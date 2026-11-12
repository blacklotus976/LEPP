// lepp_soak.exe -- the overnight hardware test for recording (see tests/SOAK_TEST.md).
//
// With the real sound card and output it does, for hours, what a session does:
// records takes from the card while loud parts play back over it (overdub with
// the parts written into the take), and logs every sign of a crack:
//   card underruns / lost frames  -> a gap in what the take receives
//   overruns                      -> the computer was too slow for a block
//   lock misses                   -> a block faded out because the engine was busy
//   limiter dB                    -> how hard the speaker limiter worked
//   CLIPPED / WARNING in a take   -> flat tops at the input, lost frames
// Exit code 0 = nothing went wrong.
//
//   lepp_soak --api WASAPI_Exclusive --card UGM --hours 8 --take 120 --rate 48000
#include "lepp_sdk.h"
#include <windows.h>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <string>
#include <vector>

namespace {
FILE* g_log = nullptr;
void logf(const char* fmt, ...) {
    char line[1024];
    va_list a; va_start(a, fmt); vsnprintf(line, sizeof line, fmt, a); va_end(a);
    char ts[32]; std::time_t t = std::time(nullptr); std::strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", std::localtime(&t));
    std::printf("%s  %s\n", ts, line); std::fflush(stdout);
    if (g_log) { std::fprintf(g_log, "%s  %s\n", ts, line); std::fflush(g_log); }
}
std::string arg(int argc, char** argv, const char* k, const char* d) {
    for (int i = 1; i + 1 < argc; ++i) if (std::strcmp(argv[i], k) == 0) return argv[i + 1];
    return d;
}
// A loud synthetic part (float WAV): chords that peak near full scale, so two
// of them together go far over it -- the overlap case.
bool writePart(const std::string& path, int rate, double seconds, double f0) {
    const uint32_t frames = (uint32_t)(rate * seconds);
    std::vector<float> s((size_t)frames * 2);
    for (uint32_t i = 0; i < frames; ++i) {
        const double t = (double)i / rate, beat = std::fmod(t, 2.0);
        const double env = std::exp(-1.5 * beat);
        double v = 0; for (int h = 1; h <= 5; ++h) v += std::sin(2 * 3.14159265358979 * f0 * h * t) / h;
        const float x = (float)(0.6 * env * v);
        s[2 * (size_t)i] = x; s[2 * (size_t)i + 1] = x;
    }
    FILE* f = std::fopen(path.c_str(), "wb"); if (!f) return false;
    const uint32_t data = frames * 8, riff = 36 + data, fmtLen = 16, br = rate * 8; const uint16_t fmt = 3, ch = 2, ba = 8, bits = 32;
    std::fwrite("RIFF", 1, 4, f); std::fwrite(&riff, 4, 1, f); std::fwrite("WAVEfmt ", 1, 8, f); std::fwrite(&fmtLen, 4, 1, f);
    std::fwrite(&fmt, 2, 1, f); std::fwrite(&ch, 2, 1, f); std::fwrite(&rate, 4, 1, f); std::fwrite(&br, 4, 1, f); std::fwrite(&ba, 2, 1, f); std::fwrite(&bits, 2, 1, f);
    std::fwrite("data", 1, 4, f); std::fwrite(&data, 4, 1, f); std::fwrite(s.data(), 4, s.size(), f);
    std::fclose(f); return true;
}
} // namespace

