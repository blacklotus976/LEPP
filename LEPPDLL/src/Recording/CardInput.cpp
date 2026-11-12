// CardInput.cpp -- see CardInput.h.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "CardInput.h"
#include "PedalCaptureDevice.h"
#include <windows.h>
#include <Audioclient.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#include <ksmedia.h>
#include <functiondiscoverykeys_devpkey.h>

namespace lepp_rec {
namespace {
const CLSID kEnumerator = __uuidof(MMDeviceEnumerator);
const IID kEnumeratorI = __uuidof(IMMDeviceEnumerator);
const IID kClient = __uuidof(IAudioClient);
const IID kCapture = __uuidof(IAudioCaptureClient);
template <class T> void drop(T*& p) { if (p) { p->Release(); p = nullptr; } }
std::wstring wide(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w((size_t)std::max(0, n - 1), L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}
} // namespace

std::vector<CardInput::Device> CardInput::list() {
    std::vector<Device> v;
    for (const auto& d : PedalCaptureDevice::listCaptureDevices()) v.push_back({ d.name, d.id });
    v.push_back({ "What the computer is playing", "loopback" });
    return v;
}

bool CardInput::open(const Device& device, int sampleRate, std::string& err) {
    close();
    m_device = device;
    m_rate = sampleRate > 0 ? sampleRate : 48000;
    m_openState.store(0);
    m_keep.store(true);
    m_thread = std::thread(&CardInput::loop, this);
    for (int i = 0; i < 400 && m_openState.load() == 0; ++i) Sleep(5);
    if (m_openState.load() != 1) {
        err = m_openState.load() == 0 ? "The sound card did not answer." : m_openError;
        close();
        return false;
    }
    return true;
}

void CardInput::close() {
    m_keep.store(false);
    if (m_thread.joinable()) m_thread.join();
    m_running.store(false);
    peakL.store(0.0f); peakR.store(0.0f);
}

void CardInput::loop() {
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IMMDeviceEnumerator* en = nullptr; IMMDevice* dev = nullptr; IAudioClient* client = nullptr; IAudioCaptureClient* cap = nullptr;
    const bool loopback = m_device.id == "loopback";
    const auto failed = [&](const char* what, HRESULT hr) {
        char b[220];
        sprintf_s(b, "%s (0x%08lX)", what, (unsigned long)hr);
        m_openError = b;
        m_openState.store(-1);
    };
    do {
        HRESULT hr = CoCreateInstance(kEnumerator, nullptr, CLSCTX_ALL, kEnumeratorI, (void**)&en);
        if (FAILED(hr)) { failed("Windows audio devices are not available", hr); break; }
        hr = loopback ? en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)
                      : m_device.id.empty() ? en->GetDefaultAudioEndpoint(eCapture, eConsole, &dev)
                                            : en->GetDevice(wide(m_device.id).c_str(), &dev);
        if (FAILED(hr)) { failed("That input is not there any more", hr); break; }
        hr = dev->Activate(kClient, CLSCTX_ALL, nullptr, (void**)&client);
        if (FAILED(hr)) { failed("Could not open that input", hr); break; }
        // Ask for the card's own signal: no Windows noise suppression or automatic gain.
        const auto askRaw = [&] {
            IAudioClient2* c2 = nullptr;
            bool raw = false;
            if (!loopback && SUCCEEDED(client->QueryInterface(__uuidof(IAudioClient2), (void**)&c2))) {
                AudioClientProperties pr{};
                pr.cbSize = sizeof(pr);
                pr.eCategory = AudioCategory_Media;
                pr.Options = AUDCLNT_STREAMOPTIONS_RAW;
                raw = SUCCEEDED(c2->SetClientProperties(&pr));
                c2->Release();
            }
            return raw;
        };
        // 1. EXCLUSIVE at the rate asked for: LEPP sets the card's hardware rate
        //    itself, nothing of Windows in between (no mixer, no processing, no
        //    converter). 2. If the card refuses: SHARED at Windows' rate for the
        //    card, unconverted, and LEPP's own converter takes it to the output rate.
        const int want = m_cardRate > 0 ? m_cardRate : m_rate;
        auto makeFmt = [](int rate, WORD bits, WORD valid, bool isFloat) {
            WAVEFORMATEXTENSIBLE e{};
            e.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE; e.Format.nChannels = 2; e.Format.nSamplesPerSec = (DWORD)rate;
            e.Format.wBitsPerSample = bits; e.Format.nBlockAlign = (WORD)(2 * bits / 8); e.Format.nAvgBytesPerSec = (DWORD)rate * e.Format.nBlockAlign;
            e.Format.cbSize = sizeof(e) - sizeof(WAVEFORMATEX); e.Samples.wValidBitsPerSample = valid;
            e.dwChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
            e.SubFormat = isFloat ? KSDATAFORMAT_SUBTYPE_IEEE_FLOAT : KSDATAFORMAT_SUBTYPE_PCM;
            return e; };
        int capRate = want, kind = 0;   // kind: 0 float32, 1 int32 (24 or 32 valid), 2 int24 packed, 3 int16
        bool excl = false, raw = false;
        if (!loopback && m_tryExclusive) {
            struct Cand { WORD bits, valid; bool f; int kind, id; };
            const Cand cands[] = { {32, 32, true, 0, 1}, {32, 24, false, 1, 3}, {24, 24, false, 2, 4}, {32, 32, false, 1, 2}, {16, 16, false, 3, 5} };
            REFERENCE_TIME def = 0, mn = 0; client->GetDevicePeriod(&def, &mn);
            if (def <= 0) def = 100000;
            for (const auto& c : cands) {
                if (m_format != 0 && c.id != m_format) continue;
                WAVEFORMATEXTENSIBLE e = makeFmt(want, c.bits, c.valid, c.f);
                if (client->IsFormatSupported(AUDCLNT_SHAREMODE_EXCLUSIVE, &e.Format, nullptr) != S_OK) continue;
                hr = client->Initialize(AUDCLNT_SHAREMODE_EXCLUSIVE, 0, def * 4, def, &e.Format, nullptr);
                if (hr == AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED) {
                    UINT32 aligned = 0; client->GetBufferSize(&aligned); drop(client);
                    if (FAILED(dev->Activate(kClient, CLSCTX_ALL, nullptr, (void**)&client))) break;
                    const REFERENCE_TIME per = (REFERENCE_TIME)(1e7 * aligned / want + 0.5);
                    hr = client->Initialize(AUDCLNT_SHAREMODE_EXCLUSIVE, 0, per * 4, per, &e.Format, nullptr);
                }
                if (SUCCEEDED(hr)) { excl = true; kind = c.kind; capRate = want; openedBits.store(c.valid); openedFloat.store(c.f); break; }
                drop(client);
                if (FAILED(dev->Activate(kClient, CLSCTX_ALL, nullptr, (void**)&client))) break;
            }
        }
        if (!excl) {
            raw = askRaw();
            WAVEFORMATEX* mix = nullptr;
            capRate = (!loopback && SUCCEEDED(client->GetMixFormat(&mix)) && mix) ? (int)mix->nSamplesPerSec : m_rate;
            if (mix) CoTaskMemFree(mix);
            WAVEFORMATEXTENSIBLE f = makeFmt(capRate, 32, 32, true);
            const DWORD flags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | (loopback ? AUDCLNT_STREAMFLAGS_LOOPBACK : 0);
            hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 1000000 /* 100 ms */, 0, &f.Format, nullptr);
            if (FAILED(hr) && raw) {   // this driver refuses raw: the ordinary stream then
                raw = false;
                drop(client);
                if (SUCCEEDED(dev->Activate(kClient, CLSCTX_ALL, nullptr, (void**)&client)))
                    hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 1000000, 0, &f.Format, nullptr);
            }
        }
        if (!excl) { openedBits.store(32); openedFloat.store(true); }   // shared: Windows hands over 32-bit float
        rawMode.store(raw || excl);
        exclusiveMode.store(excl);
        captureRate.store(capRate);
        if (FAILED(hr)) {
            failed(hr != AUDCLNT_E_DEVICE_IN_USE ? "The card refused the stream" : loopback ? "The sound output holds the card exclusively: choose WASAPI shared or PortAudio as output to record what the computer plays" : "Another program holds this input exclusively", hr);
            break;
        }
        m_jit.init(m_rate, capRate);   // before anyone pulls: open() publishes the card only after this thread reports running
        hr = client->GetService(kCapture, (void**)&cap);
        if (FAILED(hr)) { failed("The card gave no capture service", hr); break; }
        hr = client->Start();
        if (FAILED(hr)) { failed("The card would not start", hr); break; }
        {   // the packet size Windows works in: the ring keeps two of them in hand
            REFERENCE_TIME def = 0, mn = 0;
            if (SUCCEEDED(client->GetDevicePeriod(&def, &mn)) && def > 0) m_jit.setPeriod((size_t)((double)def * 1e-7 * capRate + 0.5));
        }
        m_running.store(true);
        m_openState.store(1);
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
        std::vector<float> conv;
        while (m_keep.load()) {
            UINT32 packet = 0;
            if (FAILED(cap->GetNextPacketSize(&packet))) break;
            if (packet == 0) { Sleep(2); continue; }
            BYTE* data = nullptr; UINT32 frames = 0; DWORD fl = 0;
            if (FAILED(cap->GetBuffer(&data, &frames, &fl, nullptr, nullptr))) break;
            if ((fl & AUDCLNT_BUFFERFLAGS_SILENT) || kind == 0) m_jit.push((fl & AUDCLNT_BUFFERFLAGS_SILENT) ? nullptr : reinterpret_cast<const float*>(data), frames);
            else {   // exclusive integer formats -> float
                const size_t n = (size_t)frames * 2;
                if (conv.size() < n) conv.resize(n);
                if (kind == 1) { const int32_t* p = (const int32_t*)data; for (size_t i = 0; i < n; ++i) conv[i] = (float)(p[i] * (1.0 / 2147483648.0)); }
                else if (kind == 2) { const uint8_t* b = (const uint8_t*)data; for (size_t i = 0; i < n; ++i) { const int32_t v = (int32_t)((uint32_t)b[3*i] << 8 | (uint32_t)b[3*i+1] << 16 | (uint32_t)b[3*i+2] << 24) >> 8; conv[i] = (float)(v * (1.0 / 8388608.0)); } }
                else { const int16_t* p = (const int16_t*)data; for (size_t i = 0; i < n; ++i) conv[i] = p[i] * (1.0f / 32768.0f); }
                m_jit.push(conv.data(), frames);
            }
            cap->ReleaseBuffer(frames);
        }
        client->Stop();
    } while (false);
    m_running.store(false);
    drop(cap); drop(client); drop(dev); drop(en);
    if (SUCCEEDED(co)) CoUninitialize();
}

void CardInput::pull(float* out, size_t frames) {
    const size_t n = frames * 2;
    m_jit.pull(out, frames);
    const float g = gain.load(std::memory_order_relaxed);
    for (size_t i = 0; i < n; ++i) out[i] *= g;
    fx.process(out, frames);
    float pl = 0.0f, pr = 0.0f;
    for (size_t i = 0; i < frames; ++i) { pl = std::max(pl, std::fabs(out[2 * i])); pr = std::max(pr, std::fabs(out[2 * i + 1])); }
    if (pl > peakL.load(std::memory_order_relaxed)) peakL.store(pl, std::memory_order_relaxed);
    if (pr > peakR.load(std::memory_order_relaxed)) peakR.store(pr, std::memory_order_relaxed);
}

} // namespace lepp_rec
