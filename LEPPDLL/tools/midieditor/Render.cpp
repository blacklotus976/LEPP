// Render.cpp -- the song as audio, faster than real time, with its own SoundFont synth.
// It runs beside the engines and never touches them, so exporting can't disturb playback.
#define TSF_IMPLEMENTATION
#include "tsf.h"
#include "Doc.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>

namespace med {

bool renderAudio(const Doc& doc, const RenderOptions& opt, std::vector<int16_t>& pcm, std::string& err) {
    tsf* f = tsf_load_filename(opt.soundfont.c_str());
    if (!f) { err = "Could not open the SoundFont: " + opt.soundfont; return false; }
    tsf_set_output(f, TSF_STEREO_INTERLEAVED, opt.rate, -6.0f);
    tsf_set_max_voices(f, 1024);
    // Each channel of the song is its own synth channel, so instruments never collide.
    for (size_t i = 0; i < doc.layers.size(); ++i) tsf_channel_set_presetnumber(f, (int)i, doc.layers[i].program, doc.layers[i].drum);

    const bool ranged = opt.fromBeat >= 0.0 && opt.toBeat > opt.fromBeat;
    const double offset = ranged ? doc.beatToSec(opt.fromBeat) : 0.0;
    std::vector<const Note*> notes;
    doc.collectPlayed(notes, true);
    struct Ev { double sec; int ch, key; float vel; };
    std::vector<Ev> evs;
    double end = 0.0;
    for (const Note* n : notes) {
        if (n->layer >= doc.layers.size() || !doc.layerAudible(n->layer)) continue;
        if (ranged && (n->start < opt.fromBeat - 1e-6 || n->start >= opt.toBeat)) continue;
        const double a = doc.beatToSec(n->start) - offset;
        const double endBeat = ranged ? std::min(n->end(), opt.toBeat) : n->end();
        const double b = std::max(a + 0.001, doc.beatToSec(endBeat) - offset);
        const float v = std::clamp((float)n->playVel() / 127.f * doc.layers[n->layer].gain, 0.f, 1.f);
        evs.push_back({ a, n->layer, n->pitch, v });
        evs.push_back({ b, n->layer, n->pitch, 0.f });
        end = std::max(end, b);
    }
    if (evs.empty()) { tsf_close(f); err = "There is nothing to render here."; return false; }
    std::stable_sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) { return x.sec != y.sec ? x.sec < y.sec : x.vel < y.vel; });

    const size_t total = (size_t)((end + 3.0) * opt.rate);   // room for the last notes to ring out
    std::vector<float> out(total * 2);
    size_t done = 0, ei = 0;
    while (done < total) {
        while (ei < evs.size() && (size_t)(evs[ei].sec * opt.rate) <= done) {
            const Ev& e = evs[ei++];
            if (e.vel > 0.f) tsf_channel_note_on(f, e.ch, e.key, e.vel); else tsf_channel_note_off(f, e.ch, e.key);
        }
        size_t next = std::min(total, done + 256);
        if (ei < evs.size()) next = std::min(next, std::max(done + 1, (size_t)(evs[ei].sec * opt.rate)));
        tsf_render_float(f, out.data() + done * 2, (int)(next - done), 0);
        done = next;
        if (opt.progress) opt.progress->store((float)done / (float)total);
        if (opt.cancel && opt.cancel->load()) { tsf_close(f); err = "Cancelled."; return false; }
    }
    tsf_close(f);
    // Loud as it can be without clipping, and nothing is limited or squashed.
    float peak = 0.f;
    for (float s : out) peak = std::max(peak, std::fabs(s));
    const float gain = peak > 0.0001f ? 0.95f / peak : 1.f;
    // Silence at the very end goes.
    size_t last = out.size();
    while (last > 2 && std::fabs(out[last - 1]) * gain < 1.f / 32768.f) --last;
    pcm.resize(last);
    for (size_t i = 0; i < last; ++i) pcm[i] = (int16_t)std::lround(std::clamp(out[i] * gain, -1.f, 1.f) * 32767.f);
    return true;
}

