#include "WasapiAPI.h"
#include "../AudioApiSettingsPanel.h"
#include <iostream>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <cmath>
#include <functiondiscoverykeys_devpkey.h>
#include <ksmedia.h>
#include <avrt.h>                    // MMCSS "Pro Audio" real-time scheduling (like ASIO)
#pragma comment(lib, "avrt.lib")

namespace {

template <class T> void safeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }

std::string lowerStr(std::string s) { std::transform(s.begin(), s.end(), s.begin(), ::tolower); return s; }

std::string friendlyNameOf(IMMDevice* dev) {
    std::string out = "?";
    IPropertyStore* props = nullptr;
    if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &props)) && props) {
        PROPVARIANT v; PropVariantInit(&v);
        if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR && v.pwszVal) {
            int len = WideCharToMultiByte(CP_UTF8, 0, v.pwszVal, -1, nullptr, 0, nullptr, nullptr);
            if (len > 1) { out.assign(len - 1, '\0'); WideCharToMultiByte(CP_UTF8, 0, v.pwszVal, -1, &out[0], len, nullptr, nullptr); }
        }
        PropVariantClear(&v); props->Release();
    }
    return out;
}

bool isFloatFmt(const WAVEFORMATEX* f) {
    if (f->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) return true;
    if (f->wFormatTag == WAVE_FORMAT_EXTENSIBLE)
        return reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(f)->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
    return false;
}

WAVEFORMATEXTENSIBLE makeFormat(DWORD rate, WORD ch, WORD bits, WORD validBits, bool isFloat) {
    WAVEFORMATEXTENSIBLE f{};
    f.Format.wFormatTag      = WAVE_FORMAT_EXTENSIBLE;
    f.Format.nChannels       = ch;
    f.Format.nSamplesPerSec  = rate;
    f.Format.wBitsPerSample  = bits;
    f.Format.nBlockAlign     = (WORD)(ch * bits / 8);
    f.Format.nAvgBytesPerSec = rate * f.Format.nBlockAlign;
    f.Format.cbSize          = 22;
    f.Samples.wValidBitsPerSample = validBits;
    f.dwChannelMask          = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
    f.SubFormat              = isFloat ? KSDATAFORMAT_SUBTYPE_IEEE_FLOAT : KSDATAFORMAT_SUBTYPE_PCM;
    return f;
}

// Render endpoint by "default" / index / name substring.
IMMDevice* pickRenderDevice(IMMDeviceEnumerator* en, const std::string& selector) {
    IMMDevice* dev = nullptr;
    const std::string sel = lowerStr(selector);
    if (!sel.empty() && sel != "default" && sel != "-1") {
        const bool numeric = std::all_of(sel.begin(), sel.end(), [](unsigned char c) { return std::isdigit(c); });
        IMMDeviceCollection* col = nullptr;
        if (SUCCEEDED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col)) && col) {
            UINT n = 0; col->GetCount(&n);
            for (UINT i = 0; i < n && !dev; ++i) {
                IMMDevice* d = nullptr;
                if (FAILED(col->Item(i, &d)) || !d) continue;
                const bool match = numeric ? ((int)i == std::stoi(sel))
                                           : lowerStr(friendlyNameOf(d)).find(sel) != std::string::npos;
                if (match) dev = d; else d->Release();
            }
            col->Release();
        }
        if (!dev) std::cout << "[WASAPI] output device '" << selector << "' not found -> default device\n";
    }
    if (!dev) en->GetDefaultAudioEndpoint(eRender, eConsole, &dev);
    return dev;
}

} // namespace

std::vector<std::string> wasapiOutputDevices() {
    std::vector<std::string> out;
    const bool needUninit = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    IMMDeviceEnumerator* en = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), NULL, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en)) && en) {
        IMMDeviceCollection* col = nullptr;
        if (SUCCEEDED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col)) && col) {
            UINT n = 0; col->GetCount(&n);
            for (UINT i = 0; i < n; ++i) { IMMDevice* d = nullptr; if (SUCCEEDED(col->Item(i, &d)) && d) { out.push_back(friendlyNameOf(d)); d->Release(); } }
            col->Release();
        }
        en->Release();
    }
    if (needUninit) CoUninitialize();
    return out;
}

