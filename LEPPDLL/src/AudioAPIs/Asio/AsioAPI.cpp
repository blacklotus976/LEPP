#include "AsioAPI.h"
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
    // COM: the calling AsioAPI holds it (m_com) -- no unbalanced init here.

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
        std::wstring wstr(varName.pwszVal);
        deviceName = std::string(wstr.begin(), wstr.end());
    }

    PropVariantClear(&varName);
    pProps->Release();

    return deviceName;
}

extern bool loadAsioDriver(char *name);
AsioAPI* AsioAPI::instance = nullptr;
extern AsioDrivers* asioDrivers;

AsioAPI::AsioAPI() {
    instance = this;
}

AsioAPI::~AsioAPI() {
    std::cout << "[ASIO DEBUG] Shutting down ASIO driver..." << std::endl;
    if (asioStarted) ASIOStop();
    if (inputMode != -2 && buffersCreated) {
        LiveAudioBus::instance().setActive(false);
        LiveAudioBus::instance().setDirectProducer(false);
    }
    if (buffersCreated) ASIODisposeBuffers();
    if (driverLoaded) ASIOExit();
    if (driverClaimed) {
        if (asioDrivers) asioDrivers->removeCurrentDriver();
        AsioShared::releaseDriver(1);
    }
    std::cout << "[ASIO DEBUG] ASIO shutdown complete." << std::endl;
}

// bool AsioAPI::initialize(const SampleDataMap& samples, int sample_rate, const std::map<std::string, std::string>& params) {
//     std::string driver_name = params.count("driver_name") ? params.at("driver_name") : "FlexASIO";

//     if (!loadAsioDriver(const_cast<char*>(driver_name.c_str()))) return false;

//     ASIODriverInfo info = {0};
//     if (ASIOInit(&info) != ASE_OK) return false;
//     driverLoaded = true;

//     ASIOSampleRate actualRate = sample_rate;
//     if (ASIOSetSampleRate((double)sample_rate) != ASE_OK) {
//         ASIOGetSampleRate(&actualRate);
//         std::cout << "[ASIO WARNING] Hardware rejected " << sample_rate 
//                   << "Hz. Forced to hardware rate: " << (int)actualRate << "Hz" << std::endl;
//     }

//     long minSize, maxSize, preferredSize, granularity;
//     ASIOGetBufferSize(&minSize, &maxSize, &preferredSize, &granularity);
//     currentBufferSize = preferredSize;
    
//     std::cout << "[ASIO INFO] Using Hardware Buffer Size: " << currentBufferSize << std::endl;

//     if (!synth.init(samples, (int)actualRate, currentBufferSize)) {
//         std::cerr << "[ASIO FATAL] Synth Bridge failed to initialize!" << std::endl;
//         return false;
//     }
    
namespace {
std::string lowerStr(std::string s) { std::transform(s.begin(), s.end(), s.begin(), ::tolower); return s; }

} // namespace

