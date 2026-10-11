// ab_render.cpp -- offline A/B regression + speed harness.
//
// Drives the REAL production path, exactly as LEPP Control does:
//   InputEvent -> lepp::Runtime::dispatchToEngine -> ITranslationLayer
//              -> IAudioAPI -> CoreSynthesisBridge -> IMusicEngine -> effects
// The only substitute is the sound card: an "Offline" IAudioAPI registered
// through the normal ComponentRegistry, which renders on demand instead of
// from a device callback. Every engine gets the translation layer (and the
// payload) it is actually used with in the app.
//
// Output: <outdir>/<case>.f32 raw interleaved stereo, and CSV on stdout:
//   case,hash,peak,best_ms,median_ms
// Usage: ab_render.exe <outdir> [repeats]
#include <windows.h>
#include <cstdio>
#include <cstdint>
#include <cmath>
#include <string>
#include <vector>
#include <algorithm>
#include <fstream>
#include <chrono>
#include <filesystem>
#include <thread>
#include <atomic>
#include "ConfigLoader.h"
#include "ENGINES_PARAMS.h"
#include "ComponentRegistry.h"
#include "Runtime.h"
#include "GuitarProtocol.h"
#include "VST3Browse.h"
#include "VST3Loader.h"
#include "PluginLoader.h"

static constexpr int    kBlock  = 256;
static constexpr int    kBlocks = 1500;          // ~8 s: attack, hold, long release tail

// Offline sound card: same IAudioAPI contract as WASAPI/PortAudio/ASIO, but the
// harness pulls blocks instead of a device thread.
class OfflineAudioAPI : public IAudioAPI {
public:
    bool initialize(std::unique_ptr<IMusicEngine> engine,
                    const std::map<std::string, std::string>&,
                    const std::map<std::string, std::string>& synthParams) override {
        return synth.init(std::move(engine), synthParams);
    }
    void renderBlock(float* out, unsigned long frames) { synth.render(out, frames); }
protected:
    bool createScreen() override { return false; }
    void destroyScreen() override {}
};

// Note script, as MIDI numbers (what keyboard/MIDI inputs emit).
struct Ev { int block; int midi; bool on; };
static const Ev kScript[] = {
    {0, 60, true}, {0, 64, true}, {0, 67, true},
    {40, 48, true}, {60, 49, true}, {80, 69, true}, {90, 50, true},
    {200, 60, false}, {200, 64, false}, {200, 67, false},
    {220, 48, false}, {230, 49, false}, {260, 69, false}, {261, 50, false},
    {400, 62, true}, {420, 62, false},
};

struct Case { std::string id, engine, layer, effect; bool guitar = false; };

// GuitarStringEngine is driven by the fretboard input's NamedNote+PlayEvent
// events (layer "None"), exactly what GuitarFretboardInputHandler emits.
static InputEvent makeEvent(const Case& c, const Ev& e) {
    InputEvent ev;
    ev.isDown = e.on;
    ev.velocity127 = 108;
    if (!c.guitar) {
        ev.kind = InputEvent::Kind::MidiNote;
        ev.midiNote = e.midi;
        return ev;
    }
    int string = e.midi % 3;
    guitar::PlayEvent p;
    p.kind = guitar::PlayEvent::Kind::Pluck;
    p.string = string;
    p.value = 440.0f * std::pow(2.0f, (e.midi - 69) / 12.0f);
    p.isDown = e.on;
    ev.kind = InputEvent::Kind::NamedNote;
    ev.name = "string_" + std::to_string(string);
    ev.extra = p;
    return ev;
}

static uint64_t fnv(const std::vector<float>& v) {
    uint64_t h = 1469598103934665603ull;
    const auto* p = reinterpret_cast<const uint8_t*>(v.data());
    for (size_t i = 0; i < v.size() * sizeof(float); ++i) { h ^= p[i]; h *= 1099511628211ull; }
    return h;
}

static bool renderCase(const Case& c, std::vector<float>& out, double& ms) {
    lepp::Runtime rt;
    if (!rt.setAudioAPI("Offline").empty()) return false;
    if (!rt.setMusicEngine(c.engine).empty()) return false;
    if (!rt.setLayer(c.layer).empty()) return false;
    rt.flushPendingDestroy();
    auto* api = static_cast<OfflineAudioAPI*>(rt.api());
    if (!c.effect.empty()) {
        auto fx = ComponentRegistry::createSoundEffect(c.effect);
        if (!fx || !fx->init({{"open_ui", "0"}}, api->getSampleRate())) return false;
        api->addEffectStage(std::move(fx));
    }
    out.assign((size_t)kBlock * 2 * kBlocks, 0.0f);
    size_t ev = 0;
    auto t0 = std::chrono::high_resolution_clock::now();
    for (int b = 0; b < kBlocks; ++b) {
        while (ev < std::size(kScript) && kScript[ev].block == b)
            rt.dispatchToEngine(makeEvent(c, kScript[ev++]));
        api->renderBlock(out.data() + (size_t)b * kBlock * 2, kBlock);
    }
    auto t1 = std::chrono::high_resolution_clock::now();
    ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    return true;
}

