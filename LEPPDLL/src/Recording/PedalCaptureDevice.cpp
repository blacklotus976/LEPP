#include "PedalCaptureDevice.h"
#include <functiondiscoverykeys_devpkey.h>
#include <ksmedia.h>
#include <cmath>
#include <cstring>
#include <algorithm>
#include <iostream>

#pragma comment(lib, "propsys.lib")
#pragma comment(lib, "ole32.lib")

namespace {

std::string wideToUtf8(const wchar_t* w) {
    if (!w) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return {};
    std::string s(len - 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], len, nullptr, nullptr);
    return s;
}

std::string friendlyNameOf(IMMDevice* dev) {
    std::string out = "?";
    IPropertyStore* props = nullptr;
    if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &props)) && props) {
        PROPVARIANT v; PropVariantInit(&v);
        if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR && v.pwszVal) {
            out = wideToUtf8(v.pwszVal);
        }
        PropVariantClear(&v); props->Release();
    }
    return out;
}

std::string idOf(IMMDevice* dev) {
    LPWSTR id = nullptr;
    std::string out;
    if (SUCCEEDED(dev->GetId(&id)) && id) { out = wideToUtf8(id); CoTaskMemFree(id); }
    return out;
}

bool isFloatFmt(const WAVEFORMATEX* f) {
    if (f->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) return true;
    if (f->wFormatTag == WAVE_FORMAT_EXTENSIBLE)
        return reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(f)->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
    return false;
}

} // namespace

PedalCaptureDevice::PedalCaptureDevice() = default;
PedalCaptureDevice::~PedalCaptureDevice() { close(); }

std::vector<PedalCaptureDevice::DeviceInfo> PedalCaptureDevice::listCaptureDevices() {
    std::vector<DeviceInfo> out;
    IMMDeviceEnumerator* pEnum = nullptr;
    HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool ownCom = SUCCEEDED(comHr);
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), NULL, CLSCTX_ALL,
                                 __uuidof(IMMDeviceEnumerator), (void**)&pEnum)) || !pEnum) {
        if (ownCom) CoUninitialize();
        return out;
    }
    IMMDeviceCollection* col = nullptr;
    UINT count = 0;
    pEnum->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &col);
    if (col) { col->GetCount(&count);
        for (UINT i = 0; i < count; ++i) {
            IMMDevice* dev = nullptr;
            if (FAILED(col->Item(i, &dev)) || !dev) continue;
            out.push_back({friendlyNameOf(dev), idOf(dev)});
            dev->Release();
        }
        col->Release();
    }
    pEnum->Release();
    if (ownCom) CoUninitialize();
    return out;
}

bool PedalCaptureDevice::open(const std::string& deviceId) {
    close();

    HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    m_comInit = SUCCEEDED(comHr);

    IMMDeviceEnumerator* pEnum = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), NULL, CLSCTX_ALL,
                                 __uuidof(IMMDeviceEnumerator), (void**)&pEnum)) || !pEnum) {
        return false;
    }

    if (deviceId.empty()) {
        pEnum->GetDefaultAudioEndpoint(eCapture, eConsole, &m_device);
    } else {
        std::wstring wid(deviceId.begin(), deviceId.end()); // device IDs are ASCII-safe GUID-based strings
        pEnum->GetDevice(wid.c_str(), &m_device);
    }
    pEnum->Release();
    if (!m_device) { std::cerr << "[PedalCapture] could not open device '" << deviceId << "'\n"; return false; }

    if (FAILED(m_device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, NULL, (void**)&m_audioClient))) {
        std::cerr << "[PedalCapture] Activate(IAudioClient) failed\n"; close(); return false;
    }

    // Without this, Windows has no declared category for this capture
    // stream and several drivers default an undeclared mic-in capture to
    // AudioCategory_Communications -- which engages "communications mode"
    // audio processing (AEC/ducking/channel-steering enhancements) on OTHER
    // active streams system-wide for as long as this stream is open,
    // including this app's own stereo OUTPUT stream. That's the likely
    // cause of "pedal plugged in -> app's own audio goes right-channel-only
    // while unrelated apps like YouTube stay fine" -- this stream is a
    // level-detector, not a voice call, so declare it as Other explicitly.
    {
        IAudioClient2* client2 = nullptr;
        if (SUCCEEDED(m_audioClient->QueryInterface(__uuidof(IAudioClient2), (void**)&client2)) && client2) {
            AudioClientProperties props{};
            props.cbSize = sizeof(props);
            props.eCategory = AudioCategory_Other;
            client2->SetClientProperties(&props);
            client2->Release();
        }
    }

    WAVEFORMATEX* mix = nullptr;
    m_audioClient->GetMixFormat(&mix);
    m_sampleRate = mix ? mix->nSamplesPerSec : 44100.0;

    // Shared mode + autoconvert: this device may simultaneously be used
    // elsewhere (or not), and we don't need exclusive/low-latency here —
    // pedal presses are a slow, human-timescale event, not real-time audio.
    DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                  AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    HRESULT hr = m_audioClient->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 0, 0, mix, NULL);
    if (FAILED(hr)) {
        std::cerr << "[PedalCapture] Initialize failed 0x" << std::hex << hr << std::dec << "\n";
        if (mix) CoTaskMemFree(mix);
        close(); return false;
    }
    m_srcChannels = mix->nChannels;
    m_srcBits     = mix->wBitsPerSample;
    m_srcFloat    = isFloatFmt(mix);
    if (mix) CoTaskMemFree(mix);

    m_event = CreateEvent(NULL, FALSE, FALSE, NULL);
    m_audioClient->SetEventHandle(m_event);
    if (FAILED(m_audioClient->GetService(__uuidof(IAudioCaptureClient), (void**)&m_captureClient))) {
        std::cerr << "[PedalCapture] GetService(IAudioCaptureClient) failed\n"; close(); return false;
    }

    m_keepRunning.store(true);
    m_running.store(true);
    m_audioClient->Start();
    m_captureThread = std::thread(&PedalCaptureDevice::captureLoop, this);
    std::cout << "[PedalCapture] monitoring '" << friendlyNameOf(m_device) << "' @ " << m_sampleRate << " Hz\n";
    return true;
}

