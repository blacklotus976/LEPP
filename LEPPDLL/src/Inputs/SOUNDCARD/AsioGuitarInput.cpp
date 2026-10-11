#include "AsioGuitarInput.h"
#include <windows.h>
#include "AsioShared.h"
#include "ASIO/host/asiodrivers.h"
#include "LiveAudioBus.h"
#include <iostream>
#include <algorithm>
#include <cctype>
#include <cmath>

extern bool loadAsioDriver(char* name);
extern AsioDrivers* asioDrivers;

AsioGuitarInput* AsioGuitarInput::s_self = nullptr;

namespace {
std::string lowerStr(std::string s) { std::transform(s.begin(), s.end(), s.begin(), ::tolower); return s; }
ASIOBufferInfo  g_bufInfo[2];
ASIOCallbacks   g_callbacks;
}

AsioGuitarInput::AsioGuitarInput() = default;
AsioGuitarInput::~AsioGuitarInput() { stop(); }

bool AsioGuitarInput::init(const std::map<std::string, std::string>& params) {
    auto get = [&](const char* k, const std::string& d) { auto it = params.find(k); return it != params.end() ? it->second : d; };
    m_driverName = get("driver_name", "ASIO 2.0 - ESI UGM192");
    m_rateParam  = lowerStr(get("sample_rate", "device"));
    try { m_requestedBuffer = std::max(0L, std::stol(get("buffer_size", "0"))); } catch (...) { m_requestedBuffer = 0; }
    const std::string ch = lowerStr(get("input_channel", "auto"));
    m_inputMode = (ch == "1") ? 0 : (ch == "2") ? 1 : -1;
    double gdb = 0.0;
    try { gdb = std::stod(get("input_gain_db", "0")); } catch (...) {}
    m_gain = (float)std::pow(10.0, std::clamp(gdb, -24.0, 48.0) / 20.0);
    LiveAudioBus::instance().configure();
    return true;
}

void AsioGuitarInput::start() {
    if (m_thread.joinable()) return;
    m_quit = false;
    m_wake = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE opened = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    bool ok = false;
    m_thread = std::thread(&AsioGuitarInput::driverThread, this, (void*)opened, &ok);
    WaitForSingleObject(opened, 10000);
    if (!ok) stop();          // joins the thread: it can no longer touch `ok` / `opened`
    CloseHandle(opened);
}

void AsioGuitarInput::stop() {
    m_quit = true;
    if (m_wake) SetEvent((HANDLE)m_wake);
    if (m_thread.joinable()) m_thread.join();
    if (m_wake) { CloseHandle((HANDLE)m_wake); m_wake = nullptr; }
}

void AsioGuitarInput::driverThread(void* openedEvent, bool* openedOk) {
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);   // a fresh thread: always STA
    const bool ok = openDriver();
    *openedOk = ok;
    SetEvent((HANDLE)openedEvent);            // start() stops waiting; openedOk/openedEvent are dead after this
    if (ok) {
        // An STA thread must pump messages while it waits (some drivers post to it).
        while (!m_quit.load()) {
            HANDLE h = (HANDLE)m_wake;
            const DWORD r = MsgWaitForMultipleObjects(1, &h, FALSE, 200, QS_ALLINPUT);
            if (r == WAIT_OBJECT_0 + 1) { MSG msg; while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); } }
        }
    }
    closeDriver();
    if (SUCCEEDED(hr)) CoUninitialize();
}