// Counts every note the engine actually receives, so the stress test can
// prove nothing is dropped or duplicated by the command ring.
class CountingEngine : public IMusicEngine {
public:
    std::atomic<long long> ons{0}, offs{0};
    bool init(const std::map<std::string, std::string>&) override { return true; }
    bool noteOn(const std::string&, std::optional<double>) override { ++ons; return true; }
    void noteOff(const std::string&) override { ++offs; }
    void renderBuffer(float* out, size_t n, long long) override { std::fill(out, out + n * 2, 0.0f); }
    void shutdown() override {}
    int getChannelCount() const override { return 1; }
    std::string getChannelName(int) const override { return "c"; }
    void setChannelPreset(int, int) override {}
    int getChannelPreset(int) const override { return 0; }
    void setChannelVolume(int, float) override {}
    float getChannelVolume(int) const override { return 1; }
    void setChannelMute(int, bool) override {}
    bool getChannelMute(int) const override { return false; }
protected:
    bool createScreen() override { return false; }
    void destroyScreen() override {}
};

// Threads: an "audio" thread rendering continuously, 4 producers hammering
// notes through the real Runtime path, and the main thread hot-swapping real
// engines. Then: ring-full fallback with no audio thread, and exact counts.
static int stressTest() {
    int failures = 0;
    {   // 1. exact delivery count, concurrent producers, audio thread draining
        lepp::Runtime rt;
        rt.setAudioAPI("Offline");
        auto* api = static_cast<OfflineAudioAPI*>(rt.api());
        auto counter = std::make_unique<CountingEngine>();
        CountingEngine* c = counter.get();
        api->swapEngine(std::move(counter), {});
        std::atomic<bool> run{true};
        std::thread audio([&] { std::vector<float> b(kBlock * 2); while (run) api->renderBlock(b.data(), kBlock); });
        const int perThread = 50000;
        std::vector<std::thread> prod;
        for (int t = 0; t < 4; ++t) prod.emplace_back([&] {
            for (int i = 0; i < perThread; ++i) {
                InputEvent ev; ev.kind = InputEvent::Kind::NamedNote; ev.name = "note_C4"; ev.isDown = (i & 1) == 0;
                rt.dispatchToEngine(ev);
            }
        });
        for (auto& p : prod) p.join();
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        run = false; audio.join();
        long long expect = 4LL * perThread / 2;
        bool ok = c->ons == expect && c->offs == expect;
        std::printf("stress.delivery      ons=%lld offs=%lld expected=%lld each -> %s\n",
                    c->ons.load(), c->offs.load(), expect, ok ? "PASS" : "FAIL");
        failures += !ok;
    }
    {   // 2. ring-full fallback: no audio thread at all, 5000 notes must all land in order
        lepp::Runtime rt;
        rt.setAudioAPI("Offline");
        auto* api = static_cast<OfflineAudioAPI*>(rt.api());
        auto counter = std::make_unique<CountingEngine>();
        CountingEngine* c = counter.get();
        api->swapEngine(std::move(counter), {});
        for (int i = 0; i < 5000; ++i) { InputEvent ev; ev.kind = InputEvent::Kind::NamedNote; ev.name = "x"; ev.isDown = true; rt.dispatchToEngine(ev); }
        std::vector<float> b(kBlock * 2); api->renderBlock(b.data(), kBlock);
        bool ok = c->ons == 5000;
        std::printf("stress.ringfull      ons=%lld expected=5000 -> %s\n", c->ons.load(), ok ? "PASS" : "FAIL");
        failures += !ok;
    }
    {   // 3. live engine hot-swaps while notes + rendering run
        lepp::Runtime rt;
        rt.setAudioAPI("Offline");
        rt.setLayer("Keyboard/MIDI \xE2\x86\x92 LEPPEW");
        auto* api = static_cast<OfflineAudioAPI*>(rt.api());
        std::atomic<bool> run{true};
        std::atomic<long long> blocks{0};
        std::thread audio([&] { std::vector<float> b(kBlock * 2); while (run) { api->renderBlock(b.data(), kBlock); ++blocks; } });
        std::thread notes([&] { for (int i = 0; run; ++i) {
            InputEvent ev; ev.kind = InputEvent::Kind::MidiNote; ev.midiNote = 48 + i % 24; ev.isDown = (i & 1) == 0;
            rt.dispatchToEngine(ev); std::this_thread::sleep_for(std::chrono::microseconds(200)); } });
        const char* engines[] = {"SoundFontEngine", "DrumEngine", "Maximilian", "GuitarStringEngine", "LEPPEW"};
        std::string err;
        for (int round = 0; round < 3 && err.empty(); ++round)
            for (const char* e : engines) {
                err = rt.setMusicEngine(e); if (!err.empty()) break; rt.flushPendingDestroy();
            }
        run = false; audio.join(); notes.join();
        bool ok = err.empty() && blocks > 0;
        std::printf("stress.hotswap       15 swaps, %lld blocks rendered concurrently -> %s %s\n",
                    blocks.load(), ok ? "PASS" : "FAIL", err.c_str());
        failures += !ok;
    }
    {   // 4. real VST3 effect (if installed): normal blocks + one oversized block
        const char* path = "C:/Program Files/Common Files/VST3/Audified/GK Amplification 3 LE.vst3";
        auto scan = LEPP_VST3::scanAndClassify(path);
        const LEPP_VST3::PluginClassInfo* fxClass = nullptr;
        for (auto& c : scan.classes) if (c.kind == LEPP_VST3::PluginKind::Effect) { fxClass = &c; break; }
        if (!scan.loaded || !fxClass) {
            std::printf("stress.vst3effect    SKIPPED (plugin not found)\n");
        } else {
            auto fx = ComponentRegistry::createVst3SoundEffect(path, *fxClass);
            bool ok = fx != nullptr;
            float peakIn = 0, peakOut = 0;
            if (ok) {
                const size_t big = 5000;   // > the adapter's 4096-frame cap
                std::vector<float> buf(big * 2);
                for (int rep = 0; rep < 40; ++rep) {
                    size_t n = (rep == 20 && !std::getenv("AB_NOBIG")) ? big : 256;
                    for (size_t i = 0; i < n; ++i)
                        buf[2 * i] = buf[2 * i + 1] = 0.3f * std::sin(0.05f * (float)(i + rep * 256));
                    if (rep == 20) for (size_t i = 0; i < n * 2; ++i) peakIn = std::max(peakIn, std::fabs(buf[i]));
                    fx->process(buf.data(), n);
                    if (rep == 20) for (size_t i = 4096 * 2; i < n * 2; ++i) peakOut = std::max(peakOut, std::fabs(buf[i]));
                }
                fx.reset();
            }
            std::printf("stress.vst3effect    '%s' normal+5000-frame block processed, tail peak %.3f -> %s\n",
                        fxClass->name.c_str(), peakOut, ok ? "PASS" : "FAIL");
            failures += !ok;
        }
    }
    {   // 5. component DLLs (lepp_plugin.h): third-party, main DLL as a plugin, moved DLL
        using namespace lepp::plugins;
        char exe[MAX_PATH]; GetModuleFileNameA(nullptr, exe, MAX_PATH);
        std::string dir = std::filesystem::path(exe).parent_path().string() + "\\";
        const std::string toLeppew = "Keyboard/MIDI \xE2\x86\x92 LEPPEW";
        const std::string toSf     = "Keyboard/MIDI \xE2\x86\x92 SoundFont";

        Probe p = probe(dir + "lepp_example_sine.dll");
        bool ok = p.ok && p.components.size() == 4;
        ok = ok && registerComponent(Kind::MusicEngine, "My Sine", dir + "lepp_example_sine.dll", "Example Sine").empty();
        ok = ok && registerComponent(Kind::SoundEffect, "My Tremolo", dir + "lepp_example_sine.dll", "Example Tremolo").empty();
        std::vector<float> out; double ms = 0; float pk = 0;
        ok = ok && renderCase({"sine", "My Sine", toLeppew, "My Tremolo"}, out, ms);
        for (float s : out) pk = std::max(pk, std::fabs(s));
        ok = ok && pk > 0.01f;
        std::printf("stress.plugin3rd     example DLL: %zu components, engine+effect rendered, peak %.3f -> %s\n",
                    p.components.size(), pk, ok ? "PASS" : "FAIL");
        failures += !ok;

        Probe core = probe(dir + "lepp.dll");
        size_t builtins = ComponentRegistry::musicEngineNames().size() - 1;   // minus "My Sine"
        bool ok2 = core.ok && registerComponent(Kind::MusicEngine, "SoundFont (via DLL)", dir + "lepp.dll", "SoundFontEngine").empty();
        std::vector<float> viaDll, native; double t1 = 0, t2 = 0;
        ok2 = ok2 && renderCase({"a", "SoundFont (via DLL)", toSf, ""}, viaDll, t1)
                  && renderCase({"b", "SoundFontEngine", toSf, ""}, native, t2)
                  && viaDll == native;
        size_t coreEngines = 0; for (auto& c : core.components) coreEngines += c.kind == Kind::MusicEngine;
        std::printf("stress.pluginCore    lepp.dll exports %zu components (%zu engines, %zu built-in); SoundFont via DLL bit-identical=%d -> %s\n",
                    core.components.size(), coreEngines, builtins, (int)(viaDll == native && !viaDll.empty()), ok2 ? "PASS" : "FAIL");
        failures += !ok2;

        bool ok3 = registerComponent(Kind::MusicEngine, "Ghost", "C:\\moved\\away\\ghost.dll", "Example Sine").empty();
        lepp::Runtime rt; rt.setAudioAPI("Offline");
        std::string e = rt.setMusicEngine("Ghost");
        std::string why = takeLoadError(Kind::MusicEngine, "Ghost");
        ok3 = ok3 && !e.empty() && !why.empty();
        unregisterComponent(Kind::MusicEngine, "Ghost");
        auto& names = ComponentRegistry::musicEngineNames();
        ok3 = ok3 && std::find(names.begin(), names.end(), "Ghost") == names.end();
        std::printf("stress.pluginMoved   rejected with '%s' then removed -> %s\n", why.c_str(), ok3 ? "PASS" : "FAIL");
        failures += !ok3;
    }
    {   // 7. games + GraphicsInfo from a DLL, raw note paths, vanished DLL graphics
        using namespace lepp::plugins;
        char exe[MAX_PATH]; GetModuleFileNameA(nullptr, exe, MAX_PATH);
        const std::string dll = std::filesystem::path(exe).parent_path().string() + "\\lepp_example_sine.dll";
        const std::string toLeppew = "Keyboard/MIDI \xE2\x86\x92 LEPPEW";
        bool reg = registerComponent(Kind::Game, "Arp (DLL)", dll, "Example Arpeggiator").empty()
                && registerComponent(Kind::GraphicsInfo, "Peak (DLL)", dll, "Example Peak Meter").empty()
                && registerComponent(Kind::MusicEngine, "Sine (DLL)", dll, "Example Sine").empty();

        // 7a. DLL game drives a DLL engine through the pipeline while a DLL GraphicsInfo taps it
        lepp::Runtime rt;
        rt.setAudioAPI("Offline");
        rt.setLayer(toLeppew);
        rt.graphicsInfoImplNameRef() = "Peak (DLL)";
        rt.graphicsInfoEnabledRef() = true;
        std::string e1 = rt.setMusicEngine("Sine (DLL)");
        std::string e2 = rt.setGame("Arp (DLL)");
        rt.flushPendingDestroy();
        auto* api = static_cast<OfflineAudioAPI*>(rt.api());
        std::vector<float> buf(kBlock * 2);
        float peak = 0;
        for (int b = 0; b < 300; ++b) {
            rt.tickGame();
            api->renderBlock(buf.data(), kBlock);
            for (float s : buf) peak = std::max(peak, std::fabs(s));
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));   // let the GraphicsInfo thread drain
        uint64_t seq = rt.graphicsImpl() ? rt.graphicsImpl()->lastSeq() : 0;
        bool ok = reg && e1.empty() && e2.empty() && rt.gameName() == "Arp (DLL)" && peak > 0.01f && seq > 0;
        std::printf("stress.gameDll       DLL game played DLL engine via pipeline (peak %.3f); DLL GraphicsInfo cached %llu records -> %s %s%s\n",
                    peak, (unsigned long long)seq, ok ? "PASS" : "FAIL", e1.c_str(), e2.c_str());
        failures += !ok;

        // 7b. game survives engine swaps (repointed), closes cleanly, rejects unknown names
        bool ok2 = rt.setMusicEngine("SoundFontEngine").empty() && rt.gameName() == "Arp (DLL)";
        for (int b = 0; b < 50; ++b) { rt.tickGame(); api->renderBlock(buf.data(), kBlock); }
        ok2 = ok2 && rt.setGame("None").empty() && rt.game() == nullptr && !rt.setGame("No Such Game").empty();
        rt.flushPendingDestroy();
        std::printf("stress.gameSwap      game kept through engine swap, closed, unknown name rejected -> %s\n", ok2 ? "PASS" : "FAIL");
        failures += !ok2;

        // 7c. raw note paths (engine documents its payload as { int midi; })
        struct SineRawNote { int midi; };
        lepp::Runtime r2;
        r2.setAudioAPI("Offline");
        r2.setMusicEngine("Sine (DLL)");
        r2.flushPendingDestroy();
        auto* a2 = static_cast<OfflineAudioAPI*>(r2.api());
        auto blockPeak = [&](int blocks) { float p = 0; for (int b = 0; b < blocks; ++b) { a2->renderBlock(buf.data(), kBlock); for (float s : buf) p = std::max(p, std::fabs(s)); } return p; };
        float silent = blockPeak(5);
        { SineRawNote n{69}; r2.noteOnRaw(&n); }                  // sync: payload may die right after
        float syncOn = blockPeak(20);
        { SineRawNote n{69}; r2.noteOffRaw(&n); }
        blockPeak(40);
        float syncOff = blockPeak(5);
        SineRawNote n2{72};
        bool taken = r2.noteRawCopy(true, &n2, sizeof n2);
        n2.midi = -999;                                            // caller's memory changes: the copy must not care
        float copyOn = blockPeak(20);
        r2.setMusicEngine("SoundFontEngine"); r2.flushPendingDestroy();
        bool refused = !r2.noteRawCopy(true, &n2, sizeof n2);     // not raw-aware -> not taken
        bool ok3 = silent == 0.0f && syncOn > 0.05f && syncOff < 1e-3f && taken && copyOn > 0.05f && refused;
        std::printf("stress.rawNotes      sync on=%.3f off=%.4f | copy on=%.3f (caller buffer mutated) | non-raw engine refused=%d -> %s\n",
                    syncOn, syncOff, copyOn, (int)refused, ok3 ? "PASS" : "FAIL");
        failures += !ok3;

        // 7d. a DLL GraphicsInfo whose DLL vanished: engine must keep playing, graphics turns off
        registerComponent(Kind::GraphicsInfo, "Ghost Viz", "C:\\moved\\ghost.dll", "Example Peak Meter");
        lepp::Runtime r3;
        r3.setAudioAPI("Offline");
        r3.graphicsInfoImplNameRef() = "Ghost Viz";
        r3.graphicsInfoEnabledRef() = true;
        std::string e3 = r3.setMusicEngine("Sine (DLL)");
        std::string why = takeLoadError(Kind::GraphicsInfo, "Ghost Viz");
        bool ok4 = e3.empty() && r3.engine() != nullptr && !r3.graphicsInfoEnabledRef() && !why.empty();
        unregisterComponent(Kind::GraphicsInfo, "Ghost Viz");
        std::printf("stress.gfxMoved      engine kept playing, GRAPHICSINFO turned off ('%s') -> %s\n", why.c_str(), ok4 ? "PASS" : "FAIL");
        failures += !ok4;
    }
    {   // 6. every VST3 on this machine: instruments through Runtime (with an
        //    oversized block -> chunking), effects load/process/unload.
        std::vector<std::string> paths;
        for (const char* dir : {"C:/Program Files/Common Files/VST3", "C:/Users/james/Downloads"}) {
            std::error_code ec;
            for (auto it = std::filesystem::recursive_directory_iterator(dir, std::filesystem::directory_options::skip_permission_denied, ec);
                 it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
                if (ec) break;
                if (it->path().extension() == ".vst3" && it->is_directory(ec) &&
                    it->path().parent_path().extension() != ".vst3" &&
                    it->path().string().find("Contents") == std::string::npos) {
                    paths.push_back(it->path().string());
                    it.disable_recursion_pending();
                }
                if (it.depth() > 3) it.disable_recursion_pending();
            }
        }
        for (const auto& path : paths) {
            auto scan = LEPP_VST3::scanAndClassify(path);
            std::string file = std::filesystem::path(path).filename().string();
            if (!scan.loaded) { std::printf("stress.vst3scan      %-28s could not load: %s (skipped)\n", file.c_str(), scan.errorMessage.c_str()); continue; }
            for (const auto& cls : scan.classes) {
                if (cls.kind == LEPP_VST3::PluginKind::Instrument) {
                    lepp::Runtime rt;
                    rt.setAudioAPI("Offline");
                    std::string err = rt.setMusicEngineVst3(path, cls);
                    rt.setLayer("VST3 Note Router");
                    rt.flushPendingDestroy();
                    auto* api = static_cast<OfflineAudioAPI*>(rt.api());
                    float peak = 0; bool ok = err.empty();
                    if (ok) {
                        std::vector<float> buf(1500 * 2);
                        for (int b = 0; b < 200; ++b) {
                            if (b == 0 || b == 100) { InputEvent ev; ev.kind = InputEvent::Kind::MidiNote; ev.midiNote = b ? 67 : 60; ev.isDown = true; ev.velocity127 = 110; rt.dispatchToEngine(ev); }
                            if (b == 60) { InputEvent ev; ev.kind = InputEvent::Kind::MidiNote; ev.midiNote = 60; ev.isDown = false; rt.dispatchToEngine(ev); }
                            size_t n = (b % 50 == 7) ? 1500 : 256;          // 1500 > the 512 the plugin prepared for
                            api->renderBlock(buf.data(), (unsigned long)n);
                            for (size_t i = 0; i < n * 2; ++i) { if (!std::isfinite(buf[i])) ok = false; peak = std::max(peak, std::fabs(buf[i])); }
                        }
                    }
                    ok = ok && peak > 1e-4f;
                    std::printf("stress.vst3instr     %-28s '%s' played via Runtime (oversized blocks chunked), peak %.3f -> %s %s\n",
                                file.c_str(), cls.name.c_str(), peak, ok ? "PASS" : "FAIL", err.c_str());
                    failures += !ok;
                } else if (cls.kind == LEPP_VST3::PluginKind::Effect) {
                    auto fx = ComponentRegistry::createVst3SoundEffect(path, cls);
                    bool ok = fx != nullptr, finite = true;
                    if (ok) {
                        std::vector<float> buf(5000 * 2);
                        for (int b = 0; b < 30; ++b) {
                            size_t n = b == 15 ? 5000 : 256;
                            for (size_t i = 0; i < n; ++i) buf[2 * i] = buf[2 * i + 1] = 0.3f * std::sin(0.03f * (float)(i + b * 256));
                            fx->process(buf.data(), n);
                            for (size_t i = 0; i < n * 2; ++i) if (!std::isfinite(buf[i])) finite = false;
                        }
                        fx.reset();   // the path that used to corrupt the heap
                    }
                    ok = ok && finite;
                    std::printf("stress.vst3effect    %-28s '%s' load/process/unload -> %s\n", file.c_str(), cls.name.c_str(), ok ? "PASS" : "FAIL");
                    failures += !ok;
                }
            }
        }
    }
    if (std::getenv("AB_NONE_SWEEP")) {   // 8. every slot choice, then back to None (UI-free repro of the panel's swaps)
        lepp::Runtime rt;
        rt.setAudioAPI("Offline");
        rt.setMusicEngine("SoundFontEngine");
        rt.flushPendingDestroy();
        auto* api = static_cast<OfflineAudioAPI*>(rt.api());
        std::atomic<bool> run{true};
        std::thread audio([&] { std::vector<float> b(kBlock * 2); while (run) api->renderBlock(b.data(), kBlock); });
        auto step = [&](const char* what, const std::string& name, std::string err) {
            std::printf("  %-8s %-40s %s\n", what, name.c_str(), err.empty() ? "ok" : err.c_str()); std::fflush(stdout);
            rt.flushPendingDestroy();
        };
        std::vector<std::string> inputs = ComponentRegistry::inputModeNames();
        for (const auto& n : inputs) { step("input", n, rt.setInput(n)); step("input", "None", rt.setInput("None")); }
        std::vector<std::string> layers = ComponentRegistry::translationLayerNames();
        for (const auto& n : layers) { step("layer", n, rt.setLayer(n)); step("layer", "None", rt.setLayer("None")); }
        run = false; audio.join();
        std::printf("stress.noneSweep     every input/layer -> None survived\n");
    }
    if (std::getenv("AB_UI_SWEEP")) {   // 9. retire components WHILE their screens are open (the None-crash class)
        lepp::Runtime rt;
        rt.setAudioAPI("Offline");
        rt.flushPendingDestroy();
        auto* api = static_cast<OfflineAudioAPI*>(rt.api());
        std::atomic<bool> run{true};
        std::thread audio([&] { std::vector<float> b(kBlock * 2); while (run) api->renderBlock(b.data(), kBlock); });
        auto openAndWait = [](IVisualizable* v) { if (v) { v->showUI(); std::this_thread::sleep_for(std::chrono::milliseconds(400)); } };
        int steps = 0;
        for (const char* in : {"NativeKeyboardHook", "GuitarFretboardInput", "MIDI"}) {
            rt.setInput(in); rt.flushPendingDestroy();
            openAndWait(rt.input());
            rt.setInput("None"); rt.flushPendingDestroy(); ++steps;       // input -> None with its window open
        }
        for (const char* e : {"SoundFontEngine", "DrumEngine", "GuitarStringEngine", "LEPPEW"}) {
            rt.setMusicEngine(e); rt.flushPendingDestroy();
            openAndWait(rt.engine());
            ++steps;                                                       // next swap destroys it with its window open
        }
        {
            auto fx = ComponentRegistry::createSoundEffect("amp");
            fx->init({{"open_ui", "0"}}, api->getSampleRate());
            IVisualizable* v = fx.get();
            size_t id = api->addEffectStage(std::move(fx));
            openAndWait(v);
            api->removeEffectStage(id); ++steps;                          // effect removed with its window open
        }
        run = false; audio.join();          // the test's own "device" thread renders into `api`: stop it first
        openAndWait(rt.api());
        rt.setAudioAPI("Offline"); rt.flushPendingDestroy(); ++steps;      // API replaced with its window open
        std::printf("stress.uiSweep       %d component retirements with screens open -> PASS\n", steps);
    }
    std::printf("stress: %s\n", failures ? "FAILED" : "ALL PASS");
    return failures;
}