WasapiAPI::WasapiAPI() {}

// Windows calls this from its own threads: only flags are set here.
struct WasapiAPI::DeviceWatcher : public IMMNotificationClient {
    WasapiAPI* owner; LONG refs = 1;
    explicit DeviceWatcher(WasapiAPI* o) : owner(o) {}
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs); }
    ULONG STDMETHODCALLTYPE Release() override { LONG r = InterlockedDecrement(&refs); if (!r) delete this; return r; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** pp) override {
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IMMNotificationClient)) { *pp = this; AddRef(); return S_OK; }
        *pp = nullptr; return E_NOINTERFACE;
    }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR id) override {
        if (flow == eRender && role == eConsole) owner->onDeviceEvent(true, id, true);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR id, DWORD state) override {
        owner->onDeviceEvent(false, id, state == DEVICE_STATE_ACTIVE); return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR id) override { owner->onDeviceEvent(false, id, true); return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR id) override { owner->onDeviceEvent(false, id, false); return S_OK; }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }
};

void WasapiAPI::onDeviceEvent(bool defaultChanged, LPCWSTR id, bool nowActive) {
    const bool ours = id && m_deviceId == id;
    const bool followsWindows = lowerStr(m_selector) == "default" || m_selector == "-1";
    if (defaultChanged && (followsWindows || m_fellBack) && !ours) m_needsReopen.store(true);   // follow Windows' new output
    else if (ours && !nowActive) m_needsReopen.store(true);                                  // our device was unplugged
    else if (!defaultChanged && nowActive && m_fellBack) m_needsReopen.store(true);           // the chosen device came back
}

WasapiAPI::~WasapiAPI() {
    m_settingsPanel.reset();   // the screen reads this object: close it first
    if (m_watchEnum) {
        if (m_watcher) m_watchEnum->UnregisterEndpointNotificationCallback(m_watcher);
        m_watchEnum->Release(); m_watchEnum = nullptr;
    }
    if (m_watcher) { m_watcher->Release(); m_watcher = nullptr; }
    keepRunning.store(false);
    if (hEvent) SetEvent(hEvent);
    if (renderThread.joinable()) renderThread.join();
    if (pAudioClient) pAudioClient->Stop();
    safeRelease(pRenderClient);
    safeRelease(pAudioClient);
    safeRelease(pDevice);
    if (hEvent) CloseHandle(hEvent);
    // COM itself is released by m_com, after this (ComScope.h).
}