bool AsioGuitarInput::openDriver() {
    if (!AsioShared::claimDriver(2)) {
        std::cerr << "[AsioGuitarInput] the ASIO driver is already in use by the ASIO audio API -- "
                     "use WASAPI/PortAudio for output with this input" << std::endl;
        return false;
    }
    auto fail = [&](const std::string& why) { std::cerr << "[AsioGuitarInput] " << why << std::endl; return false; };

    if (!loadAsioDriver(const_cast<char*>(m_driverName.c_str()))) {
        AsioShared::releaseDriver(2);
        return fail("could not load driver '" + m_driverName + "'");
    }
    m_driverLoaded = true;
    ASIODriverInfo info = {0};
    info.asioVersion = 2;
    if (ASIOInit(&info) != ASE_OK) return fail(std::string("ASIOInit failed: ") + info.errorMessage);

    // rate: the driver's own, or the one asked for
    if (m_rateParam != "device") {
        double want = 0;
        try { want = std::stod(m_rateParam); } catch (...) {}
        if (want >= 8000 && want <= 384000 && ASIOSetSampleRate(want) != ASE_OK)
            std::cerr << "[AsioGuitarInput] driver refused " << want << " Hz, keeping its own rate" << std::endl;
    }
    ASIOSampleRate rate = 0;
    ASIOGetSampleRate(&rate);
    if (!(rate >= 8000 && rate <= 384000)) return fail("driver reports no valid sample rate");
    m_rate = rate;

    long minS = 0, maxS = 0, pref = 0, gran = 0;
    ASIOGetBufferSize(&minS, &maxS, &pref, &gran);
    m_bufferSize = pref;
    if (m_requestedBuffer > 0) {
        long b = std::clamp(m_requestedBuffer, minS, maxS);
        if (gran == -1) { long p = minS; while (p < b && p < maxS) p *= 2; b = std::min(p, maxS); }
        else if (gran > 0) b = minS + ((b - minS + gran - 1) / gran) * gran;
        m_bufferSize = std::clamp(b, minS, maxS);
    }

    long numIn = 0, numOut = 0;
    ASIOGetChannels(&numIn, &numOut);
    m_numIn = (int)std::min<long>(numIn, 2);
    if (m_numIn < 1) return fail("driver has no inputs");

    for (int c = 0; c < m_numIn; ++c) {
        g_bufInfo[c] = ASIOBufferInfo{};
        g_bufInfo[c].isInput = ASIOTrue;
        g_bufInfo[c].channelNum = c;
        m_scratch[c].assign((size_t)m_bufferSize, 0.0f);
    }
    g_callbacks.bufferSwitch         = &AsioGuitarInput::cbBufferSwitch;
    g_callbacks.sampleRateDidChange  = &AsioGuitarInput::cbSampleRateChanged;
    g_callbacks.asioMessage          = &AsioGuitarInput::cbMessage;
    g_callbacks.bufferSwitchTimeInfo = &AsioGuitarInput::cbBufferSwitchTimeInfo;
    s_self = this;
    if (ASIOCreateBuffers(g_bufInfo, m_numIn, m_bufferSize, &g_callbacks) != ASE_OK) return fail("ASIOCreateBuffers failed");
    m_buffersCreated = true;
    for (int c = 0; c < m_numIn; ++c) {
        ASIOChannelInfo ci{}; ci.channel = c; ci.isInput = ASIOTrue;
        ASIOGetChannelInfo(&ci);
        m_types[c] = ci.type;
        m_bufs[c][0] = g_bufInfo[c].buffers[0];
        m_bufs[c][1] = g_bufInfo[c].buffers[1];
    }
    m_energy[0] = m_energy[1] = 0.0;
    m_autoPick = 0;

    auto& bus = LiveAudioBus::instance();
    bus.setDirectProducer(false);
    bus.setInputRate(m_rate);            // the bus converts this -> the universal rate
    bus.setActive(true);
    if (ASIOStart() != ASE_OK) return fail("ASIOStart failed");
    m_running = true;

    long inLat = 0, outLat = 0;
    ASIOGetLatencies(&inLat, &outLat);
    std::cout << "[AsioGuitarInput] '" << m_driverName << "' " << (int)m_rate << " Hz, buffer " << m_bufferSize
              << " fr, input latency " << (1000.0 * inLat / m_rate) << " ms, channel "
              << (m_inputMode < 0 ? "auto" : std::to_string(m_inputMode + 1)) << " -> LiveAudioBus" << std::endl;
    return true;
}

void AsioGuitarInput::closeDriver() {
    if (m_running) { ASIOStop(); m_running = false; }
    if (m_buffersCreated) { ASIODisposeBuffers(); m_buffersCreated = false; }
    if (m_driverLoaded) {
        ASIOExit();
        if (asioDrivers) asioDrivers->removeCurrentDriver();
        m_driverLoaded = false;
        LiveAudioBus::instance().setActive(false);
        AsioShared::releaseDriver(2);
    }
    if (s_self == this) s_self = nullptr;
}

// Driver thread. No allocation, no locks.
void AsioGuitarInput::onBuffer(long half) {
    const long n = m_bufferSize;
    for (int c = 0; c < m_numIn; ++c) AsioShared::toFloat(m_bufs[c][half], m_types[c], m_scratch[c].data(), n);
    int pick = m_inputMode;
    if (pick < 0) {
        if (m_numIn >= 2) {   // smoothed energy, switch only on a clear (6 dB) winner
            double e[2] = { 0, 0 };
            for (int c = 0; c < 2; ++c) for (long i = 0; i < n; ++i) e[c] += (double)m_scratch[c][i] * m_scratch[c][i];
            const double k = 1.0 - std::exp(-(double)n / (0.3 * m_rate));
            for (int c = 0; c < 2; ++c) m_energy[c] += k * (e[c] / n - m_energy[c]);
            const int other = 1 - m_autoPick;
            if (m_energy[other] > 4.0 * m_energy[m_autoPick] && m_energy[other] > 1e-8) m_autoPick = other;
        }
        pick = m_autoPick;
    }
    float* in = m_scratch[std::min(pick, m_numIn - 1)].data();
    if (m_gain != 1.0f) for (long i = 0; i < n; ++i) in[i] *= m_gain;
    LiveAudioBus::instance().push(in, (size_t)n);
}

void AsioGuitarInput::cbBufferSwitch(long half, long) { if (s_self) s_self->onBuffer(half); }
ASIOTime* AsioGuitarInput::cbBufferSwitchTimeInfo(ASIOTime* t, long half, long) { if (s_self) s_self->onBuffer(half); return t; }
void AsioGuitarInput::cbSampleRateChanged(double rate) {
    std::cerr << "[AsioGuitarInput] driver rate changed to " << rate << " Hz" << std::endl;
    LiveAudioBus::instance().setInputRate(rate);   // the bus re-converts; nothing to restart
}
long AsioGuitarInput::cbMessage(long selector, long value, void*, double*) { return AsioShared::hostMessage(selector, value); }

std::any AsioGuitarInput::passInfo() const {
    std::map<std::string, std::string> info;
    info["mode"] = "AsioGuitarInput";
    info["driver"] = m_driverName;
    info["capture_rate"] = std::to_string((int)m_rate);
    info["buffer"] = std::to_string(m_bufferSize);
    return info;
}
