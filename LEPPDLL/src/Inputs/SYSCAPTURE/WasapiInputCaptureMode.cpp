#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "WasapiInputCaptureMode.h"
#include "LiveAudioBus.h"
#include "GuitarScopePanel.h"
#include "ENGINES_PARAMS.h"

#include <avrt.h>                             // MMCSS "Pro Audio" (ASIO-class scheduling)
#include <functiondiscoverykeys_devpkey.h>   // PKEY_Device_FriendlyName
#include <mmreg.h>
#include <ksmedia.h>                          // KSDATAFORMAT_SUBTYPE_*
#include <cstdint>
#include <algorithm>
#include <cctype>
#include <iostream>

#pragma comment(lib, "avrt.lib")
#pragma comment(lib, "propsys.lib")
#pragma comment(lib, "ole32.lib")

// ── helpers ───────────────────────────────────────────────────────────────────
static bool isFloatFmt(const WAVEFORMATEX* f) {
    if (f->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) return true;
    if (f->wFormatTag == WAVE_FORMAT_PCM)        return false;
    if (f->wFormatTag == WAVE_FORMAT_EXTENSIBLE)
        return reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(f)->SubFormat
               == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
    return false;
}

static std::string friendlyName(IMMDevice* dev) {
    std::string out = "?";
    IPropertyStore* props = nullptr;
    if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &props)) && props) {
        PROPVARIANT v; PropVariantInit(&v);
        if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR && v.pwszVal) {
            int len = WideCharToMultiByte(CP_UTF8, 0, v.pwszVal, -1, nullptr, 0, nullptr, nullptr);
            if (len > 1) { std::string s(len - 1, '\0');
                WideCharToMultiByte(CP_UTF8, 0, v.pwszVal, -1, &s[0], len, nullptr, nullptr); out = s; }
        }
        PropVariantClear(&v); props->Release();
    }
    return out;
}

WasapiInputCaptureMode::WasapiInputCaptureMode()  = default;
WasapiInputCaptureMode::~WasapiInputCaptureMode() { shutdown(); }


int WasapiInputCaptureMode::chooseAndActivateDevice() {
    IMMDeviceEnumerator* pEnum = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), NULL, CLSCTX_ALL,
                                __uuidof(IMMDeviceEnumerator), (void**)&pEnum)) || !pEnum)
        return -1;

    std::string sel = deviceSelector;
    std::transform(sel.begin(), sel.end(), sel.begin(), ::tolower);
    bool numeric = !sel.empty() && std::all_of(sel.begin(), sel.end(), [](unsigned char c){ return std::isdigit(c); });

    // list all active capture endpoints (for the log + selection)
    IMMDeviceCollection* col = nullptr;
    UINT count = 0;
    pEnum->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &col);
    if (col) col->GetCount(&count);

    std::cout << "\n[WasapiInput] capture (recording) devices:\n";
    int picked = -1;
    for (UINT i = 0; i < count; ++i) {
        IMMDevice* dev = nullptr;
        if (FAILED(col->Item(i, &dev)) || !dev) continue;
        std::string nm = friendlyName(dev);
        std::string nml = nm; std::transform(nml.begin(), nml.end(), nml.begin(), ::tolower);
        bool match = (numeric && (int)i == std::stoi(sel)) ||
                     (!numeric && sel != "default" && sel != "auto" && !sel.empty() && nml.find(sel) != std::string::npos);
        std::cout << "   [" << i << "] " << nm << (match ? "   <= SELECTED" : "") << "\n";
        if (match && picked < 0) { pDevice = dev; chosenName = nm; picked = (int)i; }
        else dev->Release();
    }
    if (col) col->Release();

    if (!pDevice) {   // default recording endpoint (usually the mic — pick line-in by name/index)
        if (SUCCEEDED(pEnum->GetDefaultAudioEndpoint(eCapture, eConsole, &pDevice)) && pDevice) {
            chosenName = friendlyName(pDevice) + " (default)";
            std::cout << "   -> using DEFAULT recording endpoint: " << chosenName << "\n";
        }
    }
    std::cout << "   (select the blue LINE-IN via input_device = its index or a name substring like \"line\")\n\n";
    pEnum->Release();
    return pDevice ? 0 : -1;
}


