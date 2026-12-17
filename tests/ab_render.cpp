#include "../LEPPDLL/src/SoundEffects/GuitarAmp/AmpEffect.h"
#include "../LEPPDLL/src/SoundEffects/Eq/EqEffect.h"
#include "../LEPPDLL/src/Engines/Identity/IdentityForwardEngine.h"
#include "../LEPPDLL/src/sdk/lepp_sdk.h"
#include "../LEPPDLL/src/AudioApiSettingsStore.h"
#include "dr_wav.h"
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#include "../LEPPDLL/src/Recording/Studio.h"
#include "../LEPPDLL/src/Recording/CardJitter.h"
#include "../LEPPDLL/src/Recording/LookaheadLimiter.h"
#include "../LEPPDLL/src/Recording/AudioFile.h"
#include "../LEPPDLL/src/Recording/RateIsland.h"
#include "../LEPPDLL/src/LiveAudioBus.h"
#include <limits>
#include <array>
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
#include "VST3EffectAdapter.h"
#include "PluginLoader.h"
#include "ISoundEffect.h"
#include "dr_wav.h"
#include <memory>
#include <map>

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
    size_t stageCount() const { return synth.effectStageCount(); }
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

struct Case { std::string id, engine, layer, effect; bool guitar = false; std::string failingSwap; };   // failingSwap: an engine tried after `engine` that must fail and leave `engine` playing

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

#include "../LEPPDLL/src/sdk/MidiFileReader.h"
using lepp::midi::MidiNoteEvent; using lepp::midi::readMidiFile;

// --midivst3 <plugin.vst3> <class name> <file.mid> <out.wav> [seconds max] [rate]
// Plays a MIDI file through ANY VST3 instrument as a LEPP music engine, offline,
// through the real path (Runtime -> VST3 Note Router -> the plugin), and writes a
// 32-bit float stereo WAV. A generic way to give a VST3 engine a MIDI file.
static int renderMidiVst3(const std::string& vst3, const std::string& cls, const std::string& mid, const std::string& wavPath, double maxSec, int rate) {
    std::string err; auto evs = readMidiFile(mid, true, err);
    if (!err.empty() || evs.empty()) { std::fprintf(stderr, "%s\n", err.empty() ? "no notes" : err.c_str()); return 2; }
    lepp::Runtime rt;
    if (auto e = rt.setAudioAPI("Offline"); !e.empty()) { std::fprintf(stderr, "%s\n", e.c_str()); return 2; }
    if (rate > 0) rt.setAudioAPISampleRate(rate);
    std::string useCls = cls;
    {   // "*" or an unknown name: list the plugin's classes, take its first instrument
        auto scan = LEPP_VST3::scanAndClassify(vst3); bool found = false; std::string first;
        for (const auto& c : scan.classes) { std::printf("class '%s' %s\n", c.name.c_str(), c.kind == LEPP_VST3::PluginKind::Instrument ? "(instrument)" : ""); if (c.kind == LEPP_VST3::PluginKind::Instrument) { if (first.empty()) first = c.name; if (c.name == cls) found = true; } }
        if (!found) useCls = first;
    }
    if (auto e = rt.setMusicEngineVst3ByName(vst3, useCls); !e.empty()) { std::fprintf(stderr, "%s\n", e.c_str()); return 2; }
    if (auto e = rt.setLayer("VST3 Note Router"); !e.empty()) std::fprintf(stderr, "layer: %s\n", e.c_str());
    rt.flushPendingDestroy();
    auto* api = static_cast<OfflineAudioAPI*>(rt.api());
    const int sr = api->getSampleRate(), block = 64;
    double endT = evs.back().t + 2.0; if (maxSec > 0) endT = std::min(endT, maxSec + 1.5);
    const size_t blocks = (size_t)(endT * sr / block); std::vector<float> out(blocks * block * 2, 0.f); size_t e = 0;
    for (size_t bl = 0; bl < blocks; ++bl) {
        const double tEnd = (double)(bl + 1) * block / sr;
        while (e < evs.size() && evs[e].t < tEnd) {
            const MidiNoteEvent& m = evs[e++];
            if (maxSec > 0 && m.t > maxSec && m.on) continue;
            InputEvent ev; ev.kind = InputEvent::Kind::MidiNote; ev.midiNote = m.note; ev.isDown = m.on; ev.velocity127 = m.on ? m.velocity : 0; ev.channel = m.channel;
            rt.dispatchToEngine(ev);
        }
        api->renderBlock(out.data() + bl * block * 2, block);
    }
    FILE* f = nullptr;
    if (fopen_s(&f, wavPath.c_str(), "wb") != 0 || !f) return 2;
    const uint32_t dataBytes = (uint32_t)(out.size() * 4), fmtSize = 16, riffSize = 36 + dataBytes, r = (uint32_t)sr, byteRate = r * 8;
    const uint16_t fmtTag = 3, ch = 2, bits = 32, align = 8;
    std::fwrite("RIFF", 1, 4, f); std::fwrite(&riffSize, 4, 1, f); std::fwrite("WAVEfmt ", 1, 8, f);
    std::fwrite(&fmtSize, 4, 1, f); std::fwrite(&fmtTag, 2, 1, f); std::fwrite(&ch, 2, 1, f);
    std::fwrite(&r, 4, 1, f); std::fwrite(&byteRate, 4, 1, f); std::fwrite(&align, 2, 1, f);
    std::fwrite(&bits, 2, 1, f); std::fwrite("data", 1, 4, f); std::fwrite(&dataBytes, 4, 1, f);
    std::fwrite(out.data(), 4, out.size(), f); std::fclose(f);
    float pk = 0; for (float v : out) pk = std::max(pk, std::fabs(v));
    std::printf("%zu notes, %.1f s at %d Hz, peak %.3f -> %s\n", evs.size(), out.size() / 2.0 / sr, sr, pk, wavPath.c_str());
    return 0;
}