bool WasapiAPI::initialize(std::unique_ptr<IMusicEngine> synth_engine, const std::map<std::string, std::string>& params, const std::map<std::string, std::string>& synth_params) {
    m_params = params;
    auto get = [&](const char* k, const std::string& d) { auto it = params.find(k); return it != params.end() ? it->second : d; };
    int requestedRate = synth_params.count("sample_rate") ? std::stoi(synth_params.at("sample_rate")) : SAMPLE_RATE;
    const bool explicitRate = synth_params.count("sample_rate_explicit") != 0;
    const bool followDevice = lowerStr(get("sample_rate", "device")) == "device" && !explicitRate;
    const bool wantExclusive = lowerStr(get("exclusive", "true")) != "false";
    int bufferFrames = 0;
    try { bufferFrames = std::max(0, std::stoi(get("buffer_size", "0"))); } catch (...) {}

    // ── 1. Device ─────────────────────────────────────────────────────────────
    IMMDeviceEnumerator* pEnumerator = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), NULL, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&pEnumerator)) || !pEnumerator)
        return false;
    m_selector = get("device", get("device_id", "default"));
    pDevice = pickRenderDevice(pEnumerator, m_selector);
    if (pDevice) {
        LPWSTR wid = nullptr;
        if (SUCCEEDED(pDevice->GetId(&wid)) && wid) { m_deviceId = wid; CoTaskMemFree(wid); }
        const std::string sel = lowerStr(m_selector);
        m_fellBack = sel != "default" && sel != "-1" && lowerStr(friendlyNameOf(pDevice)).find(sel) == std::string::npos
                     && !std::all_of(sel.begin(), sel.end(), ::isdigit);
    }
    // Watch for unplugging / Windows' output switch, even when nothing could be opened.
    m_watcher = new DeviceWatcher(this);
    if (SUCCEEDED(pEnumerator->RegisterEndpointNotificationCallback(m_watcher))) m_watchEnum = pEnumerator;
    else pEnumerator->Release();
    if (!pDevice) return false;
    const std::string devName = friendlyNameOf(pDevice);

    auto activate = [&]() -> bool {
        safeRelease(pAudioClient);
        return SUCCEEDED(pDevice->Activate(__uuidof(IAudioClient), CLSCTX_ALL, NULL, (void**)&pAudioClient)) && pAudioClient;
    };
    if (!activate()) return false;

    WAVEFORMATEX* mix = nullptr;
    if (FAILED(pAudioClient->GetMixFormat(&mix)) || !mix) return false;
    const DWORD deviceRate = mix->nSamplesPerSec;
    const DWORD rate = followDevice ? deviceRate : (DWORD)requestedRate;

    REFERENCE_TIME defP = 0, minP = 0;
    pAudioClient->GetDevicePeriod(&defP, &minP);

    // Render streams are "Other" (never Communications -> no ducking/AEC).
    auto setCategory = [&]() {
        IAudioClient2* c2 = nullptr;
        if (SUCCEEDED(pAudioClient->QueryInterface(__uuidof(IAudioClient2), (void**)&c2)) && c2) {
            AudioClientProperties p{}; p.cbSize = sizeof(p); p.eCategory = AudioCategory_Other;
            c2->SetClientProperties(&p); c2->Release();
        }
    };

    HRESULT hr = E_FAIL;
    WAVEFORMATEXTENSIBLE fmt{};
    bool autoConvert = false, lowLatency = false;
    m_exclusive = false;

    // ── 2. EXCLUSIVE: hardware at `rate`, our format, period-sized buffer ───
    if (wantExclusive) {
        struct Cand { WORD bits, valid; bool f; };
        const Cand cands[] = { {32, 32, true}, {32, 24, false}, {24, 24, false}, {32, 32, false}, {16, 16, false} };
        for (const auto& c : cands) {
            WAVEFORMATEXTENSIBLE f = makeFormat(rate, 2, c.bits, c.valid, c.f);
            if (pAudioClient->IsFormatSupported(AUDCLNT_SHAREMODE_EXCLUSIVE, &f.Format, nullptr) != S_OK) continue;
            REFERENCE_TIME per = bufferFrames > 0 ? (REFERENCE_TIME)(1e7 * bufferFrames / rate + 0.5) : minP;
            per = std::max(per, minP);
            setCategory();
            hr = pAudioClient->Initialize(AUDCLNT_SHAREMODE_EXCLUSIVE, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, per, per, &f.Format, NULL);
            if (hr == AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED) {
                UINT32 aligned = 0; pAudioClient->GetBufferSize(&aligned);
                if (aligned && activate()) {
                    per = (REFERENCE_TIME)(1e7 * aligned / rate + 0.5);
                    setCategory();
                    hr = pAudioClient->Initialize(AUDCLNT_SHAREMODE_EXCLUSIVE, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, per, per, &f.Format, NULL);
                }
            }
            if (SUCCEEDED(hr)) { fmt = f; m_exclusive = true; break; }
            if (!activate()) break;
        }
        if (!m_exclusive) std::cout << "[WASAPI] exclusive refused at " << rate << " Hz -> shared mode\n";
    }

    // ── 3. SHARED at the device rate: mixer format, smallest engine period ──
    if (!m_exclusive && rate == deviceRate) {
        if (!pAudioClient && !activate()) { CoTaskMemFree(mix); return false; }
        std::memcpy(&fmt, mix, std::min<size_t>(sizeof(fmt), sizeof(WAVEFORMATEX) + mix->cbSize));
        IAudioClient3* c3 = nullptr;
        if (SUCCEEDED(pAudioClient->QueryInterface(__uuidof(IAudioClient3), (void**)&c3)) && c3) {
            UINT32 defF = 0, fundF = 0, minF = 0, maxF = 0;
            if (SUCCEEDED(c3->GetSharedModeEnginePeriod(mix, &defF, &fundF, &minF, &maxF)) && fundF) {
                UINT32 want = bufferFrames > 0 ? (UINT32)bufferFrames : minF;
                want = std::clamp(((want + fundF - 1) / fundF) * fundF, minF, maxF);
                setCategory();
                hr = c3->InitializeSharedAudioStream(AUDCLNT_STREAMFLAGS_EVENTCALLBACK, want, mix, nullptr);
                lowLatency = SUCCEEDED(hr);
            }
            c3->Release();
        }
        if (!lowLatency) {
            if (!activate()) { CoTaskMemFree(mix); return false; }
            setCategory();
            hr = pAudioClient->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, 0, 0, mix, NULL);
        }
    }

    // ── 4. SHARED at a different rate: Windows converts (explicit rate only) ──
    if (!m_exclusive && rate != deviceRate) {
        if (!activate()) { CoTaskMemFree(mix); return false; }
        fmt = makeFormat(rate, 2, 32, 32, true);
        setCategory();
        hr = pAudioClient->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                      AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                                      0, 0, &fmt.Format, NULL);
        autoConvert = SUCCEEDED(hr);
    }
    CoTaskMemFree(mix);

    if (FAILED(hr)) {
        std::cerr << "[WASAPI FATAL] Init failed. Error: 0x" << std::hex << hr << std::dec << std::endl;
        return false;
    }

    m_devChannels = fmt.Format.nChannels;
    m_devBits     = fmt.Format.wBitsPerSample;
    m_devFloat    = isFloatFmt(&fmt.Format);
    pAudioClient->GetBufferSize(&m_bufferFrames);
    m_scratch.assign((size_t)m_bufferFrames * 2, 0.0f);

    // ── 5. The engine runs at the rate the hardware ACTUALLY plays ──────────
    std::map<std::string, std::string> engineParams = synth_params;
    engineParams["sample_rate"] = std::to_string((int)rate);
    if (!synth.init(std::move(synth_engine), engineParams)) {
        std::cerr << "[WASAPI FATAL] Synth Bridge failed to initialize!" << std::endl;
        return false;
    }

    hEvent = CreateEvent(NULL, FALSE, FALSE, NULL);
    pAudioClient->SetEventHandle(hEvent);
    if (FAILED(pAudioClient->GetService(__uuidof(IAudioRenderClient), (void**)&pRenderClient)) || !pRenderClient) return false;

    UINT32 periodFrames = m_bufferFrames;
    if (!m_exclusive) {
        IAudioClient3* c3 = nullptr; WAVEFORMATEX* cf = nullptr; UINT32 cur = 0;
        if (SUCCEEDED(pAudioClient->QueryInterface(__uuidof(IAudioClient3), (void**)&c3)) && c3) {
            if (SUCCEEDED(c3->GetCurrentSharedModeEnginePeriod(&cf, &cur)) && cur) periodFrames = cur;
            if (cf) CoTaskMemFree(cf);
            c3->Release();
        } else {
            REFERENCE_TIME d = 0;
            if (SUCCEEDED(pAudioClient->GetDevicePeriod(&d, nullptr))) periodFrames = (UINT32)(d * (double)rate / 1e7 + 0.5);
        }
        // Shared: keep only TWO periods queued, not the whole (larger) buffer --
        // the queue depth IS the output latency.
        m_sharedFill = std::min(m_bufferFrames, std::max<UINT32>(2 * periodFrames, 1));
    }

    // Pre-fill silence: exclusive = the one period WASAPI double-buffers;
    // shared = one period. The first event then never starts empty.
    BYTE* pData = nullptr;
    UINT32 prefill = m_exclusive ? m_bufferFrames : std::min(periodFrames, m_bufferFrames);
    if (SUCCEEDED(pRenderClient->GetBuffer(prefill, &pData))) pRenderClient->ReleaseBuffer(prefill, AUDCLNT_BUFFERFLAGS_SILENT);
    std::cout << "[WASAPI] '" << devName << "'  " << rate << " Hz (device " << deviceRate << ")  "
              << (m_exclusive ? "EXCLUSIVE" : autoConvert ? "shared + Windows SRC" : lowLatency ? "shared low-latency" : "shared")
              << "  " << m_devChannels << "ch " << m_devBits << "-bit " << (m_devFloat ? "float" : "int")
              << "  period " << periodFrames << " fr = " << (1000.0 * periodFrames / rate) << " ms"
              << "  buffer " << m_bufferFrames << " fr" << std::endl;

    {
        char b[256];
        m_statusLines.clear();
        m_statusLines.push_back("Device: " + devName);
        sprintf_s(b, "Mode: %s   %u Hz (device runs at %lu Hz)", m_exclusive ? "EXCLUSIVE (other apps muted)"
                  : autoConvert ? "shared + Windows resampling" : lowLatency ? "shared, low-latency (other apps keep playing)" : "shared (other apps keep playing)",
                  (unsigned)rate, (unsigned long)deviceRate);
        m_statusLines.push_back(b);
        const UINT32 queued = m_exclusive ? 2 * periodFrames : m_sharedFill;
        sprintf_s(b, "Period %u frames = %.2f ms   queued ~%u frames = %.2f ms (output delay)",
                  periodFrames, 1000.0 * periodFrames / rate, queued, 1000.0 * queued / rate);
        m_statusLines.push_back(b);
        sprintf_s(b, "Format: %d ch, %d-bit %s", m_devChannels, m_devBits, m_devFloat ? "float" : "int");
        m_statusLines.push_back(b);
    }
    pAudioClient->Start();
    renderThread = std::thread(&WasapiAPI::renderLoop, this);
    return true;
}