bool WasapiInputCaptureMode::init(const std::map<std::string, std::string>& params) {
    auto get = [&](const std::string& k, const std::string& d) {
        auto it = params.find(k); return it != params.end() ? it->second : d;
    };
    deviceSelector = get("input_device", "default");
    captureSr      = std::stod(get("capture_sample_rate", std::to_string(SAMPLE_RATE)));
    auto boolp = [&](const std::string& k, bool d) {
        std::string v = get(k, d ? "true" : "false");
        std::transform(v.begin(), v.end(), v.begin(), ::tolower);
        return !(v == "0" || v == "false" || v == "no" || v == "off");
    };
    wasapiExclusive = boolp("wasapi_exclusive", true);
    showScope       = boolp("show_scope", true);
    // 1024 (~23ms) was too tight and caused constant underruns (DiagLog.h
    // evidence). 8192 (~186ms) fixed that but carried more monitoring latency
    // than needed. 3072 (~70ms) keeps real headroom without the extra delay —
    // matches GuitarInputCaptureMode.cpp's own cap for consistency.
    try { monitorCap = (size_t)std::stoul(get("monitor_latency_cap", "3072")); } catch (...) { monitorCap = 3072; }

    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    comInit = SUCCEEDED(hr);                 // balance CoUninitialize only if we owned it
    if (chooseAndActivateDevice() != 0) std::cerr << "[WasapiInput] no capture device found - staying selected, doing nothing\n";
    LiveAudioBus::instance().configure();
    return true;
}