int main(int argc, char** argv) {
    const std::string api = arg(argc, argv, "--api", "WASAPI_Exclusive"), cardWant = arg(argc, argv, "--card", "UGM");
    const double hours = std::atof(arg(argc, argv, "--hours", "8").c_str());
    const int takeSec = std::atoi(arg(argc, argv, "--take", "120").c_str());
    const int rateWant = std::atoi(arg(argc, argv, "--rate", "0").c_str());
    char exe[MAX_PATH]; GetModuleFileNameA(nullptr, exe, MAX_PATH);
    const std::filesystem::path dir = std::filesystem::path(exe).parent_path() / "soak_logs";
    std::filesystem::create_directories(dir);
    char stamp[32]; std::time_t now = std::time(nullptr); std::strftime(stamp, sizeof stamp, "%Y%m%d_%H%M%S", std::localtime(&now));
    const std::string logPath = (dir / (std::string("soak_") + stamp + ".log")).string();
    g_log = std::fopen(logPath.c_str(), "w");
    logf("lepp_soak: api=%s card~'%s' hours=%.2f take=%ds rate=%s  log=%s", api.c_str(), cardWant.c_str(), hours, takeSec, rateWant ? std::to_string(rateWant).c_str() : "device", logPath.c_str());

    LeppRuntime* rt = lepp_runtime_create();
    if (!rt) { logf("FAIL: no runtime"); return 2; }
    if (rateWant) lepp_set_audio_api_sample_rate(rt, rateWant);
    if (!lepp_set_audio_api(rt, api.c_str())) {
        logf("FAIL: output '%s' did not open: %s. Outputs:", api.c_str(), lepp_last_error(rt));
        for (size_t i = 0; i < lepp_audio_api_count(); ++i) logf("   %s", lepp_audio_api_name(i));
        return 2;
    }
    const int sr = lepp_get_sample_rate(rt);
    lepp_card_refresh(rt);
    int pick = -1;
    for (int i = 0; i < lepp_card_device_count(rt); ++i) {
        const std::string n = lepp_card_device_name(rt, i);
        logf("   input %d: %s", i, n.c_str());
        if (pick < 0 && n.find(cardWant) != std::string::npos) pick = i;
    }
    lepp_card_set_rate(rt, std::atoi(arg(argc, argv, "--cardrate", "0").c_str()));
    if (!arg(argc, argv, "--synth", "").empty()) pick = -2;
    if (pick == -2) {} else if (pick < 0 || !lepp_card_open(rt, pick)) { logf("FAIL: no input matching '%s' opened: %s", cardWant.c_str(), lepp_last_error(rt)); return 2; }
    lepp_card_set_monitor(rt, 0);
    logf("output %s at %d Hz, input '%s' at %d Hz %s (raw %s)%s", api.c_str(), sr, lepp_card_current(rt), lepp_card_capture_rate(rt), lepp_card_exclusive(rt) ? "EXCLUSIVE" : "shared", lepp_card_raw(rt) ? "yes" : "no", lepp_card_capture_rate(rt) != sr ? " -> LEPP converter" : " -> no converter");

    // --synth file.wav --out mix.wav: play a WAV as a clip written into a take
    // (REC on) for its length, and save the take's Mix: what LEPP records,
    // before the output (and before any conversion Windows does there).
    const std::string synth = arg(argc, argv, "--synth", "");
    if (!synth.empty()) {
        const std::string out = arg(argc, argv, "--out", (dir / "synth_mix.wav").string().c_str());
        const int clip = lepp_arr_import_wav(rt, synth.c_str());
        if (!clip) { logf("FAIL: import: %s", lepp_last_error(rt)); return 2; }
        lepp_arr_set_into_take(rt, clip, 1);
        const double secs = (double)lepp_arr_clip_frames(rt, clip) / sr;
        if (!lepp_take_start_overdub(rt, 0, 1, 3)) { logf("FAIL: take: %s", lepp_last_error(rt)); return 2; }
        logf("playing %s (%.1f s) into a take -- listen", synth.c_str(), secs);
        Sleep((DWORD)(secs * 1000) + 300);
        lepp_take_stop(rt);
        const int id = lepp_take_id(rt, 0);
        lepp_take_save_track(rt, id, 0, out.c_str(), LEPP_FLOAT32);
        logf("take: %s | saved Mix %s", lepp_take_info(rt, id), out.c_str());
        lepp_runtime_destroy(rt); if (g_log) std::fclose(g_log);
        return 0;
    }
    // --overdub N --out prefix: take 1 records the card for N s; take 1 then
    // plays back (REC on: written into take 2) while take 2 records N s more.
    // Saves both card tracks and take 2's Mix; logs every counter.
    const double odSec = std::atof(arg(argc, argv, "--overdub", "0").c_str());
    if (odSec > 0) {
        const std::string pre = arg(argc, argv, "--out", (dir / "overdub").string().c_str());
        float la2, lp2, ldb2; unsigned long long ov2, lm2;
        auto cardTrackOf = [&](int id) { for (int t = 0, n = lepp_take_track_count(rt, id); t < n; ++t)
            if (std::string(lepp_take_track_name(rt, id, t)).rfind("Sound card", 0) == 0) return t; return -1; };
        auto counters = [&](const char* what) {
            lepp_audio_stats(rt, &la2, &lp2, &ov2, &lm2, &ldb2);
            logf("%s: SLOW %llu LOCK %llu | card gaps %lld lost %lld | drift %+.0f ppm margin %.1f ms | limiter %.1f dB | load peak %.0f%%", what, ov2, lm2,
                 lepp_card_underruns(rt), lepp_card_lost(rt), lepp_card_drift_ppm(rt), lepp_card_buffer_ms(rt), ldb2, lp2 * 100); };
        lepp_audio_stats(rt, &la2, &lp2, &ov2, &lm2, &ldb2);
        if (!lepp_take_start_overdub(rt, 0, 1, 0)) { logf("FAIL: take 1: %s", lepp_last_error(rt)); return 2; }
        logf("TAKE 1: PLAY NOW, %.0f s", odSec); Sleep((DWORD)(odSec * 1000)); lepp_take_stop(rt);
        const int t1 = lepp_take_id(rt, 0); const int c1 = cardTrackOf(t1);
        logf("take 1: %s", lepp_take_info(rt, t1)); counters("after take 1");
        lepp_take_save_track(rt, t1, c1, (pre + "_take1_card.wav").c_str(), LEPP_FLOAT32);
        const int clip = lepp_arr_add_track(rt, t1, c1);
        lepp_arr_set_into_take(rt, clip, 1);
        logf("TAKE 2: take 1 plays back (written into take 2) -- PLAY ON TOP NOW, %.0f s", odSec);
        Sleep(1500);
        if (!lepp_take_start_overdub(rt, 0, 1, 3)) { logf("FAIL: take 2: %s", lepp_last_error(rt)); return 2; }
        Sleep((DWORD)(odSec * 1000)); lepp_take_stop(rt);
        const int t2 = lepp_take_id(rt, 0);
        logf("take 2: %s", lepp_take_info(rt, t2)); counters("after take 2");
        lepp_take_save_track(rt, t2, cardTrackOf(t2), (pre + "_take2_card.wav").c_str(), LEPP_FLOAT32);
        lepp_take_save_track(rt, t2, 0, (pre + "_take2_mix.wav").c_str(), LEPP_FLOAT32);
        logf("saved %s_take1_card.wav, _take2_card.wav, _take2_mix.wav", pre.c_str());
        lepp_card_open(rt, -1); lepp_runtime_destroy(rt); if (g_log) std::fclose(g_log);
        return 0;
    }
    // --listen N --out file.wav: record N seconds from the card alone and save
    // the card's track as 32-bit float (what the card delivered, unchanged).
    const double listenSec = std::atof(arg(argc, argv, "--listen", "0").c_str());
    if (listenSec > 0) {
        const std::string out = arg(argc, argv, "--out", (dir / "listen.wav").string().c_str());
        const long long lost0l = lepp_card_lost(rt), und0l = lepp_card_underruns(rt);
        if (!lepp_take_start_overdub(rt, 0, 1, 0)) { logf("FAIL: take: %s", lepp_last_error(rt)); return 2; }
        logf("LISTENING %.0f s ... play now", listenSec);
        Sleep((DWORD)(listenSec * 1000));
        lepp_take_stop(rt);
        const int id = lepp_take_id(rt, 0); int card = -1;
        for (int t = 0, n = lepp_take_track_count(rt, id); t < n; ++t)
            if (std::string(lepp_take_track_name(rt, id, t)).rfind("Sound card", 0) == 0) card = t;
        if (card < 0 || !lepp_take_save_track(rt, id, card, out.c_str(), LEPP_FLOAT32)) { logf("FAIL: no card track saved: %s", lepp_last_error(rt)); return 2; }
        logf("saved %s  | take: %s | card gaps +%lld lost +%lld | drift %+.0f ppm margin %.1f ms", out.c_str(), lepp_take_info(rt, id),
             lepp_card_underruns(rt) - und0l, lepp_card_lost(rt) - lost0l, lepp_card_drift_ppm(rt), lepp_card_buffer_ms(rt));
        lepp_card_open(rt, -1); lepp_runtime_destroy(rt); if (g_log) std::fclose(g_log);
        return 0;
    }
    // two loud parts that overlap, written into every take (REC on) and heard
    const std::string a = (dir / "soak_partA.wav").string(), b = (dir / "soak_partB.wav").string();
    writePart(a, sr, takeSec, 110.0); writePart(b, sr, takeSec, 164.8);
    const int ca = lepp_arr_import_wav(rt, a.c_str()), cb = lepp_arr_import_wav(rt, b.c_str());
    for (int c : { ca, cb }) if (c) { lepp_arr_set_into_take(rt, c, 1); lepp_arr_set_loop(rt, c, 1); }
    logf("parts: A=%d B=%d (together they peak about 2x full scale)", ca, cb);

    using Clock = std::chrono::steady_clock;
    const auto end = Clock::now() + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(hours * 3600.0));
    unsigned long long badTotal = 0; int takes = 0, badTakes = 0;
    long long lost0 = lepp_card_lost(rt), und0 = lepp_card_underruns(rt);
    float la, lp, ldb; unsigned long long ov, lm; lepp_audio_stats(rt, &la, &lp, &ov, &lm, &ldb);
    unsigned long long ov0 = ov, lm0 = lm;
    while (Clock::now() < end) {
        if (!lepp_take_start_overdub(rt, 0, 1, 3)) { logf("FAIL: take did not start: %s", lepp_last_error(rt)); ++badTotal; Sleep(5000); continue; }
        const auto tEnd = Clock::now() + std::chrono::seconds(takeSec);
        while (Clock::now() < tEnd) {
            Sleep(10000);
            lepp_audio_stats(rt, &la, &lp, &ov, &lm, &ldb);
            const long long lost = lepp_card_lost(rt) - lost0, und = lepp_card_underruns(rt) - und0;
            const unsigned long long dov = ov - ov0, dlm = lm - lm0;
            const bool bad = lost > 0 || und > 0 || dov > 0 || dlm > 0;
            logf("%s load %.0f%% (peak %.0f%%)  overruns +%llu  lockmiss +%llu  card gaps +%lld lost +%lld  drift %+.0f ppm  margin %.1f ms  limiter %.1f dB  in-peak %.2f",
                 bad ? "BAD " : "ok  ", la * 100, lp * 100, dov, dlm, und, lost, lepp_card_drift_ppm(rt), lepp_card_buffer_ms(rt), ldb, lepp_card_peak(rt, 0));
            if (bad) ++badTotal;
            lost0 += lost; und0 += und; ov0 = ov; lm0 = lm;
        }
        lepp_take_stop(rt);
        ++takes;
        const int id = lepp_take_id(rt, 0);
        const std::string info = id ? lepp_take_info(rt, id) : "";
        const bool warn = info.find("WARNING") != std::string::npos || info.find("CLIPPED") != std::string::npos;
        if (warn) ++badTakes;
        logf("take %d: %s%s", takes, warn ? "PROBLEM: " : "", info.c_str());
        if (id) lepp_take_delete(rt, id);   // RAM stays flat all night
    }
    logf("DONE: %d takes, %d with problems, %llu bad 10-second checks. %s", takes, badTakes, badTotal, (badTakes || badTotal) ? "SOMETHING CRACKED: see BAD lines" : "CLEAN");
    lepp_card_open(rt, -1);
    lepp_runtime_destroy(rt);
    if (g_log) std::fclose(g_log);
    return (badTakes || badTotal) ? 1 : 0;
}
