#include "AsioAPI.h"
#include "../AudioApiSettingsPanel.h"
#include <iostream>
#include <vector>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include "LiveAudioBus.h"
#include "AsioShared.h"

#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <comdef.h> 

std::string GetWindowsDefaultPlaybackDeviceName() {
    std::string deviceName = "";
    HRESULT hr;
    // COM: called on the AsioAPI driver thread, which holds an STA apartment.

    IMMDeviceEnumerator* pEnumerator = nullptr;
    hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), NULL, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&pEnumerator);
    if (FAILED(hr)) return deviceName;

    IMMDevice* pDevice = nullptr;
    hr = pEnumerator->GetDefaultAudioEndpoint(eRender, eConsole, &pDevice);
    pEnumerator->Release();
    if (FAILED(hr)) return deviceName;

    IPropertyStore* pProps = nullptr;
    hr = pDevice->OpenPropertyStore(STGM_READ, &pProps);
    pDevice->Release();
    if (FAILED(hr)) return deviceName;

    PROPVARIANT varName;
    PropVariantInit(&varName);
    hr = pProps->GetValue(PKEY_Device_FriendlyName, &varName);
    if (SUCCEEDED(hr) && varName.vt == VT_LPWSTR) {
        int len = WideCharToMultiByte(CP_UTF8, 0, varName.pwszVal, -1, nullptr, 0, nullptr, nullptr);
        if (len > 1) { deviceName.assign(len - 1, '\0'); WideCharToMultiByte(CP_UTF8, 0, varName.pwszVal, -1, &deviceName[0], len, nullptr, nullptr); }
    }

    PropVariantClear(&varName);
    pProps->Release();

    return deviceName;
}

extern bool loadAsioDriver(char *name);
std::atomic<AsioAPI*> AsioAPI::instance{ nullptr };
extern AsioDrivers* asioDrivers;

namespace {
std::string lowerStr(std::string s) { std::transform(s.begin(), s.end(), s.begin(), ::tolower); return s; }
}

AsioAPI::AsioAPI(bool interfaceMonitor) : interfaceMonitor(interfaceMonitor) {}

AsioAPI::~AsioAPI() {
    m_settingsPanel.reset();   // the screen reads this object: close it first
    quit = true;
    if (wakeEvent) SetEvent((HANDLE)wakeEvent);
    if (goEvent) SetEvent((HANDLE)goEvent);          // a thread still waiting for "go" gives up
    if (driverThread.joinable()) driverThread.join();
    for (void* h : { wakeEvent, phaseEvent, goEvent }) if (h) CloseHandle((HANDLE)h);
}

