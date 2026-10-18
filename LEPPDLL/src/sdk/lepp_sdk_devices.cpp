// lepp_sdk_devices.cpp -- the C ABI for the loop pedal (a footswitch on an
// audio capture input) and the looper (Recording/Looper.h). Its own
// translation unit because PedalCaptureDevice needs <windows.h> first.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "PedalCaptureDevice.h"
#include "lepp_sdk.h"
#include "lepp_sdk_internal.h"
#include <algorithm>
#include <mutex>

LeppRuntime::LeppRuntime() = default;
LeppRuntime::~LeppRuntime() = default;   // PedalCaptureDevice is complete here

namespace {
std::mutex g_devMutex;
std::vector<PedalCaptureDevice::DeviceInfo> g_devices;
} // namespace

// ── Pedal ────────────────────────────────────────────────────────────────
int lepp_pedal_device_count(void) {
    std::lock_guard<std::mutex> lock(g_devMutex);
    g_devices = PedalCaptureDevice::listCaptureDevices();
    return (int)g_devices.size();
}
const char* lepp_pedal_device_name(int index) {
    std::lock_guard<std::mutex> lock(g_devMutex);
    return (index >= 0 && index < (int)g_devices.size()) ? g_devices[(size_t)index].name.c_str() : "";
}
int lepp_pedal_open(LeppRuntime* rt, int deviceIndex) {
    if (!rt) return 0;
    std::string id;
    {
        std::lock_guard<std::mutex> lock(g_devMutex);
        if (deviceIndex < 0 || deviceIndex >= (int)g_devices.size()) { rt->lastError = "Unknown pedal device index."; return 0; }
        id = g_devices[(size_t)deviceIndex].id;
    }
    if (!rt->pedal) rt->pedal = std::make_unique<PedalCaptureDevice>();
    if (!rt->pedal->open(id)) { rt->lastError = "Could not open that capture device."; return 0; }
    rt->lastError.clear();
    return 1;
}
int lepp_pedal_is_open(LeppRuntime* rt)            { return (rt && rt->pedal && rt->pedal->isOpen()) ? 1 : 0; }
void lepp_pedal_begin_calibration(LeppRuntime* rt) { if (rt && rt->pedal) rt->pedal->beginCalibration(); }
int lepp_pedal_is_calibrated(LeppRuntime* rt)      { return (rt && rt->pedal && rt->pedal->isCalibrated()) ? 1 : 0; }
const char* lepp_pedal_instruction(LeppRuntime* rt) {
    if (!rt) return "";
    rt->pedalInstruction = rt->pedal ? rt->pedal->calibrationInstruction() : std::string();
    return rt->pedalInstruction.c_str();
}
float lepp_pedal_level(LeppRuntime* rt)            { return (rt && rt->pedal) ? rt->pedal->currentLevel() : 0.0f; }
float lepp_pedal_threshold(LeppRuntime* rt)        { return (rt && rt->pedal) ? rt->pedal->threshold() : 0.0f; }
uint64_t lepp_pedal_press_count(LeppRuntime* rt)   { return (rt && rt->pedal) ? rt->pedal->pressEdgeCount() : 0; }

void lepp_pedal_drive_looper(LeppRuntime* rt, int on) {
    if (!rt) return;
    if (!rt->pedal) rt->pedal = std::make_unique<PedalCaptureDevice>();
    if (on) {
        lepp_rec::Looper* lp = &rt->rt.looper();     // the Runtime outlives the pedal (member order)
        rt->pedal->setPressCallback([lp](int64_t qpc) { lp->press(qpc); });
    } else {
        rt->pedal->setPressCallback({});
    }
}

// ── Looper ───────────────────────────────────────────────────────────────
void      lepp_looper_press(LeppRuntime* rt)  { if (rt) rt->rt.looper().press(); }
void      lepp_looper_stop(LeppRuntime* rt)   { if (rt) rt->rt.looper().stop(); }
void      lepp_looper_undo(LeppRuntime* rt)   { if (rt) rt->rt.looper().undo(); }
void      lepp_looper_redo(LeppRuntime* rt)   { if (rt) rt->rt.looper().redo(); }
void      lepp_looper_clear(LeppRuntime* rt)  { if (rt) rt->rt.looper().clear(); }
int       lepp_looper_state(LeppRuntime* rt)  { return rt ? (int)rt->rt.looper().state() : 0; }
long long lepp_looper_length(LeppRuntime* rt) { return rt ? rt->rt.looper().loopLength() : 0; }
long long lepp_looper_position(LeppRuntime* rt) { return rt ? rt->rt.looper().position() : 0; }
int       lepp_looper_layers(LeppRuntime* rt) { return rt ? rt->rt.looper().layerCount() : 0; }
int       lepp_looper_redo_count(LeppRuntime* rt) { return rt ? rt->rt.looper().redoCount() : 0; }
void      lepp_looper_set_gain(LeppRuntime* rt, float g) { if (rt) rt->rt.looper().setLoopGain(std::clamp(g, 0.0f, 4.0f)); }
float     lepp_looper_gain(LeppRuntime* rt)   { return rt ? rt->rt.looper().loopGain() : 0.0f; }
void      lepp_looper_set_latency(LeppRuntime* rt, int frames) { if (rt) rt->rt.looper().setLatencyFrames(frames); }
int lepp_looper_peaks(LeppRuntime* rt, int layer, long long start, long long end, int buckets, float* outMin, float* outMax) {
    if (!rt || !outMin || !outMax) return 0;
    return rt->rt.looper().peaks(layer, start, end, buckets, outMin, outMax);
}
int lepp_looper_export(LeppRuntime* rt, const char* path, int format) {
    if (!rt || !path || format < 0 || format > 4) return 0;
    if (!rt->rt.looper().exportLoop(path, (lepp_rec::SampleFormat)format)) { rt->lastError = "No loop to export, or the file could not be written."; return 0; }
    rt->lastError.clear();
    return 1;
}