void WasapiInputCaptureMode::start() {
    if (running.load() || !pDevice) return;

    if (FAILED(pDevice->Activate(__uuidof(IAudioClient), CLSCTX_ALL, NULL, (void**)&pAudioClient))) {
        std::cerr << "[WasapiInput] Activate(IAudioClient) failed\n"; return;
    }

    const UINT32 targetRate = (UINT32)captureSr;
    WAVEFORMATEX* pMix = nullptr;
    pAudioClient->GetMixFormat(&pMix);
    REFERENCE_TIME defP = 0, minP = 0;
    pAudioClient->GetDevicePeriod(&defP, &minP);

    // Our robust fallback format: MONO 32-bit float @ target rate (shared+autoconvert
    // lets WASAPI down-mix + resample the device to exactly this — always float).
    WAVEFORMATEXTENSIBLE reqFmt{};
    reqFmt.Format.wFormatTag      = WAVE_FORMAT_EXTENSIBLE;
    reqFmt.Format.nChannels       = 1;
    reqFmt.Format.nSamplesPerSec  = targetRate;
    reqFmt.Format.wBitsPerSample  = 32;
    reqFmt.Format.nBlockAlign     = 4;
    reqFmt.Format.nAvgBytesPerSec = targetRate * 4;
    reqFmt.Format.cbSize          = 22;
    reqFmt.Samples.wValidBitsPerSample = 32;
    reqFmt.dwChannelMask          = SPEAKER_FRONT_CENTER;
    reqFmt.SubFormat              = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;

    AUDCLNT_SHAREMODE mode  = AUDCLNT_SHAREMODE_SHARED;
    DWORD             flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
    WAVEFORMATEX*     useFmt = nullptr;
    REFERENCE_TIME    dur   = 0;
    exclusiveActive = false;

    // EXCLUSIVE (lowest latency) only when the device's native mix format already
    // matches our target rate (so no resample is needed) AND exclusive accepts it.
    if (wasapiExclusive && pMix && pMix->nSamplesPerSec == targetRate &&
        pAudioClient->IsFormatSupported(AUDCLNT_SHAREMODE_EXCLUSIVE, pMix, nullptr) == S_OK) {
        mode = AUDCLNT_SHAREMODE_EXCLUSIVE; useFmt = pMix; dur = (minP > 0 ? minP : 30000);
    } else {
        mode = AUDCLNT_SHAREMODE_SHARED;
        flags |= (AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY);
        useFmt = &reqFmt.Format; dur = 0;
    }

    HRESULT hr = pAudioClient->Initialize(mode, flags, dur, 0, useFmt, NULL);

    if (hr == AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED && mode == AUDCLNT_SHAREMODE_EXCLUSIVE) {
        UINT32 aligned = 0; pAudioClient->GetBufferSize(&aligned);
        pAudioClient->Release(); pAudioClient = nullptr;
        if (aligned > 0 && SUCCEEDED(pDevice->Activate(__uuidof(IAudioClient), CLSCTX_ALL, NULL, (void**)&pAudioClient))) {
            dur = (REFERENCE_TIME)(10000000.0 * aligned / targetRate + 0.5);
            hr = pAudioClient->Initialize(mode, flags, dur, 0, useFmt, NULL);
        }
    }
    if (FAILED(hr) && mode == AUDCLNT_SHAREMODE_EXCLUSIVE) {   // guarantee capture: shared fallback
        if (pAudioClient) { pAudioClient->Release(); pAudioClient = nullptr; }
        if (SUCCEEDED(pDevice->Activate(__uuidof(IAudioClient), CLSCTX_ALL, NULL, (void**)&pAudioClient))) {
            mode = AUDCLNT_SHAREMODE_SHARED;
            flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
            useFmt = &reqFmt.Format; dur = 0;
            hr = pAudioClient->Initialize(mode, flags, dur, 0, useFmt, NULL);
        }
    }
    if (FAILED(hr)) { std::cerr << "[WasapiInput] Initialize failed 0x" << std::hex << hr << std::dec << "\n";
                      if (pMix) CoTaskMemFree(pMix); return; }

    exclusiveActive = (mode == AUDCLNT_SHAREMODE_EXCLUSIVE);
    srcChannels = useFmt->nChannels;
    srcBits     = useFmt->wBitsPerSample;
    srcFloat    = isFloatFmt(useFmt);
    if (pMix) CoTaskMemFree(pMix);

    hEvent = CreateEvent(NULL, FALSE, FALSE, NULL);
    pAudioClient->SetEventHandle(hEvent);
    if (FAILED(pAudioClient->GetService(__uuidof(IAudioCaptureClient), (void**)&pCaptureClient))) {
        std::cerr << "[WasapiInput] GetService(IAudioCaptureClient) failed\n"; return;
    }

    LiveAudioBus::instance().setMaxDepth(monitorCap);
    LiveAudioBus::instance().setActive(true);
    keepRunning.store(true);
    running.store(true);
    pAudioClient->Start();
    captureThread = std::thread(&WasapiInputCaptureMode::captureLoop, this);
    SetThreadPriority(captureThread.native_handle(), THREAD_PRIORITY_TIME_CRITICAL);

    std::cout << "[WasapiInput] capturing '" << chosenName << "' @ " << targetRate << " Hz  ["
              << (exclusiveActive ? "WASAPI exclusive" : "shared+autoconvert") << "]  src="
              << srcChannels << "ch/" << srcBits << (srcFloat ? "f" : "i") << "  (no PortAudio)\n";

    if (showScope) {
        if (!scope) scope = std::make_unique<GuitarScopePanel>();
        scope->start("Guitar Input - Live Scope (native WASAPI)", 780, 460);
    }
}