std::vector<std::string> AsioAPI::installedDrivers() {
    std::vector<std::string> out;
    HKEY key = nullptr;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SOFTWARE\\ASIO", 0, KEY_READ, &key) != ERROR_SUCCESS) return out;
    char name[256];
    for (DWORD i = 0;; ++i) {
        DWORD len = sizeof(name);
        if (RegEnumKeyExA(key, i, name, &len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        out.emplace_back(name, len);
    }
    RegCloseKey(key);
    return out;
}

// The hardware's own driver: wrappers (ASIO4ALL, FlexASIO, generic/realtek
// shims) sit on top of WDM/WASAPI and give none of ASIO's benefits.
std::string AsioAPI::autoDriver() {
    const auto all = installedDrivers();
    for (const auto& d : all) {
        const std::string l = lowerStr(d);
        if (l.find("asio4all") != std::string::npos || l.find("flexasio") != std::string::npos ||
            l.find("generic") != std::string::npos || l.find("realtek") != std::string::npos) continue;
        return d;
    }
    return {};
}

bool AsioAPI::initialize(std::unique_ptr<IMusicEngine> synth_engine, const std::map<std::string, std::string>& params, const std::map<std::string, std::string>& synth_params) {
    m_params = params;
    auto get = [&](const char* k, const std::string& d) { auto it = params.find(k); return it != params.end() ? it->second : d; };
    driverName = get("driver_name", "auto");
    if (lowerStr(driverName) == "auto") {
        driverName = autoDriver();
        if (driverName.empty()) {
            std::cerr << "[ASIO FATAL] no hardware ASIO driver installed (found:";
            for (const auto& d : installedDrivers()) std::cerr << " '" << d << "'";
            std::cerr << ") -- use WASAPI, or set driver_name explicitly" << std::endl;
            return false;
        }
    }
    const int sample_rate = synth_params.count("sample_rate") ? std::stoi(synth_params.at("sample_rate")) : SAMPLE_RATE;
    const bool explicitRate = synth_params.count("sample_rate_explicit") != 0;
    // Interface-monitor mode: in and out are the SAME device, so the stream
    // runs at the device's own rate -- no universal rate, no converter.
    const bool followDevice = interfaceMonitor || (lowerStr(get("sample_rate", "device")) == "device" && !explicitRate);
    requestedRate = followDevice ? 0.0 : (double)sample_rate;
    try { requestedBuffer = std::max(0L, std::stol(get("buffer_size", "0"))); } catch (...) { requestedBuffer = 0; }
    guitarParam = lowerStr(get("guitar_input", "auto"));
    allowOtherOutput = interfaceMonitor || lowerStr(get("allow_non_windows_output", "false")) == "true";
    if (interfaceMonitor && guitarParam == "off") guitarParam = "auto";   // the whole point of this mode
    if (interfaceMonitor && explicitRate)
        std::cout << "[ASIO] interface monitor: runs at the interface's own rate (the Out rate setting does not apply)" << std::endl;
    double gdb = 0.0;
    try { gdb = std::stod(get("input_gain_db", "0")); } catch (...) {}
    inputGain = (float)std::pow(10.0, std::clamp(gdb, -24.0, 48.0) / 20.0);

    // phase 1 (driver thread): open the driver, learn the real rate + buffer
    wakeEvent  = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    phaseEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    goEvent    = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    driverThread = std::thread(&AsioAPI::driverMain, this);
    WaitForSingleObject((HANDLE)phaseEvent, INFINITE);
    if (!phaseOk) return false;                      // the destructor joins the thread

    // the engine (and every effect, which asks the API for its rate) runs at
    // the rate the hardware ACTUALLY plays; built here, before any callback
    std::map<std::string, std::string> engineParams = synth_params;
    engineParams["sample_rate"] = std::to_string((int)sampleRate);
    goOk = synth.init(std::move(synth_engine), engineParams);
    if (!goOk) std::cerr << "[ASIO FATAL] Synth Bridge failed to initialize!" << std::endl;

    // phase 2 (driver thread): buffers + start
    SetEvent((HANDLE)goEvent);
    WaitForSingleObject((HANDLE)phaseEvent, INFINITE);
    return goOk && phaseOk;
}

void AsioAPI::driverMain() {
    const HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);   // a fresh thread: always STA
    phaseOk = openDriver();
    SetEvent((HANDLE)phaseEvent);
    if (phaseOk) {
        WaitForSingleObject((HANDLE)goEvent, INFINITE);
        phaseOk = goOk && !quit && startStreaming();
        SetEvent((HANDLE)phaseEvent);
    }
    while (phaseOk && !quit.load()) {
        HANDLE h = (HANDLE)wakeEvent;
        const DWORD r = MsgWaitForMultipleObjects(1, &h, FALSE, 200, QS_ALLINPUT);
        if (r == WAIT_OBJECT_0 + 1) { MSG msg; while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); } }
        if (openPanelRequested.exchange(false) && driverLoaded) ASIOControlPanel();   // the driver's own settings window
        if (resetRequested.exchange(false) && !quit.load()) {
            // The driver asked to be re-opened (settings changed in its panel).
            const double oldRate = sampleRate;
            std::cerr << "[ASIO] driver reset requested -- re-opening '" << driverName << "'" << std::endl;
            stopStreaming();
            if (driverLoaded) { ASIOExit(); driverLoaded = false; }
            if (asioDrivers) asioDrivers->removeCurrentDriver();
            const double keep = requestedRate;
            requestedRate = oldRate;                 // the engine was built for this rate
            const bool ok = openDriver() && startStreaming();
            requestedRate = keep;
            if (!ok) std::cerr << "[ASIO] re-open failed -- re-select the audio API" << std::endl;
            else if (sampleRate != oldRate)
                std::cerr << "[ASIO] the driver now runs at " << sampleRate << " Hz (engine: " << oldRate << ") -- re-select the audio API" << std::endl;
        }
    }
    closeDriver();
    if (SUCCEEDED(co)) CoUninitialize();
}