void PedalCaptureDevice::close() {
    m_keepRunning.store(false);
    if (m_event) SetEvent(m_event);
    if (m_captureThread.joinable()) m_captureThread.join();
    if (m_audioClient) m_audioClient->Stop();
    if (m_captureClient) { m_captureClient->Release(); m_captureClient = nullptr; }
    if (m_audioClient)   { m_audioClient->Release();   m_audioClient   = nullptr; }
    if (m_device)        { m_device->Release();        m_device        = nullptr; }
    if (m_event)         { CloseHandle(m_event);       m_event         = nullptr; }
    if (m_comInit)       { CoUninitialize();           m_comInit       = false; }
    m_running.store(false);
    m_calState.store(CalibrationState::Idle);
    m_calibrated.store(false);
}

void PedalCaptureDevice::beginCalibration(float timeoutSeconds) {
    m_baselineSumSq = 0.0;
    m_baselineSamples = 0;
    m_baselineTargetSamples = static_cast<size_t>(m_sampleRate * 1.0); // ~1s ambient noise floor
    m_calTimeoutSamples = static_cast<size_t>(m_sampleRate * timeoutSeconds);
    m_calElapsedSamples = 0;
    m_pressPeakRms = 0.0f;
    m_calibrated.store(false);
    m_calState.store(CalibrationState::MeasuringBaseline);
}

std::string PedalCaptureDevice::calibrationInstruction() const {
    switch (m_calState.load(std::memory_order_relaxed)) {
        case CalibrationState::Idle:              return "Click \"Detect Pedal\" to start.";
        case CalibrationState::MeasuringBaseline: return "Measuring silence -- don't touch the pedal yet...";
        case CalibrationState::WaitingForPress:   return "Now PRESS the pedal once.";
        case CalibrationState::Detected:          return "Pedal detected! Ready to use.";
        case CalibrationState::TimedOut:          return "No press detected in time -- click \"Detect Pedal\" to retry.";
    }
    return "";
}