void WasapiInputCaptureMode::pushConverted(const BYTE* data, UINT32 frames, bool silent) {
    if (monoScratch.size() < frames) monoScratch.assign(frames, 0.0f);
    const int ch = srcChannels < 1 ? 1 : srcChannels;

    if (silent || !data) {
        for (UINT32 i = 0; i < frames; ++i) monoScratch[i] = 0.0f;
    } else if (srcFloat && srcBits == 32) {
        const float* p = reinterpret_cast<const float*>(data);
        for (UINT32 i = 0; i < frames; ++i) { float s = 0.f; for (int c = 0; c < ch; ++c) s += p[i*ch+c]; monoScratch[i] = s / ch; }
    } else if (!srcFloat && srcBits == 16) {
        const int16_t* p = reinterpret_cast<const int16_t*>(data);
        for (UINT32 i = 0; i < frames; ++i) { int s = 0; for (int c = 0; c < ch; ++c) s += p[i*ch+c]; monoScratch[i] = (float)s / (32768.0f * ch); }
    } else if (!srcFloat && srcBits == 32) {
        const int32_t* p = reinterpret_cast<const int32_t*>(data);
        for (UINT32 i = 0; i < frames; ++i) { double s = 0; for (int c = 0; c < ch; ++c) s += p[i*ch+c]; monoScratch[i] = (float)(s / (2147483648.0 * ch)); }
    } else if (!srcFloat && srcBits == 24) {
        for (UINT32 i = 0; i < frames; ++i) { double acc = 0;
            for (int c = 0; c < ch; ++c) { const BYTE* b = data + (i*ch + c) * 3;
                int32_t v = (int32_t)(b[0] | (b[1] << 8) | (b[2] << 16)); if (v & 0x800000) v |= ~0xFFFFFF; acc += v; }
            monoScratch[i] = (float)(acc / (8388608.0 * ch)); }
    } else {
        for (UINT32 i = 0; i < frames; ++i) monoScratch[i] = 0.0f;   // unknown format -> silence (safe)
    }
    LiveAudioBus::instance().push(monoScratch.data(), frames);
}


void WasapiInputCaptureMode::captureLoop() {
    // MMCSS "Pro Audio" — same real-time class ASIO drivers use.
    DWORD  idx = 0;
    HANDLE hMmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &idx);
    if (hMmcss) AvSetMmThreadPriority(hMmcss, AVRT_PRIORITY_CRITICAL);

    while (keepRunning.load()) {
        WaitForSingleObject(hEvent, 200);
        if (!keepRunning.load()) break;

        UINT32 packet = 0;
        if (FAILED(pCaptureClient->GetNextPacketSize(&packet))) continue;
        while (packet > 0) {
            BYTE* pData = nullptr; UINT32 frames = 0; DWORD flags = 0;
            if (FAILED(pCaptureClient->GetBuffer(&pData, &frames, &flags, nullptr, nullptr))) break;
            pushConverted(pData, frames, (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0);
            pCaptureClient->ReleaseBuffer(frames);
            if (FAILED(pCaptureClient->GetNextPacketSize(&packet))) break;
        }
    }
    if (hMmcss) AvRevertMmThreadCharacteristics(hMmcss);
}


void WasapiInputCaptureMode::stop() {
    if (!running.load()) return;
    if (scope) scope->stop();
    keepRunning.store(false);
    if (hEvent) SetEvent(hEvent);                 // wake the capture thread to exit
    if (captureThread.joinable()) captureThread.join();
    if (pAudioClient) pAudioClient->Stop();
    LiveAudioBus::instance().setActive(false);
    running.store(false);
}


void WasapiInputCaptureMode::shutdown() {
    stop();
    if (pCaptureClient) { pCaptureClient->Release(); pCaptureClient = nullptr; }
    if (pAudioClient)   { pAudioClient->Release();   pAudioClient   = nullptr; }
    if (pDevice)        { pDevice->Release();        pDevice        = nullptr; }
    if (hEvent)         { CloseHandle(hEvent);       hEvent         = nullptr; }
    if (comInit)        { CoUninitialize();          comInit        = false; }
}


std::any WasapiInputCaptureMode::passInfo() const {
    std::map<std::string, std::string> info;
    info["mode"]   = "WasapiInputCapture";
    info["device"] = chosenName;
    info["backend"] = exclusiveActive ? "wasapi_exclusive" : "wasapi_shared";
    return info;
}