// Sound goes out where Windows' selected output device is -- never silently
// somewhere else. A hardware ASIO driver can only play through ITS interface,
// so it may only be the output when that interface IS the Windows output.
// (Wrappers like ASIO4ALL / FlexASIO follow the Windows device themselves.)
static bool driverMatchesWindowsOutput(const std::string& driver, const std::string& winDevice) {
    auto lower = [](std::string x) { std::transform(x.begin(), x.end(), x.begin(), ::tolower); return x; };
    const std::string d = lower(driver), w = lower(winDevice);
    if (d.find("asio4all") != std::string::npos || d.find("flexasio") != std::string::npos) return true;
    static const char* noise[] = { "asio", "driver", "audio", "2.0", "usb", "the" };
    std::string tok;
    auto check = [&](const std::string& t) {
        if (t.size() < 3) return false;
        for (const char* n : noise) if (t == n) return false;
        return w.find(t) != std::string::npos;
    };
    for (char c : d + " ") {
        if (std::isalnum((unsigned char)c) || c == '.') tok += c;
        else { if (check(tok)) return true; tok.clear(); }
    }
    return false;
}

bool AsioAPI::openDriver() {
    if (!allowOtherOutput) {
        const std::string win = GetWindowsDefaultPlaybackDeviceName();
        if (!driverMatchesWindowsOutput(driverName, win)) {
            std::cerr << "[ASIO] not used for output: '" << driverName << "' can only play through its own interface, but the "
                         "Windows output device is '" << win << "'. Use WASAPI_Exclusive for output (lowest latency to that "
                         "device) and the AsioGuitarInput input mode for the guitar." << std::endl;
            return false;
        }
    }
    if (!driverClaimed) {
        if (!AsioShared::claimDriver(1)) {
            std::cerr << "[ASIO FATAL] the ASIO driver is in use by the AsioGuitarInput input mode -- with an ASIO output the guitar already comes in through the output: set the input mode to None" << std::endl;
            return false;
        }
        driverClaimed = true;
    }
    if (!loadAsioDriver(const_cast<char*>(driverName.c_str()))) {
        std::cerr << "[ASIO FATAL] could not load driver '" << driverName << "'" << std::endl;
        return false;
    }
    ASIODriverInfo info = {0};
    info.asioVersion = 2;
    info.sysRef = GetDesktopWindow();
    if (ASIOInit(&info) != ASE_OK) {
        std::cerr << "[ASIO FATAL] ASIOInit failed: " << info.errorMessage
                  << " (is the interface connected, and not in use by another ASIO program?)" << std::endl;
        return false;
    }
    driverLoaded = true;

    // ── Rate: the device's own (no conversion anywhere) or the requested one ──
    ASIOSampleRate actualRate = 0;
    if (requestedRate > 0 && ASIOSetSampleRate(requestedRate) != ASE_OK)
        std::cout << "[ASIO WARNING] Hardware rejected " << requestedRate << " Hz -- using its own rate" << std::endl;
    ASIOGetSampleRate(&actualRate);
    if (!(actualRate >= 8000.0 && actualRate <= 384000.0)) actualRate = requestedRate > 0 ? requestedRate : SAMPLE_RATE;
    sampleRate = actualRate;

    // ── Buffer: driver preferred, or the requested size snapped to what it allows ──
    long minSize = 0, maxSize = 0, preferredSize = 0, granularity = 0;
    ASIOGetBufferSize(&minSize, &maxSize, &preferredSize, &granularity);
    currentBufferSize = preferredSize;
    if (requestedBuffer > 0) {
        long b = std::clamp(requestedBuffer, minSize, maxSize);
        if (granularity == -1) { long p = minSize; while (p < b && p < maxSize) p *= 2; b = std::min(p, maxSize); }   // powers of two
        else if (granularity > 0) b = minSize + ((b - minSize + granularity - 1) / granularity) * granularity;
        currentBufferSize = std::clamp(b, minSize, maxSize);
    }
    ASIOGetChannels(&numInputs, &numOutputs);
    std::cout << "[ASIO INFO] '" << driverName << "' buffer " << currentBufferSize << " frames (driver min " << minSize
              << ", preferred " << preferredSize << ", max " << maxSize << ")  @ " << (int)actualRate << " Hz, "
              << numInputs << " in / " << numOutputs << " out" << std::endl;
    return numOutputs >= 1;
}