// stereo float -> device format (extra device channels get silence)
void WasapiAPI::writeFrames(BYTE* dst, const float* st, UINT32 frames) const {
    const int ch = m_devChannels;
    if (m_devFloat && m_devBits == 32) {
        float* d = reinterpret_cast<float*>(dst);
        if (ch == 2) { std::memcpy(d, st, (size_t)frames * 2 * sizeof(float)); return; }
        for (UINT32 i = 0; i < frames; ++i) {
            d[i * ch] = st[2 * i];
            if (ch > 1) d[i * ch + 1] = st[2 * i + 1];
            for (int c = 2; c < ch; ++c) d[i * ch + c] = 0.f;
        }
        return;
    }
    auto q = [](float s) { return std::clamp(s, -1.0f, 1.0f); };
    for (UINT32 i = 0; i < frames; ++i)
        for (int c = 0; c < ch; ++c) {
            const float s = c < 2 ? q(st[2 * i + c]) : 0.f;
            const size_t k = (size_t)i * ch + c;
            if (m_devBits == 16) {
                reinterpret_cast<int16_t*>(dst)[k] = (int16_t)std::lrintf(s * 32767.0f);
            } else if (m_devBits == 24) {
                int32_t v = (int32_t)std::lrintf(s * 8388607.0f);
                dst[k * 3] = (BYTE)v; dst[k * 3 + 1] = (BYTE)(v >> 8); dst[k * 3 + 2] = (BYTE)(v >> 16);
            } else {   // 32-bit PCM container (24 valid bits are MSB-aligned)
                reinterpret_cast<int32_t*>(dst)[k] = (int32_t)std::llrint((double)s * 2147483647.0);
            }
        }
}