// --guitar <wav>: a lead line and chords from GuitarStringEngine, for testing effects on real notes.
static int renderGuitarLine(const std::string& wavPath) {
    lepp::Runtime rt;
    if (!rt.setAudioAPI("Offline").empty() || !rt.setMusicEngine("GuitarStringEngine").empty() || !rt.setLayer("None").empty()) return 2;
    rt.flushPendingDestroy();
    auto* api = static_cast<OfflineAudioAPI*>(rt.api());
    const int sr = api->getSampleRate(), block = 64;
    struct G { double t; int midi; bool on; int string; };
    std::vector<G> evs;
    double t = 0.0;
    const auto note = [&](int m, double len, int st) { evs.push_back({t, m, true, st}); evs.push_back({t + len * 0.95, m, false, st}); t += len; };
    for (int m : {52, 55, 57, 59, 62, 64, 67, 69}) note(m, 0.45, 0);     // fast run up (E minor pentatonic)
    note(76, 2.0, 1); note(74, 1.0, 1); note(72, 1.0, 1); note(69, 2.0, 1);  // held lead notes
    if (std::getenv("AB_GUITAR_MELODY")) { evs.clear(); t = 0.0; for (int m : {57, 60, 62, 64, 62, 60, 57, 55, 57, 60, 64, 62, 60, 57, 57, 55}) note(m, 0.8, 1); }
    if (const char* list = std::getenv("AB_GUITAR_NOTES")) {                 // "40,43,45@0.5": midi notes, then seconds each
        evs.clear(); t = 0.0; std::string l = list; double len = 0.8; const size_t at = l.find('@');
        if (at != std::string::npos) { len = std::atof(l.c_str() + at + 1); l = l.substr(0, at); }
        size_t from = 0;
        while (from < l.size()) { size_t to = l.find(',', from); if (to == std::string::npos) to = l.size(); const int m = std::atoi(l.substr(from, to - from).c_str()); note(m, len, m < 45 ? 0 : m < 52 ? 1 : m < 59 ? 2 : 3); from = to + 1; }
    }
    for (int k = 0; k < 2 && !std::getenv("AB_GUITAR_MELODY") && !std::getenv("AB_GUITAR_NOTES"); ++k) {        // power chords
        for (int st = 0; st < 3; ++st) { const int m = (k ? 45 : 40) + std::array<int, 3>{0, 7, 12}[st]; evs.push_back({t, m, true, st}); evs.push_back({t + 1.9, m, false, st}); }
        t += 2.0;
    }
    std::stable_sort(evs.begin(), evs.end(), [](const G& a, const G& b) { return a.t < b.t; });
    const size_t blocks = (size_t)((t + 1.0) * sr / block);
    std::vector<float> out(blocks * block * 2, 0.f);
    size_t e = 0;
    for (size_t b = 0; b < blocks; ++b) {
        const double tEnd = (double)(b + 1) * block / sr;
        while (e < evs.size() && evs[e].t < tEnd) {
            const G& g = evs[e++];
            guitar::PlayEvent p; p.kind = guitar::PlayEvent::Kind::Pluck; p.string = g.string;
            p.value = 440.0f * std::pow(2.0f, (g.midi - 69) / 12.0f); p.isDown = g.on;
            InputEvent ev; ev.isDown = g.on; ev.velocity127 = 108; ev.kind = InputEvent::Kind::NamedNote; ev.name = "string_" + std::to_string(g.string); ev.extra = p;
            rt.dispatchToEngine(ev);
        }
        api->renderBlock(out.data() + b * block * 2, block);
    }
    FILE* f = nullptr;
    if (fopen_s(&f, wavPath.c_str(), "wb") != 0 || !f) return 2;
    const uint32_t dataBytes = (uint32_t)(out.size() * 4), fmtSize = 16, riffSize = 36 + dataBytes, rate = (uint32_t)sr, byteRate = rate * 8;
    const uint16_t fmtTag = 3, ch = 2, bits = 32, align = 8;
    std::fwrite("RIFF", 1, 4, f); std::fwrite(&riffSize, 4, 1, f); std::fwrite("WAVEfmt ", 1, 8, f);
    std::fwrite(&fmtSize, 4, 1, f); std::fwrite(&fmtTag, 2, 1, f); std::fwrite(&ch, 2, 1, f);
    std::fwrite(&rate, 4, 1, f); std::fwrite(&byteRate, 4, 1, f); std::fwrite(&align, 2, 1, f);
    std::fwrite(&bits, 2, 1, f); std::fwrite("data", 1, 4, f); std::fwrite(&dataBytes, 4, 1, f);
    std::fwrite(out.data(), 4, out.size(), f); std::fclose(f);
    return 0;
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
    if (!c.failingSwap.empty()) {
        const std::string err = rt.setMusicEngine(c.failingSwap);
        if (err.empty()) { std::fprintf(stderr, "%s: swap to %s unexpectedly succeeded\n", c.id.c_str(), c.failingSwap.c_str()); return false; }
        if (rt.musicEngineName() != c.engine) { std::fprintf(stderr, "%s: current engine is '%s' after a failed swap\n", c.id.c_str(), rt.musicEngineName().c_str()); return false; }
    }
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


// --shadowfx: the effect stages that REALLY run must be exactly the ones LEPP's
// effect list (the Rack) knows -- also after the output is rebuilt (device
// change, rate change) and in a new group. Here the list is empty: 0 everywhere.
static int shadowFx() {
    lepp::Runtime rt;
    if (!rt.setAudioAPI("Offline").empty() || !rt.setMusicEngine("IdentityForwardEngine").empty()) { std::printf("shadowfx: setup failed\n"); return 2; }
    rt.flushPendingDestroy();
    int fails = 0;
    auto check = [&](const char* when) {
        const size_t n = rt.api() ? rt.api()->bridge().effectStageCount() : 999;
        std::printf("%-5s main mixer %-42s: %zu effect stage(s) running (the Rack knows 0)\n", n == 0 ? "PASS" : "FAIL", when, n);
        fails += n != 0; };
    check("at start");
    rt.setAudioAPI("Offline"); rt.flushPendingDestroy(); check("after an output rebuild (device change)");
    rt.setAudioAPISampleRate(96000); rt.flushPendingDestroy(); check("after a rate change to 96 kHz");
    std::string gerr;
    const int g = rt.addGroup("IdentityForwardEngine", "None", gerr);
    if (g > 0) {
        const size_t n = rt.groupEffectStageCount(g);
        std::printf("%-5s new Identity group: %zu effect stage(s) running (the Rack knows 0)\n", n == 0 ? "PASS" : "FAIL", n);
        fails += n != 0;
    }
    std::printf("shadowfx: %d failed\n", fails);
    return fails;
}

// --devfollow: the real WASAPI output, then the same signal Windows sends when
// its default device changes (or the device is lost): LEPP must reopen the
// output by itself on the host thread, on the default device, and keep playing.
static int devFollow() {
    lepp::Runtime rt;
    const std::string e1 = rt.setAudioAPI("WASAPI_Exclusive");
    if (!e1.empty()) { std::printf("devfollow: SKIPPED (no WASAPI output: %s)\n", e1.c_str()); return 0; }
    rt.flushPendingDestroy();
    const void* before = rt.api(); const int r0 = rt.api() ? rt.api()->getSampleRate() : 0;
    std::printf("output open: %d Hz. Simulating 'default device changed' ...\n", r0);
    AudioApiSettings::requestReapply();          // what DefaultDeviceWatcher / a lost device does
    Sleep(50);
    rt.flushPendingDestroy();                    // what LEPP Studio does every frame
    const void* after = rt.api(); const int r1 = rt.api() ? rt.api()->getSampleRate() : 0;
    std::string status; { std::lock_guard<std::mutex> lk(AudioApiSettings::detail::statusMtx()); status = AudioApiSettings::detail::status(); }
    const bool ok = after && after != before && r1 > 0;
    std::printf("%-5s reopened: new output object %s, %d Hz, status '%s'\n", ok ? "PASS" : "FAIL", after != before ? "yes" : "NO", r1, status.c_str());
    // twice more: a burst of notifications (Windows sends several) must not break it
    for (int i = 0; i < 2; ++i) { AudioApiSettings::requestReapply(); rt.flushPendingDestroy(); }
    const bool ok2 = rt.api() && rt.api()->getSampleRate() > 0;
    std::printf("%-5s after a burst of changes: output %s\n", ok2 ? "PASS" : "FAIL", ok2 ? "running" : "GONE");
    std::printf("devfollow: %d failed (the Windows notification itself needs the real plug/unplug)\n", (!ok) + (!ok2));
    return (!ok) + (!ok2);
}

// --guitarhd <folder> [rate]: the guitar input at a high rate through LEPP's real
// path -- packets into the guitar bus (as GuitarInputCapture does), Identity
// engine, an in-RAM take -- then STORE as 32- and 64-bit float, read back.
// The take must hold exactly the samples that were "captured" (bit-identical),
// at the input's rate, with the ultrasonic test tone intact.
static int guitarHd(const std::string& dir, int rate) {
    std::filesystem::create_directories(dir);
    lepp::Runtime rt;
    if (!rt.setAudioAPI("Offline").empty()) return 2;
    if (!rt.setAudioAPISampleRate(rate).empty() || !rt.setMusicEngine("IdentityForwardEngine").empty()) { std::printf("guitarhd: could not set %d Hz / Identity\n", rate); return 2; }
    rt.flushPendingDestroy();
    auto* api = static_cast<OfflineAudioAPI*>(rt.api());
    const int sr = api->getSampleRate();
    auto& bus = LiveAudioBus::instance(); bus.configure(); bus.resetStats(); bus.setDirectProducer(false);
    bus.setInputRate(rate); bus.setOutputRate(sr); bus.setMarginMs(2.0); bus.setActive(true);
    const size_t pkt = (size_t)rate * 3 / 1000, N = (size_t)rate * 4;   // 3 ms packets, 4 s
    std::vector<float> in(N);
    const double fHi = std::min(50000.0, rate * 0.26);
    for (size_t i = 0; i < N; ++i) { const double t = (double)i / rate; double v = 0;
        for (double f : { 82.41, 110.0, 146.83 }) for (int h = 1; h <= 8; ++h) v += 0.07 / h * std::sin(2 * 3.14159265358979 * f * h * t);
        v += 0.05 * std::sin(2 * 3.14159265358979 * fHi * t);   // only a high rate can hold this
        in[i] = (float)v; }
    if (!rt.startTake(lepp_rec::SampleFormat::Float32, 0, false, 0)) { std::printf("guitarhd: take did not start\n"); return 2; }
    std::vector<float> out(pkt * 2);
    for (size_t at = 0; at + pkt <= N; at += pkt) { bus.push(in.data() + at, pkt); api->renderBlock(out.data(), (unsigned long)pkt); }
    std::printf("  (bus path at the end: converter mode %d [0 copy, 1 drift filter, 2 rate], clock owner %d [0 output, 1 card, 2 bus], underruns %llu)\n", bus.converterMode(), lepp_rec::inputClock().owner.load(), (unsigned long long)bus.underrunEvents());
    rt.stopTake(); rt.flushPendingDestroy(); bus.setActive(false);
    const auto& tk = rt.takes();
    if (tk.empty() || tk.front()->tracks.empty()) { std::printf("guitarhd: no take\n"); return 2; }
    const auto& tr = *tk.front()->tracks[0];
    std::vector<float> rec(tr.frames); for (size_t i = 0; i < tr.frames; ++i) rec[i] = tr.sample(i, 0);
    // where the input starts in the take (the bus keeps a few packets in hand)
    size_t off = 0; bool found = false;
    const size_t a0 = 4096;   // past the bus's 64-sample fade-in at the very start
    for (; off + 3 < rec.size() && off < (size_t)rate + a0; ++off) if (rec[off] == in[a0] && rec[off + 1] == in[a0 + 1] && rec[off + 2] == in[a0 + 2]) { found = true; break; }
    if (found) off -= a0;   // where input sample 0 sits in the take
    size_t same = 0, cmp = 0;
    if (found) for (size_t i = a0; off + i < rec.size() && i < N; ++i, ++cmp) same += rec[off + i] == in[i];
    // the ultrasonic tone in the take
    auto toneDb = [&](const std::vector<float>& v, size_t from, size_t n, int fs, double f) { double c = 0, s = 0, e = 0;
        for (size_t i = from; i < from + n && i < v.size(); ++i) { const double w = 2 * 3.14159265358979 * f * (double)i / fs; c += v[i] * std::cos(w); s += v[i] * std::sin(w); e += (double)v[i] * v[i]; }
        return 10 * std::log10((c * c + s * s) * 2 / (double)n / (0.05 * 0.05 / 2 * n) + 1e-30); };
    std::printf("guitarhd %d Hz: engine/take at %d Hz, track rate %d Hz | recording = input, bit-identical: %zu of %zu samples | %.0f Hz tone in the take: %+.2f dB of its level\n",
                rate, sr, tr.sampleRate, same, cmp, fHi, found ? toneDb(rec, off + (size_t)rate, (size_t)rate, tr.sampleRate, fHi) : -999.0);
    int fails = (found && same == cmp && cmp + a0 >= N - pkt * 4 && tr.sampleRate == rate) ? 0 : 1;
    for (auto fmt : { lepp_rec::SampleFormat::Float32, lepp_rec::SampleFormat::Float64 }) {
        const std::string path = dir + "\\guitarhd_" + std::to_string(rate) + (fmt == lepp_rec::SampleFormat::Float32 ? "_f32.wav" : "_f64.wav");
        std::string err;
        if (!rt.saveTrack(tk.front()->id, 0, path, fmt, err)) { std::printf("  store %s FAILED: %s\n", path.c_str(), err.c_str()); ++fails; continue; }
        drwav w; if (!drwav_init_file(&w, path.c_str(), nullptr)) { std::printf("  cannot read back %s\n", path.c_str()); ++fails; continue; }
        std::vector<double> y((size_t)w.totalPCMFrameCount * w.channels);
        size_t got = 0;
        if (w.bitsPerSample == 64) { got = (size_t)drwav_read_pcm_frames(&w, w.totalPCMFrameCount, y.data()); }   // raw doubles
        else { std::vector<float> f(y.size()); got = (size_t)drwav_read_pcm_frames_f32(&w, w.totalPCMFrameCount, f.data()); for (size_t i = 0; i < f.size(); ++i) y[i] = f[i]; }
        const unsigned hdr = w.sampleRate, bits = w.bitsPerSample; drwav_uninit(&w);
        size_t eq = 0; for (size_t i = 0; i < tr.frames && i < got; ++i) eq += (float)y[2 * i] == rec[i];
        const bool ok = hdr == (unsigned)rate && eq == tr.frames;
        fails += !ok;
        std::printf("  %-5s stored %-26s header %u Hz, %u-bit float, %zu of %zu samples identical to the take\n", ok ? "PASS" : "FAIL",
                    std::filesystem::path(path).filename().string().c_str(), hdr, bits, eq, (size_t)tr.frames);
    }
    std::printf("guitarhd %d: %d failed\n", rate, fails);
    return fails;
}

// --vst3rate: the installed VST3 amp at every chain rate, natively and forced to
// run at 48 kHz inside the chain (RateIsland). Output must be finite, audible,
// gap-free, and the forced-48k version must sound like the native-48k one
// (same level, same tone balance).
static int vst3RateTest() {
    const char* path = "C:/Program Files/Common Files/VST3/Audified/GK Amplification 3 LE.vst3";
    auto scan = LEPP_VST3::scanAndClassify(path);
    const LEPP_VST3::PluginClassInfo* cls = nullptr;
    for (auto& c : scan.classes) if (c.kind == LEPP_VST3::PluginKind::Effect) { cls = &c; break; }
    if (!scan.loaded || !cls) { std::printf("vst3rate: SKIPPED (plugin not found)\n"); return 0; }
    struct R { double rms, hiShare; long gaps; bool finite; int plugin; };
    auto run = [&](int rate, const char* force) {
        VST3EffectAdapter fx; std::map<std::string, std::string> p = { {"vst3_path", path}, {"vst3_class_uid", cls->uid.toString()} };
        if (force) p["plugin_rate"] = force;
        R r{ 0, 0, 0, true, 0 };
        if (!fx.init(p, rate)) { r.plugin = -1; return r; }
        r.plugin = fx.pluginRate();
        const size_t N = (size_t)rate * 3, blk = 256; std::vector<float> x(2 * N);
        for (size_t i = 0; i < N; ++i) { const double t = (double)i / rate; double v = 0;
            for (double f : { 82.41, 110.0, 146.83 }) for (int h = 1; h <= 6; ++h) v += 0.08 / h * std::sin(2 * 3.14159265358979 * f * h * t);
            x[2 * i] = x[2 * i + 1] = (float)(v * std::exp(-0.6 * std::fmod(t, 1.5))); }
        for (size_t at = 0; at < N; at += blk) fx.process(x.data() + 2 * at, std::min(blk, N - at));
        double e = 0, hi = 0; int run0 = 0; const size_t from = (size_t)rate;
        for (size_t i = from; i < N; ++i) { const double v = x[2 * i]; r.finite = r.finite && std::isfinite(v); e += v * v;
            if (i > from) { const double d = v - x[2 * i - 2]; hi += d * d; }
            run0 = v == 0.0 ? run0 + 1 : 0; if (run0 == 32) ++r.gaps; }
        r.rms = 10 * std::log10(e / (N - from) + 1e-30); r.hiShare = 10 * std::log10(hi / (e + 1e-30) + 1e-30) + 20 * std::log10((double)rate / 48000.0);
        return r; };
    int fails = 0;
    const R ref = run(48000, nullptr);
    std::printf("reference: chain 48000 Hz, plugin %d Hz: level %.1f dB\n", ref.plugin, ref.rms);
    for (int rate : { 44100, 48000, 88200, 96000, 176400, 192000 }) {
        for (const char* force : { (const char*)nullptr, "48000" }) {
            const R r = run(rate, force);
            const bool ok = r.plugin > 0 && r.finite && r.gaps == 0 && r.rms > -60 && (!force || std::fabs(r.rms - ref.rms) < 1.5);
            fails += !ok;
            std::printf("%-5s chain %6d Hz, %-15s -> plugin runs at %6d Hz%s | level %6.1f dB | gaps %ld | finite %s\n", ok ? "PASS" : "FAIL", rate,
                        force ? "forced to 48000" : "native first", r.plugin, r.plugin != rate && r.plugin > 0 ? " (converted)" : "", r.rms, r.gaps, r.finite ? "yes" : "NO");
        }
    }
    std::printf("vst3rate: %d failed (forced-48k level must match the native-48k reference within 1.5 dB)\n", fails);
    return fails;
}

// --safety: the guitar bus in Safe / Fast / Extreme, with WASAPI-exclusive-sized
// packets (3 ms) arriving late by up to `late` ms, clocks 100 ppm apart, 60 s.
// Prints the sound kept in hand (the delay this mode adds) and the gaps.
static int safetyTest() {
    const int rate = 48000; const size_t pkt = 144, pull = 64;   // 3 ms packets, 1.3 ms output blocks
    std::printf("%-12s %-16s %10s %8s\n", "in hand", "packets late by", "delay", "gaps/60s");
    for (double ahead : { 2.0, 1.75, 1.5, 1.25, 1.0 }) for (double lateMs : { 0.0, 0.5, 1.5, 3.0 }) {
        auto& bus = LiveAudioBus::instance(); bus.configure(); bus.resetStats(); bus.setDirectProducer(false);
        bus.setInputRate(rate); bus.setOutputRate(rate); bus.setPacketsAhead(ahead); bus.setMarginMs(2.0); bus.setQuality(12); bus.setActive(true);
        uint32_t st = 5; auto rnd = [&] { st = st * 1664525u + 1013904223u; return (double)(st >> 8) / 16777216.0; };
        std::vector<float> pk(pkt), out(pull); double ph = 0, nominal = pkt * (1 - 100e-6), next = nominal; double depthSum = 0; long depthN = 0;
        for (long long t = 0; t < (long long)rate * 60; t += pull) {
            const double now = (double)(t + pull);
            while (next <= now) { for (size_t i = 0; i < pkt; ++i) { pk[i] = 0.5f * (float)std::sin(ph); ph += 2 * 3.14159265358979 * 440.0 / rate; }
                bus.push(pk.data(), pkt); nominal += pkt * (1 - 100e-6); next = std::max(next, nominal + lateMs * 1e-3 * rate * rnd()); }
            bus.pull(out.data(), pull);
            if (t > rate * 5) { depthSum += (double)bus.depth(); ++depthN; }
        }
        char lt[32]; snprintf(lt, sizeof lt, "0-%.1f ms", lateMs); char ah[32]; snprintf(ah, sizeof ah, "%.2f pkts%s", ahead, ahead == 2.0 ? " SAFE" : "");
        std::printf("%-12s %-16s %7.2f ms %8llu\n", ah, lt, depthSum / std::max(1L, depthN) * 1000.0 / rate, (unsigned long long)bus.underrunEvents());
        bus.setActive(false); bus.setPacketsAhead(2.0);
    }
    return 0;
}

// --latencies: the delay each converter adds, at each quality.
static int converterLatencies() {
    std::printf("%-26s %8s %8s %8s\n", "converter (48 kHz)", "q6 ms", "q12 ms", "q24 ms");
    auto row = [](const char* what, int a, int b) {
        double ms[3]; int i = 0;
        for (int q : { 6, 12, 24 }) { LiveClockBridge br; br.configure(a, b, q, 2048, false); ms[i++] = br.latencyMs(); }
        std::printf("%-26s %8.3f %8.3f %8.3f\n", what, ms[0], ms[1], ms[2]); };
    row("same rate (drift only)", 48000, 48000);
    row("192k -> 48k", 192000, 48000);
    row("48k -> 192k", 48000, 192000);
    row("44.1k -> 48k", 44100, 48000);
    lepp_rec::RateIsland isl; isl.init(192000, 48000, 256);
    std::printf("rate island 192k <-> 48k (q12 both ways + cushion): %.3f ms\n", isl.latencyFrames() * 1000.0 / 192000);
    return 0;
}

// --island: RateIsland (an effect run at its own rate inside the chain) with a
// do-nothing inner effect: out must equal in, delayed by a constant, no gaps,
// for every rate pair and block size. Prints noise+distortion vs. the delayed input.
static int islandTest() {
    const int rates[] = { 44100, 48000, 88200, 96000, 192000 };
    const int blocks[] = { 32, 64, 100, 512, 2048 };
    int fails = 0; double worst = -999; uint64_t starvedAll = 0;
    for (int outer : rates) for (int inner : rates) {
        if (outer == inner) continue;
        for (int blk : blocks) {
            lepp_rec::RateIsland isl; isl.init(outer, inner, (size_t)blk);
            const size_t N = (size_t)outer * 3; std::vector<float> x(2 * N), y(2 * N);
            const double f1 = 997.0, f2 = std::min(outer, inner) * 0.3;
            for (size_t i = 0; i < N; ++i) { const double t = (double)i / outer; const float v = (float)(0.5 * std::sin(2 * 3.14159265358979 * f1 * t) + 0.2 * std::sin(2 * 3.14159265358979 * f2 * t)); x[2*i] = v; x[2*i+1] = v; }
            y = x;
            for (size_t at = 0; at < N; at += (size_t)blk) isl.process(y.data() + 2 * at, std::min<size_t>((size_t)blk, N - at), [](float*, size_t) {});
            // the delay: fractional in general -> compare against the ideal tones at t - d (d from latencyFrames, refined by a small search)
            double best = 1e30, bestD = 0; const double d0 = isl.latencyFrames();
            for (double d = d0 - 24; d <= d0 + 24; d += 0.05) {
                double e = 0; for (size_t i = (size_t)outer; i < (size_t)outer + 4000; ++i) { const double t = ((double)i - d) / outer; const double ref = 0.5 * std::sin(2 * 3.14159265358979 * f1 * t) + 0.2 * std::sin(2 * 3.14159265358979 * f2 * t); e += (y[2*i] - ref) * (y[2*i] - ref); }
                if (e < best) { best = e; bestD = d; } }
            for (double step : { 0.005, 0.0005 }) {   // refine: the delay is a fraction of a sample
                const double c = bestD;
                for (double d = c - 20 * step; d <= c + 20 * step; d += step) {
                    double e2 = 0; for (size_t i = (size_t)outer; i < (size_t)outer + 4000; ++i) { const double t = ((double)i - d) / outer; const double ref = 0.5 * std::sin(2 * 3.14159265358979 * f1 * t) + 0.2 * std::sin(2 * 3.14159265358979 * f2 * t); e2 += (y[2*i] - ref) * (y[2*i] - ref); }
                    if (e2 < best) { best = e2; bestD = d; } } }
            double e = 0, s2 = 0;
            for (size_t i = (size_t)outer; i < N - 200; ++i) { const double t = ((double)i - bestD) / outer; const double ref = 0.5 * std::sin(2 * 3.14159265358979 * f1 * t) + 0.2 * std::sin(2 * 3.14159265358979 * f2 * t); e += (y[2*i] - ref) * (y[2*i] - ref); s2 += ref * ref; }
            const double nd = 10 * std::log10(std::max(e, 1e-30) / s2);
            worst = std::max(worst, nd); starvedAll += isl.starved();
            const bool ok = nd < -70 && isl.starved() == 0;   // worst measured -74.8 dB (13 kHz through two conversions): inaudible
            if (!ok) { ++fails; std::printf("FAIL %6d -> %6d block %4d: %.1f dB, starved %llu, delay %.2f\n", outer, inner, blk, nd, (unsigned long long)isl.starved(), bestD); }
        }
    }
    std::printf("island: %d failed; worst noise+distortion %.1f dB (vs the input, delayed); gaps %llu\n", fails, worst, (unsigned long long)starvedAll);
    return fails;
}

// --filesrc: the whole-file converter used when storing/exporting at another
// rate. A 1 kHz + 7 kHz tone at every guitar rate -> every other rate; compared
// with the ideal tones at the new rate at the SAME instants (so timing errors
// count too). Prints noise+distortion in dB and the speed.
static int fileSrc() {
    const int rates[] = { 44100, 48000, 88200, 96000, 176400, 192000 };
    int fails = 0; double worst = -999, slow = 0;
    for (int from : rates) for (int to : rates) {
        if (from == to) continue;
        const double secs = 10.0; const size_t N = (size_t)(from * secs);
        std::vector<float> x(2 * N);
        auto sig = [](double t) { return 0.5 * std::sin(2 * 3.14159265358979 * 1000 * t) + 0.25 * std::sin(2 * 3.14159265358979 * 7000 * t); };
        for (size_t i = 0; i < N; ++i) { const float v = (float)sig((double)i / from); x[2 * i] = v; x[2 * i + 1] = v; }
        const auto t0 = std::chrono::steady_clock::now();
        const auto y = lepp_rec::resampleStereo(x, from, to);
        const double dt = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        slow = std::max(slow, dt / secs * 60.0);
        double e = 0, s2 = 0; const size_t M = y.size() / 2;
        for (size_t i = (size_t)to; i + (size_t)to < M; ++i) { const double ref = sig((double)i / to); e += (y[2 * i] - ref) * (y[2 * i] - ref); s2 += ref * ref; }
        const double nd = 10 * std::log10(std::max(e, 1e-30) / s2);
        worst = std::max(worst, nd);
        const bool ok = nd < -90 && M == (size_t)((double)N * to / from);
        fails += !ok;
        if (!ok) std::printf("FAIL %6d -> %6d : %.1f dB, %zu frames\n", from, to, nd, M);
    }
    std::printf("filesrc: %d failed; worst noise+distortion %.1f dB (in time, vs the ideal tones); slowest: %.2f s per minute of audio\n", fails, worst, slow);
    return fails;
}

// --exporttest <folder>: every guitar rate x every save format, through LEPP's
// real save path (lepp_take_save_track = the STORE button). Each file is read
// back and compared with what was recorded, and Windows' own decoder (Media
// Foundation: Media Player, Explorer, most Windows apps) is asked to open it.
static bool windowsCanOpen(const std::string& path) {
    static bool started = false;
    if (!started) { CoInitializeEx(nullptr, COINIT_MULTITHREADED); MFStartup(MF_VERSION); started = true; }
    std::wstring w(path.begin(), path.end());
    IMFSourceReader* rd = nullptr;
    if (FAILED(MFCreateSourceReaderFromURL(w.c_str(), nullptr, &rd)) || !rd) return false;
    IMFMediaType* t = nullptr; bool ok = false;
    if (SUCCEEDED(MFCreateMediaType(&t))) {
        t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio); t->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float);
        if (SUCCEEDED(rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, t))) {
            DWORD flags = 0; IMFSample* smp = nullptr;
            ok = SUCCEEDED(rd->ReadSample((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, nullptr, &flags, nullptr, &smp)) && smp;
            if (smp) smp->Release();
        }
        t->Release();
    }
    rd->Release();
    return ok;
}
static int exportTest(const std::string& dir) {
    std::filesystem::create_directories(dir);
    LeppRuntime* rt = lepp_runtime_create();
    const int rates[] = { 44100, 48000, 88200, 96000, 176400, 192000 };
    struct F { int code; const char* name; const char* ext; } fmts[] = { {0, "16-bit PCM", "pcm16"}, {1, "24-bit PCM", "pcm24"}, {2, "32-bit PCM", "pcm32"}, {3, "32-bit float", "f32"}, {4, "64-bit float", "f64"} };
    std::printf("%-8s %-13s %9s %10s %10s %11s %6s %8s %s\n", "rate", "format", "header", "error dB", "quiet SNR", "1.4 peaks", "gaps", "Windows", "verdict");
    int bad = 0;
    for (const int sr : rates) {
        // 6 s: chord (0-2 s), -80 dBFS whisper (2-3 s), peaks at 1.4 = +2.9 dBFS (3-4 s), a tone at 40% of the band (4-6 s)
        const size_t N = (size_t)sr * 6; std::vector<float> x(2 * N);
        for (size_t i = 0; i < N; ++i) { const double t = (double)i / sr; double v = 0;
            if (t < 2) { for (double f : { 82.41, 110.0, 146.83, 196.0 }) for (int h = 1; h <= 8; ++h) v += 0.06 / h * std::sin(2 * 3.14159265358979 * f * h * t); }
            else if (t < 3) v = 1e-4 * std::sin(2 * 3.14159265358979 * 440 * t);
            else if (t < 4) v = 1.4 * std::sin(2 * 3.14159265358979 * 220 * t);
            else v = 0.5 * std::sin(2 * 3.14159265358979 * 0.4 * sr * t / 2.0);
            x[2 * i] = (float)v; x[2 * i + 1] = (float)v; }
        const int id = lepp_take_add_audio(rt, "synthetic", sr, x.data(), (long long)N);
        for (const auto& f : fmts) {
            char path[512]; snprintf(path, sizeof path, "%s\\synth_%d_%s.wav", dir.c_str(), sr, f.ext);
            if (!lepp_take_save_track(rt, id, 0, path, f.code)) { std::printf("%-8d %-13s SAVE FAILED: %s\n", sr, f.name, lepp_last_error(rt)); ++bad; continue; }
            drwav w; if (!drwav_init_file(&w, path, nullptr)) { std::printf("%-8d %-13s cannot read back\n", sr, f.name); ++bad; continue; }
            std::vector<float> y((size_t)w.totalPCMFrameCount * w.channels); drwav_read_pcm_frames_f32(&w, w.totalPCMFrameCount, y.data());
            const unsigned hdr = w.sampleRate; const size_t M = (size_t)w.totalPCMFrameCount; drwav_uninit(&w);
            double err = 0, qn = 0, qs = 0, pk = 0; long gaps = 0; int run = 0;
            for (size_t i = 0; i < std::min(M, N); ++i) {
                const double t = (double)i / sr, a = x[2 * i], b = y[2 * i];
                if (t < 2) err = std::max(err, std::fabs(a - b));   // the chord: nothing over full scale near it, so no limiting (integer files limit only around overs)
                if (t >= 2.05 && t < 2.95) { qs += a * a; qn += (a - b) * (a - b); }
                if (t >= 3 && t < 4) pk = std::max(pk, std::fabs(b));
                run = (b == 0.0 && std::fabs(a) > 1e-3) ? run + 1 : 0; if (run == 16) ++gaps;
            }
            const bool win = windowsCanOpen(path);
            const double errDb = 20 * std::log10(std::max(err, 1e-30)), snr = 10 * std::log10(qs / std::max(qn, 1e-40));
            const bool isFloat = f.code >= 3;
            const bool ok = hdr == (unsigned)sr && M == N && gaps == 0 && errDb < (f.code == 0 ? -80 : -120) && (isFloat ? pk > 1.39 : pk <= 0.981);
            bad += !ok;
            std::printf("%-8d %-13s %9u %10.1f %10.1f %11.3f %6ld %8s %s\n", sr, f.name, hdr, errDb, snr, pk, gaps, win ? "opens" : "NO", ok ? "PASS" : "FAIL");
        }
        lepp_take_delete(rt, id);
    }
    lepp_runtime_destroy(rt);
    std::printf("exporttest: %d failed. error dB = largest difference from what was recorded (normal parts); quiet SNR = the -80 dBFS whisper's clarity;\n"
                "1.4 peaks = what is left of peaks 40%% over full scale (float keeps 1.4, integer files are limited to 0.98: integers cannot hold more).\n", bad);
    return bad;
}