bool AsioAPI::startStreaming() {
    interleavedBuffer.assign((size_t)currentBufferSize * 2, 0.0f);

    int targetLeftChannel = 0;
    int targetRightChannel = numOutputs > 1 ? 1 : 0;
    // ONLY scan and override channels for ASIO4ALL (vendor drivers route
    // channels 0 & 1 to the device's main output).
    if (driverName == "ASIO4ALL v2") {
        std::string searchKey = GetWindowsDefaultPlaybackDeviceName();
        size_t parenStart = searchKey.find('(');
        if (parenStart != std::string::npos) searchKey = searchKey.substr(parenStart + 1);
        size_t spacePos = searchKey.find(' ');
        if (spacePos != std::string::npos) searchKey = searchKey.substr(0, spacePos);
        for (int i = 0; i < numOutputs; ++i) {
            ASIOChannelInfo scanInfo = {0};
            scanInfo.channel = i;
            scanInfo.isInput = ASIOFalse;
            if (ASIOGetChannelInfo(&scanInfo) == ASE_OK && !searchKey.empty() &&
                std::string(scanInfo.name).find(searchKey) != std::string::npos) {
                targetLeftChannel = i;
                targetRightChannel = (i + 1 < numOutputs) ? (i + 1) : i;   // never index a missing channel
                break;
            }
        }
    }

    // ── Guitar input (full duplex) ──────────────────────────────────────────
    inputMode = (guitarParam == "off" || guitarParam == "none" || guitarParam == "false") ? -2
              : (guitarParam == "1") ? 0 : (guitarParam == "2") ? 1 : -1;
    if (numInputs < 1) inputMode = -2;
    if (inputMode == 1 && numInputs < 2) inputMode = 0;
    numBuffers = 2;
    for (int i = 0; i < 4; ++i) bufferInfos[i] = ASIOBufferInfo{};
    bufferInfos[0].isInput = ASIOFalse; bufferInfos[0].channelNum = targetLeftChannel;
    bufferInfos[1].isInput = ASIOFalse; bufferInfos[1].channelNum = targetRightChannel;
    if (inputMode != -2) {
        const int nIn = (int)std::min<long>(numInputs, 2);
        for (int c = 0; c < nIn; ++c) {
            bufferInfos[2 + c].isInput = ASIOTrue;
            bufferInfos[2 + c].channelNum = c;
            inScratch[c].assign((size_t)currentBufferSize, 0.0f);
        }
        numBuffers = 2 + nIn;
    }
    chanEnergy[0] = chanEnergy[1] = 0.0;
    autoPick = 0;

    asioCallbacks.bufferSwitch = &AsioAPI::bufferSwitch;
    asioCallbacks.sampleRateDidChange = &AsioAPI::sampleRateChanged;
    asioCallbacks.asioMessage = &AsioAPI::asioMessages;
    asioCallbacks.bufferSwitchTimeInfo = &AsioAPI::bufferSwitchTimeInfo;
    instance = this;
    if (ASIOCreateBuffers(bufferInfos, numBuffers, currentBufferSize, &asioCallbacks) != ASE_OK) {
        std::cerr << "[ASIO FATAL] ASIOCreateBuffers failed" << std::endl;
        return false;
    }
    buffersCreated = true;
    for (int i = 0; i < numBuffers; ++i) {
        channelInfos[i] = ASIOChannelInfo{};
        channelInfos[i].channel = bufferInfos[i].channelNum;
        channelInfos[i].isInput = bufferInfos[i].isInput;
        ASIOGetChannelInfo(&channelInfos[i]);
    }
    postOutput = (ASIOOutputReady() == ASE_OK);

    long inLat = 0, outLat = 0;
    ASIOGetLatencies(&inLat, &outLat);
    std::cout << "[ASIO INFO] latency in " << (1000.0 * inLat / sampleRate) << " ms + out "
              << (1000.0 * outLat / sampleRate) << " ms = round trip " << (1000.0 * (inLat + outLat) / sampleRate) << " ms"
              << (postOutput ? "  (OutputReady)" : "") << std::endl;

    if (inputMode != -2) {
        // The guitar arrives in the same callback the engine renders in: the
        // bus only ever holds the current block.
        auto& bus = LiveAudioBus::instance();
        bus.configure();
        bus.setDirectProducer(true);
        bus.setMaxDepth((size_t)currentBufferSize * 2);
        bus.setActive(true);
        std::cout << "[ASIO INFO] guitar input: " << (inputMode == -1 ? "auto (louder of 1/2)" : inputMode == 0 ? "input 1" : "input 2")
                  << " -> LiveAudioBus (same callback, zero extra latency)" << std::endl;
    }
    if (ASIOStart() != ASE_OK) { std::cerr << "[ASIO FATAL] ASIOStart failed" << std::endl; return false; }
    asioStarted = true;
    {
        char b[256];
        m_statusLines.clear();
        m_statusLines.push_back("Driver: " + driverName + (interfaceMonitor ? "   (guitar interface: in AND out)" : ""));
        sprintf_s(b, "%d Hz, buffer %ld frames = %.2f ms", (int)sampleRate, currentBufferSize, 1000.0 * currentBufferSize / sampleRate);
        m_statusLines.push_back(b);
        sprintf_s(b, "Driver latency: in %.2f ms + out %.2f ms = round trip %.2f ms%s", 1000.0 * inLat / sampleRate,
                  1000.0 * outLat / sampleRate, 1000.0 * (inLat + outLat) / sampleRate, postOutput ? "  (OutputReady)" : "");
        m_statusLines.push_back(b);
        m_statusLines.push_back(inputMode == -2 ? "Guitar input: off"
                                : std::string("Guitar input: ") + (inputMode == -1 ? "auto (louder of 1/2)" : inputMode == 0 ? "input 1" : "input 2")
                                  + " -> engine in the same callback");
    }
    std::cout << "[ASIO SUCCESS] Engine is Live." << std::endl;
    return true;
}