void WasapiAPI::renderLoop() {
    // MMCSS "Pro Audio" -- the same OS scheduling class ASIO drivers use.
    DWORD  mmcssTaskIndex = 0;
    HANDLE hMmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &mmcssTaskIndex);
    if (hMmcss) AvSetMmThreadPriority(hMmcss, AVRT_PRIORITY_CRITICAL);
    else SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);

    while (keepRunning.load()) {
        WaitForSingleObject(hEvent, 200);
        if (!keepRunning.load()) break;

        // EXCLUSIVE event mode: every event = one whole period to refill.
        // SHARED: refill whatever the mixer has consumed.
        UINT32 frames = m_bufferFrames;
        if (!m_exclusive) {
            UINT32 padding = 0;
            if (FAILED(pAudioClient->GetCurrentPadding(&padding))) continue;
            frames = padding < m_sharedFill ? m_sharedFill - padding : 0;
        }
        if (frames == 0) continue;

        BYTE* pData = nullptr;
        HRESULT hr = pRenderClient->GetBuffer(frames, &pData);
        if (hr == AUDCLNT_E_DEVICE_INVALIDATED) {
            std::cerr << "[WASAPI] output device removed / format changed -- reopening" << std::endl;
            m_needsReopen.store(true);   // the Runtime re-opens on the current output
            break;
        }
        if (FAILED(hr) || !pData) continue;

        float* st = m_scratch.data();
        if (m_isPlaying.load()) synth.render(st, frames);
        else std::memset(st, 0, (size_t)frames * 2 * sizeof(float));
        writeFrames(pData, st, frames);
        pRenderClient->ReleaseBuffer(frames, 0);
    }
    if (hMmcss) AvRevertMmThreadCharacteristics(hMmcss);
}