// --identity: a clean tone through the Identity engine (the live guitar's way
// into LEPP): output = input, both channels, nothing added. Prints noise +
// distortion in dB below the tone, and the same for the OLD scrambled order.
static int identityCheck() {
    const int rate = 48000; const size_t N = (size_t)rate * 2;
    auto& bus = LiveAudioBus::instance(); bus.configure(); bus.resetStats(); bus.setDirectProducer(true); bus.setActive(true);
    IdentityForwardEngine eng; eng.init({});
    std::vector<float> in(N), out(2 * N), blk(64);
    for (size_t i = 0; i < N; ++i) in[i] = 0.5f * (float)std::sin(2 * 3.14159265358979 * 1000.0 * i / rate) + 0.2f * (float)std::sin(2 * 3.14159265358979 * 3170.0 * i / rate);
    for (size_t at = 0; at < N; at += 64) { bus.push(in.data() + at, 64); eng.renderBuffer(out.data() + 2 * at, 64, (long long)at); }
    bus.setActive(false); bus.setDirectProducer(false);
    double err = 0, sig = 0, lr = 0; for (size_t i = 1024; i < N; ++i) { err += (out[2*i] - in[i]) * (out[2*i] - in[i]); sig += in[i] * in[i]; lr = std::max(lr, (double)std::fabs(out[2*i] - out[2*i+1])); }
    std::vector<float> old(N); for (size_t b = 0; b + 8 <= N; b += 8) { const int ord[8] = { 0, 1, 4, 5, 2, 3, 6, 7 }; for (int k = 0; k < 8; ++k) old[b + k] = in[b + ord[k]]; }
    double eo = 0; for (size_t i = 1024; i < N; ++i) eo += (old[i] - in[i]) * (old[i] - in[i]);
    const double now = 10 * std::log10(std::max(err, 1e-30) / sig), before = 10 * std::log10(eo / sig);
    const bool ok = now < -120 && lr == 0;
    std::printf("%-5s Identity engine: error vs the guitar %.1f dB (exact copy = below -120), left/right identical %s | the OLD scrambled order: %.1f dB (that is the fizz)\n",
                ok ? "PASS" : "FAIL", now, lr == 0 ? "yes" : "NO", before);
    return ok ? 0 : 1;
}