void AsioAPI::stopStreaming() {
    if (asioStarted) { ASIOStop(); asioStarted = false; }
    if (inputMode != -2 && buffersCreated) {
        LiveAudioBus::instance().setActive(false);
        LiveAudioBus::instance().setDirectProducer(false);
    }
    if (buffersCreated) { ASIODisposeBuffers(); buffersCreated = false; }
    AsioAPI* self = this;
    instance.compare_exchange_strong(self, nullptr);
}

void AsioAPI::closeDriver() {
    stopStreaming();
    if (driverLoaded) { ASIOExit(); driverLoaded = false; }
    if (driverClaimed) {
        if (asioDrivers) asioDrivers->removeCurrentDriver();
        AsioShared::releaseDriver(1);
        driverClaimed = false;
    }
}

// --- High Speed Audio Thread ---
void AsioAPI::bufferSwitch(long idx, ASIOBool /*directProcess*/) {
    AsioAPI* self = instance.load(std::memory_order_acquire);
    if (!self) return;
    const long frames = self->currentBufferSize;

    // 1) guitar in -> bus (before the engine renders, same block)
    if (self->inputMode != -2) {
        const int nIn = self->numBuffers - 2;
        for (int c = 0; c < nIn; ++c)
            AsioShared::toFloat(self->bufferInfos[2 + c].buffers[idx], self->channelInfos[2 + c].type, self->inScratch[c].data(), frames);
        int pick = self->inputMode;
        if (pick == -1) {
            if (nIn >= 2) {
                double e[2] = { 0, 0 };
                for (int c = 0; c < 2; ++c) for (long i = 0; i < frames; ++i) e[c] += (double)self->inScratch[c][i] * self->inScratch[c][i];
                const double k = 1.0 - std::exp(-(double)frames / (0.3 * self->sampleRate));
                for (int c = 0; c < 2; ++c) self->chanEnergy[c] += k * (e[c] / frames - self->chanEnergy[c]);
                const int other = 1 - self->autoPick;
                if (self->chanEnergy[other] > 4.0 * self->chanEnergy[self->autoPick] && self->chanEnergy[other] > 1e-8) self->autoPick = other;
            } else self->autoPick = 0;
            pick = self->autoPick;
        }
        float* in = self->inScratch[std::min(pick, nIn - 1)].data();
        if (self->inputGain != 1.0f) for (long i = 0; i < frames; ++i) in[i] *= self->inputGain;
        LiveAudioBus::instance().push(in, (size_t)frames);
    }

    // 2) render
    float* st = self->interleavedBuffer.data();
    if (self->m_isPlaying.load()) self->synth.render(st, frames);
    else std::memset(st, 0, frames * 2 * sizeof(float));

    // 3) out
    AsioShared::fromStereo(st, 0, self->channelInfos[0].type, self->bufferInfos[0].buffers[idx], frames);
    AsioShared::fromStereo(st, 1, self->channelInfos[1].type, self->bufferInfos[1].buffers[idx], frames);
    if (self->postOutput) ASIOOutputReady();
}

