// Footswitch.cpp -- see Footswitch.h.
#include "Footswitch.h"
#include "PedalCaptureDevice.h"
#include <algorithm>
#include <cstdlib>
#include <atomic>
#include <chrono>
#include <cmath>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace footswitch {
namespace {

std::atomic<int> g_want{0};
std::atomic<bool> g_present{false}, g_held{false};
std::atomic<float> g_dbgLevel{0}, g_dbgIdle{0}, g_dbgEdge{0};
std::atomic<int> g_dbgEdges{0};
std::once_flag g_start;
std::mutex g_nameMutex;
std::string g_name;

// The detector, on the capture thread. It reads the PHYSICAL state of the
// jack (open: the input floats and hums; shorted: the switch grounds it, no
// hum) and decides which of the two is "released" by itself: the state the
// switch rests in most of the time. So a normally-open AND a normally-closed
// switch both work, with no setting: pressing is always gas.
struct Detector {
    double sr = 48000;
    // the hum: a 40..75 Hz band (50 and 60 Hz mains), its RMS over 20 ms
    double b0 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    double sumSq = 0; size_t win = 960, n = 0;
    float humOpen = 0;          // the hum while the jack is open (learned; 0 = not seen yet)
    float level = 0;            // the last 20 ms
    bool open = true;           // physical state now
    bool known = false;         // the physical state has been read once
    float occ = 0.5f;           // share of the time spent open (~8 s memory)
    bool restOpen = true;       // the state the switch rests in = released
    bool seeded = false;
    int warm = 0;               // samples since start (edges ignored for the first 200 ms)
    // the edges: a fast difference (x[n] - x[n-8]) and its extreme over 2 ms
    float hist[8] = {}; int hp = 0;
    int edgeLeft = 0; float edgeMin = 0, edgeMax = 0;
    int refractory = 0;
    int settle = 0;             // samples until the hum may correct the state