// --ratechain: the guitar through Identity and the Lepp-Amp, over a run of sample-rate changes (what an ASIO panel or a new device rate does).
// After every change there must be the SAME number of effect stages as at the start (no amp piling up), and the same playing must come out at the same level.
static int rateChain() {
    lepp::Runtime rt; std::string err;
    if (!rt.setAudioAPI("Offline").empty() || !rt.setMusicEngine("IdentityForwardEngine").empty()) { std::printf("ratechain: could not start\n"); return 2; }
    const size_t id = rt.addEffect("Lepp-Amp", err);
    if (!id) { std::printf("ratechain: no amp: %s\n", err.c_str()); return 2; }
    auto& bus = LiveAudioBus::instance();
    int fails = 0; double ref = -1000; size_t firstStages = 0;
    for (const int rate : { 48000, 192000, 96000, 44100, 48000, 192000, 192000, 48000, 96000, 48000 }) {
        if (!rt.setAudioAPISampleRate(rate).empty()) { std::printf("FAIL  could not change to %d Hz\n", rate); ++fails; continue; }
        rt.flushPendingDestroy();
        auto* api = static_cast<OfflineAudioAPI*>(rt.api()); const int sr = api->getSampleRate();
        bus.configure(); bus.resetStats(); bus.setDirectProducer(false); bus.setInputRate(rate); bus.setOutputRate(sr); bus.setMarginMs(2.0); bus.setActive(true);
        const size_t pkt = (size_t)rate * 3 / 1000, N = (size_t)rate * 3; std::vector<float> out(pkt * 2 + 64), rec; rec.reserve(N);
        for (size_t at = 0; at + pkt <= N; at += pkt) {
            std::vector<float> in(pkt); for (size_t i = 0; i < pkt; ++i) { const double t = (double)(at + i) / rate; in[i] = (float)(0.15 * (std::sin(2 * 3.14159265358979 * 196.0 * t) + 0.5 * std::sin(2 * 3.14159265358979 * 392.0 * t))); }
            bus.push(in.data(), pkt); api->renderBlock(out.data(), (unsigned long)pkt); for (size_t i = 0; i < pkt; ++i) rec.push_back(out[2 * i]);
        }
        bus.setActive(false);
        double e = 0; const size_t from = rec.size() / 2; for (size_t i = from; i < rec.size(); ++i) e += (double)rec[i] * rec[i]; const double lv = 20 * std::log10(std::sqrt(e / (double)(rec.size() - from)) + 1e-12);
        if (ref < -500) ref = lv;
        const size_t st = api->stageCount(); if (!firstStages) firstStages = st; const bool ok = st == firstStages && std::fabs(lv - ref) < 2.0;
        std::printf("%-5s %6d Hz: %zu effect stage(s), output %.1f dB (first: %.1f dB)\n", ok ? "PASS" : "FAIL", rate, st, lv, ref); fails += !ok;
    }
    std::printf("ratechain: %d failed\n", fails); return fails;
}


// --adaptive: the bus keeps fewer packets in hand while the input is steady, and puts them back after a gap.
static int adaptiveBus() {
    auto& bus = LiveAudioBus::instance(); int fails = 0;
    for (const int rate : { 44100, 48000, 192000 }) {
        bus.configure(); bus.resetStats(); bus.setDirectProducer(false); bus.setInputRate(rate); bus.setOutputRate(rate); bus.setMarginMs(2.0); bus.setPacketsAhead(1.0); bus.setPacketsAhead(2.0); bus.setActive(true);
        const size_t pkt = (size_t)rate * 3 / 1000; std::vector<float> in(pkt, 0.1f), out(64); double t = 0, nextPush = 0; const double dt = 64.0 / rate;
        auto run = [&](double secs, double lateAt, double lateBy) { const double end = t + secs; bool late = false;
            while (t < end) { if (!late && lateAt > 0 && t >= lateAt) { nextPush += lateBy; late = true; } while (nextPush <= t) { bus.push(in.data(), pkt); nextPush += (double)pkt / rate; } bus.pull(out.data(), 64); t += dt; } };
        run(3.0, 0, 0); const double start = bus.packetsAheadNow(); const uint64_t u0 = bus.underrunEvents();
        run(40.0, 0, 0); const double steady = bus.packetsAheadNow(); const uint64_t u1 = bus.underrunEvents();
        const double before = (double)bus.depth();
        run(2.0, t + 0.5, 0.020);   // one 20 ms stall of the input
        const double after = bus.packetsAheadNow();
        run(5.0, 0, 0);
        const bool ok = start > 1.7 && steady < 1.35 && u1 == u0 && after > steady + 0.3;
        std::printf("%-5s %6d Hz, 3 ms packets: in hand %.2f at the start -> %.2f after 40 s of steady input (no gaps: %s); after a 20 ms stall %.2f packets (depth was %.0f samples)\n", ok ? "PASS" : "FAIL", rate, start, steady, u1 == u0 ? "yes" : "NO", after, before);
        fails += !ok; bus.setActive(false);
    }
    std::printf("adaptive: %d failed\n", fails); return fails;
}

// --eqshot out.png [low_cut] [hum_hz] [harm]: open the EQ's screen with these
// settings and save a picture of it (for the how-to).
static int eqShot(int argc, char** argv) {
    const std::string png = argv[2];
    _putenv_s("LEPP_FXUI_SHOT", png.c_str());
    std::remove(png.c_str());
    EqEffect eq; eq.init({ {"low_cut_hz", argc > 3 ? argv[3] : "70"}, {"hum_hz", argc > 4 ? argv[4] : "50"}, {"hum_harmonics", argc > 5 ? argv[5] : "8"} }, 48000);
    eq.createRaylibScreen();
    for (int i = 0; i < 150 && !std::filesystem::exists(png); ++i) { std::vector<float> z(2 * 256, 0.0f); eq.process(z.data(), 256); Sleep(100); }
    Sleep(500);
    std::printf("eqshot: %s %s\n", png.c_str(), std::filesystem::exists(png) ? "saved" : "NOT saved");
    eq.destroyRaylibScreen();
    return 0;
}

// --eqfile in.f32 out.f32 [low_cut_hz] [hum_hz] [hum_harmonics] [rate]: run a raw
// stereo float32 file through LEPP's EQ (the same code as the effect) and save it.
static int eqFile(int argc, char** argv) {
    const std::string in = argv[2], out = argv[3];
    const std::string lc = argc > 4 ? argv[4] : "70", hz = argc > 5 ? argv[5] : "50", hh = argc > 6 ? argv[6] : "8";
    const int rate = argc > 7 ? std::atoi(argv[7]) : 48000;
    FILE* f = std::fopen(in.c_str(), "rb"); if (!f) { std::printf("no %s\n", in.c_str()); return 1; }
    std::vector<float> x; float buf[4096]; size_t n; while ((n = std::fread(buf, 4, 4096, f)) > 0) x.insert(x.end(), buf, buf + n); std::fclose(f);
    EqEffect eq; eq.init({ {"low_cut_hz", lc}, {"hum_hz", hz}, {"hum_harmonics", hh} }, rate);
    for (size_t at = 0; at < x.size() / 2; at += 256) eq.process(x.data() + 2 * at, std::min<size_t>(256, x.size() / 2 - at));
    FILE* o = std::fopen(out.c_str(), "wb"); std::fwrite(x.data(), 4, x.size(), o); std::fclose(o);
    std::printf("eqfile: %s -> %s (low cut %s Hz, hum %s Hz x%s)\n", in.c_str(), out.c_str(), lc.c_str(), hz.c_str(), hh.c_str());
    return 0;
}

// --noisecheck <raw stereo float32 48k file>: does LEPP ADD noise? (1) digital
// silence through the amp: the output must be silence. (2) a real recording of
// the guitar's own hum through the amp (defaults): how much the amp raises it.
static int noiseCheck(const char* rawPath) {
    const int rate = 48000; int fails = 0;
    auto run = [&](std::vector<float> x) { AmpEffect a; a.init({{"open_ui","0"}}, rate);
        for (size_t at = 0; at < x.size() / 2; at += 64) a.process(x.data() + 2 * at, std::min<size_t>(64, x.size() / 2 - at)); return x; };
    auto rmsDb = [](const std::vector<float>& v, size_t from) { double e = 0; size_t n = 0; for (size_t i = from; i < v.size(); i += 2) { e += (double)v[i] * v[i]; ++n; } return 10 * std::log10(std::max(e / std::max<size_t>(n, 1), 1e-30)); };
    { std::vector<float> z((size_t)rate * 2 * 3, 0.0f); const auto y = run(z); double mx = 0; for (float v : y) mx = std::max(mx, (double)std::fabs(v));
      double late = 0; size_t lastNz = 0, pk = 0; for (size_t i = 0; i < y.size(); ++i) { if (y[i] != 0.0f) lastNz = i; if (std::fabs(y[i]) > std::fabs(y[pk])) pk = i; if (i >= (size_t)rate * 2) late = std::max(late, (double)std::fabs(y[i])); }
      const bool ok = late < 1e-6 && mx < 1e-6; fails += !ok;   // -120 dBFS: below any 24-bit converter
      std::printf("%-5s silence in -> amp (defaults): peak %.3g at %.1f ms, last non-zero sample at %.1f ms, after 1 s: %.3g\n", ok ? "PASS" : "FAIL", mx, pk / 2 * 1000.0 / rate, lastNz / 2 * 1000.0 / rate, late); }
    {   // which section makes sound out of silence: switch each off alone
        const char* offs[][2] = { {"preamp_bypass","0"}, {"power_bypass","0"}, {"eq_bypass","0"}, {"cab_on","0"}, {"mod_bypass","0"}, {"delay_bypass","0"},
                                  {"reverb_bypass","0"}, {"comp_bypass","0"}, {"wah_bypass","0"}, {"amp_bypass","0"}, {"ampstage_bypass","0"}, {"bright_bypass","0"} };
        for (auto& o : offs) { AmpEffect a; a.init({{"open_ui","0"}, {o[0], o[1]}}, rate); std::vector<float> z((size_t)rate * 2 * 3, 0.0f);
            for (size_t at = 0; at < z.size() / 2; at += 64) a.process(z.data() + 2 * at, 64);
            double late = 0; for (size_t i = (size_t)rate * 2; i < z.size(); ++i) late = std::max(late, (double)std::fabs(z[i]));
            std::printf("      %-16s off -> idle output %.3g\n", o[0], late); }
    }
    FILE* f = std::fopen(rawPath, "rb"); if (!f) { std::printf("no file %s\n", rawPath); return 1; }
    std::vector<float> x; float buf[4096]; size_t n; while ((n = std::fread(buf, 4, 4096, f)) > 0) x.insert(x.end(), buf, buf + n); std::fclose(f);
    const auto y = run(x);
    const size_t skip = (size_t)rate;   // past the amp's start-up
    std::printf("      your guitar's hum: in %.1f dBFS -> after the amp (defaults) %.1f dBFS : the amp's gain multiplies it by %.1f dB\n", rmsDb(x, skip), rmsDb(y, skip), rmsDb(y, skip) - rmsDb(x, skip));
    return fails;
}