// ── Settings screen ──────────────────────────────────────────────────────────
bool WasapiAPI::createScreen() {
    if (m_settingsPanel) return false;
    auto cur = [&](const char* k, const std::string& d) { auto it = m_params.find(k); return it != m_params.end() ? it->second : d; };
    using F = AudioApiSettingsPanel::Field;
    F dev{ "device", "Output device", "Where the sound goes. 'default' follows the device selected in Windows." };
    dev.values = { "default" }; dev.labels = { "default (the Windows output device)" };
    {
        IMMDeviceEnumerator* en = nullptr;
        if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), NULL, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en)) && en) {
            IMMDeviceCollection* col = nullptr;
            if (SUCCEEDED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col)) && col) {
                UINT n = 0; col->GetCount(&n);
                for (UINT i = 0; i < n; ++i) {
                    IMMDevice* d = nullptr;
                    if (SUCCEEDED(col->Item(i, &d)) && d) { const std::string nm = friendlyNameOf(d); dev.values.push_back(nm); dev.labels.push_back(nm); d->Release(); }
                }
                col->Release();
            }
            en->Release();
        }
    }
    AudioApiSettingsPanel::select(dev, cur("device", cur("device_id", "default")) == "-1" ? "default" : cur("device", "default"));
    F ex{ "exclusive", "Mode", "Exclusive: lowest latency, other apps are muted. Shared: other apps (YouTube) keep playing." };
    ex.values = { "true", "false" }; ex.labels = { "Exclusive (lowest latency, mutes other apps)", "Shared (other apps keep playing)" };
    AudioApiSettingsPanel::select(ex, cur("exclusive", "true"));
    F buf{ "buffer_size", "Buffer (frames)", "The device period. Auto = the smallest the device allows. Raise it if you hear crackles." };
    buf.values = { "0", "64", "96", "128", "192", "256", "480", "512", "1024" };
    buf.labels = { "Auto (device minimum)", "64", "96", "128", "192", "256", "480", "512", "1024" };
    AudioApiSettingsPanel::select(buf, cur("buffer_size", "0"));
    F sr{ "sample_rate", "Sample rate", "device = whatever the device runs at (no conversion). The Out rate selector overrides this." };
    sr.values = { "device", "engine" }; sr.labels = { "Device's own rate", "Engine default rate" };
    AudioApiSettingsPanel::select(sr, cur("sample_rate", "device"));
    m_settingsPanel = std::make_unique<AudioApiSettingsPanel>("WASAPI_Exclusive", std::vector<F>{ dev, ex, buf, sr },
        [this] { return m_statusLines; });
    m_settingsPanel->start("WASAPI settings", 760, 420);
    return true;
}
void WasapiAPI::destroyScreen() { m_settingsPanel.reset(); }