std::vector<float> resampleStereo(const std::vector<float>& in, int from, int to) {
    if (from == to) return in;
    const size_t frames = in.size() / 2;
    const size_t outFrames = (size_t)((double)frames * to / from);
    std::vector<float> out(outFrames * 2);
    // Kaiser-windowed sinc, cut just under the lower Nyquist so nothing folds back.
    const double ratio = (double)to / from, cutoff = std::min(1.0, ratio) * 0.97;
    const int half = (int)std::ceil(32.0 / std::min(1.0, cutoff));
    const auto bessel = [](double x) { double s = 1, t = 1; for (int k = 1; k < 24; ++k) { t *= (x / (2.0 * k)) * (x / (2.0 * k)); s += t; } return s; };
    const double beta = 9.0, denom = bessel(beta), pi = 3.14159265358979323846;
    for (size_t o = 0; o < outFrames; ++o) {
        const double pos = (double)o / ratio;
        const long long c = (long long)std::floor(pos);
        double l = 0, r = 0;
        for (long long i = c - half + 1; i <= c + half; ++i) {
            if (i < 0 || i >= (long long)frames) continue;
            const double d = pos - (double)i, a = d * cutoff;
            const double sinc = std::fabs(a) < 1e-9 ? 1.0 : std::sin(pi * a) / (pi * a);
            const double u = d / half, w = std::fabs(u) >= 1.0 ? 0.0 : bessel(beta * std::sqrt(1.0 - u * u)) / denom;
            const double k = sinc * w * cutoff;
            l += in[(size_t)i * 2] * k; r += in[(size_t)i * 2 + 1] * k;
        }
        out[o * 2] = (float)l; out[o * 2 + 1] = (float)r;
    }
    return out;
}
bool writeWav24(const std::string& path, const std::vector<float>& s, int rate, std::string& err) {
    std::ofstream o(std::filesystem::u8path(path), std::ios::binary);
    if (!o) { err = "Could not write the file. Is it open in another program?"; return false; }
    const uint32_t bytes = (uint32_t)(s.size() * 3), riff = 36 + bytes, fmt = 16, sr = (uint32_t)rate, br = sr * 6;
    const uint16_t pcmTag = 1, ch = 2, align = 6, bits = 24;
    const auto put = [&](const void* p, size_t n) { o.write((const char*)p, (std::streamsize)n); };
    put("RIFF", 4); put(&riff, 4); put("WAVEfmt ", 8); put(&fmt, 4); put(&pcmTag, 2); put(&ch, 2); put(&sr, 4); put(&br, 4); put(&align, 2); put(&bits, 2);
    put("data", 4); put(&bytes, 4);
    std::vector<char> b; b.reserve(s.size() * 3);
    for (float v : s) { const int x = (int)std::lround(std::clamp(v, -1.f, 1.f) * 8388607.f); b.push_back((char)x); b.push_back((char)(x >> 8)); b.push_back((char)(x >> 16)); }
    o.write(b.data(), (std::streamsize)b.size());
    if (!o.good()) { err = "Could not write the whole file. Is the disk full?"; return false; }
    return true;
}
bool writeWav(const std::string& path, const std::vector<int16_t>& pcm, int rate, std::string& err) {
    std::ofstream o(std::filesystem::u8path(path), std::ios::binary);
    if (!o) { err = "Could not write the file. Is it open in another program?"; return false; }
    const uint32_t bytes = (uint32_t)(pcm.size() * 2), riff = 36 + bytes, fmt = 16, sr = (uint32_t)rate, br = sr * 4;
    const uint16_t pcmTag = 1, ch = 2, align = 4, bits = 16;
    const auto put = [&](const void* p, size_t n) { o.write((const char*)p, (std::streamsize)n); };
    put("RIFF", 4); put(&riff, 4); put("WAVEfmt ", 8); put(&fmt, 4); put(&pcmTag, 2); put(&ch, 2); put(&sr, 4); put(&br, 4); put(&align, 2); put(&bits, 2);
    put("data", 4); put(&bytes, 4); put(pcm.data(), bytes);
    if (!o.good()) { err = "Could not write the whole file. Is the disk full?"; return false; }
    return true;
}

} // namespace med