void PedalCaptureDevice::processWindow(const float* mono, size_t n) {
    // Exponential-moving-average RMS -- ~10ms time constant at this
    // sample rate, smooth enough to ignore single-sample clicks from
    // digital noise but fast enough to catch a real footswitch transient.
    static thread_local float ema = 0.0f;
    const float decay = static_cast<float>(std::exp(-1.0 / (0.010 * m_sampleRate)));

    for (size_t i = 0; i < n; ++i) {
        float s = mono[i];
        ema = ema * decay + (s * s) * (1.0f - decay);
        float rms = std::sqrt(std::max(0.0f, ema));
        m_currentRms.store(rms, std::memory_order_relaxed);

        CalibrationState st = m_calState.load(std::memory_order_relaxed);
        if (st == CalibrationState::MeasuringBaseline) {
            m_baselineSumSq += static_cast<double>(s) * s;
            if (++m_baselineSamples >= m_baselineTargetSamples) {
                double baselineRms = std::sqrt(m_baselineSumSq / std::max<size_t>(1, m_baselineSamples));
                // Threshold = well above the ambient noise floor, with a
                // sane floor of its own so a dead-silent line doesn't end
                // up with a threshold of ~0 (which would false-trigger on
                // any tiny hum).
                float thr = static_cast<float>(baselineRms * 6.0 + 0.01);
                m_threshold.store(thr, std::memory_order_relaxed);
                m_calElapsedSamples = 0;
                m_calState.store(CalibrationState::WaitingForPress);
            }
        } else if (st == CalibrationState::WaitingForPress) {
            float thr = m_threshold.load(std::memory_order_relaxed);
            if (rms > thr) {
                m_calibrated.store(true);
                m_calState.store(CalibrationState::Detected);
                m_pressEdges.fetch_add(1, std::memory_order_relaxed);
                m_above = true;
                m_refractorySamplesLeft = static_cast<size_t>(m_sampleRate * 0.3); // 300ms debounce
            } else if (++m_calElapsedSamples >= m_calTimeoutSamples) {
                m_calState.store(CalibrationState::TimedOut);
            }
        } else if (m_calibrated.load(std::memory_order_relaxed)) {
            // Runtime edge detection, once calibrated.
            if (m_refractorySamplesLeft > 0) {
                --m_refractorySamplesLeft;
                continue;
            }
            float thr = m_threshold.load(std::memory_order_relaxed);
            bool above = rms > thr;
            if (above && !m_above) {
                m_pressEdges.fetch_add(1, std::memory_order_relaxed);
                firePress(i);
                m_refractorySamplesLeft = static_cast<size_t>(m_sampleRate * 0.3);
            }
            m_above = above;
        }
    }
}

void PedalCaptureDevice::pushConverted(const BYTE* data, UINT32 frames, bool silent) {
    if (m_monoScratch.size() < frames) m_monoScratch.assign(frames, 0.0f);
    const int ch = m_srcChannels < 1 ? 1 : m_srcChannels;

    if (silent || !data) {
        std::fill(m_monoScratch.begin(), m_monoScratch.begin() + frames, 0.0f);
    } else if (m_srcFloat && m_srcBits == 32) {
        const float* p = reinterpret_cast<const float*>(data);
        for (UINT32 i = 0; i < frames; ++i) { float s = 0.f; for (int c = 0; c < ch; ++c) s += p[i*ch+c]; m_monoScratch[i] = s / ch; }
    } else if (!m_srcFloat && m_srcBits == 16) {
        const int16_t* p = reinterpret_cast<const int16_t*>(data);
        for (UINT32 i = 0; i < frames; ++i) { int s = 0; for (int c = 0; c < ch; ++c) s += p[i*ch+c]; m_monoScratch[i] = (float)s / (32768.0f * ch); }
    } else {
        std::fill(m_monoScratch.begin(), m_monoScratch.begin() + frames, 0.0f); // unknown format -> safe silence
    }
    if (m_tap) m_tap(m_monoScratch.data(), frames, m_sampleRate);
    processWindow(m_monoScratch.data(), frames);
}

void PedalCaptureDevice::firePress(size_t sampleInPacket) {
    if (!m_qpcFreq) { LARGE_INTEGER f; QueryPerformanceFrequency(&f); m_qpcFreq = f.QuadPart; }
    int64_t qpc;
    if (m_packetQpc100ns) {
        // Packet start (100 ns units) + offset of the crossing sample -> QPC ticks.
        const double t100 = (double)m_packetQpc100ns + (double)sampleInPacket * 1e7 / m_sampleRate;
        qpc = (int64_t)(t100 * (double)m_qpcFreq / 1e7);
    } else {
        LARGE_INTEGER t; QueryPerformanceCounter(&t); qpc = t.QuadPart;
    }
    std::lock_guard<std::mutex> lk(m_cbMutex);
    if (m_onPress) m_onPress(qpc);
}

void PedalCaptureDevice::captureLoop() {
    while (m_keepRunning.load(std::memory_order_relaxed)) {
        WaitForSingleObject(m_event, 200);
        if (!m_keepRunning.load(std::memory_order_relaxed)) break;

        UINT32 packet = 0;
        if (FAILED(m_captureClient->GetNextPacketSize(&packet))) continue;
        while (packet > 0) {
            BYTE* pData = nullptr; UINT32 frames = 0; DWORD flags = 0; UINT64 qpcPos = 0;
            if (FAILED(m_captureClient->GetBuffer(&pData, &frames, &flags, nullptr, &qpcPos))) break;
            m_packetQpc100ns = qpcPos;
            pushConverted(pData, frames, (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0);
            m_captureClient->ReleaseBuffer(frames);
            if (FAILED(m_captureClient->GetNextPacketSize(&packet))) break;
        }
    }
}
