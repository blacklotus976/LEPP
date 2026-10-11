// lepp_sdk_devices.cpp -- the C ABI for the loop pedal (a footswitch on an
// audio capture input) and the IdentityForwardEngine looper. Its own
// translation unit because PedalCaptureDevice needs <windows.h> first.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "PedalCaptureDevice.h"
#include "IdentityForwardEngine.h"
#include "GraphicsInformations.h"
#include "lepp_sdk.h"
#include "lepp_sdk_internal.h"
#include <algorithm>
#include <mutex>

LeppRuntime::LeppRuntime() = default;
LeppRuntime::~LeppRuntime() = default;   // PedalCaptureDevice is complete here

namespace {
std::mutex g_devMutex;
std::vector<PedalCaptureDevice::DeviceInfo> g_devices;

IdentityForwardEngine* identity(LeppRuntime* rt) {
    return rt ? dynamic_cast<IdentityForwardEngine*>(gi::unwrap(rt->rt.engine())) : nullptr;
}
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

// ── Identity looper ──────────────────────────────────────────────────────
int lepp_loop_available(LeppRuntime* rt) { return identity(rt) ? 1 : 0; }
int lepp_loop_start_recording(LeppRuntime* rt) {
    auto* e = identity(rt);
    if (!e) return 0;
    e->startLoopRecording();
    return 1;
}
int lepp_loop_is_recording(LeppRuntime* rt) { auto* e = identity(rt); return (e && e->isLoopRecording()) ? 1 : 0; }
size_t lepp_loop_stop_recording(LeppRuntime* rt) {
    auto* e = identity(rt);
    if (!e) return 0;
    rt->loopTake = e->stopLoopRecording();
    return rt->loopTake.size();
}
size_t lepp_loop_copy_take(LeppRuntime* rt, float* out, size_t maxSamples) {
    if (!rt || !out) return 0;
    size_t n = std::min(maxSamples, rt->loopTake.size());
    std::copy(rt->loopTake.begin(), rt->loopTake.begin() + (ptrdiff_t)n, out);
    return n;
}
int lepp_loop_set_buffer(LeppRuntime* rt, const float* mono, size_t n) {
    auto* e = identity(rt);
    if (!e) return 0;
    e->setLoopBuffer(mono && n ? std::vector<float>(mono, mono + n) : std::vector<float>{});
    return 1;
}
int lepp_loop_set_playing(LeppRuntime* rt, int playing) {
    auto* e = identity(rt);
    if (!e) return 0;
    e->setLoopPlaying(playing != 0);
    return 1;
}
int lepp_loop_is_playing(LeppRuntime* rt) { auto* e = identity(rt); return (e && e->isLoopPlaying()) ? 1 : 0; }
int lepp_loop_has_buffer(LeppRuntime* rt) { auto* e = identity(rt); return (e && e->hasLoopBuffer()) ? 1 : 0; }
int lepp_loop_play_preview(LeppRuntime* rt, const float* mono, size_t n) {
    auto* e = identity(rt);
    if (!e || !mono || !n) return 0;
    e->playPreview(std::vector<float>(mono, mono + n));
    return 1;
}