    void init(double rate) {
        sr = rate;
        const double f0 = 55.0, q = 0.9, w = 2 * 3.14159265358979 * f0 / sr, al = std::sin(w) / (2 * q), a0 = 1 + al;
        b0 = al / a0; b2 = -al / a0; a1 = -2 * std::cos(w) / a0; a2 = (1 - al) / a0;
        win = (size_t)(sr * 0.02);
    }
    void publish() { g_held.store(known && open != restOpen, std::memory_order_relaxed); }
    void feed(const float* x, size_t cnt) {
        const float edgeThr = std::max(0.02f, humOpen * 4.0f);   // a click is far above the hum
        for (size_t i = 0; i < cnt; ++i) {
            const float s = x[i];
            ++warm;
            // ── hum level ──
            const double y = b0 * s + z1;
            z1 = -a1 * y + z2;
            z2 = b2 * s - a2 * y;
            sumSq += y * y;
            if (++n >= win) {
                level = (float)std::sqrt(sumSq / n);
                g_dbgLevel.store(level); g_dbgIdle.store(humOpen);
                sumSq = 0; n = 0;
                onWindow();
            }
            // ── edges: a step DOWN = the jack was just shorted, UP = it just opened ──
            const float d = s - hist[hp];
            hist[hp] = s; hp = (hp + 1) & 7;
            if (refractory > 0) { --refractory; }
            else if (edgeLeft == 0 && std::fabs(d) > edgeThr && warm > (int)(sr * 0.2)) {
                edgeLeft = (int)(sr * 0.002); edgeMin = d; edgeMax = d;
            }
            if (edgeLeft > 0) {
                edgeMin = std::min(edgeMin, d); edgeMax = std::max(edgeMax, d);
                if (--edgeLeft == 0) {
                    const bool down = -edgeMin > edgeMax;
                    g_dbgEdge.store(down ? edgeMin : edgeMax); g_dbgEdges.fetch_add(1);
                    open = !down; known = true;
                    publish();
                    refractory = (int)(sr * 0.06);
                    settle = (int)(sr * 0.7);
                }
            }
            if (settle > 0) --settle;
        }
    }
    void onWindow() {
        // the hum when open: any clear hum teaches it (a floating jack hums; an empty input is quiet)
        if (humOpen == 0.0f) {
            if (level > 3e-4f && level < 0.05f) { humOpen = level; g_present.store(true, std::memory_order_relaxed); }
        }
        // the hum reads the physical state once the click has died away
        if (humOpen > 0.0f && settle == 0 && level < humOpen * 3.0f) {
            if (level > humOpen * 0.55f) { open = true; known = true; }
            else if (level < humOpen * 0.25f) { open = false; known = true; }
            if (open && level > humOpen * 0.6f && level < humOpen * 1.6f) humOpen += (level - humOpen) * 0.01f;   // follow the room
        } else if (humOpen == 0.0f && level < 3e-4f) {
            open = false; known = true;   // shorted from the start: no hum to learn yet (it is learned when it opens)
        }
        if (!known) return;
        if (!seeded) { seeded = true; occ = open ? 1.0f : 0.0f; restOpen = open; }   // the first state seen is taken as rest...
        // ...and corrected by where it actually rests: which state is "released": the one it rests in (hysteresis so taps never flip it)
        const float k = (float)(0.02 / 8.0);
        occ += ((open ? 1.0f : 0.0f) - occ) * k;
        if (restOpen && occ < 0.3f) restOpen = false;
        else if (!restOpen && occ > 0.7f) restOpen = true;
        publish();
    }
};

void watcher() {
    std::unique_ptr<PedalCaptureDevice> dev;
    std::shared_ptr<Detector> det;
    for (;;) {
        static const bool noInput = [] { const char* e = std::getenv("LEPP_NO_AUDIO_IN"); return e && *e && *e != '0'; }();   // tests: never open a real input
        const bool want = g_want.load() > 0 && !noInput;
        if (want && !dev) {
            auto list = PedalCaptureDevice::listCaptureDevices();
            const PedalCaptureDevice::DeviceInfo* pick = nullptr;
            for (const auto& d : list) if (d.name.find("Line In") != std::string::npos || d.name.find("Line in") != std::string::npos) { pick = &d; break; }
            if (!pick && !list.empty()) pick = &list.front();
            if (pick) {
                auto p = std::make_unique<PedalCaptureDevice>();
                det = std::make_shared<Detector>();
                auto dp = det;
                bool inited = false;
                p->setSampleTap([dp, inited](const float* x, size_t n, double sr) mutable {
                    if (!inited) { dp->init(sr); inited = true; }
                    dp->feed(x, n);
                });
                if (p->open(pick->id)) {
                    dev = std::move(p);
                    std::lock_guard<std::mutex> lk(g_nameMutex);
                    g_name = pick->name;
                }
            }
        } else if (!want && dev) {
            dev->close();
            dev.reset();
            det.reset();
            g_present.store(false); g_held.store(false);
            std::lock_guard<std::mutex> lk(g_nameMutex);
            g_name.clear();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(want && !dev ? 2000 : 200));
    }
}

} // namespace

void prepare() { std::call_once(g_start, [] { std::thread(watcher).detach(); }); }
void want(bool on) {   // counted: every RPM pedal that is in use wants it
    if (on) { g_want.fetch_add(1); prepare(); }
    else g_want.fetch_sub(1);
}
bool present() { return g_present.load(std::memory_order_relaxed); }
bool held() { return g_present.load(std::memory_order_relaxed) && g_held.load(std::memory_order_relaxed); }
void debug(float& level, float& idle, float& lastEdge, int& edges) {
    level = g_dbgLevel.load(); idle = g_dbgIdle.load(); lastEdge = g_dbgEdge.load(); edges = g_dbgEdges.load();
}
const char* deviceName() {
    static thread_local std::string copy;
    std::lock_guard<std::mutex> lk(g_nameMutex);
    copy = g_name;
    return copy.c_str();
}

} // namespace footswitch