// --inputmaster: the live input card is the MASTER clock. Its samples go into
// the engine untouched (CardJitter in master mode, no trim); what the engine
// renders is recorded; ONE converter at the very end takes it to the output's
// clock (the same steps as CoreSynthesisBridge::render). Checks:
//  a) the recording is BIT-IDENTICAL to what the card delivered (no resampling)
//  b) the output has no gaps
//  c) the end correction finds the real clock difference
static int inputMaster() {
    const int rate = 48000; int fails = 0;
    struct Sc { double ppm; int block; double jitMs; };
    const Sc sc[] = { {-1500, 64, 3}, {1300, 128, 5}, {-300, 32, 8}, {0, 256, 10}, {3000, 64, 4} };
    for (const auto& c : sc) {
        auto& clk = lepp_rec::inputClock(); clk.owner.store(lepp_rec::InputClock::Card);
        lepp_rec::CardJitter j; j.init(rate, rate); j.setPeriod(480);
        LiveClockBridge cl, cr; const size_t inMax = 2048 + 2048 / 50 + 256; cl.configure(rate, rate, 12, inMax, false); cr.configure(rate, rate, 12, inMax, false);
        DriftController dc; dc.reset(5000.0);
        std::vector<float> eng(2 * inMax), inL(inMax), inR(inMax), oL(2048), oR(2048), rec, sent, out; rec.reserve(1 << 23); sent.reserve(1 << 23);
        uint32_t st = 7; auto rnd = [&] { st = st * 1664525u + 1013904223u; return (double)(st >> 8) / 16777216.0; };
        double nominal = 480.0 / (1 + c.ppm * 1e-6), next = nominal, ph = 0; std::vector<float> pk(960);
        const double secs = 120.0; double lastTrim = 0;
        for (long long t = 0; t < (long long)(secs * rate); t += c.block) {
            const double now = (double)(t + c.block);
            while (next <= now) {   // the card delivers 10 ms packets on ITS clock
                for (int i = 0; i < 480; ++i) { const float v = 0.4f * (float)std::sin(ph) + 0.1f * (float)std::sin(ph * 7.31); ph += 2 * 3.14159265358979 * 440.0 / rate; pk[2*i] = v; pk[2*i+1] = v; sent.push_back(v); }
                j.push(pk.data(), 480); nominal += 480.0 / (1 + c.ppm * 1e-6); next = std::max(next, nominal + c.jitMs * 1e-3 * rate * rnd());
            }
            // the output asks for `block` frames: steer by the card buffer, render the engine, convert at the end
            const double trim = dc.update(clk.depth.load(), clk.target.load(), (double)c.block / rate, clk.rate.load());
            cl.setDriftTrim(trim); cr.setDriftTrim(trim); lastTrim = trim;
            const size_t need = std::min(cl.inputNeededFor((size_t)c.block), inMax);
            if (need) {
                j.pull(eng.data(), need);                        // the engine: takes the card's samples as they are...
                for (size_t i = 0; i < need; ++i) { rec.push_back(eng[2*i]); inL[i] = eng[2*i]; inR[i] = eng[2*i+1]; }   // ...and records them
                cl.feed(inL.data(), need); cr.feed(inR.data(), need);
            }
            const size_t got = std::min(cl.generate(oL.data(), (size_t)c.block), cr.generate(oR.data(), (size_t)c.block));
            for (size_t i = 0; i < (size_t)c.block; ++i) out.push_back(i < got ? oL[i] : 0.0f);
        }
        clk.owner.store(lepp_rec::InputClock::None);
        // a) find where the recording starts in what was sent, compare sample by sample
        size_t r0 = 0; while (r0 < rec.size() && rec[r0] == 0.0f) ++r0;
        size_t s0 = 0; bool found = false;
        for (; s0 < 20000 && s0 < sent.size(); ++s0) if (sent[s0] == rec[r0] && sent[s0 + 1] == rec[r0 + 1] && sent[s0 + 2] == rec[r0 + 2]) { found = true; break; }
        size_t same = 0, n = 0;
        if (found) for (; r0 + n < rec.size() && s0 + n < sent.size(); ++n) if (rec[r0 + n] == sent[s0 + n]) ++same;
        // b) gaps in the output
        long gaps = 0; for (size_t i = (size_t)rate * 4 + 2; i < out.size(); ++i) if (std::fabs(out[i] - 2 * out[i-1] + out[i-2]) > 0.05f) ++gaps;
        const bool ok = found && same == n && n > (size_t)rate * 100 && gaps == 0 && j.underruns() == 0 && std::fabs(lastTrim * 1e6 - c.ppm) < 300;
        fails += !ok;
        std::printf("%-5s card %+5.0f ppm block %3d late 0-%2.0f ms | recording: %zu of %zu samples IDENTICAL to the card | output gaps %ld, card underruns %llu | end correction %+6.0f ppm\n",
                    ok ? "PASS" : "FAIL", c.ppm, c.block, c.jitMs, same, n, gaps, (unsigned long long)j.underruns(), lastTrim * 1e6);
    }
    std::printf("inputmaster: %d failed\n", fails);
    return fails;
}

// --srcquality: the generic sample-rate converter (LiveClockBridge, through
// LiveAudioBus) at every common rate pair, with worst-case guitar material:
//  * a pure 1 kHz tone           -> noise + distortion it adds (dB below the tone)
//  * a tone near the top (0.4 fs) -> images / aliasing
//  * tiny (-80 dBFS) and huge (+12 dBFS, 4x full scale) levels -> it is linear
//    and never clips (floats), so the level in = level out
//  * hard pick: a 2 kHz-rich square-ish wave with a step attack -> no gaps
static int srcQuality() {
    const double rates[] = { 22050, 32000, 44100, 48000, 88200, 96000, 176400, 192000 };
    const double outs[]  = { 44100, 48000, 96000 };
    int fails = 0;
    std::printf("%-17s %10s %10s %10s %10s %8s\n", "in -> out", "1k N+D dB", "hi N+D dB", "-80dBFS", "+12dBFS", "gaps");
    for (double out : outs) for (double in : rates) {
        auto measure = [&](double hz, double amp, double& gainOut, long& gaps) {
            LiveClockBridge br; const int push = (int)std::lround(in / 100.0);
            br.configure(in, out, 12, (size_t)push + 16, false);
            const double secs = 4.0; std::vector<float> pk((size_t)push), o(br.maxOut((size_t)push) + 16), y; y.reserve((size_t)(out * secs) + 4096);
            double ph = 0; const double w = 2 * 3.14159265358979 * hz / in; gaps = 0;
            for (long long t = 0; t < (long long)(secs * in); t += push) {
                for (int i = 0; i < push; ++i) { pk[(size_t)i] = (float)(amp * std::sin(ph)); ph += w; }
                const size_t got = br.process(pk.data(), (size_t)push, o.data());
                y.insert(y.end(), o.begin(), o.begin() + (std::ptrdiff_t)got);
            }
            const double expect = (double)((long long)(secs * in + push - 1) / push * push) * out / in; if (std::fabs((double)y.size() - expect) > 64 + br.taps()) gaps = 1;   // samples made = time x rate
            // least-squares fit of a sine at hz on the last 2 s: residual = noise + distortion
            const size_t n0 = y.size() - (size_t)(out * 2), N = (size_t)(out * 2);
            const double wo = 2 * 3.14159265358979 * hz / out; double ss = 0, cc = 0, sc = 0, ys = 0, yc = 0;
            for (size_t i = 0; i < N; ++i) { const double sv = std::sin(wo * i), cv = std::cos(wo * i), v = y[n0 + i]; ss += sv*sv; cc += cv*cv; sc += sv*cv; ys += v*sv; yc += v*cv; }
            const double det = ss * cc - sc * sc, a = (ys * cc - yc * sc) / det, b = (yc * ss - ys * sc) / det;
            double sig = 0, res = 0;
            for (size_t i = 0; i < N; ++i) { const double f = a * std::sin(wo * i) + b * std::cos(wo * i), v = y[n0 + i]; sig += f * f; res += (v - f) * (v - f); }
            gainOut = std::sqrt(a * a + b * b) / amp;
            return 10 * std::log10(std::max(res, 1e-30) / std::max(sig, 1e-30)); };
        double g1, g2, g3, g4; long gp1, gp2, gp3, gp4;
        const double hi = 0.4 * std::min(in, out);
        const double nd1 = measure(1000.0, 0.5, g1, gp1), nd2 = measure(hi, 0.5, g2, gp2);
        measure(1000.0, 1e-4, g3, gp3); measure(1000.0, 4.0, g4, gp4);
        const long gaps = gp1 + gp2 + gp3 + gp4;
        const bool ok = nd1 < -90 && nd2 < -60 && std::fabs(g3 - 1) < 0.01 && std::fabs(g4 - 1) < 0.01 && gaps == 0;
        if (!ok) ++fails;
        char nm[40]; snprintf(nm, sizeof nm, "%6.0f -> %6.0f", in, out);
        std::printf("%-17s %10.1f %10.1f %9.4fx %9.4fx %8ld  %s\n", nm, nd1, nd2, g3, g4, gaps, ok ? "PASS" : "FAIL");
    }
    std::printf("srcquality: %d failed (pass = 1 kHz N+D < -90 dB, top-band < -60 dB, level exact at -80 and +12 dBFS, no gaps)\n", fails);
    return fails;
}