// --score <notes.csv> <out.wav> [engine] [seconds]: plays a note list through
// the real Runtime + engine offline (no real-time jitter: events land on
// 64-frame block boundaries, ~1.5 ms) and writes a float32 stereo WAV.
// CSV rows: time_seconds,midi,velocity127,duration_seconds  (# = comment)
static int renderScore(const std::string& csvPath, const std::string& wavPath,
                       const std::string& engine, double seconds) {
    // kind: 0 note on, 1 note off, 2 program change (midi=program), 3 channel volume (vel=0..127)
    struct N { double t; int midi, vel; bool on; int ch = 0; int kind = 0; };
    std::vector<N> evs;
    std::ifstream in(csvPath);
    if (!in) { std::fprintf(stderr, "cannot open %s\n", csvPath.c_str()); return 2; }
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        double t = 0, d = 0; int m = 0, v = 0, c = 0;
        if (line[0] == 'P' && std::sscanf(line.c_str() + 1, ",%lf,%d,%d", &t, &c, &m) == 3) {
            evs.push_back({t, m, 0, false, c, 2});
        } else if (line[0] == 'V' && std::sscanf(line.c_str() + 1, ",%lf,%d,%d", &t, &c, &v) == 3) {
            evs.push_back({t, 0, v, false, c, 3});
        } else {
            const int got = std::sscanf(line.c_str(), "%lf,%d,%d,%lf,%d", &t, &m, &v, &d, &c);
            if (got >= 4) {
                if (got < 5) c = 0;
                evs.push_back({t, m, v, true, c, 0});
                evs.push_back({t + d, m, 0, false, c, 1});
            }
        }
    }
    std::stable_sort(evs.begin(), evs.end(), [](const N& a, const N& b) { return a.t < b.t; });

    lepp::Runtime rt;
    if (!rt.setAudioAPI("Offline").empty() || !rt.setMusicEngine(engine).empty() ||
        !rt.setLayer("Keyboard/MIDI \xE2\x86\x92 SoundFont").empty()) {
        std::fprintf(stderr, "could not set up '%s'\n", engine.c_str());
        return 2;
    }
    rt.flushPendingDestroy();
    auto* api = static_cast<OfflineAudioAPI*>(rt.api());
    const int sr = api->getSampleRate();
    const int block = 64;
    const size_t blocks = (size_t)(seconds * sr / block) + 1;
    std::vector<float> out(blocks * block * 2, 0.0f);
    size_t e = 0;
    for (size_t b = 0; b < blocks; ++b) {
        const double tEnd = (double)(b + 1) * block / sr;
        while (e < evs.size() && evs[e].t < tEnd) {
            const N& x = evs[e++];
            if (x.kind >= 2) {   // channel setup goes to the engine's IChannel side
                if (IMusicEngine* chn = rt.engine()) {
                    if (x.kind == 2) chn->setChannelPreset(x.ch, x.midi);
                    else             chn->setChannelVolume(x.ch, x.vel / 127.0f);
                }
                continue;
            }
            InputEvent ev;
            ev.kind = InputEvent::Kind::MidiNote;
            ev.midiNote = x.midi;
            ev.velocity127 = x.on ? x.vel : 0;
            ev.isDown = x.on;
            ev.channel = x.ch;
            rt.dispatchToEngine(ev);
        }
        api->renderBlock(out.data() + b * block * 2, block);
    }
    FILE* f = nullptr;
    if (fopen_s(&f, wavPath.c_str(), "wb") != 0 || !f) return 2;
    const uint32_t dataBytes = (uint32_t)(out.size() * 4), fmtSize = 16, riffSize = 36 + dataBytes;
    const uint16_t fmtTag = 3, ch = 2, bits = 32, align = 8;
    const uint32_t rate = (uint32_t)sr, byteRate = rate * align;
    std::fwrite("RIFF", 1, 4, f); std::fwrite(&riffSize, 4, 1, f); std::fwrite("WAVEfmt ", 1, 8, f);
    std::fwrite(&fmtSize, 4, 1, f); std::fwrite(&fmtTag, 2, 1, f); std::fwrite(&ch, 2, 1, f);
    std::fwrite(&rate, 4, 1, f); std::fwrite(&byteRate, 4, 1, f); std::fwrite(&align, 2, 1, f);
    std::fwrite(&bits, 2, 1, f); std::fwrite("data", 1, 4, f); std::fwrite(&dataBytes, 4, 1, f);
    std::fwrite(out.data(), 4, out.size(), f);
    std::fclose(f);
    float peak = 0; for (float s : out) peak = std::max(peak, std::fabs(s));
    std::printf("score: %zu events, %.2fs at %d Hz, peak %.3f -> %s\n", evs.size(), seconds, sr, peak, wavPath.c_str());
    return 0;
}

