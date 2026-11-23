// recording_tests.cpp -- offline checks for the looper, the WAV writer and the
// amp's anti-aliasing. No audio device: process() is driven directly with
// known signals, so every check is exact and repeatable.
//
//   recording_tests.exe            run everything, exit code = failures
#define NOMINMAX
#include <windows.h>
#include <cstdio>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>
#include <filesystem>
#include <thread>
#include <chrono>
#include <fftw3.h>
#include <algorithm>
#include <cstdlib>
#include "Looper.h"
#include "WavFormat.h"
#include "AmpEffect.h"
#include "CoreSynthesisBridge.h"
#include "ENGINES_PARAMS.h"
#include "Studio.h"
#include "EqEffect.h"
#include "MidiDeck.h"
#include <tlhelp32.h>
#include <map>
#include <memory>

using lepp_rec::Looper;
static int g_fail = 0;
#define CHECK(cond, ...) do { if (cond) { std::printf("  ok    "); std::printf(__VA_ARGS__); std::printf("\n"); } \
                              else { ++g_fail; std::printf("  FAIL  "); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

// A QPC time far in the future: the looper clamps it to "now" = the start of
// the next processed block, which makes press placement exact and testable.
static const int64_t kNow = INT64_MAX / 4;
static const int SR = 48000, BLOCK = 256;

// Distinct, non-repeating test signal: every frame is recognisable.
static float sig(long long f, int ch) { return 0.5f * std::sin(0.0137 * f + ch) * (0.6f + 0.4f * std::sin(0.00071 * f)); }

struct Rig {
    Looper lp;
    long long frame = 0;
    std::vector<float> buf = std::vector<float>(2 * BLOCK);
    // Runs one block: input = sig() (or silence), returns the looper's output.
    const std::vector<float>& block(bool silentInput = false, float constIn = 0.0f) {
        for (int i = 0; i < BLOCK; ++i)
            for (int c = 0; c < 2; ++c)
                buf[2 * i + c] = silentInput ? constIn : sig(frame + i, c);
        lp.process(buf.data(), BLOCK, frame, SR);
        frame += BLOCK;
        return buf;
    }
    void waitWorker() { std::this_thread::sleep_for(std::chrono::milliseconds(40)); }
};

static void testLoopLengthAndPlayback() {
    std::printf("looper: length, playback, seam, overdub, undo\n");
    Rig r;
    r.lp.setLatencyFrames(0);
    r.waitWorker();
    for (int b = 0; b < 4; ++b) r.block();
    const long long recStart = r.frame;
    r.lp.press(kNow);                                   // -> Recording, at recStart
    for (int b = 0; b < 100; ++b) r.block();            // 100 blocks = 25600 frames
    const long long closeAt = r.frame;
    r.lp.press(kNow);                                   // -> Playing
    r.block(true);                                      // first block of playback, silent input
    CHECK(r.lp.state() == Looper::State::Playing, "state is Playing after the second press");
    CHECK(r.lp.loopLength() == closeAt - recStart, "loop length exact: %lld frames (expected %lld)",
          r.lp.loopLength(), closeAt - recStart);

    // With silent input, output = loop. Past the start-up fade-in, the loop
    // must be the recorded input, bit for bit.
    const long long L = r.lp.loopLength();
    const long long xf = (long long)(0.005 * SR);
    int bad = 0; long long checked = 0;
    for (int b = 0; b < 50; ++b) {
        const long long f0 = r.frame;
        const auto& out = r.block(true);
        for (int i = 0; i < BLOCK; ++i) {
            const long long f = f0 + i, p = (f - recStart) % L;
            if (f < closeAt + xf) continue;              // start-up fade
            if (f >= recStart + 2 * L && p < xf) continue;   // seam crossfade region
            ++checked;
            if (out[2 * i] != sig(recStart + p, 0) || out[2 * i + 1] != sig(recStart + p, 1)) ++bad;
        }
    }
    CHECK(bad == 0 && checked > 10000, "playback is the recorded take, bit-exact (%lld frames checked, %d wrong)", checked, bad);

    // Seam: across the wrap the output must be continuous (no click). Measure
    // the largest sample-to-sample jump there vs. the signal's own maximum.
    while ((r.frame - recStart) % L > L - 4 * BLOCK || (r.frame - recStart) % L < L / 2) r.block(true);
    float prev = 0.0f, maxJumpSeam = 0.0f; bool havePrev = false;
    for (int b = 0; b < 8; ++b) {
        const long long f0 = r.frame;
        const auto& out = r.block(true);
        for (int i = 0; i < BLOCK; ++i) {
            const long long p = (f0 + i - recStart) % L;
            if (havePrev && (p < 64 || p > L - 64)) maxJumpSeam = std::max(maxJumpSeam, std::fabs(out[2 * i] - prev));
            prev = out[2 * i]; havePrev = true;
        }
    }
    float maxStep = 0.0f;
    for (long long f = 1; f < 200000; ++f) maxStep = std::max(maxStep, std::fabs(sig(f, 0) - sig(f - 1, 0)));
    CHECK(maxJumpSeam <= 1.5f * maxStep, "seam is click-free: max jump %.5f (signal's own max step %.5f)", maxJumpSeam, maxStep);

    // Overdub one full pass of a constant, then punch out.
    r.waitWorker();                                     // spare layer gets prepared
    r.lp.press(kNow);                                   // -> Overdubbing (as soon as the spare is ready)
    for (int b = 0; b < (int)(L / BLOCK) - 2; ++b) r.block(true, 0.125f);   // just under one pass: no region dubbed twice
    CHECK(r.lp.state() == Looper::State::Overdubbing, "overdub engaged");
    r.lp.press(kNow);                                   // -> Playing
    for (int b = 0; b < 4; ++b) r.block(true);
    CHECK(r.lp.layerCount() == 2, "two layers after one overdub (got %d)", r.lp.layerCount());

    // Undo: output must equal the base layer again, bit for bit.
    auto capture = [&](std::vector<float>& dst, int blocks) {
        dst.clear();
        for (int b = 0; b < blocks; ++b) { const auto& o = r.block(true); dst.insert(dst.end(), o.begin(), o.end()); }
    };
    // align to loop start so captures are comparable
    while ((r.frame - recStart) % L >= BLOCK) r.block(true);
    std::vector<float> withDub, afterUndo, afterRedo;
    const long long phase = (r.frame - recStart) % L;
    capture(withDub, 20);
    r.lp.undo();
    while ((r.frame - recStart) % L != phase) r.block(true);
    capture(afterUndo, 20);
    double diffDub = 0, diffBase = 0;
    int mism = 0;
    for (size_t k = 0; k < afterUndo.size(); ++k) {
        const long long f = (long long)(k / 2);
        const long long p = (phase + f) % L;
        const float base = sig(recStart + p, (int)(k % 2));
        if (p < xf) continue;
        diffDub = std::max(diffDub, (double)std::fabs(withDub[k] - afterUndo[k]));
        diffBase = std::max(diffBase, (double)std::fabs(afterUndo[k] - base));
        if (afterUndo[k] != base) ++mism;
    }
    CHECK(r.lp.layerCount() == 1 && mism == 0, "undo restores the base loop bit-exact (%d mismatches)", mism);
    CHECK(diffDub > 0.1, "the overdub was audible before undo (max diff %.3f)", diffDub);
    r.lp.redo();
    while ((r.frame - recStart) % L != phase) r.block(true);
    capture(afterRedo, 20);
    int redoMism = 0;
    for (size_t k = 0; k < withDub.size(); ++k) if (withDub[k] != afterRedo[k]) ++redoMism;
    CHECK(redoMism == 0, "redo brings the overdub back bit-exact (%d mismatches)", redoMism);

    // Export: one loop length, readable, matches playback (32-bit float).
    const std::string path = (std::filesystem::temp_directory_path() / "lepp_loop_test.wav").string();
    CHECK(r.lp.exportLoop(path, lepp_rec::SampleFormat::Float32), "loop exported");
    unsigned int ch = 0, rate = 0; drwav_uint64 n = 0;
    float* data = drwav_open_file_and_read_pcm_frames_f32(path.c_str(), &ch, &rate, &n, nullptr);
    CHECK(data && (long long)n == L && ch == 2 && (int)rate == SR, "export is %llu frames, %u ch, %u Hz", (unsigned long long)n, ch, rate);
    if (data) {
        int em = 0;
        for (long long p = xf; p < L; ++p)
            for (int c = 0; c < 2; ++c) {
                float dub = 0.125f;   // the layer holds the constant wherever the punch was fully in
                const float got = data[2 * p + c] - sig(recStart + p, c);
                if (std::fabs(got - dub) > 1e-6f && std::fabs(got) > 1e-6f) ++em;
            }
        CHECK(em < (int)(L / 20), "export = base + overdub layer (%d frames outside punch ramps)", em);
        drwav_free(data, nullptr);
    }
    r.lp.clear();
    r.block(true);
    CHECK(r.lp.state() == Looper::State::Empty && r.lp.loopLength() == 0, "clear empties the looper");
}

static void testWavFormats() {
    std::printf("wav: every format reads back within its resolution\n");
    const int N = 48000;
    std::vector<float> src(2 * N);
    for (int i = 0; i < N; ++i) { src[2 * i] = sig(i, 0); src[2 * i + 1] = sig(i, 1); }
    struct F { lepp_rec::SampleFormat f; double tol; } fs[] = {
        { lepp_rec::SampleFormat::PCM16, 2.0 / 32767 }, { lepp_rec::SampleFormat::PCM24, 2.0 / 8388607 },
        { lepp_rec::SampleFormat::PCM32, 1e-7 }, { lepp_rec::SampleFormat::Float32, 0.0 },
        { lepp_rec::SampleFormat::Float64, 0.0 } };
    for (auto& t : fs) {
        const std::string path = (std::filesystem::temp_directory_path() / ("lepp_fmt_" + std::to_string((int)t.f) + ".wav")).string();
        drwav w; drwav_data_format df = lepp_rec::makeDrwavFormat(t.f, 2, SR);
        drwav_init_file_write(&w, path.c_str(), &df, nullptr);
        lepp_rec::WavConverter conv(t.f);
        for (int off = 0; off < N; off += 1000) conv.write(&w, src.data() + 2 * off, std::min(1000, N - off), 2);
        drwav_uninit(&w);
        unsigned int ch = 0, rate = 0; drwav_uint64 n = 0;
        double maxErr = 1.0;
        if (t.f == lepp_rec::SampleFormat::Float64) {
            drwav r; if (drwav_init_file(&r, path.c_str(), nullptr)) {
                std::vector<double> d((size_t)r.totalPCMFrameCount * 2);
                drwav_read_raw(&r, d.size() * 8, d.data()); n = r.totalPCMFrameCount; ch = r.channels; rate = r.sampleRate;
                maxErr = 0; for (size_t k = 0; k < d.size(); ++k) maxErr = std::max(maxErr, std::fabs(d[k] - (double)src[k]));
                drwav_uninit(&r);
            }
        } else if (float* d = drwav_open_file_and_read_pcm_frames_f32(path.c_str(), &ch, &rate, &n, nullptr)) {
            maxErr = 0; for (size_t k = 0; k < (size_t)n * 2; ++k) maxErr = std::max(maxErr, (double)std::fabs(d[k] - src[k]));
            drwav_free(d, nullptr);
        }
        CHECK((int)n == N && ch == 2 && maxErr <= t.tol, "%-12s %d frames, max error %.3g (limit %.3g)",
              lepp_rec::formatName(t.f), (int)n, maxErr, t.tol);
    }
}

// Aliasing: drive the amp hard with a pure tone and measure the energy that
// is NOT at a harmonic of it. Everything else is aliasing (or noise).
static double aliasDb(int oversample, double f0) {
    AmpEffect amp;
    std::map<std::string, std::string> p = {
        { "amp_model", "hi_gain" }, { "drive", "8.0" }, { "master", "8.0" }, { "cabinet_on", "0" },
        { "oversample", std::to_string(oversample) }, { "output_volume", "0.5" },
        // Only the distortion core: the time-based effects (tremolo LFO,
        // delay, reverb tails) make non-harmonic energy of their own.
        { "mod_bypass", "0" }, { "delay_bypass", "0" }, { "reverb_bypass", "0" }, { "comp_bypass", "0" } };
    amp.init(p, SR);
    const int N = 1 << 16, warm = SR / 2;
    std::vector<float> buf(2 * 512);
    std::vector<float> out; out.reserve(N);
    long long f = 0;
    while ((int)out.size() < N) {
        for (int i = 0; i < 512; ++i, ++f) buf[2 * i] = buf[2 * i + 1] = 0.5f * (float)std::sin(2.0 * 3.141592653589793 * f0 * f / SR);
        amp.process(buf.data(), 512);
        if (f > warm) for (int i = 0; i < 512 && (int)out.size() < N; ++i) out.push_back(buf[2 * i]);
    }
    // Blackman-Harris window, power spectrum.
    std::vector<float> in(N); fftwf_complex* spec = fftwf_alloc_complex(N / 2 + 1);
    for (int i = 0; i < N; ++i) {
        const double a = 2 * 3.141592653589793 * i / (N - 1);
        in[i] = out[i] * (float)(0.35875 - 0.48829 * std::cos(a) + 0.14128 * std::cos(2 * a) - 0.01168 * std::cos(3 * a));
    }
    fftwf_plan plan = fftwf_plan_dft_r2c_1d(N, in.data(), spec, FFTW_ESTIMATE);
    fftwf_execute(plan);
    double harm = 0, alias = 0;
    const double binHz = (double)SR / N;
    for (int k = 2; k <= N / 2; ++k) {
        const double hz = k * binHz;
        if (hz < 20.0) continue;
        const double pw = (double)spec[k][0] * spec[k][0] + (double)spec[k][1] * spec[k][1];
        const double h = hz / f0;
        const bool isHarm = std::fabs(h - std::round(h)) * f0 < 6 * binHz;   // within the window's main lobe
        (isHarm ? harm : alias) += pw;
    }
    if (std::getenv("ALIAS_DEBUG")) {
        std::vector<std::pair<double,double>> top;
        for (int k = 2; k <= N / 2; ++k) {
            const double hz = k * binHz, h = hz / f0;
            if (std::fabs(h - std::round(h)) * f0 < 6 * binHz) continue;
            top.push_back({ (double)spec[k][0] * spec[k][0] + (double)spec[k][1] * spec[k][1], hz });
        }
        std::sort(top.rbegin(), top.rend());
        std::printf("        os=%d top non-harmonic bins:", oversample);
        for (int i = 0; i < 6 && i < (int)top.size(); ++i) std::printf(" %.1fHz(%.0fdB)", top[i].second, 10 * std::log10(top[i].first / std::max(harm, 1e-30)));
        std::printf("\n");
    }
    fftwf_destroy_plan(plan); fftwf_free(spec);
    return 10.0 * std::log10(std::max(alias, 1e-30) / std::max(harm, 1e-30));
}

// CPU: seconds of audio rendered per second of wall time, one core.
static double ampSpeed(int oversample) {
    AmpEffect amp;
    std::map<std::string, std::string> p = { { "amp_model", "hi_gain" }, { "drive", "8.0" }, { "oversample", std::to_string(oversample) } };
    amp.init(p, SR);
    std::vector<float> buf(2 * 256);
    const int blocks = SR * 10 / 256;
    const auto t0 = std::chrono::steady_clock::now();
    long long f = 0;
    for (int b = 0; b < blocks; ++b) {
        for (int i = 0; i < 256; ++i, ++f) buf[2 * i] = buf[2 * i + 1] = 0.4f * (float)std::sin(0.05 * f);
        amp.process(buf.data(), 256);
    }
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    return (blocks * 256.0 / SR) / s;
}

static void testAmpAliasing() {
    std::printf("amp: speed (x real time, one core): 1x %.0f   2x %.0f   4x %.0f   8x %.0f   16x %.0f\n",
                ampSpeed(1), ampSpeed(2), ampSpeed(4), ampSpeed(8), ampSpeed(16));
    std::printf("amp: aliasing (non-harmonic energy vs harmonic energy, hi_gain, drive 8, no cab)\n");
    const double tones[] = { 1244.5, 2489.0, 4978.0 };   // D#6, D#7, D#8 -- high notes alias the most
    for (double t : tones) {
        const double a1 = aliasDb(1, t), a2 = aliasDb(2, t), a4 = aliasDb(4, t), a8 = aliasDb(8, t), a16 = aliasDb(16, t);
        std::printf("        %7.1f Hz :  1x %6.1f   2x %6.1f   4x %6.1f   8x %6.1f   16x %6.1f dB\n", t, a1, a2, a4, a8, a16);
        CHECK(a4 < a1 - 10.0, "4x is at least 10 dB cleaner than no oversampling at %.0f Hz", t);
    }
}

// The half-band filters on their own: an identity round trip (up, then down)
// must return the input delayed, and the upsampler's image must be gone.
static void testHalfBand() {
    std::printf("antialias: half-band oversampler\n");
    {   // 2x: one stage, the round trip is a whole number of samples
        aa::OversamplerN os; os.init(2);
        const int N = 1 << 15;
        std::vector<float> in(N), out(N);
        for (int i = 0; i < N; ++i) in[i] = 0.5f * (float)std::sin(2 * 3.141592653589793 * 3000.0 * i / SR);
        for (int i = 0; i < N; ++i) out[i] = os.process(in[i], [](float u) { return u; });
        int bestD = 0; double bestE = 1e30;
        for (int d = 0; d < 200; ++d) {
            double e = 0; for (int i = 4000; i < N; ++i) e += std::fabs(out[i] - in[i - d]);
            if (e < bestE) { bestE = e; bestD = d; }
        }
        double maxErr = 0; for (int i = 4000; i < N; ++i) maxErr = std::max(maxErr, (double)std::fabs(out[i] - in[i - bestD]));
        CHECK(maxErr < 1e-3, "2x round trip = input delayed %d samples (reported %d), max error %.2g", bestD, os.latency(), maxErr);
    }
    // Every factor: flat passband. Later stages add a fractional delay (a
    // constant group delay, inaudible), so compare levels, not samples.
    for (int factor : { 2, 4, 8, 16 }) {
        double worst = 0;
        for (double hz : { 100.8, 1000.8, 5001.6, 9998.4, 18000.0 }) {   // whole cycles in 20000 samples
            aa::OversamplerN os; os.init(factor);
            double ein = 0, eout = 0;
            for (int i = 0; i < 24000; ++i) {
                const float x = 0.5f * (float)std::sin(2 * 3.141592653589793 * hz * i / SR);
                const float y = os.process(x, [](float u) { return u; });
                if (i >= 4000) { ein += (double)x * x; eout += (double)y * y; }
            }
            worst = std::max(worst, std::fabs(10 * std::log10(eout / ein)));
        }
        CHECK(worst < 0.01, "%2dx passband flat to 18 kHz: worst deviation %.4f dB", factor, worst);
    }
    // Image rejection: upsample a 20 kHz tone with one stage, look at 28 kHz.
    aa::HalfBandFIR hb; hb.design(0.90, 100.0);
    const int N = 1 << 16;
    std::vector<float> up(N);
    for (int i = 0; i < N / 2; ++i) {
        float a, b; hb.up(0.5f * (float)std::sin(2 * 3.141592653589793 * 20000.0 * i / SR), a, b);
        up[2 * i] = a; up[2 * i + 1] = b;
    }
    fftwf_complex* spec = fftwf_alloc_complex(N / 2 + 1);
    std::vector<float> w(N);
    for (int i = 0; i < N; ++i) { const double ph = 2 * 3.141592653589793 * i / (N - 1);
        w[i] = up[i] * (float)(0.35875 - 0.48829 * std::cos(ph) + 0.14128 * std::cos(2 * ph) - 0.01168 * std::cos(3 * ph)); }
    fftwf_plan pl = fftwf_plan_dft_r2c_1d(N, w.data(), spec, FFTW_ESTIMATE); fftwf_execute(pl);
    auto peakNear = [&](double hz) { double m = 0; const int c = (int)std::lround(hz / (2.0 * SR) * N);
        for (int k = c - 8; k <= c + 8; ++k) m = std::max(m, (double)spec[k][0] * spec[k][0] + (double)spec[k][1] * spec[k][1]); return m; };
    const double rej = 10 * std::log10(peakNear(28000.0) / peakNear(20000.0));
    fftwf_destroy_plan(pl); fftwf_free(spec);
    CHECK(rej < -90.0, "image of a 20 kHz tone at 28 kHz: %.1f dB", rej);

    // Minimum-phase (polyphase IIR) stages: same checks.
    {
        aa::HalfBandIIR iir; iir.design(100.0, 0.05);
        std::vector<float> u2(N);
        for (int i = 0; i < N / 2; ++i) {
            float a, b; iir.up(0.5f * (float)std::sin(2 * 3.141592653589793 * 20000.0 * i / SR), a, b);
            u2[2 * i] = a; u2[2 * i + 1] = b;
        }
        fftwf_complex* sp2 = fftwf_alloc_complex(N / 2 + 1);
        for (int i = 0; i < N; ++i) { const double ph = 2 * 3.141592653589793 * i / (N - 1);
            w[i] = u2[i] * (float)(0.35875 - 0.48829 * std::cos(ph) + 0.14128 * std::cos(2 * ph) - 0.01168 * std::cos(3 * ph)); }
        fftwf_plan p2 = fftwf_plan_dft_r2c_1d(N, w.data(), sp2, FFTW_ESTIMATE); fftwf_execute(p2);
        auto near2 = [&](double hz) { double m = 0; const int c = (int)std::lround(hz / (2.0 * SR) * N);
            for (int k = c - 8; k <= c + 8; ++k) m = std::max(m, (double)sp2[k][0] * sp2[k][0] + (double)sp2[k][1] * sp2[k][1]); return m; };
        const double rej2 = 10 * std::log10(near2(28000.0) / near2(20000.0));
        fftwf_destroy_plan(p2); fftwf_free(sp2);
        CHECK(rej2 < -90.0, "min-phase: image of 20 kHz at 28 kHz: %.1f dB (%d allpass coefficients)", rej2, iir.coefCount());
    }
    for (int factor : { 2, 4, 8 }) {
        double worst = 0;
        for (double hz : { 100.8, 1000.8, 5001.6, 9998.4, 18000.0 }) {
            aa::OversamplerN os; os.init(factor, 100.0, true);
            double ein = 0, eout = 0;
            for (int i = 0; i < 24000; ++i) {
                const float x = 0.5f * (float)std::sin(2 * 3.141592653589793 * hz * i / SR);
                const float y = os.process(x, [](float u) { return u; });
                if (i >= 4000) { ein += (double)x * x; eout += (double)y * y; }
            }
            worst = std::max(worst, std::fabs(10 * std::log10(eout / ein)));
        }
        CHECK(worst < 0.01, "min-phase %dx passband flat to 18 kHz: worst deviation %.4f dB", factor, worst);
    }
    // Delay at 200 Hz (period 240 samples, so the fit is unambiguous): linear vs minimum phase, 8x.
    for (bool mp : { false, true }) {
        aa::OversamplerN os; os.init(8, 100.0, mp);
        const int M = 16000;
        std::vector<float> x(M), y(M);
        for (int i = 0; i < M; ++i) { x[i] = (float)std::sin(2 * 3.141592653589793 * 200.0 * i / SR); y[i] = os.process(x[i], [](float u) { return u; }); }
        // phase of y relative to x at 1 kHz -> delay in samples (+ whole periods by search)
        double bestD = 0, bestE = 1e30;
        for (double d = 0; d < 120; d += 0.05) {
            double e = 0;
            for (int i = 4000; i < M; i += 7) { const double ref = std::sin(2 * 3.141592653589793 * 200.0 * (i - d) / SR); e += (y[i] - ref) * (y[i] - ref); }
            if (e < bestE) { bestE = e; bestD = d; }
        }
        std::printf("        8x %s phase: delay at 200 Hz = %.2f samples (%.3f ms)\n", mp ? "minimum" : "linear ", bestD, bestD * 1000.0 / SR);
        if (mp) CHECK(bestD < 10.0, "min-phase 8x adds under 10 samples");
    }
}

// ── Engine groups, armed takes, stems, metronome, take playback ───────────
// A constant-output engine makes every expected sample exact.
class ConstEngine : public IMusicEngine {
public:
    explicit ConstEngine(float v) : m_v(v) {}
    bool init(const std::map<std::string, std::string>&) override { return true; }
    bool noteOn(const std::string&, std::optional<double>) override { return true; }
    void noteOff(const std::string&) override {}
    void renderBuffer(float* out, size_t frames, long long) override { for (size_t i = 0; i < frames * 2; ++i) out[i] = m_v; }
    void shutdown() override {}
    int getChannelCount() const override { return 1; }
    std::string getChannelName(int) const override { return "const"; }
    void setChannelPreset(int, int) override {}
    int getChannelPreset(int) const override { return 0; }
    void setChannelVolume(int, float) override {}
    float getChannelVolume(int) const override { return 1.0f; }
    void setChannelMute(int, bool) override {}
    bool getChannelMute(int) const override { return false; }
private:
    float m_v;
};

static std::vector<float> readWav(const std::string& path, unsigned& ch) {
    unsigned rate = 0; drwav_uint64 n = 0;
    float* d = drwav_open_file_and_read_pcm_frames_f32(path.c_str(), &ch, &rate, &n, nullptr);
    std::vector<float> v;
    if (d) { v.assign(d, d + n * ch); drwav_free(d, nullptr); }
    return v;
}

static void testStudio() {
    std::printf("\n[studio: engine groups, armed take, stems, metronome, take playback]\n");
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "lepp_studio_test";
    fs::remove_all(dir); fs::create_directories(dir);
    RECORDING_STORING_FOLDER = dir.string() + "\\";
    NOTES_RECORDING_STORING_FOLDER = dir.string() + "\\";

    const std::map<std::string, std::string> params = {{"sample_rate", std::to_string(SR)}};
    CoreSynthesisBridge mainB, pianoB;
    mainB.init(std::make_unique<ConstEngine>(0.1f), params);
    pianoB.init(std::make_unique<ConstEngine>(0.2f), params);
    lepp_rec::GroupMix mainMix, pianoMix;
    mainMix.name = "guitar"; pianoMix.name = "piano";
    mainB.setGroups(&mainMix, {{&pianoB, &pianoMix}});

    std::vector<float> buf(10000 * 2);
    auto render = [&](unsigned long frames) { mainB.render(buf.data(), frames); };
    auto all = [&](unsigned long frames, float v) {
        for (size_t i = 0; i < frames * 2; ++i) if (std::fabs(buf[i] - v) > 1e-5f) return false;
        return true;
    };

    render(BLOCK); render(BLOCK);   // the master limiter looks 1.5 ms ahead: the first block starts with that delay
    CHECK(all(BLOCK, 0.3f), "two groups play together: 0.1 + 0.2 = %.3f", buf[0]);
    render(10000);
    CHECK(all(10000, 0.3f), "a block larger than the group chunk (10000 frames) mixes completely");
    // faders glide (~5 ms, no zipper noise): let each change settle before reading the level
    auto settle = [&] { render(4000); };
    pianoMix.mute.store(true); settle(); render(BLOCK);
    CHECK(all(BLOCK, 0.1f), "mute on the piano group leaves the guitar (%.3f)", buf[0]);
    pianoMix.mute.store(false); pianoMix.solo.store(true); settle(); render(BLOCK);
    CHECK(all(BLOCK, 0.2f), "solo on the piano group silences the guitar (%.3f)", buf[0]);
    pianoMix.solo.store(false);
    mainMix.pan.store(-1.0f); settle(); render(BLOCK);
    CHECK(std::fabs(buf[0] - (0.1f * 1.41421356f + 0.2f)) < 1e-4f && std::fabs(buf[1] - 0.2f) < 1e-4f,
          "pan hard left: L %.4f R %.4f", buf[0], buf[1]);
    mainMix.pan.store(0.0f); settle();

    // Armed take: starts 1000 frames into the future, mid-block, with stems
    // and the metronome running (the click must not reach any file).
    lepp_rec::Metronome met;
    met.enabled.store(true); met.bpm.store(240.0f); met.anchorFrame.store(mainB.currentFrame());
    mainB.setMetronome(&met);
    const long long arm = mainB.currentFrame() + 1000;
    CHECK(mainB.startTake(lepp_rec::SampleFormat::Float32, arm, true), "take armed");
    long long rendered = 0;
    bool heardClick = false;
    while (mainB.currentFrame() < arm + 48000) {
        const long long before = mainB.currentFrame();
        render(BLOCK);
        for (int i = 0; i < BLOCK * 2; ++i) if (std::fabs(buf[i] - 0.3f) > 1e-3f) heardClick = true;
        if (before + BLOCK > arm) rendered += std::min<long long>(BLOCK, before + BLOCK - arm);
    }
    const std::string stamp = mainB.lastTakeStamp();
    mainB.stopRecording();
    CHECK(heardClick, "the click is heard on the output");

    std::string mixPath, stem1, stem2;
    for (auto& e : fs::directory_iterator(dir)) {
        const std::string n = e.path().filename().string();
        if (n.rfind(stamp + "_recording", 0) == 0 && e.path().extension() == ".wav") mixPath = e.path().string();
        if (n.rfind(stamp + "_stem1_guitar", 0) == 0) stem1 = e.path().string();
        if (n.rfind(stamp + "_stem2_piano", 0) == 0) stem2 = e.path().string();
    }
    unsigned ch = 0;
    auto mix = readWav(mixPath, ch);
    CHECK(!mix.empty() && (long long)mix.size() / 2 == rendered, "mix starts exactly at the armed frame: %lld frames (expected %lld)",
          (long long)mix.size() / 2, rendered);
    bool clean = !mix.empty();
    for (size_t i = 0; i < mix.size(); ++i) if (std::fabs(mix[i] - 0.3f) > 1e-6f) { clean = false; std::printf("        first wrong sample %zu of %zu: %.7f\n", i, mix.size(), mix[i]); break; }
    CHECK(clean, "mix holds both groups and NO click");
    auto s1 = readWav(stem1, ch), s2 = readWav(stem2, ch);
    bool s1ok = s1.size() == mix.size(), s2ok = s2.size() == mix.size();
    for (float s : s1) if (std::fabs(s - 0.1f) > 1e-6f) { s1ok = false; break; }
    for (float s : s2) if (std::fabs(s - 0.2f) > 1e-6f) { s2ok = false; break; }
    CHECK(s1ok, "stem 1 (guitar) is the guitar alone, same length (%zu samples)", s1.size());
    CHECK(s2ok, "stem 2 (piano) is the piano alone, same length (%zu samples)", s2.size());

    // Take playback adds the take on top of the live groups (and is not recorded).
    met.enabled.store(false);
    lepp_rec::TakePlayer player;
    std::string err;
    CHECK(player.loadFile(stem2, SR, err), "take loads for audition");
    mainB.setTakePlayer(&player);
    player.play();
    render(BLOCK); render(BLOCK);
    CHECK(all(BLOCK, 0.5f), "audition: live 0.3 + take 0.2 = %.3f", buf[0]);
    player.stop();

    // ── RAM takes: every stream captured into memory, armed mid-block ─────
    pianoB.setOwnMix(&pianoMix);
    lepp_rec::TakeRecorder rec;
    mainB.setTakeRecorder(&rec);
    auto startTake = [&](long long arm) {
        rec.mix.start("Mix", SR); mainMix.ram.start("guitar", SR); pianoMix.ram.start("piano", SR);
        rec.armFrame.store(arm); rec.active.store(true);
    };
    auto stopTake = [&]() {
        rec.active.store(false); mainB.syncWithAudio();
        return std::vector<std::shared_ptr<lepp_rec::Track>>{ rec.mix.stop(), mainMix.ram.stop(), pianoMix.ram.stop() };
    };
    auto constant = [](const lepp_rec::Track& t, float v) {
        for (size_t i = 0; i < t.frames; ++i) if (std::fabs(t.sample(i, 0) - v) > 1e-6f || std::fabs(t.sample(i, 1) - v) > 1e-6f) return false;
        return t.frames > 0;
    };
    long long ramArm = mainB.currentFrame() + 777;
    startTake(ramArm);
    long long expect = 0;
    for (int b = 0; b < 200; ++b) {
        const long long before = mainB.currentFrame();
        if (b == 50) pianoB.noteOn("C4", 0.9f, 0, std::nullopt, {});
        if (b == 60) pianoB.noteOff("C4", 0, {});
        render(BLOCK);
        if (before + BLOCK > ramArm) expect += std::min<long long>(BLOCK, before + BLOCK - ramArm);
    }
    auto take1 = stopTake();
    CHECK(take1[0] && (long long)take1[0]->frames == expect, "RAM take starts at the armed frame: %zu frames (expected %lld)", take1[0] ? take1[0]->frames : 0, expect);
    CHECK(constant(*take1[0], 0.3f) && constant(*take1[1], 0.1f) && constant(*take1[2], 0.2f),
          "RAM take: Mix = both, guitar track = guitar only, piano track = piano only");
    CHECK(take1[2]->notes.size() == 2 && take1[1]->notes.empty(), "the piano's notes are logged on the piano track only (%zu)", take1[2]->notes.size());
    CHECK(take1[0]->finished.load() && take1[0]->frames == take1[1]->frames && take1[1]->frames == take1[2]->frames, "all streams equally long and frozen");
    {
        std::vector<float> mn(64), mx(64);
        const int n = take1[0]->peaks(0, (long long)take1[0]->frames, 64, mn.data(), mx.data());
        CHECK(n == 64 && std::fabs(mx[10] - 0.3f) < 1e-6f, "waveform peaks read from RAM (%.3f)", mx[10]);
    }

    // Overdub "alone": the base (take 1's piano) is heard but NOT in the new Mix.
    player.setTracks({take1[2]});
    player.intoMode.store(0);   // heard only
    ramArm = mainB.currentFrame() + 300;
    player.startAt(ramArm);
    startTake(ramArm);
    bool heardBase = false;
    for (int b = 0; b < 40; ++b) { render(BLOCK); if (std::fabs(buf[2 * (BLOCK - 1)] - 0.5f) < 1e-5f) heardBase = true; }
    auto alone = stopTake();
    CHECK(heardBase && constant(*alone[0], 0.3f), "overdub ALONE: base heard (0.5 out), new Mix holds only the live 0.3");

    // Overdub "with base": the new Mix contains it, from its first frame.
    player.intoMode.store(1);   // every clip into the new Mix
    ramArm = mainB.currentFrame() + 300;
    player.startAt(ramArm);
    startTake(ramArm);
    for (int b = 0; b < 40; ++b) render(BLOCK);
    auto with = stopTake();
    CHECK(constant(*with[0], 0.5f) && constant(*with[2], 0.2f), "overdub WITH base: new Mix = live 0.3 + base 0.2; group tracks stay clean");
    player.stop();
    mainB.setTakeRecorder(nullptr);

    mainB.setTakePlayer(nullptr);
    mainB.setMetronome(nullptr);
    mainB.setGroups(nullptr, {});
    fs::remove_all(dir);
}

// ── Arrangement clips: offset, loop, mute, gain -- sample-exact ───────────
// A clip whose sample k holds the value k+1 shows exactly which clip frame
// lands on which output frame.
static std::shared_ptr<lepp_rec::Track> rampTrack(size_t n) {
    auto t = std::make_shared<lepp_rec::Track>();
    std::vector<float> d(n * 2);
    for (size_t i = 0; i < n; ++i) d[2 * i] = d[2 * i + 1] = (float)(i + 1);
    t->append(d.data(), n);
    t->finished.store(true);
    return t;
}
static void testClips() {
    std::printf("\n[arrangement: clip offset / loop / mute / gain, sample-exact]\n");
    lepp_rec::TakePlayer pl;
    auto a = std::make_shared<lepp_rec::Clip>(); a->track = rampTrack(100);
    pl.setClips({a});
    std::vector<float> out(2 * 64);
    auto run = [&](long long blockStart) { std::fill(out.begin(), out.end(), 0.0f); pl.begin(64, blockStart); pl.mix(out.data(), 64, true); pl.mix(out.data(), 64, false); pl.end(64); };

    // offset 10: frames 0..9 silent, frame 10 = clip frame 0 (value 1)
    a->offset.store(10); pl.play(); run(0);
    CHECK(out[2 * 9] == 0.0f && out[2 * 10] == 1.0f && out[2 * 63] == 54.0f, "offset 10: starts on output frame 10 (got %.0f at 10)", out[20]);
    // negative offset: the head is cut, frame 0 = clip frame 5
    a->offset.store(-5); pl.play(); run(0);
    CHECK(out[0] == 6.0f, "offset -5: first output frame is clip frame 5 (%.0f)", out[0]);
    // loop: 100-frame clip, second block wraps at frame 100
    a->offset.store(0); a->loop.store(true); pl.play(); run(0); run(64);
    CHECK(out[2 * 35] == 100.0f && out[2 * 36] == 1.0f, "loop wraps exactly: ...100, 1 (%.0f, %.0f)", out[70], out[72]);
    run(128); run(192);
    CHECK(pl.playing(), "a looping clip keeps playing past its end");
    // mute and gain
    a->loop.store(false); a->muted.store(true); pl.play(); run(0);
    CHECK(out[0] == 0.0f, "muted clip is silent");
    a->muted.store(false); a->gain.store(0.5f); pl.play(); run(0);
    CHECK(out[2 * 3] == 2.0f, "gain 0.5 halves it (%.1f)", out[6]);
    a->gain.store(1.0f);
    // two clips, one starting mid-block on the 2nd block; startAt delays timeline 0
    auto b = std::make_shared<lepp_rec::Clip>(); b->track = rampTrack(50); b->offset.store(70);
    pl.setClips({a, b});
    a->offset.store(0);
    pl.startAt(1000);
    run(960);   // timeline 0 = output frame 1000 = buf index 40
    CHECK(out[2 * 39] == 0.0f && out[2 * 40] == 1.0f, "startAt: timeline 0 lands on the armed frame (index 40 = %.0f)", out[80]);
    run(1024);  // timeline 24..87; b starts at 70 = index 46
    CHECK(out[2 * 46] == 71.0f + 1.0f && out[2 * 45] == 70.0f, "second clip joins at its offset: %.0f = a 71 + b 1", out[92]);
    // non-looping arrangement ends by itself
    pl.play(); for (int k = 0; k < 4; ++k) run(k * 64);
    CHECK(!pl.playing(), "playback stops after the last clip ends");
}

// Mixdown at arrangement offsets (Runtime) is exercised through the C ABI in
// tests/groups_smoke.py; here: the "WITH loops" take lines up at timeline 0.
static void testLoopsIntoTake() {
    std::printf("\n[arrangement under a take: recorded WITH the loops, aligned]\n");
    const std::map<std::string, std::string> params = {{"sample_rate", std::to_string(SR)}};
    CoreSynthesisBridge br;
    br.init(std::make_unique<ConstEngine>(0.0f), params);
    lepp_rec::GroupMix mm; br.setGroups(&mm, {});
    lepp_rec::TakePlayer pl;
    auto c = std::make_shared<lepp_rec::Clip>(); c->track = rampTrack(300); c->offset.store(20);
    pl.setClips({c});
    pl.intoMode.store(1);
    lepp_rec::TakeRecorder rec;
    br.setTakePlayer(&pl); br.setTakeRecorder(&rec);
    std::vector<float> buf(2 * BLOCK);
    for (int i = 0; i < 3; ++i) br.render(buf.data(), BLOCK);
    const long long arm = br.currentFrame() + 101;     // mid-block
    rec.mix.start("Mix", SR); rec.armFrame.store(arm); rec.active.store(true);
    pl.startAt(arm);
    for (int i = 0; i < 4; ++i) br.render(buf.data(), BLOCK);
    rec.active.store(false); br.syncWithAudio();
    auto t = rec.mix.stop();
    CHECK(t && t->frames > 330 && t->sample(19, 0) == 0.0f && t->sample(20, 0) == 1.0f && t->sample(319, 0) == 300.0f,
          "the take's frame 20 = the clip's first frame (clip at offset 20): %.0f", t ? t->sample(20, 0) : -1.0f);
    br.setTakePlayer(nullptr); br.setTakeRecorder(nullptr); br.setGroups(nullptr, {});
}

// ── Per-channel effects: the channels are rendered apart ──────────────────
class TwoChannelEngine : public ConstEngine {
public:
    TwoChannelEngine() : ConstEngine(0.3f) {}
    int getChannelCount() const override { return 2; }
    bool canRenderChannels() const override { return true; }
    bool renderChannels(float* const* outs, int n, size_t frames, long long) override {
        for (size_t i = 0; i < frames * 2; ++i) { outs[0][i] = 0.1f; if (n > 1) outs[1][i] = 0.2f; }
        return true;
    }
};
class GainFx : public ISoundEffect {
public:
    explicit GainFx(float g) : m_g(g) {}
    bool init(const std::map<std::string, std::string>&, int) override { return true; }
    bool init(const std::map<std::string, std::string>&) override { return true; }
    void process(float* b, size_t n) override { for (size_t i = 0; i < n * 2; ++i) b[i] *= m_g; }
    const char* name() const override { return "gain"; }
private:
    float m_g;
};
static void testChannelFx() {
    std::printf("\n[per-channel effects: channel 2 x2, then the group chain x0.5]\n");
    const std::map<std::string, std::string> params = {{"sample_rate", std::to_string(SR)}};
    CoreSynthesisBridge br;
    br.init(std::make_unique<TwoChannelEngine>(), params);
    std::vector<float> buf(2 * 5000);
    // the master limiter delays the output 1.5 ms (it looks ahead): each change is read a block later
    const size_t last = 2 * (BLOCK - 1);
    br.render(buf.data(), BLOCK); br.render(buf.data(), BLOCK);
    CHECK(std::fabs(buf[last] - 0.3f) < 1e-6f, "no channel effects: the plain mix (%.3f)", buf[last]);
    br.addEffectStage(std::make_unique<GainFx>(2.0f), 1);
    br.render(buf.data(), BLOCK); br.render(buf.data(), BLOCK);
    CHECK(std::fabs(buf[last] - 0.5f) < 1e-6f, "channel 2 doubled alone: 0.1 + 0.4 = %.3f", buf[last]);
    br.addEffectStage(std::make_unique<GainFx>(0.5f));
    br.render(buf.data(), BLOCK);
    br.render(buf.data(), 5000);   // > one split chunk
    bool all = true;
    for (size_t i = 0; i < 10000; ++i) if (std::fabs(buf[i] - 0.25f) > 1e-6f) all = false;
    CHECK(all, "then the group chain on the sum: 0.5 x 0.5 = 0.25 over 5000 frames (%.3f)", buf[9999]);
}

// Several effect screens open at once: one lepp_fxui.exe per screen.
// Opens real windows, so it only runs with LEPP_UI_TEST=1.
static int countFxUi() {
    int n = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32 pe{}; pe.dwSize = sizeof(pe);
    for (BOOL ok = Process32First(snap, &pe); ok; ok = Process32Next(snap, &pe))
        if (_stricmp(pe.szExeFile, "lepp_fxui.exe") == 0) ++n;
    CloseHandle(snap);
    return n;
}
static void testManyScreens() {
    if (!std::getenv("LEPP_UI_TEST")) return;
    std::printf("\n[effect screens: amp + EQ + EQ open together]\n");
    const int before = countFxUi();
    AmpEffect amp; EqEffect eq1, eq2;
    amp.init({}, SR); eq1.init({}, SR); eq2.init({}, SR);
    amp.showUI(); eq1.showUI(); eq2.showUI();
    std::this_thread::sleep_for(std::chrono::seconds(3));
    const int open = countFxUi() - before;
    CHECK(open == 3, "three screens running at once (%d lepp_fxui.exe)", open);
    amp.hideUI(); eq1.hideUI(); eq2.hideUI();
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    CHECK(countFxUi() == before, "all three close cleanly");
}

// ── EQ: what you hear is exactly the curve on its screen ──────────────────
// A sine through the EQ, measured after it settles, must match responseDb()
// (the analytic product of every active biquad) to 0.05 dB -- at several host
// rates, with bands, both cuts and the output trim all in play.
static void testEqMath() {
    std::printf("\n[EQ maths: measured gain == drawn curve]\n");
    struct Case { int sr; std::map<std::string, std::string> p; const char* what; };
    const std::vector<Case> cases = {
        {48000, {}, "flat"},
        {48000, {{"band0","6"},{"band3","-9"},{"band5","12"},{"band8","-4.5"},{"q","1.41"}}, "mixed bands"},
        {44100, {{"band2","-15"},{"band6","15"},{"q","4"},{"low_cut_hz","120"},{"high_cut_hz","9000"},{"output_db","-6"}}, "narrow + cuts + trim"},
        {96000, {{"band9","10"},{"band1","-8"},{"q","0.5"},{"low_cut_hz","40"}}, "96 kHz, wide Q"},
    };
    const double freqs[] = {40, 80, 160, 333, 700, 1000, 1500, 3100, 6000, 9000, 14000};
    for (const auto& c : cases) {
        double worst = 0.0, worstHz = 0.0;
        for (double hz : freqs) {
            EqEffect eq;
            eq.init(c.p, c.sr);
            const int settle = c.sr, meas = c.sr / 2;
            std::vector<float> buf(2 * 512);
            double inE = 0, outE = 0;
            long long n = 0;
            while (n < settle + meas) {
                for (int i = 0; i < 512; ++i) {
                    const float x = 0.1f * (float)std::sin(2.0 * 3.14159265358979 * hz * (n + i) / c.sr);
                    buf[2 * i] = buf[2 * i + 1] = x;
                }
                std::vector<float> in(buf);
                eq.process(buf.data(), 512);
                if (n >= settle) for (int i = 0; i < 1024; ++i) { inE += in[i] * (double)in[i]; outE += buf[i] * (double)buf[i]; }
                n += 512;
            }
            const double measured = 10.0 * std::log10(outE / inE);
            const double err = std::fabs(measured - eq.responseDb(hz));
            if (err > worst) { worst = err; worstHz = hz; }
        }
        CHECK(worst < 0.05, "%-22s %d Hz: worst |measured - curve| = %.4f dB (at %.0f Hz)", c.what, c.sr, worst, worstHz);
    }
    {   // flat EQ is a bit-exact pass-through
        EqEffect eq; eq.init({}, 48000);
        std::vector<float> a(2 * 256), b;
        for (int i = 0; i < 512; ++i) a[i] = sig(i, i & 1);
        b = a; eq.process(b.data(), 256);
        CHECK(a == b, "flat EQ is bit-exact");
    }
}

// ── Amp: stable, finite, bounded, DC-free, silent tail ────────────────────
static void testAmpStability() {
    std::printf("\n[amp maths: stability at every rate and extreme setting]\n");
    const std::vector<std::map<std::string, std::string>> presets = {
        {},
        {{"amp_model","lead"},{"input_gain","10"},{"master","10"},{"preamp_stages","5"},{"bass","10"},{"treble","10"},{"mid","0"},{"presence","10"},{"resonance","10"},{"boost_type","3"},{"boost_drive","10"},{"sag","1"}},
        {{"low_cut","0"},{"high_cut","99999"},{"wah_q","0"},{"wah_min_hz","5000"},{"wah_max_hz","100"},{"wah_depth","1"},{"output_volume","50"}},
        {{"mod_type","2"},{"mod_feedback","0.9"},{"mod_mix","1"},{"delay_fb","0.9"},{"delay_mix","1"},{"delay_time","10"},{"reverb_decay","5"},{"reverb_mix","1"},{"reverb_type","1"}},
        {{"comp_ratio","10"},{"comp_thresh","0.01"},{"comp_mix","1"},{"noise_gate","0.5"},{"bias","0"},{"mod_type","3"},{"mod_mix","1"}},
    };
    const int rates[] = {44100, 48000, 96000};
    int idx = 0;
    for (const auto& p : presets) {
        ++idx;
        for (int sr : rates) {
            AmpEffect amp;
            amp.init(p, sr);
            bool finite = true, bounded = true;
            double sum = 0; long long cnt = 0;
            std::vector<float> buf(2 * 512);
            const long long loud = 2LL * sr, total = loud + 3LL * sr;
            double tailE = 0; long long tailN = 0;
            for (long long n = 0; n < total; n += 512) {
                for (int i = 0; i < 512; ++i) {
                    const long long f = n + i;
                    const float x = f < loud ? 0.6f * (float)std::sin(2.0 * 3.14159265 * 110.0 * f / sr) * (float)std::exp(-(double)(f % (sr / 2)) / (0.2 * sr)) : 0.0f;
                    buf[2 * i] = buf[2 * i + 1] = x;
                }
                amp.process(buf.data(), 512);
                for (int i = 0; i < 1024; ++i) {
                    if (!std::isfinite(buf[i])) finite = false;
                    if (std::fabs(buf[i]) > 1.0f) bounded = false;
                    if (n < loud) { sum += buf[i]; ++cnt; }
                    if (n >= total - sr / 2) { tailE += buf[i] * (double)buf[i]; ++tailN; }
                }
            }
            const double dc = std::fabs(sum / std::max<long long>(1, cnt));
            const double tailDb = 10.0 * std::log10(tailE / std::max<long long>(1, tailN) + 1e-30);
            const bool longTail = idx == 4;   // delay at 0.9 feedback + 5 s hall: still ringing on purpose
            CHECK(finite && bounded && dc < 0.01 && (longTail || tailDb < -60.0),
                  "preset %d @ %d Hz: finite %d, |x|<=1 %d, DC %.4f, tail %.0f dBFS%s", idx, sr, finite, bounded, dc, tailDb,
                  longTail ? " (long reverb/delay: not required to be silent)" : "");
        }
    }
}


// ── The MIDI player's seek and looper (MidiDeck), on a file written here ──
static void testMidiDeck() {
    std::printf("\nMIDI player: seek and the A-B looper\n");
    // 20 quarter notes at 120 bpm = 10 s; note on at each beat, off half a beat later
    std::vector<uint8_t> trk;
    auto vlq = [&](uint32_t v) { uint8_t b[4]; int n = 0; b[n++] = v & 0x7F; while (v >>= 7) b[n++] = (uint8_t)(0x80 | (v & 0x7F)); while (n) trk.push_back(b[--n]); };
    for (int i = 0; i < 20; ++i) { vlq(i ? 240 : 0); trk.insert(trk.end(), { 0x90, (uint8_t)(60 + i % 12), 100 }); vlq(240); trk.insert(trk.end(), { 0x80, (uint8_t)(60 + i % 12), 0 }); }
    vlq(0); trk.insert(trk.end(), { 0xFF, 0x2F, 0x00 });
    std::vector<uint8_t> f = { 'M','T','h','d', 0,0,0,6, 0,0, 0,1, 0x01,0xE0, 'M','T','r','k' };
    const uint32_t L = (uint32_t)trk.size();
    f.insert(f.end(), { (uint8_t)(L >> 24), (uint8_t)(L >> 16), (uint8_t)(L >> 8), (uint8_t)L });
    f.insert(f.end(), trk.begin(), trk.end());
    const std::string path = (std::filesystem::temp_directory_path() / "lepp_deck_test.mid").string();
    { FILE* o = nullptr; fopen_s(&o, path.c_str(), "wb"); if (o) { fwrite(f.data(), 1, f.size(), o); fclose(o); } }

    MidiDeck deck; std::atomic<int> ons{0}, offs{0};
    deck.setSinks([&](const std::string&, float, int, bool on) { (on ? ons : offs)++; }, nullptr);
    std::string err;
    CHECK(deck.load(path, err), "a MIDI file loads (%s)", err.c_str());
    CHECK(std::fabs(deck.length() - 9.75) < 0.3, "its length: %.2f s", deck.length());
    deck.seek(6.0);
    CHECK(std::fabs(deck.position() - 6.0) < 1e-6 && !deck.playing(), "seek while stopped: at %.2f s, still stopped", deck.position());
    deck.play(); std::this_thread::sleep_for(std::chrono::milliseconds(300));
    deck.seek(2.0);
    CHECK(deck.playing() && deck.position() >= 2.0 && deck.position() < 2.3, "seek while playing: jumps to %.2f s and keeps playing", deck.position());
    deck.setLoopRange(1.0, 2.0); deck.loop.store(true);
    double lo = 99, hi = -1;
    for (int i = 0; i < 150; ++i) { std::this_thread::sleep_for(std::chrono::milliseconds(20)); const double p = deck.position(); if (i > 60) { lo = std::min(lo, p); hi = std::max(hi, p); } }
    CHECK(lo >= 0.99 && hi <= 2.05, "the looper repeats A-B = 1..2 s (seen %.2f .. %.2f s over 1.8 s)", lo, hi);
    deck.setLoopRange(0, 0);
    CHECK(std::fabs(deck.loopB() - deck.length()) < 1e-9, "WHOLE: B goes back to the end of the file");
    deck.stop();
    CHECK(ons.load() == offs.load(), "every note that started was released (%d on, %d off)", ons.load(), offs.load());
    std::filesystem::remove(path);
}

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);   // a crash must not swallow what was printed
    testHalfBand();
    testLoopLengthAndPlayback();
    testWavFormats();
    testAmpAliasing();
    testEqMath();
    testAmpStability();
    testStudio();
    testClips();
    testLoopsIntoTake();
    testChannelFx();
    testManyScreens();
    testMidiDeck();
    std::printf(g_fail ? "\n%d check(s) FAILED\n" : "\nall checks passed\n", g_fail);
    return g_fail;
}