ASIOTime* AsioAPI::bufferSwitchTimeInfo(ASIOTime* timeInfo, long doubleBufferIndex, ASIOBool directProcess) {
    bufferSwitch(doubleBufferIndex, directProcess);
    return timeInfo;
}

void AsioAPI::sampleRateChanged(ASIOSampleRate sRate) {
    std::cerr << "[ASIO] driver sample rate changed to " << sRate << " Hz" << std::endl;
    if (AsioAPI* self = instance.load()) { self->resetRequested = true; if (self->wakeEvent) SetEvent((HANDLE)self->wakeEvent); }
}

long AsioAPI::asioMessages(long selector, long value, void* /*message*/, double* /*opt*/) {
    if (selector == kAsioResetRequest || selector == kAsioResyncRequest) {
        // never re-open from inside the driver's callback: hand it to the driver thread
        if (AsioAPI* self = instance.load()) { self->resetRequested = true; if (self->wakeEvent) SetEvent((HANDLE)self->wakeEvent); }
    }
    return AsioShared::hostMessage(selector, value);
}

// ── Settings screen ──────────────────────────────────────────────────────────
bool AsioAPI::createScreen() {
    if (m_settingsPanel) return false;
    auto cur = [&](const char* k, const std::string& d) { auto it = m_params.find(k); return it != m_params.end() ? it->second : d; };
    using F = AudioApiSettingsPanel::Field;
    F drv{ "driver_name", "ASIO driver", "auto = the installed hardware driver (never ASIO4ALL / FlexASIO)." };
    drv.values = { "auto" }; drv.labels = { "auto (hardware driver)" };
    for (const auto& d : installedDrivers()) { drv.values.push_back(d); drv.labels.push_back(d); }
    AudioApiSettingsPanel::select(drv, cur("driver_name", "auto"));
    F buf{ "buffer_size", "Buffer (frames)", "Smaller = less delay. 0 = the driver's own setting. Raise it if you hear crackles." };
    buf.values = { "0", "32", "48", "64", "96", "128", "192", "256", "512", "1024" };
    buf.labels = { "Driver default", "32", "48", "64", "96", "128", "192", "256", "512", "1024" };
    AudioApiSettingsPanel::select(buf, cur("buffer_size", "0"));
    F gi{ "guitar_input", "Guitar input", "Which interface input carries the guitar (read in the same callback as the output)." };
    gi.values = { "auto", "1", "2", "off" }; gi.labels = { "auto (louder of 1/2)", "input 1", "input 2", "off" };
    AudioApiSettingsPanel::select(gi, cur("guitar_input", "auto"));
    F gain{ "input_gain_db", "Guitar gain (dB)", "Digital gain after the interface. Use the interface's GAIN knob first." };
    for (int g = -12; g <= 30; g += 3) { gain.values.push_back(std::to_string(g)); gain.labels.push_back((g > 0 ? "+" : "") + std::to_string(g) + " dB"); }
    AudioApiSettingsPanel::select(gain, cur("input_gain_db", "0"));
    std::vector<F> fields{ drv, buf, gi, gain };
    if (!interfaceMonitor) {
        F sr{ "sample_rate", "Sample rate", "device = the rate the driver runs at. The Out rate selector overrides this." };
        sr.values = { "device", "engine" }; sr.labels = { "Driver's own rate", "Engine default rate" };
        AudioApiSettingsPanel::select(sr, cur("sample_rate", "device"));
        fields.push_back(sr);
    }
    std::vector<AudioApiSettingsPanel::Action> actions{
        { "DRIVER PANEL", [this] { openPanelRequested = true; if (wakeEvent) SetEvent((HANDLE)wakeEvent); } } };
    const std::string name = interfaceMonitor ? "ASIO_GuitarInterface" : "ASIO_Engine";
    m_settingsPanel = std::make_unique<AudioApiSettingsPanel>(name, fields, [this] { return m_statusLines; }, actions);
    m_settingsPanel->start(name + " settings", 820, 460);
    return true;
}
void AsioAPI::destroyScreen() { m_settingsPanel.reset(); }