// --torture [minutes]: the recording path with synthetic audio, worst cases on
// purpose. Every check prints PASS/FAIL and the numbers; exit code = failures.
//  1 limiter     : two clips peaking together + loud live input (sum ~2.7x full
//                  scale) -> speakers never over the ceiling, the take keeps the
//                  real sum, the gain never jumps (no crunch)
//  2 limiter NaN : an effect emitting NaN/inf -> silence, never a bang
//  3 card clocks : card -300..+300 ppm, packets late 0..8 ms, blocks 32..512,
//                  computer stalls -> no gaps in what the take receives
//  4 rate change : guitar input at 44.1 kHz into a 48 kHz output (and 96k ->
//                  48k) through LiveAudioBus, ASIO-sized pushes -> no gaps
//  5 speed       : how many times faster than real time each piece runs
static int torture(double minutes) {
    const int rate = 48000; int fails = 0;
    auto verdict = [&](bool ok, const char* what, const std::string& nums) {
        std::printf("%-5s %-58s %s\n", ok ? "PASS" : "FAIL", what, nums.c_str()); fflush(stdout); if (!ok) ++fails; };
    char b[256];
    // gap / click detector for a sine: its second difference is tiny, a gap is not
    auto cracks = [](const std::vector<float>& v, size_t from, float limit) { long c = 0;
        for (size_t i = from + 2; i < v.size(); ++i) if (std::fabs(v[i] - 2 * v[i-1] + v[i-2]) > limit) ++c; return c; };

    {   // 1: overlapping peaks
        using namespace lepp_rec;
        const size_t N = (size_t)(rate * 20);
        auto mk = [&](int id, double hz, float amp) {
            auto t = std::make_shared<Track>(); const size_t chunks = N / Track::kChunkFrames + 1;
            for (size_t c = 0; c < chunks; ++c) t->chunks.emplace_back(Track::kChunkFrames * 2, 0.0f);
            for (size_t i = 0; i < N; ++i) { const float v = amp * (float)std::sin(2 * 3.14159265358979 * hz * i / rate) * (float)std::fabs(std::sin(3.14159265358979 * i / rate));
                t->chunks[i / Track::kChunkFrames][(i % Track::kChunkFrames) * 2] = v; t->chunks[i / Track::kChunkFrames][(i % Track::kChunkFrames) * 2 + 1] = v; }
            t->frames = N; t->finished.store(true);
            auto c = std::make_shared<Clip>(); c->id = id; c->track = t; c->intoTake.store(true); return c; };
        TakePlayer p; p.intoMode.store(2); p.setClips({ mk(1, 110.0, 0.95f), mk(2, 165.0, 0.95f) }); p.play();
        LookaheadLimiter lim; lim.init(rate);
        std::vector<float> blk(2 * 64), spk; spk.reserve(2 * N); double takeMax = 0, spkMax = 0, maxStep = 0; float prevG = 1.0f;
        for (size_t at = 0; at + 64 <= N; at += 64) {
            for (int i = 0; i < 64; ++i) { const float live = 0.9f * (float)std::sin(2 * 3.14159265358979 * 220.0 * (at + i) / rate); blk[2*i] = live; blk[2*i+1] = live; }
            p.begin(64, (long long)at); p.mix(blk.data(), 64, true);
            for (float v : blk) takeMax = std::max(takeMax, (double)std::fabs(v));      // what the take captures
            p.mix(blk.data(), 64, false); p.end(64);
            std::vector<float> pre = blk;
            lim.process(blk.data(), 64);
            for (int i = 0; i < 128; ++i) spkMax = std::max(spkMax, (double)std::fabs(blk[i]));
            spk.insert(spk.end(), blk.begin(), blk.end());
        }
        // gain smoothness: the limiter's gain = out/in on the delayed signal; measure its largest per-sample change
        { LookaheadLimiter l2; l2.init(rate); const int L = l2.latency(); std::vector<float> ramp(2 * 4800);
          for (int i = 0; i < 4800; ++i) { const float v = (i >= 2400 && i < 2410) ? 2.5f : 0.5f; ramp[2*i] = v; ramp[2*i+1] = v; }
          std::vector<float> in = ramp; l2.process(ramp.data(), 4800);
          for (int i = L + 1; i < 4800; ++i) { const float g0 = ramp[2*(i-1)] / in[2*(i-1-L)], g1 = ramp[2*i] / in[2*(i-L)]; maxStep = std::max(maxStep, (double)std::fabs(g1 - g0)); } }
        snprintf(b, sizeof b, "take peak %.3f (kept), speakers peak %.4f (ceiling 0.98)", takeMax, spkMax);
        verdict(takeMax > 2.0 && spkMax <= 0.98 + 1e-4, "1a overlapping peaks: take real, speakers under ceiling", b);
        snprintf(b, sizeof b, "largest gain change per sample %.4f (old limiter: a jump to the full dip at once)", maxStep);
        verdict(maxStep < 0.05, "1b the volume dip is a smooth ramp, not a chop", b);
    }
    {   // 2: NaN / inf
        lepp_rec::LookaheadLimiter lim; lim.init(rate); std::vector<float> v(2 * 512, 0.3f);
        v[200] = std::numeric_limits<float>::quiet_NaN(); v[201] = std::numeric_limits<float>::infinity(); v[700] = -std::numeric_limits<float>::infinity();
        lim.process(v.data(), 512); bool fin = true; double mx = 0; for (float x : v) { fin = fin && std::isfinite(x); mx = std::max(mx, (double)std::fabs(x)); }
        snprintf(b, sizeof b, "all finite %s, peak %.3f", fin ? "yes" : "NO", mx);
        verdict(fin && mx <= 0.98 + 1e-4, "2  NaN / inf from an effect never reaches the speakers", b);
    }
    {   // 3: card clocks
        const double secs = 60.0 * minutes;
        struct Sc { int block; double ppm, jitMs, stallSec; int in = 48000; };
        const Sc sc[] = { {32, -300, 8, 2.0}, {64, -100, 3, 5.0}, {64, 100, 3, 5.0}, {128, 300, 8, 3.0}, {256, -50, 10, 4.0}, {512, 0, 10, 0}, {48, -200, 6, 1.0},
                          {64, -100, 3, 5.0, 192000}, {64, 80, 5, 3.0, 44100}, {128, -50, 3, 0, 96000}, {32, 150, 4, 2.0, 88200}, {64, -1500, 3, 2.0, 44100}, {64, 2500, 5, 3.0, 48000}, {128, -3000, 4, 0, 192000} };   // real cheap clocks: Realtek measured 1300-1500 ppm off   // card rate != output rate: LEPP converts
        for (const auto& c : sc) {
            lepp_rec::CardJitter j; j.init(rate, c.in); const int pkt = c.in / 100; j.setPeriod((size_t)pkt);
            uint32_t st = 99; auto rnd = [&] { st = st * 1664525u + 1013904223u; return (double)(st >> 8) / 16777216.0; };
            const double w0 = 2 * 3.14159265358979 * 440.0 / c.in; double ph = 0, nominal = 480.0 / (1 + c.ppm * 1e-6), next = nominal;   // packet time in OUTPUT samples (10 ms)
            std::vector<float> pkc((size_t)pkt * 2);
            double nextStall = c.stallSec > 0 ? c.stallSec * rate : 1e18; std::vector<float> pk(960), out(2 * c.block), mono; mono.reserve((size_t)(secs * rate) + 1024);
            for (long long t = 0; t < (long long)(secs * rate); t += c.block) {
                double now = (double)(t + c.block);
                if (now > nextStall) { now += 0.020 * rate; nextStall += c.stallSec * rate * (0.5 + rnd()); }
                while (next <= now) { for (int i = 0; i < pkt; ++i) { const float v = 0.5f * (float)std::sin(ph); ph += w0; pkc[2*i] = v; pkc[2*i+1] = v; }
                    j.push(pkc.data(), (size_t)pkt); nominal += 480.0 / (1 + c.ppm * 1e-6); next = std::max(next, nominal + c.jitMs * 1e-3 * rate * rnd()); }
                j.pull(out.data(), c.block); for (int i = 0; i < c.block; ++i) mono.push_back(out[2*i]);
            }
            const long cr = cracks(mono, (size_t)rate * 2, 0.02f);
            snprintf(b, sizeof b, "%ld gaps in %.0f s, underruns %llu, drift %.0f ppm, margin %.1f ms", cr, secs, (unsigned long long)j.underruns(), j.driftPpm(), j.latencyFrames() * 1000.0 / rate);
            char w[96]; snprintf(w, sizeof w, "3  card %6d Hz %+4.0f ppm, late 0-%2.0f ms, block %3d", c.in, c.ppm, c.jitMs, c.block);
            verdict(cr == 0 && j.underruns() == 0, w, b);
        }
    }
    {   // 4: sample-rate mismatch through LiveAudioBus (the guitar input)
        struct Sc { double in; int push, pull; double ppm; };
        const Sc sc[] = { {44100, 32, 64, 80}, {44100, 128, 64, -80}, {96000, 64, 64, 40}, {48000, 32, 256, -120}, {88200, 256, 48, 0}, {48000, 480, 64, -100}, {48000, 480, 32, 150}, {44100, 441, 64, -60}, {48000, 960, 128, 0}, {44100, 441, 64, -1300}, {48000, 132, 64, 1500}, {192000, 576, 64, -2500} };   // WASAPI-sized (10/20 ms) packets
        for (const auto& c : sc) {
            auto& bus = LiveAudioBus::instance(); bus.configure(); bus.resetStats(); bus.setMarginMs(2.0);
            bus.setInputRate(c.in); bus.setOutputRate(rate); bus.setDirectProducer(false); bus.setActive(true);
            { std::vector<float> d(8192); while (bus.pull(d.data(), 1) && false) {} }
            const double secs = std::min(60.0 * minutes, 120.0); std::vector<float> pk(c.push), out(c.pull), mono;
            const double w0 = 2 * 3.14159265358979 * 440.0 / c.in; double ph = 0, prod = 0, inPerOut = c.in * (1 + c.ppm * 1e-6) / rate;
            for (long long t = 0; t < (long long)(secs * rate); t += c.pull) {
                prod += c.pull * inPerOut;
                while (prod >= c.push) { for (int i = 0; i < c.push; ++i) { pk[i] = 0.5f * (float)std::sin(ph); ph += w0; } bus.push(pk.data(), c.push); prod -= c.push; }
                bus.pull(out.data(), c.pull); mono.insert(mono.end(), out.begin(), out.end());
            }
            const long cr = cracks(mono, (size_t)rate * 4, 0.02f);
            snprintf(b, sizeof b, "%ld gaps, underrun events %llu, drift %.0f ppm", cr, (unsigned long long)bus.underrunEvents(), bus.driftPpm());
            char w[96]; snprintf(w, sizeof w, "4  guitar %6.0f Hz -> 48000, push %3d pull %3d, %+4.0f ppm", c.in, c.push, c.pull, c.ppm);
            verdict(cr == 0 && bus.underrunEvents() == 0, w, b);   // a faded gap is still a gap
            bus.setActive(false);
        }
    }
    {   // 5: speed
        using C = std::chrono::steady_clock;
        lepp_rec::LookaheadLimiter lim; lim.init(rate); std::vector<float> v(2 * 64, 0.5f); const int blocks = rate * 10 / 64;
        auto t0 = C::now(); for (int i = 0; i < blocks; ++i) { v[0] = 1.5f; lim.process(v.data(), 64); } const double sl = std::chrono::duration<double>(C::now() - t0).count();
        lepp_rec::CardJitter j; j.init(rate); std::vector<float> pk(960, 0.1f), o(128);
        t0 = C::now(); for (int i = 0; i < blocks; ++i) { if (i % 7 == 0) j.push(pk.data(), 480); j.pull(o.data(), 64); } const double sj = std::chrono::duration<double>(C::now() - t0).count();
        snprintf(b, sizeof b, "limiter %.0fx real time, card buffer %.0fx real time", 10.0 / sl, 10.0 / sj);
        verdict(10.0 / sl > 50 && 10.0 / sj > 50, "5  cost: both far faster than real time", b);
    }
    std::printf("torture: %d failed\n", fails);
    return fails;
}

// --cardjitter: the sound card input between its clock and the output's. Windows
// delivers 10 ms packets, each late by a random amount, the two clocks differ by
// `ppm`, and now and then the computer stalls. A clean sine goes in; a crack is
// a jump in the output's second difference far above what a sine can make.
// OLD = the previous CardInput::pull logic, NEW = CardJitter.
static int cardJitter() {
    const int rate = 48000; const double seconds = 120.0;
    struct Res { long cracks = 0, silentBlocks = 0; };
    auto run = [&](bool useNew, int block, double ppm, double jitterMs, double stallEvery, int seed) {
        std::vector<float> ring(1u << 19); size_t w = 0, r = 0; bool primed = false;   // OLD state
        lepp_rec::CardJitter j; j.init(rate); j.setPeriod(480);
        uint32_t st = (uint32_t)seed * 2654435761u + 1;
        auto rnd = [&] { st = st * 1664525u + 1013904223u; return (double)(st >> 8) / 16777216.0; };
        const double w0 = 2 * 3.14159265358979 * 440.0 / rate; double ph = 0; long long produced = 0;
        double nominal = 480.0 / (1.0 + ppm * 1e-6);
        double nextPacket = nominal + jitterMs * 1e-3 * rate * rnd();
        double nextStall = stallEvery > 0 ? stallEvery * rate : 1e18;
        Res res; std::vector<float> out(2 * block), pk(960);
        float x1 = 0, x2 = 0; long long nOut = 0;
        for (long long t = 0; t < (long long)(seconds * rate); t += block) {
            double now = (double)(t + block);
            if (now > nextStall) { now += 0.020 * rate; nextStall += stallEvery * rate * (0.5 + rnd()); }   // the audio thread itself is late
            while (nextPacket <= now) {
                for (int i = 0; i < 480; ++i) { const float v = 0.5f * (float)std::sin(ph); ph += w0; pk[2*i] = v; pk[2*i+1] = v; }
                produced += 480;
                if (useNew) j.push(pk.data(), 480);
                else { for (int i = 0; i < 960; ++i) ring[(w + i) & (ring.size() - 1)] = pk[i]; w += 960; }
                nominal += 480.0 / (1.0 + ppm * 1e-6);
                nextPacket = std::max(nextPacket, nominal + jitterMs * 1e-3 * rate * rnd());   // each packet late by 0..jitter, in order
            }
            if (useNew) j.pull(out.data(), block);
            else {
                const size_t n = (size_t)block * 2; size_t avail = w - r;
                const size_t maxLag = (size_t)rate * 2 / 5 + n;
                if (avail > maxLag) { r += avail - n * 2; avail = n * 2; }
                if (!primed && avail >= n * 2) primed = true;
                if (!primed || avail < n) { primed = false; std::fill(out.begin(), out.end(), 0.0f); ++res.silentBlocks; }
                else { for (size_t i = 0; i < n; ++i) out[i] = ring[(r + i) & (ring.size() - 1)]; r += n; }
            }
            for (int i = 0; i < block; ++i) {
                const float x = out[2 * i];
                if (nOut > 2 * rate && std::fabs(x - 2 * x1 + x2) > 0.02f) ++res.cracks;   // a sine at 440 Hz never exceeds 0.0017
                x2 = x1; x1 = x; ++nOut;
            }
        }
        return res; };
    struct Sc { const char* what; int block; double ppm, jit, stall; };
    const Sc sc[] = { {"64 frames, same clock, steady", 64, 0, 0, 0}, {"64 frames, same clock, 3 ms late", 64, 0, 3, 0}, {"64 frames, +100 ppm, 3 ms", 64, 100, 3, 0}, {"64 frames, -100 ppm, 3 ms", 64, -100, 3, 0}, {"256 frames, 8 ms late", 256, 0, 8, 0},
                      {"128 frames, +60 ppm, 5 ms, stalls", 128, 60, 5, 7.0}, {"32 frames, -250 ppm, 5 ms, stalls", 32, -250, 5, 3.0} };
    std::printf("%-32s %12s %12s\n", "case (120 s)", "OLD cracks", "NEW cracks");
    int bad = 0;
    for (const auto& c : sc) { const Res o = run(false, c.block, c.ppm, c.jit, c.stall, 7), n = run(true, c.block, c.ppm, c.jit, c.stall, 7);
        std::printf("%-32s %12ld %12ld\n", c.what, o.cracks, n.cracks); bad += n.cracks > 0; }
    std::printf("cardjitter: %d cases with cracks (NEW)\n", bad);
    return 0;
}