int main(int argc, char** argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: ab_render <outdir> [repeats] | --stress | --score notes.csv out.wav [engine] [seconds]\n"); return 2; }
    std::filesystem::path outDir = argv[1];
    int repeats = argc > 2 ? std::atoi(argv[2]) : 7;
    if (outDir != "--stress" && outDir != "--score") std::filesystem::create_directories(outDir);

    char exe[MAX_PATH]; GetModuleFileNameA(nullptr, exe, MAX_PATH);
    std::filesystem::path root = std::filesystem::path(exe).parent_path();
    for (int i = 0; i < 6 && !std::filesystem::exists(root / "config.json"); ++i) root = root.parent_path();
    LoadConfiguration((root / "config.json").string());
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);

    ComponentRegistry::registerAudioAPI("Offline", [] { return std::make_unique<OfflineAudioAPI>(); });

    const std::string toLeppew = "Keyboard/MIDI \xE2\x86\x92 LEPPEW";
    const std::string toSf     = "Keyboard/MIDI \xE2\x86\x92 SoundFont";
    if (argc > 1 && std::string(argv[1]) == "--stress") return stressTest();
    if (argc > 3 && std::string(argv[1]) == "--score")
        return renderScore(argv[2], argv[3], argc > 4 ? argv[4] : "SoundFontEngine", argc > 5 ? std::atof(argv[5]) : 23.0);
    std::vector<Case> cases = {
        {"LEPPEW",             "LEPPEW",             toLeppew, ""},
        {"Maximilian",         "Maximilian",         toLeppew, ""},
        {"SoundFontEngine",    "SoundFontEngine",    toSf,     ""},
        {"DrumEngine",         "DrumEngine",         toLeppew, ""},
        {"GuitarStringEngine", "GuitarStringEngine", "None",   "", true},
    };
    for (const auto& fx : ComponentRegistry::soundEffectNames())
        cases.push_back({"SoundFontEngine+" + fx, "SoundFontEngine", toSf, fx});

    std::printf("case,hash,peak,best_ms,median_ms\n");
    for (const auto& c : cases) {
        std::vector<float> out, first;
        std::vector<double> times;
        bool ok = true, deterministic = true;
        for (int r = 0; r < repeats && ok; ++r) {
            double ms = 0;
            ok = renderCase(c, out, ms);
            if (!ok) break;
            times.push_back(ms);
            if (r == 0) first = out; else if (out != first) deterministic = false;
        }
        if (!ok) { std::printf("%s,FAILED,0,0,0\n", c.id.c_str()); std::fflush(stdout); continue; }
        std::sort(times.begin(), times.end());
        float peak = 0; for (float s : first) peak = std::max(peak, std::fabs(s));
        std::printf("%s,%016llx%s,%.6f,%.3f,%.3f\n", c.id.c_str(), (unsigned long long)fnv(first),
                    deterministic ? "" : "(nondet)", peak, times.front(), times[times.size() / 2]);
        std::fflush(stdout);
        FILE* f = nullptr;
        if (fopen_s(&f, (outDir / (c.id + ".f32")).string().c_str(), "wb") == 0 && f) {
            std::fwrite(first.data(), sizeof(float), first.size(), f);
            std::fclose(f);
        }
    }
    return 0;
}