bool AsioAPI::initialize(std::unique_ptr<IMusicEngine> synth_engine, const std::map<std::string, std::string>& params, const std::map<std::string, std::string>& synth_params) {
    auto get = [&](const char* k, const std::string& d) { auto it = params.find(k); return it != params.end() ? it->second : d; };
    std::string driver_name = get("driver_name", "FlexASIO");
    int sample_rate = synth_params.count("sample_rate") ? std::stoi(synth_params.at("sample_rate")) : SAMPLE_RATE;
    const bool explicitRate = synth_params.count("sample_rate_explicit") != 0;
    const bool followDevice = lowerStr(get("sample_rate", "device")) == "device" && !explicitRate;

    if (!AsioShared::claimDriver(1)) {
        std::cerr << "[ASIO FATAL] the ASIO driver is in use by the ASIO guitar input -- pick WASAPI/PortAudio for output" << std::endl;
        return false;
    }
    driverClaimed = true;
    if (!loadAsioDriver(const_cast<char*>(driver_name.c_str()))) {
        std::cerr << "[ASIO FATAL] could not load driver '" << driver_name << "'"
                  << (m_com.isSTA() ? "" : " (this thread is a COM MTA thread; most ASIO drivers need STA)") << std::endl;
        return false;
    }

    ASIODriverInfo info = {0};
    info.asioVersion = 2;
    if (ASIOInit(&info) != ASE_OK) {
        std::cerr << "[ASIO FATAL] ASIOInit failed: " << info.errorMessage << std::endl;
        return false;
    }
    driverLoaded = true;

    // ── Rate: the device's own (no conversion anywhere) or the requested one ──
    ASIOSampleRate actualRate = sample_rate;
    if (followDevice) {
        ASIOGetSampleRate(&actualRate);
    } else if (ASIOSetSampleRate((double)sample_rate) != ASE_OK) {
        ASIOGetSampleRate(&actualRate);
        std::cout << "[ASIO WARNING] Hardware rejected " << sample_rate
                  << "Hz. Forced to hardware rate: " << (int)actualRate << "Hz" << std::endl;
    }
    if (!(actualRate >= 8000.0 && actualRate <= 384000.0)) actualRate = sample_rate;
    sampleRate = actualRate;
    // The engine (and every effect, which asks the API for its rate) must run
    // at the rate the hardware ACTUALLY plays.
    std::map<std::string, std::string> engineParams = synth_params;
    engineParams["sample_rate"] = std::to_string((int)actualRate);

    // ── Buffer: driver preferred, or the requested size snapped to what it allows ──
    long minSize = 0, maxSize = 0, preferredSize = 0, granularity = 0;
    ASIOGetBufferSize(&minSize, &maxSize, &preferredSize, &granularity);
    currentBufferSize = preferredSize;
    long req = 0;
    try { req = std::stol(get("buffer_size", "0")); } catch (...) {}
    if (req > 0) {
        long b = std::clamp(req, minSize, maxSize);
        if (granularity == -1) { long p = minSize; while (p < b && p < maxSize) p *= 2; b = std::min(p, maxSize); }   // powers of two
        else if (granularity > 0) b = minSize + ((b - minSize + granularity - 1) / granularity) * granularity;
        currentBufferSize = std::clamp(b, minSize, maxSize);
    }
    std::cout << "[ASIO INFO] buffer " << currentBufferSize << " frames (driver min " << minSize << ", preferred "
              << preferredSize << ", max " << maxSize << ")  @ " << (int)actualRate << " Hz" << std::endl;

    if (!synth.init(std::move(synth_engine), engineParams)) {
        std::cerr << "[ASIO FATAL] Synth Bridge failed to initialize!" << std::endl;
        return false;
    }
    interleavedBuffer.assign(currentBufferSize * 2, 0.0f);

    long numInputs = 0, numOutputs = 0;
    ASIOGetChannels(&numInputs, &numOutputs);

    int targetLeftChannel = 0;
    int targetRightChannel = 1;

    // ONLY scan and override channels for ASIO4ALL (FlexASIO / vendor drivers
    // route channels 0 & 1 to the device's main output).
    if (driver_name == "ASIO4ALL v2") {
        std::string defaultWinDevice = GetWindowsDefaultPlaybackDeviceName();
        std::cout << "[SYSTEM] Windows Default Audio Device: " << defaultWinDevice << std::endl;
        std::string searchKey = defaultWinDevice;
        size_t parenStart = searchKey.find('(');
        if (parenStart != std::string::npos) searchKey = searchKey.substr(parenStart + 1);
        size_t spacePos = searchKey.find(' ');
        if (spacePos != std::string::npos) searchKey = searchKey.substr(0, spacePos);
        for (int i = 0; i < numOutputs; ++i) {
            ASIOChannelInfo scanInfo = {0};
            scanInfo.channel = i;
            scanInfo.isInput = ASIOFalse;
            if (ASIOGetChannelInfo(&scanInfo) == ASE_OK) {
                std::string asioChannelName = scanInfo.name;
                if (!searchKey.empty() && asioChannelName.find(searchKey) != std::string::npos) {
                    targetLeftChannel = i;
                    targetRightChannel = (i + 1 < numOutputs) ? (i + 1) : i;   // never index a missing channel
                    std::cout << "  [!] Auto-matched active Windows device! Routing to " << targetLeftChannel << " & " << targetRightChannel << std::endl;
                    break;
                }
            }
        }
    }

    // ── Guitar input (full duplex) ──────────────────────────────────────────
    {
        std::string gi = lowerStr(get("guitar_input", "auto"));
        inputMode = (gi == "off" || gi == "none" || gi == "false") ? -2 : (gi == "1") ? 0 : (gi == "2") ? 1 : -1;
        if (numInputs < 1) inputMode = -2;
        if (inputMode == 1 && numInputs < 2) inputMode = 0;
        double gdb = 0.0;
        try { gdb = std::stod(get("input_gain_db", "0")); } catch (...) {}
        inputGain = (float)std::pow(10.0, std::clamp(gdb, -24.0, 48.0) / 20.0);
    }
    numBuffers = 2;
    for (int i = 0; i < 4; ++i) bufferInfos[i] = ASIOBufferInfo{};
    bufferInfos[0].isInput = ASIOFalse; bufferInfos[0].channelNum = targetLeftChannel;
    bufferInfos[1].isInput = ASIOFalse; bufferInfos[1].channelNum = targetRightChannel;
    if (inputMode != -2) {
        const int nIn = (int)std::min<long>(numInputs, 2);
        for (int c = 0; c < nIn; ++c) {
            bufferInfos[2 + c].isInput = ASIOTrue;
            bufferInfos[2 + c].channelNum = c;
            inScratch[c].assign(currentBufferSize, 0.0f);
        }
        numBuffers = 2 + nIn;
    }

    asioCallbacks.bufferSwitch = &AsioAPI::bufferSwitch;
    asioCallbacks.sampleRateDidChange = &AsioAPI::sampleRateChanged;
    asioCallbacks.asioMessage = &AsioAPI::asioMessages;
    asioCallbacks.bufferSwitchTimeInfo = &AsioAPI::bufferSwitchTimeInfo;

    if (ASIOCreateBuffers(bufferInfos, numBuffers, currentBufferSize, &asioCallbacks) != ASE_OK) return false;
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
    std::cout << "[ASIO INFO] '" << driver_name << "' latency in " << (1000.0 * inLat / actualRate) << " ms + out "
              << (1000.0 * outLat / actualRate) << " ms = round trip " << (1000.0 * (inLat + outLat) / actualRate) << " ms"
              << (postOutput ? "  (OutputReady)" : "") << std::endl;

    if (inputMode != -2) {
        // The guitar arrives in the same callback the engine renders in: the
        // bus only ever holds the current block, so cap it at that.
        auto& bus = LiveAudioBus::instance();
        bus.configure();
        bus.setDirectProducer(true);
        bus.setMaxDepth((size_t)currentBufferSize * 2);
        bus.setActive(true);
        std::cout << "[ASIO INFO] guitar input: " << (inputMode == -1 ? "auto (louder of 1/2)" : inputMode == 0 ? "input 1" : "input 2")
                  << " -> LiveAudioBus (same callback, zero extra latency)" << std::endl;
    }

    if (ASIOStart() == ASE_OK) {
        asioStarted = true;
        std::cout << "[ASIO SUCCESS] Engine is Live." << std::endl;
        return true;
    }
    return false;
}

// --- High Speed Audio Thread ---
void AsioAPI::bufferSwitch(long idx, ASIOBool /*directProcess*/) {
    AsioAPI* self = instance;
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
    std::cerr << "[ASIO] driver sample rate changed to " << sRate << " Hz -- re-select the audio API" << std::endl;
}

long AsioAPI::asioMessages(long selector, long value, void* /*message*/, double* /*opt*/) {
    if (selector == kAsioResetRequest)
        std::cerr << "[ASIO] driver requested a reset (settings changed in its panel) -- re-select the audio API" << std::endl;
    return AsioShared::hostMessage(selector, value);
}