// --clipmix: MUTE and REC on a clip, measured at the two places of the audio thread:
// what the take captures, and what the speakers get.
static int clipMix() {
    using namespace lepp_rec;
    auto makeClip = [](int id, float level, float gain, bool muted, bool rec) {
        auto t = std::make_shared<Track>();
        t->chunks.emplace_back(Track::kChunkFrames * 2, level); t->frames = 4800; t->finished.store(true);
        auto c = std::make_shared<Clip>(); c->id = id; c->track = t; c->gain.store(gain); c->muted.store(muted); c->intoTake.store(rec);
        return c; };
    struct Case { const char* what; float gain; bool muted, rec; int mode; bool solo; float wantTake, wantHeard; };
    const Case cases[] = {
        { "REC on, heard",            0.5f, false, true,  2, false, 0.25f, 0.25f },
        { "REC on, MUTED",            0.5f, true,  true,  2, false, 0.25f, 0.0f  },
        { "REC off, heard",           0.5f, false, false, 2, false, 0.0f,  0.25f },
        { "REC off, MUTED",           0.5f, true,  false, 2, false, 0.0f,  0.0f  },
        { "not recording, muted",     0.5f, true,  true,  0, false, 0.0f,  0.0f  },
        { "not recording, alone+muted",0.5f,true,  false, 0, true,  0.0f,  0.25f },
    };
    int bad = 0;
    for (const Case& k : cases) {
        TakePlayer p; p.intoMode.store(k.mode); if (k.solo) p.soloClip.store(1);
        p.setClips({ makeClip(1, 0.5f, k.gain, k.muted, k.rec) });
        p.play();
        float buf[128] = {};
        p.begin(64, 0); p.mix(buf, 64, true); const float take = buf[20];
        p.mix(buf, 64, false); p.end(64); const float heard = buf[20];
        const bool ok = std::fabs(take - k.wantTake) < 1e-5f && std::fabs(heard - k.wantHeard) < 1e-5f;
        bad += ok ? 0 : 1;
        std::printf("%-28s take %.4f (want %.4f)  heard %.4f (want %.4f)  %s\n", k.what, take, k.wantTake, heard, k.wantHeard, ok ? "PASS" : "FAIL");
    }
    { TakePlayer p; auto a = makeClip(1, 0.5f, 1.0f, false, false), b = makeClip(2, 0.25f, 1.0f, false, false);
      p.setClips({ a, b }); p.soloClip.store(2); p.play(); float buf[128] = {};
      p.begin(64, 0); p.mix(buf, 64, true); p.mix(buf, 64, false); p.end(64);
      const bool ok = std::fabs(buf[20] - 0.25f) < 1e-5f; bad += ok ? 0 : 1; std::printf("one part alone, other silent: %.4f %s\n", buf[20], ok ? "PASS" : "FAIL"); }
    std::printf("clipmix: %d failed\n", bad);
    return bad;
}

// --ampeq: the amp's tone stack, measured: dB at test tones as each knob goes 0 -> 5 -> 10
// (preamp and power off, so only the stack is in the path), and the TONE switch.
static int ampEq() {
    const int rate = 48000; const size_t N = rate;
    const double fs[] = { 80, 150, 300, 600, 1000, 2000, 4000, 8000 };
    auto level = [&](std::map<std::string,std::string> m, double f) {
        m["open_ui"]="0"; m["preamp_bypass"]="0"; m["power_bypass"]="0"; m["cab_on"]="0"; m["presence"]="5"; m["resonance"]="5";
        for (const char* q : {"comp_bypass","wah_bypass","mod_bypass","delay_bypass","reverb_bypass"}) m[q]="0";
        AmpEffect a; a.init(m, rate); std::vector<float> y(2*N);
        for (size_t i=0;i<N;++i) y[2*i]=y[2*i+1]=(float)(0.05*std::sin(2*3.14159265358979*f*i/rate));
        for (size_t at=0;at<N;at+=64) a.process(y.data()+2*at,std::min<size_t>(64,N-at));
        double e=0; for (size_t i=N;i<2*N;++i) e+=y[i]*y[i]; return 10*std::log10(std::max(e/N,1e-20)); };
    std::map<std::string,std::string> flat={{"bass","5"},{"mid","5"},{"treble","5"},{"scoop","0"},{"cut","0"}};
    std::printf("%-12s","Hz"); for (double f:fs) std::printf("%7.0f",f); std::printf("\n%-12s","flat dB");
    std::vector<double> ref; for (double f:fs){ref.push_back(level(flat,f));std::printf("%7.1f",ref.back());} std::printf("\n");
    auto row=[&](const char* key,const char* v){auto m=flat;m[key]=v;std::printf("%-8s %-3s",key,v);int j=0;for(double f:fs)std::printf("%7.1f",level(m,f)-ref[j++]);std::printf("\n");};
    for (const char* k2:{"bass","mid","treble"}){row(k2,"0");row(k2,"10");}
    row("scoop","10"); row("cut","10"); row("eq_bypass","0");
    {auto m=flat;m["bass"]="10";m["eq_bypass"]="0";std::printf("%-12s","bass10 off");int j=0;for(double f:fs)std::printf("%7.1f",level(m,f)-ref[j++]);std::printf("\n");}
    return 0;
}

// --amptoggle: what each amp pedal changes, measured. For every pedal Q: how much of the
// output it changes (Q on vs Q off), preamp on and preamp off; and whether switching any
// OTHER pedal off, live, stops Q from working.
static int ampToggle() {
    const int rate = 48000, block = 64; const size_t N = rate * 2;
    std::vector<float> x(2 * N);
    for (size_t i = 0; i < N; ++i) { const double t = (double)i / rate, ph = std::fmod(t * 110.0, 1.0), e = std::exp(-3.0 * std::fmod(t, 0.25));
        const float v = (float)(0.2 * e * (2.0 * ph - 1.0)); x[2*i] = v; x[2*i+1] = v; }
    const char* qs[] = { "comp_bypass","wah_bypass","fuzz_bypass","oct_bypass","mod_bypass","delay_bypass","reverb_bypass","ngate_bypass","cboost_bypass",
        "vol_bypass","whammy_bypass","harm_bypass","envf_bypass","vibe_bypass","rotary_bypass","ring_bypass","crush_bypass","tape_bypass","shim_bypass","acou_bypass","talk_bypass" };
    auto run = [&](const std::map<std::string,std::string>& base, const std::string& liveOff) {
        AmpEffect a; a.init(base, rate);
        std::vector<float> y = x;
        for (size_t at = 0; at < N;) {
            if (at >= N / 4 && !liveOff.empty()) for (auto& p : a.uiParams()) if (liveOff == p.name && p.ptr) *p.ptr = 0.f;
            const size_t len = std::min<size_t>(block, N - at); a.process(y.data() + 2 * at, len); at += len; }
        return y; };
    auto diff = [&](const std::vector<float>& a, const std::vector<float>& b) { double d = 0, e = 0;
        for (size_t i = N; i < 2 * N; ++i) { d += (a[i]-b[i])*(a[i]-b[i]); e += b[i]*b[i]; } return std::sqrt(d / std::max(e, 1e-20)); };
    auto params = [&](const char* on, const char* pre) { std::map<std::string,std::string> m = {{"open_ui","0"},{"preamp_bypass",pre}};
        for (const char* q : qs) m[q] = "0"; if (on) m[on] = "1";
        if (on && !std::strcmp(on,"cboost_bypass")) m["cboost_db"] = "12";
        return m; };
    auto base1 = run(params(nullptr,"1"), ""), base0 = run(params(nullptr,"0"), "");
    double rms1 = 0, rms0 = 0; for (size_t i = N; i < 2*N; ++i) { rms1 += base1[i]*base1[i]; rms0 += base0[i]*base0[i]; }
    std::printf("all pedals off: out rms preamp on %.4f, off %.4f\npedal, change preamp ON, change preamp OFF\n", std::sqrt(rms1/N), std::sqrt(rms0/N));
    for (const char* q : qs) std::printf("%-15s %8.3f %8.3f\n", q, diff(run(params(q,"1"),""), base1), diff(run(params(q,"0"),""), base0));
    int bad = 0;
    for (const char* q : qs) { auto m = params(q,"1"); const auto ref = run(m, "");
        for (const char* other : qs) { if (!std::strcmp(q, other)) continue; auto m2 = m; m2[other] = "1"; const double d = diff(run(m2, other), ref);
            if (d > 0.5) { std::printf("switching %s off live disturbs %s: %.3f\n", other, q, d); ++bad; } } }
    std::printf("interactions: %d\n", bad);
    { auto m = params("reverb_bypass","1"); m["amp_bypass"] = "0"; const auto y = run(m, ""); double d = 0; for (size_t i = 0; i < 2*N; ++i) d = std::max(d, (double)std::fabs(y[i]-x[i]));
      std::printf("AMP ON off: largest difference from the input %.9f\n", d);
      auto a = params(nullptr,"1"); a["ampstage_bypass"] = "0"; const auto bare = run(a, ""); auto b = params("reverb_bypass","1"); b["ampstage_bypass"] = "0"; const auto wet = run(b, "");
      std::printf("AMP STAGE off: reverb still changes the output by %.3f; differs from full amp by %.3f\n", diff(wet, bare), diff(bare, base1)); }
    return 0;
}

