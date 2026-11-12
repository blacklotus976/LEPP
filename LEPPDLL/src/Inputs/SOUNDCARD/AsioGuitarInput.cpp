#include "AsioGuitarInput.h"
#include <windows.h>
#include "AsioShared.h"
#include "ASIO/host/asiodrivers.h"
#include "LiveAudioBus.h"
#include "AsioAPI.h"
#include "../../AudioAPIs/AudioApiSettingsPanel.h"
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
AsioGuitarInput::~AsioGuitarInput() { m_panel.reset(); stop(); }

bool AsioGuitarInput::init(const std::map<std::string, std::string>& params) {
    auto get = [&](const char* k, const std::string& d) { auto it = params.find(k); return it != params.end() ? it->second : d; };
    m_params = params;
    m_driverName = get("driver_name", "auto");   // auto = the hardware's own driver (never ASIO4ALL / FlexASIO)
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
            if (m_resetReq.exchange(false) && !m_quit.load()) {
                // What the driver asked for: stop, close and open it again with its new settings.
                if (m_wake) ResetEvent((HANDLE)m_wake);
                closeDriver();
                Sleep(50);
                if (!openDriver()) std::cerr << "[AsioGuitarInput] the driver did not come back after its reset request" << std::endl;
            }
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

    std::string drv = m_driverName;
    if (drv.empty() || lowerStr(drv) == "auto") drv = AsioAPI::autoDriver();
    if (drv.empty() || !loadAsioDriver(const_cast<char*>(drv.c_str()))) {
        AsioShared::releaseDriver(2);
        m_status = "could not load ASIO driver '" + drv + "'";
        return fail(m_status);
    }
    m_openedDriver = drv;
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
    {
        char st[200];
        const long ty = m_types[0];
        const char* fmt = ty == ASIOSTFloat32LSB ? "32-bit float" : ty == ASIOSTInt32LSB ? "32-bit int" : ty == ASIOSTInt32LSB24 ? "24-bit in 32" : ty == ASIOSTInt24LSB ? "24-bit packed" : ty == ASIOSTInt16LSB ? "16-bit" : "other";
        snprintf(st, sizeof st, "%s: %d Hz, %s (set by the driver), buffer %ld frames, input latency %.1f ms", m_openedDriver.c_str(), (int)m_rate, fmt, m_bufferSize, 1000.0 * inLat / m_rate);
        m_status = st;
    }
    std::cout << "[AsioGuitarInput] '" << m_openedDriver << "' " << (int)m_rate << " Hz, buffer " << m_bufferSize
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
long AsioGuitarInput::cbMessage(long selector, long value, void*, double*) {
    if ((selector == kAsioResetRequest || selector == kAsioResyncRequest) && s_self) {
        s_self->m_resetReq.store(true);                       // done on the driver thread, never inside this callback
        if (s_self->m_wake) SetEvent((HANDLE)s_self->m_wake);
        return 1L;
    }
    return AsioShared::hostMessage(selector, value);
}

std::any AsioGuitarInput::passInfo() const {
    std::map<std::string, std::string> info;
    info["mode"] = "AsioGuitarInput";
    info["driver"] = m_driverName;
    info["capture_rate"] = std::to_string((int)m_rate);
    info["buffer"] = std::to_string(m_bufferSize);
    return info;
}

// ── Settings screen ─────────────────────────────────────────────────────
void AsioGuitarInput::restartWith(const std::map<std::string, std::string>& params) {
    std::lock_guard<std::mutex> lk(m_restartMx);   // the screen thread; never the audio or driver thread
    stop();
    init(params);
    start();
}
bool AsioGuitarInput::createScreen() {
    if (m_panel) return false;
    auto cur = [&](const char* k, const std::string& d) { auto it = m_params.find(k); return it != m_params.end() ? it->second : d; };
    using F = AudioApiSettingsPanel::Field;
    F drv{ "driver_name", "ASIO driver", "auto = the hardware's own driver (never ASIO4ALL / FlexASIO)." };
    drv.values = { "auto" }; drv.labels = { "auto (hardware driver)" };
    for (const auto& d : AsioAPI::installedDrivers()) { drv.values.push_back(d); drv.labels.push_back(d); }
    AudioApiSettingsPanel::select(drv, cur("driver_name", "auto"));
    F sr{ "sample_rate", "Sample rate", "The rate the card records at. device = whatever the card is set to. Any rate works: it is converted to LEPP's Out rate." };
    sr.values = { "device", "44100", "48000", "88200", "96000", "176400", "192000" };
    sr.labels = { "Card's own rate", "44100 Hz", "48000 Hz", "88200 Hz", "96000 Hz", "176400 Hz", "192000 Hz" };
    AudioApiSettingsPanel::select(sr, cur("sample_rate", "device"));
    F buf{ "buffer_size", "Buffer (frames)", "Smaller = less delay. 0 = the driver's own setting. Raise it if the status shows gaps." };
    buf.values = { "0", "32", "48", "64", "96", "128", "192", "256", "512", "1024", "2048" };
    buf.labels = { "Driver default", "32", "48", "64", "96", "128", "192", "256", "512", "1024", "2048" };
    AudioApiSettingsPanel::select(buf, cur("buffer_size", "0"));
    F ch{ "input_channel", "Guitar input", "Which input the guitar is in. auto = the louder one (switches only on a clear 6 dB winner)." };
    ch.values = { "auto", "1", "2" }; ch.labels = { "auto", "Input 1", "Input 2" };
    AudioApiSettingsPanel::select(ch, cur("input_channel", "auto"));
    F gain{ "input_gain_db", "Gain (dB)", "Digital gain after the card. It cannot undo clipping inside the card." };
    gain.values = { "-12", "-6", "0", "6", "12", "18", "24" }; gain.labels = gain.values;
    AudioApiSettingsPanel::select(gain, cur("input_gain_db", "0"));
    m_panel = std::make_unique<AudioApiSettingsPanel>("AsioGuitarInput", std::vector<F>{ drv, sr, buf, ch, gain }, [this] {
        auto& bus = LiveAudioBus::instance();
        char b[220]; std::vector<std::string> st{ m_status };
        snprintf(b, sizeof b, "into LEPP: %.0f Hz -> %.0f Hz, %s, drift %+.0f ppm", bus.inputRate(), bus.outputRate(), bus.converterMode() == 2 ? "converting the rate" : "same rate, drift corrected", bus.driftPpm());
        st.push_back(b);
        snprintf(b, sizeof b, "gaps %llu (missing %llu samples), dropped %llu, latency skips %llu", (unsigned long long)bus.underrunEvents(), (unsigned long long)bus.underrunCount(), (unsigned long long)bus.dropCount(), (unsigned long long)bus.capSkipCount());
        st.push_back(b);
        return st; });
    m_panel->setInputMode("INPUT_MODES", "guitar input settings (ASIO)", [this] {
        auto p = m_params;
        AudioApiSettings::applyTo("INPUT_MODES", "AsioGuitarInput", p);
        restartWith(p);
        AudioApiSettings::setStatus(m_running ? "Applied." : m_status);
    });
    m_panel->start("ASIO guitar input", 820, 400);
    return true;
}
void AsioGuitarInput::destroyScreen() { m_panel.reset(); }