// --ampprofile [rate] [block] [seconds]: where the amp spends its time. Every
// section ON (mixes up so none is skipped), then each section switched off in
// turn; the difference is that section's cost. Same noise, same block size.
// Also prints an output checksum per configuration (bit-exactness A/B).
static int ampProfile(int rate, int block, double seconds) {
    const size_t N = (size_t)(rate * seconds);
    std::vector<float> x(2 * N);
    uint32_t seed = 777;
    for (size_t i = 0; i < N; ++i) { seed = seed * 1664525u + 1013904223u; float v = 0.2f * ((float)(seed >> 8) / 8388608.0f - 1.0f); x[2*i] = x[2*i+1] = v; }
    std::map<std::string, std::string> all = {
        {"open_ui","0"}, {"comp_bypass","1"}, {"comp_mix","1"}, {"comp_thresh","0.2"}, {"comp_ratio","4"},
        {"mod_bypass","1"}, {"mod_type","1"}, {"mod_mix","0.5"}, {"mod_depth","0.5"},
        {"delay_bypass","1"}, {"delay_mix","0.3"}, {"reverb_bypass","1"}, {"reverb_mix","0.3"},
        {"cabinet_on","1"}, {"room","0.3"}, {"noise_gate","0.02"}, {"wah_bypass","1"}, {"wah_depth","0.5"},
        {"eq_bypass","1"}, {"geq_bypass","1"}, {"power_bypass","1"}, {"preamp_bypass","1"} };
    struct Cfg { const char* what; const char* key; const char* off; };
    const Cfg cfgs[] = {
        {"ALL sections on", nullptr, nullptr},
        {"- preamp (tubes + gate)", "preamp_bypass", "0"}, {"- tone stack eq", "eq_bypass", "0"},
        {"- graphic eq", "geq_bypass", "0"}, {"- power amp", "power_bypass", "0"}, {"- wah", "wah_bypass", "0"},
        {"- compressor", "comp_bypass", "0"}, {"- modulation (chorus)", "mod_bypass", "0"},
        {"- delay", "delay_bypass", "0"}, {"- reverb", "reverb_bypass", "0"}, {"- built-in cab", "cabinet_on", "0"},
        {"- 2x oversampling", "oversample", "1"},
    };
    std::printf("amp profile @ %d Hz, %d-frame blocks, %.0f s of audio\n", rate, block, seconds);
    std::printf("%-28s %10s %12s %18s\n", "configuration", "ms total", "%% of core", "checksum");
    double base = 0;
    for (const auto& c : cfgs) {
        auto params = all;
        if (c.key) params[c.key] = c.off;
        double best = 1e18; uint64_t h = 0;
        for (int rep = 0; rep < 5; ++rep) {
            auto fx = ComponentRegistry::createSoundEffect("amp");
            if (!fx || !fx->init(params, rate)) { std::printf("init failed\n"); return 1; }
            std::vector<float> buf = x;
            auto t0 = std::chrono::high_resolution_clock::now();
            for (size_t pos = 0; pos < N; pos += (size_t)block) fx->process(&buf[2 * pos], std::min<size_t>(block, N - pos));
            best = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::high_resolution_clock::now() - t0).count());
            h = fnv(buf);
        }
        if (!c.key) base = best;
        std::printf("%-28s %10.2f %12.2f   %016llx%s\n", c.what, best, 100.0 * best / (1000.0 * seconds),
                    (unsigned long long)h, c.key ? "" : "  <- reference");
        if (c.key) std::printf("%-28s %10.2f  (this section's cost)\n", "", base - best);
    }
    return 0;
}

// --latency [rate] [block]: how much delay each sound effect adds, measured.
// White noise in, effect, cross-correlation of output vs input -> the lag of
// the strongest match = the effect's delay (works through nonlinear stages
// too: the dry signal's shape still dominates the correlation). Also reports
// CPU time per second of audio. Real-time rules: same block size the audio
// API would use.
static int latencyTest(int rate, int block) {
    struct Item { std::string name; std::unique_ptr<ISoundEffect> fx; };
    std::vector<Item> items;
    auto add = [&](const std::string& name, std::unique_ptr<ISoundEffect> fx, std::map<std::string, std::string> params) {
        if (fx && fx->init(params, rate)) items.push_back({ name, std::move(fx) });
        else std::printf("%-34s init FAILED\n", name.c_str());
    };
    add("amp (defaults)",             ComponentRegistry::createSoundEffect("amp"),   { {"open_ui", "0"} });
    add("amp (oversample off)",       ComponentRegistry::createSoundEffect("amp"),   { {"open_ui", "0"}, {"oversample", "1"} });
    add("water",                      ComponentRegistry::createSoundEffect("water"), { {"open_ui", "0"} });
    {   // cabinet with a delta IR: measures the convolver itself (a real IR adds its own mic distance on top)
        const std::string ir = (std::filesystem::temp_directory_path() / "lepp_delta_ir.wav").string();
        std::vector<float> d(512, 0.0f); d[0] = 1.0f;
        drwav_data_format f{}; f.container = drwav_container_riff; f.format = DR_WAVE_FORMAT_IEEE_FLOAT;
        f.channels = 1; f.sampleRate = (drwav_uint32)rate; f.bitsPerSample = 32;
        drwav w; if (drwav_init_file_write(&w, ir.c_str(), &f, nullptr)) { drwav_write_pcm_frames(&w, d.size(), d.data()); drwav_uninit(&w); }
        add("cabinet (delta IR)",     ComponentRegistry::createSoundEffect("cabinet"), { {"ir_path", ir} });
    }
    {
        const char* path = "C:/Program Files/Common Files/VST3/Audified/GK Amplification 3 LE.vst3";
        auto scan = LEPP_VST3::scanAndClassify(path);
        for (auto& c : scan.classes) if (c.kind == LEPP_VST3::PluginKind::Effect) {
            auto fx = ComponentRegistry::createVst3SoundEffect(path, c, rate);
            if (fx) items.push_back({ "VST3 " + c.name, std::move(fx) });
            else std::printf("%-34s load FAILED\n", c.name.c_str());
            break;
        }
    }

    const size_t N = (size_t)rate * 2;
    std::vector<float> x(N);
    uint32_t seed = 12345;
    for (auto& v : x) { seed = seed * 1664525u + 1013904223u; v = 0.05f * ((float)(seed >> 8) / 8388608.0f - 1.0f); }
    std::printf("effect delay @ %d Hz, %d-frame blocks (noise cross-correlation)\n", rate, block);
    std::printf("%-34s %8s %9s %8s %12s\n", "effect", "samples", "ms", "corr", "CPU %% core");
    for (auto& it : items) {
        std::vector<float> buf(2 * N);
        for (size_t i = 0; i < N; ++i) buf[2 * i] = buf[2 * i + 1] = x[i];
        auto t0 = std::chrono::high_resolution_clock::now();
        for (size_t p = 0; p < N; p += (size_t)block) it.fx->process(&buf[2 * p], std::min<size_t>(block, N - p));
        const double sec = std::chrono::duration<double>(std::chrono::high_resolution_clock::now() - t0).count();
        // normalised cross-correlation, lags 0..maxLag, over the steady second half
        const size_t s0 = N / 2, len = N / 2 - 6000, maxLag = 4800;
        double ex = 0, ey = 0;
        for (size_t i = 0; i < len; ++i) { ex += (double)x[s0 + i] * x[s0 + i]; }
        int best = 0; double bestC = 0;
        for (size_t lag = 0; lag <= maxLag; ++lag) {
            double c = 0; ey = 0;
            for (size_t i = 0; i < len; ++i) { const double y = buf[2 * (s0 + i + lag)]; c += (double)x[s0 + i] * y; ey += y * y; }
            c = (ex > 0 && ey > 0) ? std::fabs(c) / std::sqrt(ex * ey) : 0;
            if (c > bestC) { bestC = c; best = (int)lag; }
        }
        std::printf("%-34s %8d %9.3f %8.3f %12.3f\n", it.name.c_str(), best, 1000.0 * best / rate, bestC, 100.0 * sec / 2.0);
    }
    return 0;
}

int main(int argc, char** argv) {
    { char t[MAX_PATH] = {}; GetTempPathA(MAX_PATH, t); const std::string d = std::string(t) + "LEPP_test_settings"; _putenv_s("LEPP_SETTINGS_DIR", d.c_str()); }   // the tests never touch the real amp settings
    if (argc < 2) { std::fprintf(stderr, "usage: ab_render <outdir> [repeats] | --stress | --score notes.csv out.wav [engine] [seconds]\n"); return 2; }
    std::filesystem::path outDir = argv[1];
    int repeats = argc > 2 ? std::atoi(argv[2]) : 7;
    if (outDir != "--stress" && outDir != "--midivst3" && outDir != "--score" && outDir != "--latency" && outDir != "--ampprofile" && outDir != "--amptoggle" && outDir != "--ampeq" && outDir != "--clipmix" && outDir != "--cardjitter" && outDir != "--torture" && outDir != "--srcquality" && outDir != "--inputmaster" && outDir != "--noisecheck" && outDir != "--eqfile" && outDir != "--eqshot" && outDir != "--identity" && outDir != "--exporttest" && outDir != "--filesrc" && outDir != "--island" && outDir != "--latencies" && outDir != "--safety" && outDir != "--vst3rate" && outDir != "--guitarhd" && outDir != "--devfollow" && outDir != "--shadowfx" && outDir != "--ratechain" && outDir != "--adaptive") std::filesystem::create_directories(outDir);

    char exe[MAX_PATH]; GetModuleFileNameA(nullptr, exe, MAX_PATH);
    std::filesystem::path root = std::filesystem::path(exe).parent_path();
    for (int i = 0; i < 6 && !std::filesystem::exists(root / "config.json"); ++i) root = root.parent_path();
    LoadConfiguration((root / "config.json").string());
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);

    ComponentRegistry::registerAudioAPI("Offline", [] { return std::make_unique<OfflineAudioAPI>(); });

    const std::string toLeppew = "Keyboard/MIDI \xE2\x86\x92 LEPPEW";
    const std::string toSf     = "Keyboard/MIDI \xE2\x86\x92 SoundFont";
    if (argc > 5 && std::string(argv[1]) == "--midivst3") return renderMidiVst3(argv[2], argv[3], argv[4], argv[5], argc > 6 ? std::atof(argv[6]) : 0.0, argc > 7 ? std::atoi(argv[7]) : 0);
    if (argc > 2 && std::string(argv[1]) == "--guitar") return renderGuitarLine(argv[2]);
    if (argc > 1 && std::string(argv[1]) == "--ratechain") return rateChain();
    if (argc > 1 && std::string(argv[1]) == "--adaptive") return adaptiveBus();
    if (argc > 1 && std::string(argv[1]) == "--stress") return stressTest();
    if (argc > 1 && std::string(argv[1]) == "--amptoggle") return ampToggle();
    if (argc > 1 && std::string(argv[1]) == "--ampeq") return ampEq();
    if (argc > 1 && std::string(argv[1]) == "--clipmix") return clipMix();
    if (argc > 1 && std::string(argv[1]) == "--cardjitter") return cardJitter();
    if (argc > 1 && std::string(argv[1]) == "--torture") return torture(argc > 2 ? std::atof(argv[2]) : 1.0);
    if (argc > 1 && std::string(argv[1]) == "--srcquality") return srcQuality();
    if (argc > 1 && std::string(argv[1]) == "--inputmaster") return inputMaster();
    if (argc > 2 && std::string(argv[1]) == "--noisecheck") return noiseCheck(argv[2]);
    if (argc > 3 && std::string(argv[1]) == "--eqfile") return eqFile(argc, argv);
    if (argc > 2 && std::string(argv[1]) == "--eqshot") return eqShot(argc, argv);
    if (argc > 1 && std::string(argv[1]) == "--identity") return identityCheck();
    if (argc > 2 && std::string(argv[1]) == "--exporttest") return exportTest(argv[2]);
    if (argc > 1 && std::string(argv[1]) == "--filesrc") return fileSrc();
    if (argc > 1 && std::string(argv[1]) == "--island") return islandTest();
    if (argc > 1 && std::string(argv[1]) == "--latencies") return converterLatencies();
    if (argc > 1 && std::string(argv[1]) == "--safety") return safetyTest();
    if (argc > 1 && std::string(argv[1]) == "--vst3rate") return vst3RateTest();
    if (argc > 1 && std::string(argv[1]) == "--devfollow") return devFollow();
    if (argc > 1 && std::string(argv[1]) == "--shadowfx") return shadowFx();
    if (argc > 2 && std::string(argv[1]) == "--guitarhd") return guitarHd(argv[2], argc > 3 ? std::atoi(argv[3]) : 192000);
    if (argc > 1 && std::string(argv[1]) == "--ampprofile")
        return ampProfile(argc > 2 ? std::atoi(argv[2]) : 48000, argc > 3 ? std::atoi(argv[3]) : 64, argc > 4 ? std::atof(argv[4]) : 10.0);
    if (argc > 1 && std::string(argv[1]) == "--latency")
        return latencyTest(argc > 2 ? std::atoi(argv[2]) : 48000, argc > 3 ? std::atoi(argv[3]) : 64);
    if (argc > 3 && std::string(argv[1]) == "--score")
        return renderScore(argv[2], argv[3], argc > 4 ? argv[4] : "SoundFontEngine", argc > 5 ? std::atof(argv[5]) : 23.0);
    std::vector<Case> cases = {
        {"LEPPEW",             "LEPPEW",             toLeppew, ""},
        {"Maximilian",         "Maximilian",         toLeppew, ""},
        {"SoundFontEngine",    "SoundFontEngine",    toSf,     ""},
        {"DrumEngine",         "DrumEngine",         toLeppew, ""},
        {"GuitarStringEngine", "GuitarStringEngine", "None",   "", true},
        // A failed engine swap (an engine that cannot be created; SoundFont used to fail here
        // before the .sf2 shipped with the repo) must leave the previous
        // engine playing -- it used to install the dead engine: silence.
        {"LEPPEW_after_failed_swap", "LEPPEW", toLeppew, "", false, "NoSuchEngine"},
        {"TestTone",           "TestTone",           toLeppew, ""},
        {"GuitarString_after_failed_swap", "GuitarStringEngine", "None", "", true, "NoSuchEngine"},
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
