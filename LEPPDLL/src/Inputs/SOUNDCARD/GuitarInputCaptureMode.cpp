#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "GuitarInputCaptureMode.h"
#include "LiveAudioBus.h"
#include "ENGINES_PARAMS.h"
#include "Win32Panel.h"
#include "PitchDetector.h"
#include "DiagLog.h"

#include <Audioclient.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <ksmedia.h>
#include <avrt.h>
#include <immintrin.h>
#include <future>
#include <iostream>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

#pragma comment(lib, "avrt.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "propsys.lib")

// ──────────────────────────────────────────────────────────────────────────────
//  WASAPI helpers
// ──────────────────────────────────────────────────────────────────────────────
namespace {

// {8943b373-388c-4395-b557-bc6dbaffafdb},2 -- "driver can deliver RAW (unprocessed) audio"
const PROPERTYKEY kPKEY_RawProcessingSupported =
    { { 0x8943b373, 0x388c, 0x4395, { 0xb5, 0x57, 0xbc, 0x6d, 0xba, 0xff, 0xaf, 0xdb } }, 2 };

template <class T> void safeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }

struct ComInit {   // per-thread COM; balanced only if this call initialised it
    bool owned = false;
    ComInit() { HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED); owned = SUCCEEDED(hr); }
    ~ComInit() { if (owned) CoUninitialize(); }
};

std::string wideToUtf8(const wchar_t* w) {
    if (!w) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return {};
    std::string s(len - 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], len, nullptr, nullptr);
    return s;
}
std::wstring utf8ToWide(const std::string& s) {
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (len <= 1) return {};
    std::wstring w(len - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], len);
    return w;
}

std::string friendlyNameOf(IMMDevice* dev) {
    std::string out = "?";
    IPropertyStore* props = nullptr;
    if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &props)) && props) {
        PROPVARIANT v; PropVariantInit(&v);
        if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR) out = wideToUtf8(v.pwszVal);
        PropVariantClear(&v); props->Release();
    }
    return out;
}

bool rawSupported(IMMDevice* dev) {
    bool ok = false;
    IPropertyStore* props = nullptr;
    if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &props)) && props) {
        PROPVARIANT v; PropVariantInit(&v);
        if (SUCCEEDED(props->GetValue(kPKEY_RawProcessingSupported, &v)) && v.vt == VT_BOOL) ok = (v.boolVal != VARIANT_FALSE);
        PropVariantClear(&v); props->Release();
    }
    return ok;
}

bool isFloatFmt(const WAVEFORMATEX* f) {
    if (f->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) return true;
    if (f->wFormatTag == WAVE_FORMAT_EXTENSIBLE)
        return reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(f)->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
    return false;
}
int validBitsOf(const WAVEFORMATEX* f) {
    if (f->wFormatTag == WAVE_FORMAT_EXTENSIBLE && f->cbSize >= 22) {
        int v = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(f)->Samples.wValidBitsPerSample;
        if (v > 0) return v;
    }
    return f->wBitsPerSample;
}

WAVEFORMATEXTENSIBLE makeFormat(DWORD rate, WORD ch, WORD bits, WORD validBits, bool isFloat, DWORD mask) {
    WAVEFORMATEXTENSIBLE f{};
    f.Format.wFormatTag      = WAVE_FORMAT_EXTENSIBLE;
    f.Format.nChannels       = ch;
    f.Format.nSamplesPerSec  = rate;
    f.Format.wBitsPerSample  = bits;
    f.Format.nBlockAlign     = (WORD)(ch * bits / 8);
    f.Format.nAvgBytesPerSec = rate * f.Format.nBlockAlign;
    f.Format.cbSize          = 22;
    f.Samples.wValidBitsPerSample = validBits;
    f.dwChannelMask          = mask;
    f.SubFormat              = isFloat ? KSDATAFORMAT_SUBTYPE_IEEE_FLOAT : KSDATAFORMAT_SUBTYPE_PCM;
    return f;
}

std::string hrHex(HRESULT hr) { char b[16]; sprintf_s(b, "0x%08lX", (unsigned long)hr); return b; }

// Deinterleave one channel of a float stereo stream and apply gain (AVX2).
inline void pickStereoFloat(const float* in, float* out, size_t frames, int ch, float gain) {
    size_t i = 0;
#if defined(__AVX2__)
    const __m256 g = _mm256_set1_ps(gain);
    for (; i + 8 <= frames; i += 8) {
        __m256 a = _mm256_loadu_ps(in + 2 * i);        // L0 R0 L1 R1 | L2 R2 L3 R3
        __m256 b = _mm256_loadu_ps(in + 2 * i + 8);    // L4 R4 L5 R5 | L6 R6 L7 R7
        __m256 s = (ch == 0) ? _mm256_shuffle_ps(a, b, _MM_SHUFFLE(2, 0, 2, 0))
                             : _mm256_shuffle_ps(a, b, _MM_SHUFFLE(3, 1, 3, 1));   // x0 x1 x4 x5 | x2 x3 x6 x7
        s = _mm256_castpd_ps(_mm256_permute4x64_pd(_mm256_castps_pd(s), _MM_SHUFFLE(3, 1, 2, 0)));
        _mm256_storeu_ps(out + i, _mm256_mul_ps(s, g));
    }
#endif
    for (; i < frames; ++i) out[i] = in[2 * i + ch] * gain;
}

} // namespace

// ──────────────────────────────────────────────────────────────────────────────
//  Settings Panel (all params + live status + waveform + tuner)
// ──────────────────────────────────────────────────────────────────────────────
class GuitarInputSettingsPanel : public Win32Panel {
public:
    explicit GuitarInputSettingsPanel(GuitarInputCaptureMode* parent) : m_parent(parent) {}

protected:
    void onPaint(HDC dc, int W, int H) override {
        const bool down = m_lDown.load();
        const bool clicked = down && !m_prev;
        const int mx = m_mx.load(), my = m_my.load();
        auto inRect = [&](int x, int y, int w, int h) { return mx >= x && mx <= x + w && my >= y && my <= y + h; };
        m_prev = down;
        GuitarInputCaptureMode* P = m_parent;

        fillRect(dc, 8, 8, W - 8, 34, RGB(10, 20, 40));
        frameRect(dc, 8, 8, W - 8, 34, RGB(0, 160, 220));
        text(dc, 16, 13, "GUITAR INPUT  —  native WASAPI capture", RGB(120, 235, 255), 15, FW_BOLD);

        // Tooltip is drawn LAST (on top of everything) -- remember it here.
        std::string tip; int tipX = 0, tipY = 0;
        auto label = [&](const char* s, int x, int y, const char* tooltip) {
            text(dc, x, y, s, RGB(180, 200, 220), 13);
            if (inRect(x, y - 4, (int)strlen(s) * 8 + 10, 22)) { tip = tooltip; tipX = mx + 12; tipY = my - 16; }
        };
        auto button = [&](int x, int y, int w, const std::string& s, bool hot = false, COLORREF fg = RGB(220, 235, 255)) {
            bool over = inRect(x, y, w, 22);
            fillRect(dc, x, y, x + w, y + 22, (over || hot) ? RGB(50, 60, 80) : RGB(30, 36, 50));
            frameRect(dc, x, y, x + w, y + 22, RGB(100, 140, 180));
            text(dc, x + 8, y + 4, s, fg, 13);
            return clicked && over;
        };
        const int cx = 230;   // control column

        // ─── Device ───────────────────────────────────────────────────────────
        int y = 46;
        label("Device", 16, y, "WASAPI capture endpoint. For a UGM192 with the ESI driver: 'UGM192 (UGM192 Audio driver)'.");
        auto devs = P->enumerateInputs();
        int devIdx = P->m_chosenDevice.load();
        std::string devName = "(none)";
        for (const auto& d : devs) if (d.index == devIdx) { devName = d.name; break; }
        int ddY = y - 2, ddW = W - cx - 24;
        if (button(cx, ddY, ddW, devName)) {
            m_showDeviceList = !m_showDeviceList;
            if (m_showDeviceList) { P->refreshDevices(); m_deviceListDevs = P->enumerateInputs(); }
        }

        // ─── Sample rate ──────────────────────────────────────────────────────
        y += 30;
        label("Sample rate", 16, y, "Device = the rate the driver panel is set to (no conversion). A number FORCES that rate.");
        static const double srVals[] = { 0, 44100, 48000, 88200, 96000, 176400, 192000 };
        const int srCount = 7;
        int srIdx = 0;
        for (int i = 0; i < srCount; ++i) if (std::fabs(srVals[i] - P->m_captureSr.load()) < 1) { srIdx = i; break; }
        char sb[48];
        if (srIdx == 0) sprintf_s(sb, "Device (%.0f Hz)", P->m_deviceRate.load()); else sprintf_s(sb, "%.0f Hz (forced)", srVals[srIdx]);
        if (button(cx, y - 2, 200, sb)) P->m_captureSr = srVals[(srIdx + 1) % srCount];

        // ─── Sample format (exclusive) ────────────────────────────────────────
        y += 30;
        label("Sample format", 16, y, "How the card hands over each sample (exclusive mode). Auto = the best it accepts. Everything becomes 32-bit float inside LEPP.");
        static const char* fmtNames[] = { "Auto (best)", "32-bit float", "32-bit int", "24-bit in 32", "24-bit packed", "16-bit" };
        const int fSel = std::clamp(P->m_captureFormat.load(), 0, 5);
        if (button(cx, y - 2, 160, fmtNames[fSel])) P->m_captureFormat = (fSel + 1) % 6;
        { char ob[64]; sprintf_s(ob, "now: %d-bit %s", P->m_openedBits.load(), P->m_openedFloat.load() ? "float" : "int"); text(dc, cx + 172, y, ob, RGB(150, 180, 210), 11); }

        // ─── Buffer ───────────────────────────────────────────────────────────
        y += 30;
        label("Buffer (frames)", 16, y, "WASAPI period. Auto = the device minimum. Smaller = less delay, more risk of dropouts.");
        static const int bufVals[] = { 0, 32, 48, 64, 96, 128, 192, 256, 512, 1024 };
        const int bufCount = 10;
        int bufIdx = 0;
        for (int i = 0; i < bufCount; ++i) if (bufVals[i] == P->m_bufferSize.load()) { bufIdx = i; break; }
        std::string bs = bufVals[bufIdx] == 0 ? "Auto (min)" : std::to_string(bufVals[bufIdx]);
        if (button(cx, y - 2, 120, bs)) P->m_bufferSize = bufVals[(bufIdx + 1) % bufCount];

        // ─── Input channel ────────────────────────────────────────────────────
        y += 30;
        label("Input channel", 16, y, "Which input carries the guitar. Auto = the louder one. Mix averages all (adds the other input's noise).");
        static const char* chNames[] = { "Auto", "1 (left)", "2 (right)", "Mix" };
        int chSel = P->m_inputChannel.load() + 1;   // -1..2 -> 0..3
        char chBuf[48];
        if (chSel == 0) sprintf_s(chBuf, "Auto (using %d)", P->m_activeChannel.load() + 1); else sprintf_s(chBuf, "%s", chNames[chSel]);
        if (button(cx, y - 2, 160, chBuf)) P->m_inputChannel = ((chSel + 1) % 4) - 1;

        // ─── Exclusive / RAW ──────────────────────────────────────────────────
        y += 30;
        label("WASAPI Exclusive", 16, y, "Own the device: lowest latency, no Windows mixer. Other apps can't use this input meanwhile.");
        bool excl = P->m_wasapiExclusive.load();
        if (button(cx, y - 2, 70, excl ? "ON" : "OFF", false, excl ? RGB(160, 255, 200) : RGB(255, 180, 180))) P->m_wasapiExclusive = !excl;
        label("RAW", cx + 100, y, "Shared mode: ask Windows to skip all effects/enhancements on this input (if the driver supports it).");
        bool raw = P->m_rawMode.load();
        if (button(cx + 140, y - 2, 70, raw ? "ON" : "OFF", false, raw ? RGB(160, 255, 200) : RGB(255, 180, 180))) P->m_rawMode = !raw;

        // ─── Converter ────────────────────────────────────────────────────────
        y += 30;
        label("Converter", 16, y, "Rate/clock bridge to the engine. Quality = filter length: 6 lowest delay, 24 cleanest.");
        static const int qVals[] = { 6, 12, 24 };
        int qIdx = 1; for (int i = 0; i < 3; ++i) if (qVals[i] == P->m_bridgeQuality.load()) qIdx = i;
        char qb[32]; sprintf_s(qb, "quality %d", qVals[qIdx]);
        if (button(cx, y - 2, 110, qb)) P->m_bridgeQuality = qVals[(qIdx + 1) % 3];
        bool always = P->m_bridgeAlwaysOn.load();
        if (button(cx + 120, y - 2, 190, always ? "drift: always correct" : "drift: auto (copy if ok)")) P->m_bridgeAlwaysOn = !always;

        // ─── Margin ───────────────────────────────────────────────────────────
        y += 30;
        label("Jitter margin", 16, y, "Extra buffered audio (ms) between capture and output. Raise it if you see underruns.");
        char mb[32]; sprintf_s(mb, "%.1f ms", P->m_marginMs.load());
        text(dc, cx + 8, y, mb, RGB(220, 235, 255), 13);
        if (button(cx + 90, y - 2, 24, "-")) P->m_marginMs = std::max(0.0, P->m_marginMs.load() - 0.5);
        if (button(cx + 118, y - 2, 24, "+")) P->m_marginMs = std::min(50.0, P->m_marginMs.load() + 0.5);

        // ─── Packets in hand (smooth) ───
        y += 30;
        label("In hand", 16, y, "Input packets kept in hand, 1.0 .. 4.0 (2.0 = safe). Less = less delay; a packet later than the spare part is a crack. 1.0 is the floor: sound arrives a packet at a time.");
        { char pb[48]; const double ph = P->m_packetsAhead.load(); sprintf_s(pb, "%.2f packets%s", ph, ph >= 1.999 ? " (safe)" : ph <= 1.001 ? " (floor)" : "");
          text(dc, cx + 8, y, pb, ph < 2.0 ? RGB(255, 200, 120) : RGB(220, 235, 255), 13);
          if (button(cx + 160, y - 2, 24, "-")) P->m_packetsAhead = std::max(1.0, P->m_packetsAhead.load() - 0.25);
          if (button(cx + 188, y - 2, 24, "+")) P->m_packetsAhead = std::min(4.0, P->m_packetsAhead.load() + 0.25); }

        // ─── Monitor cap ──────────────────────────────────────────────────────
        y += 30;
        label("Latency cap", 16, y, "Max buffered samples before the bus skips ahead (crossfaded). Auto = 2x the target.");
        size_t cap = P->m_monitorCap.load();
        std::string capS = cap == 0 ? "Auto" : std::to_string(cap);
        text(dc, cx + 8, y, capS, RGB(220, 235, 255), 13);
        if (button(cx + 90, y - 2, 24, "-")) P->m_monitorCap = cap >= 256 ? cap - 256 : 0;
        if (button(cx + 118, y - 2, 24, "+")) P->m_monitorCap = std::min<size_t>(32768, cap + 256);

        // ─── Trim (live) ──────────────────────────────────────────────────────
        y += 34;
        label("Input trim", 16, y, "Digital gain, -12..+36 dB, live. Prefer the UGM's own GAIN knob first (cleaner); use this for the rest.");
        float trim = P->m_inputTrim.load();
        float trimDB = 20.0f * std::log10(std::max(trim, 1e-6f));
        int kr = 16;
        float v = (trimDB + 12.0f) / 48.0f;
        if (knob(dc, cx + kr, y + 4, kr, "", v, 0.0f, 1.0f, 0, true, RGB(0, 200, 255)))
            P->m_inputTrim = std::pow(10.0f, (v * 48.0f - 12.0f) / 20.0f);
        char dBuf[16]; sprintf_s(dBuf, "%+.1f dB", trimDB);
        text(dc, cx + 2 * kr + 16, y, dBuf, RGB(200, 220, 240), 13);

        // Level meters: raw input (sets the UGM gain knob) and after trim.
        // Aim: raw peaks around -12..-6 dBFS when you dig in. Red = clipping.
        {
            const float rawDb = 20.f * std::log10(std::max(P->m_peakRaw.exchange(0.f), 1e-6f));
            const float outDb = 20.f * std::log10(std::max(P->m_peakOut.exchange(0.f), 1e-6f));
            m_rawHold = std::max(rawDb, m_rawHold - 0.6f);
            m_outHold = std::max(outDb, m_outHold - 0.6f);
            auto meter = [&](int mx0, int my0, const char* name, float db) {
                const int mw = 220, mh = 10;
                fillRect(dc, mx0, my0, mx0 + mw, my0 + mh, RGB(14, 18, 30));
                float t = std::clamp((db + 60.f) / 60.f, 0.f, 1.f);
                COLORREF c = db > -1.f ? RGB(240, 70, 60) : db > -6.f ? RGB(230, 200, 60) : RGB(70, 210, 120);
                fillRect(dc, mx0, my0, mx0 + (int)(t * mw), my0 + mh, c);
                frameRect(dc, mx0, my0, mx0 + mw, my0 + mh, RGB(60, 80, 120));
                char mb2[48]; sprintf_s(mb2, "%s %5.1f dBFS", name, db < -59.f ? -99.f : db);
                text(dc, mx0 + mw + 8, my0 - 2, mb2, RGB(170, 200, 230), 11);
            };
            meter(cx + 150, y - 4, "in ", m_rawHold);
            meter(cx + 150, y + 10, "out", m_outHold);
        }

        // ─── Apply ────────────────────────────────────────────────────────────
        y += 34;
        {
            int aX = 16, aW = 200;
            bool aHot = inRect(aX, y, aW, 28);
            fillRect(dc, aX, y, aX + aW, y + 28, aHot ? RGB(0, 100, 60) : RGB(20, 60, 40));
            frameRect(dc, aX, y, aX + aW, y + 28, RGB(0, 200, 120));
            text(dc, aX + 20, y + 6, "APPLY & RESTART", RGB(200, 255, 220), 15, FW_BOLD);
            if (clicked && aHot) P->restartStream();
            text(dc, aX + aW + 16, y + 7, "trim + channel apply live; everything else on restart", RGB(90, 120, 150), 11);
        }

        // ─── Status ───────────────────────────────────────────────────────────
        y += 38;
        char s1[256];
        if (P->m_running.load()) {
            const char* mode = P->m_exclusiveActive.load() ? "EXCLUSIVE"
                             : P->m_autoConvert.load() ? "shared + Windows SRC"
                             : P->m_lowLatencyShared.load() ? "shared (low-latency)" : "shared";
            double r = P->m_openedRate.load();
            int per = P->m_periodFrames.load();
            sprintf_s(s1, "RUNNING  %s%s  |  %.0f Hz  %dch %d-bit %s  |  period %d fr = %.2f ms",
                      mode, P->m_rawActive.load() ? " RAW" : "", r, P->m_openedChannels.load(), P->m_openedBits.load(),
                      P->m_openedFloat.load() ? "float" : "int", per, r > 0 ? 1000.0 * per / r : 0.0);
        } else {
            sprintf_s(s1, "STOPPED  %s", P->lastError().c_str());
        }
        text(dc, 16, y, s1, P->m_running.load() ? RGB(160, 230, 170) : RGB(240, 150, 110), 12);

        y += 16;
        bool mismatch = P->m_running.load() && std::fabs(P->m_openedRate.load() - P->m_deviceRate.load()) > 0.5;
        char s2[200];
        sprintf_s(s2, "Driver panel rate: %.0f Hz%s", P->m_deviceRate.load(),
                  mismatch ? "   <-- DIFFERENT from the stream rate (Windows is converting)" : "   (matches)");
        text(dc, 16, y, s2, mismatch ? RGB(255, 170, 90) : RGB(140, 190, 230), 12);

        y += 16;
        static const char* bm[] = { "copy (bypass)", "drift-correct", "convert" };
        char s3[220];
        int bmi = std::clamp(P->m_bridgeMode.load(), 0, 2);
        sprintf_s(s3, "Converter (bus): %.0f -> %.0f Hz  %s  taps %d  delay %.3f ms  drift %+.1f ppm",
                  P->m_openedRate.load(), LiveAudioBus::instance().outputRate(), bm[bmi], P->m_bridgeTaps.load(),
                  P->m_bridgeLatencyMs.load(), P->m_driftPpm.load());
        text(dc, 16, y, s3, RGB(140, 190, 230), 12);

        y += 16;
        auto& bus = LiveAudioBus::instance();
        char s4[260];
        double es = std::max(1.0, P->m_openedRate.load());   // bus depth is in capture-rate samples
        sprintf_s(s4, "Bus: depth %zu / target %zu (%.1f ms)  gaps %llu  cap-skips %llu  drops %llu  dev-overruns %llu  pads %llu",
                  bus.depth(), P->m_targetDepth.load(), 1000.0 * bus.depth() / es,
                  (unsigned long long)bus.underrunEvents(), (unsigned long long)bus.capSkipCount(),
                  (unsigned long long)bus.dropCount(), (unsigned long long)P->m_discontinuities.load(),
                  (unsigned long long)P->m_silencePads.load());
        bool healthy = bus.underrunEvents() <= 1 && bus.capSkipCount() == 0 && bus.dropCount() == 0 && P->m_discontinuities.load() == 0;
        text(dc, 16, y, s4, healthy ? RGB(140, 220, 160) : RGB(240, 150, 110), 12);
        if (button(W - 100, y - 4, 80, "reset")) { bus.resetStats(); P->m_discontinuities = 0; P->m_silencePads = 0; }

        // ─── Waveform + tuner ─────────────────────────────────────────────────
        int ctrlY = y + 22;
        int pbX = W - 108;
        if (button(pbX, ctrlY, 90, m_wavePaused ? "RESUME" : "PAUSE")) m_wavePaused = !m_wavePaused;
        char taBuf[32]; sprintf_s(taBuf, "Tune: A4=%dHz", m_tuneA4Idx == 0 ? 440 : 432);
        if (button(pbX - 130, ctrlY, 120, taBuf)) m_tuneA4Idx = (m_tuneA4Idx + 1) % 2;
        const float a4Hz = (m_tuneA4Idx == 0) ? 440.0f : 432.0f;

        int waveX = 16, waveY = ctrlY + 30, waveW = W - 32, waveH = H - waveY - 112;
        if (waveW > 10 && waveH > 20) {
            fillRect(dc, waveX, waveY, waveX + waveW, waveY + waveH, RGB(0, 0, 0));
            frameRect(dc, waveX, waveY, waveX + waveW, waveY + waveH, RGB(40, 60, 80));
            if (m_wavePaused) {
                text(dc, waveX + waveW / 2 - 40, waveY + waveH / 2 - 8, "PAUSED", RGB(200, 150, 90), 14, FW_BOLD);
            } else {
                // big enough for the tuner (several periods of a low string)
                int N = std::max(waveW, 4096); if (N > 8192) N = 8192;
                if ((int)m_pitchBuf.size() < N) m_pitchBuf.assign((size_t)N, 0.0f);
                LiveAudioBus::instance().peekLatest(m_pitchBuf.data(), (size_t)N);
                HPEN pen = CreatePen(PS_SOLID, 1, RGB(0, 220, 255));
                HPEN oldPen = (HPEN)SelectObject(dc, pen);
                int mid = waveY + waveH / 2;
                for (int x = 0; x < waveW; ++x) {
                    float s = std::clamp(m_pitchBuf[(size_t)std::clamp(N - waveW + x, 0, N - 1)], -1.f, 1.f);
                    int yy = mid - (int)(s * (waveH / 2 - 4));
                    if (x == 0) MoveToEx(dc, waveX + x, yy, nullptr); else LineTo(dc, waveX + x, yy);
                }
                SelectObject(dc, oldPen); DeleteObject(pen);
                if (++m_tuneFrame >= 3) {
                    m_tuneFrame = 0;
                    float sq = 0.f; for (int i = 0; i < N; ++i) sq += m_pitchBuf[i] * m_pitchBuf[i];
                    float rms = std::sqrt(sq / (float)N), f;
                    if (rms > 0.004f && m_pitch.detect(m_pitchBuf.data(), (size_t)N, std::max(8000.0, P->m_openedRate.load()), f)) { m_lastHz = f; m_haveNote = true; }
                    else if (rms <= 0.004f) m_haveNote = false;
                }
            }
        }

        int tY = waveY + waveH + 8, tH = 80;
        fillRect(dc, waveX, tY, waveX + waveW, tY + tH, RGB(6, 8, 16));
        frameRect(dc, waveX, tY, waveX + waveW, tY + tH, RGB(40, 55, 95));
        if (!m_haveNote) {
            text(dc, waveX + 12, tY + tH / 2 - 8, "TUNER: play a note...", RGB(110, 120, 150), 14, FW_BOLD);
        } else {
            std::string name; int octave; float cents;
            freqToNote(m_lastHz, a4Hz, name, octave, cents);
            char big[32]; sprintf_s(big, "%s%d", name.c_str(), octave);
            text(dc, waveX + 12, tY + 6, big, RGB(120, 235, 255), 24, FW_BOLD, "Georgia");
            char freqBuf[32]; sprintf_s(freqBuf, "%.2f Hz", m_lastHz);
            text(dc, waveX + 100, tY + 12, freqBuf, RGB(160, 190, 220), 13);
            int barX = waveX + 12, barY = tY + tH - 22, barW = waveW - 24, barH = 12;
            fillRect(dc, barX, barY, barX + barW, barY + barH, RGB(20, 24, 40));
            frameRect(dc, barX, barY, barX + barW, barY + barH, RGB(50, 65, 100));
            int midX = barX + barW / 2;
            fillRect(dc, midX, barY, midX + 1, barY + barH, RGB(70, 90, 130));
            float c = std::clamp(cents, -50.0f, 50.0f);
            int needleX = midX + (int)(c / 50.0f * (barW / 2 - 4));
            float absC = std::fabs(cents);
            COLORREF nc = (absC < 5.0f) ? RGB(90, 230, 110) : (absC < 15.0f ? RGB(230, 210, 60) : RGB(235, 80, 70));
            fillRect(dc, needleX - 2, barY - 4, needleX + 2, barY + barH + 4, nc);
            char centsBuf[32]; sprintf_s(centsBuf, "%+.0f cents", cents);
            text(dc, barX, barY - 18, centsBuf, nc, 12, FW_BOLD);
            text(dc, barX + barW - 100, barY - 18, (absC < 5.0f) ? "IN TUNE" : (cents > 0 ? "SHARP - tune down" : "FLAT - tune up"), nc, 11, FW_BOLD);
        }
        text(dc, 16, H - 20, "Waveform tap is non-consuming (never steals audio from the amp path)", RGB(80, 110, 140), 11);

        // ─── Device list popup ────────────────────────────────────────────────
        if (m_showDeviceList) {
            int listX = cx, listY = 46 + 22, listW = ddW, itemH = 20;
            int shown = std::min((int)m_deviceListDevs.size(), 12);
            int listH = std::max(1, shown) * itemH + 4;
            fillRect(dc, listX, listY, listX + listW, listY + listH, RGB(20, 28, 48));
            frameRect(dc, listX, listY, listX + listW, listY + listH, RGB(80, 120, 180));
            for (int i = 0; i < shown; ++i) {
                int iy = listY + 2 + i * itemH;
                bool itemHot = inRect(listX, iy, listW, itemH);
                if (itemHot) fillRect(dc, listX + 1, iy, listX + listW - 1, iy + itemH, RGB(60, 80, 120));
                const auto& d = m_deviceListDevs[i];
                char lb[300];
                sprintf_s(lb, "[%d] %s   (%d ch, %d Hz)", d.index, d.name.c_str(), d.maxInputCh, d.mixRate);
                text(dc, listX + 6, iy + 3, lb, RGB(200, 220, 240), 12);
                if (clicked && itemHot) { P->m_chosenDevice = d.index; m_showDeviceList = false; }
            }
            if (clicked && !inRect(listX, listY, listW, listH) && !inRect(cx, 44, ddW, 22)) m_showDeviceList = false;
        }

        if (!tip.empty()) {
            int tw = (int)tip.size() * 7 + 20, th = 26;
            if (tipX + tw > W) tipX = std::max(8, W - tw - 8);
            if (tipY < 8) tipY = 8;
            fillRect(dc, tipX, tipY, tipX + tw, tipY + th, RGB(20, 30, 50));
            frameRect(dc, tipX, tipY, tipX + tw, tipY + th, RGB(200, 220, 255));
            text(dc, tipX + 8, tipY + 6, tip, RGB(220, 240, 255), 12);
        }
    }

private:
    GuitarInputCaptureMode* m_parent;
    bool m_prev = false;
    bool m_showDeviceList = false;
    std::vector<GuitarInputCaptureMode::DeviceInfo> m_deviceListDevs;
    bool  m_wavePaused = false;
    int   m_tuneA4Idx  = 0;
    std::vector<float> m_pitchBuf;
    PitchDetector m_pitch;
    int   m_tuneFrame = 0;
    float m_lastHz = 0.f;
    bool  m_haveNote = false;
    float m_rawHold = -99.f, m_outHold = -99.f;
};

// ──────────────────────────────────────────────────────────────────────────────
//  GuitarInputCaptureMode
// ──────────────────────────────────────────────────────────────────────────────
GuitarInputCaptureMode::GuitarInputCaptureMode() = default;
GuitarInputCaptureMode::~GuitarInputCaptureMode() { shutdown(); }

void GuitarInputCaptureMode::setError(const std::string& e) {
    std::lock_guard<std::mutex> lk(m_statusMutex);
    m_lastError = e;
}
std::string GuitarInputCaptureMode::lastError() const {
    std::lock_guard<std::mutex> lk(m_statusMutex);
    return m_lastError;
}

// ── Devices ──────────────────────────────────────────────────────────────────
void GuitarInputCaptureMode::refreshDevices() {
    ComInit com;
    std::vector<DeviceInfo> out;
    IMMDeviceEnumerator* en = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                   __uuidof(IMMDeviceEnumerator), (void**)&en)) && en) {
        IMMDeviceCollection* col = nullptr;
        UINT count = 0;
        if (SUCCEEDED(en->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &col)) && col) {
            col->GetCount(&count);
            for (UINT i = 0; i < count; ++i) {
                IMMDevice* dev = nullptr;
                if (FAILED(col->Item(i, &dev)) || !dev) continue;
                DeviceInfo d{ (int)i, friendlyNameOf(dev), "WASAPI", 0, "", 0 };
                LPWSTR id = nullptr;
                if (SUCCEEDED(dev->GetId(&id)) && id) { d.id = wideToUtf8(id); CoTaskMemFree(id); }
                IAudioClient* ac = nullptr;
                if (SUCCEEDED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&ac)) && ac) {
                    WAVEFORMATEX* mix = nullptr;
                    if (SUCCEEDED(ac->GetMixFormat(&mix)) && mix) {
                        d.maxInputCh = mix->nChannels; d.mixRate = (int)mix->nSamplesPerSec; CoTaskMemFree(mix);
                    }
                    ac->Release();
                }
                out.push_back(d);
                dev->Release();
            }
            col->Release();
        }
        en->Release();
    }
    std::lock_guard<std::mutex> lk(m_devMutex);
    m_devices = std::move(out);
}

std::vector<GuitarInputCaptureMode::DeviceInfo> GuitarInputCaptureMode::enumerateInputs() const {
    std::lock_guard<std::mutex> lk(m_devMutex);
    return m_devices;
}

int GuitarInputCaptureMode::chooseDevice(const std::vector<DeviceInfo>& devs) const {
    if (devs.empty()) return -1;
    auto lower = [](std::string s) { std::transform(s.begin(), s.end(), s.begin(), ::tolower); return s; };
    const std::string sel = lower(m_deviceSelector);
    const bool numeric = !sel.empty() && std::all_of(sel.begin(), sel.end(), [](unsigned char c) { return std::isdigit(c); });
    if (numeric) { int idx = std::stoi(sel); for (const auto& d : devs) if (d.index == idx) return idx; }
    if (!numeric && sel != "auto" && !sel.empty())
        for (const auto& d : devs) if (lower(d.name).find(sel) != std::string::npos || lower(d.id) == sel) return d.index;

    // auto: the UGM192's real hardware input under the ESI driver, then any
    // UGM192 non-virtual input, then the first endpoint. "VCHxx" endpoints are
    // ESI's virtual loopback channels, not the instrument input.
    for (const auto& d : devs) { auto n = lower(d.name);
        if (n.find("ugm192") != std::string::npos && n.find("vch") == std::string::npos && n.find("audio driver") != std::string::npos) return d.index; }
    for (const auto& d : devs) { auto n = lower(d.name);
        if (n.find("ugm192") != std::string::npos && n.find("vch") == std::string::npos) return d.index; }
    return devs.front().index;
}

void GuitarInputCaptureMode::printDevices(const std::vector<DeviceInfo>& devs, int chosen) const {
    std::cout << "\n[GuitarInput] WASAPI capture endpoints:\n";
    for (const auto& d : devs)
        std::cout << "   [" << d.index << "] " << d.name << "  (" << d.maxInputCh << " ch, " << d.mixRate << " Hz)"
                  << (d.index == chosen ? "   <= SELECTED" : "") << "\n";
}

// ── Lifecycle ────────────────────────────────────────────────────────────────
bool GuitarInputCaptureMode::init(const std::map<std::string, std::string>& params) {
    auto get = [&](const std::string& k, const std::string& d) { auto it = params.find(k); return it != params.end() ? it->second : d; };
    auto lower = [](std::string s) { std::transform(s.begin(), s.end(), s.begin(), ::tolower); return s; };
    auto boolp = [&](const std::string& k, bool d) {
        std::string v = lower(get(k, d ? "true" : "false"));
        return !(v == "0" || v == "false" || v == "no" || v == "off");
    };
    auto num = [&](const std::string& k, double d) { try { return std::stod(get(k, std::to_string(d))); } catch (...) { return d; } };

    m_deviceSelector = get("input_device", "auto");
    {
        std::string sr = lower(get("capture_sample_rate", "device"));
        double v = 0.0;
        if (sr != "device" && sr != "auto") { try { v = std::stod(sr); } catch (...) { v = 0.0; } }
        m_captureSr = (v >= 8000.0 && v <= 384000.0) ? v : 0.0;
    }
    m_engineTargetSr = (double)SAMPLE_RATE;
    { double sr = num("engine_sample_rate", 0.0); if (sr >= 8000.0 && sr <= 384000.0) m_engineTargetSr = sr; }

    m_wasapiExclusive = boolp("wasapi_exclusive", true);
    {   // capture_format: auto | float32 | int32 | int24in32 | int24 | int16
        const std::string cf = lower(get("capture_format", "auto"));
        m_captureFormat = cf == "float32" ? 1 : cf == "int32" ? 2 : cf == "int24in32" ? 3 : cf == "int24" ? 4 : cf == "int16" ? 5 : 0;
    }
    m_rawMode         = boolp("raw_mode", true);
    m_bufferSize      = (int)std::max(0.0, num("buffer_size", 0.0));
    m_inputTrim       = (float)num("input_trim", 1.0);
    m_monitorCap      = (size_t)std::max(0.0, num("monitor_latency_cap", 0.0));
    m_marginMs        = std::clamp(num("jitter_margin_ms", 2.0), 0.0, 50.0);
    m_packetsAhead    = std::clamp(num("packets_in_hand", 2.0), 1.0, 4.0);
    m_bridgeQuality   = (int)std::clamp(num("converter_quality", 12.0), 3.0, 64.0);
    m_bridgeAlwaysOn  = boolp("converter_always_on", false);
    {
        std::string ch = lower(get("input_channel", "auto"));
        m_inputChannel = (ch == "1" || ch == "left") ? 0 : (ch == "2" || ch == "right") ? 1 : (ch == "mix") ? 2 : -1;
    }

    refreshDevices();
    auto devs = enumerateInputs();
    int dev = chooseDevice(devs);
    m_chosenDevice = dev;
    printDevices(devs, dev);
    // No sound card (yet) is not an error: the input stays selected and simply
    // does nothing until a device appears.
    if (dev < 0) std::cerr << "[GuitarInput] no capture device found - staying selected, doing nothing\n";

    LiveAudioBus::instance().configure();
    return true;
}

void GuitarInputCaptureMode::start() {
    if (m_running.load()) return;
    std::lock_guard<std::mutex> lock(m_mutex);
    setupStream();
}

void GuitarInputCaptureMode::stop() {
    std::lock_guard<std::mutex> lock(m_mutex);
    closeStream();
}

void GuitarInputCaptureMode::restartStream() {
    std::lock_guard<std::mutex> lock(m_mutex);
    closeStream();
    setupStream();
}

void GuitarInputCaptureMode::shutdown() {
    m_ui.close();
    stop();
    if (m_settingsPanel) { m_settingsPanel->stop(); m_settingsPanel.reset(); }
}

bool GuitarInputCaptureMode::createScreen() {
    if (m_settingsPanel) return false;
    m_settingsPanel = std::make_unique<GuitarInputSettingsPanel>(this);
    m_settingsPanel->start("Guitar Input Settings", 900, 860);
    return true;
}

void GuitarInputCaptureMode::destroyScreen() {
    if (m_settingsPanel) { m_settingsPanel->stop(); m_settingsPanel.reset(); }
}

std::vector<float> GuitarInputCaptureMode::graphicsWaveformSnapshot() const {
    std::unique_lock<std::mutex> lk(m_graphicsMutex, std::try_to_lock);
    if (!lk.owns_lock()) return {};
    return m_graphicsSnapshot;
}

std::any GuitarInputCaptureMode::passInfo() const {
    std::map<std::string, std::string> info;
    info["mode"]    = "GuitarInputCapture";
    info["device"]  = std::to_string(m_chosenDevice.load());
    info["backend"] = m_exclusiveActive.load() ? "wasapi_exclusive" : "wasapi_shared";
    info["capture_rate"] = std::to_string((int)m_openedRate.load());
    info["engine_rate"]  = std::to_string((int)m_engineTargetSr);
    return info;
}

// ── Stream ───────────────────────────────────────────────────────────────────
// The capture thread owns every COM object (opened, used and released on the
// same MTA thread). start() waits for the open result so errors are reported
// synchronously, exactly like before.
bool GuitarInputCaptureMode::setupStream() {
    if (m_running.load()) return true;
    std::string id;
    {
        int idx = m_chosenDevice.load();
        auto devs = enumerateInputs();
        for (const auto& d : devs) if (d.index == idx) { id = d.id; m_openedName = d.name; }
        if (id.empty()) { setError("selected device is no longer present"); std::cerr << "[GuitarInput] " << lastError() << "\n"; return false; }
    }
    setError("");
    m_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    // shared: if the open outlives the 5 s wait, the thread still owns a live promise
    auto opened = std::make_shared<std::promise<bool>>();
    std::future<bool> fut = opened->get_future();
    m_keepRunning = true;
    m_thread = std::thread(&GuitarInputCaptureMode::captureThreadMain, this, id, opened);
    bool ok = fut.wait_for(std::chrono::seconds(5)) == std::future_status::ready && fut.get();
    if (!ok) {
        closeStream();
        std::cerr << "[GuitarInput] could not open '" << m_openedName << "': " << lastError() << "\n";
        return false;
    }
    char sb[320];
    sprintf_s(sb, "=== stream started: device='%s' rate=%.0f (panel %.0f) engine=%.0f %s%s period=%d ===",
              m_openedName.c_str(), m_openedRate.load(), m_deviceRate.load(), m_engineTargetSr,
              m_exclusiveActive ? "exclusive" : (m_autoConvert ? "shared+SRC" : "shared"),
              m_rawActive ? " RAW" : "", m_periodFrames.load());
    std::cout << "[GuitarInput] " << sb << "\n";
    diagLog("SESSION", sb);
    return true;
}

void GuitarInputCaptureMode::closeStream() {
    m_keepRunning = false;
    if (m_stopEvent) SetEvent((HANDLE)m_stopEvent);
    if (m_thread.joinable()) m_thread.join();
    if (m_stopEvent) { CloseHandle((HANDLE)m_stopEvent); m_stopEvent = nullptr; }
    if (m_running.exchange(false)) LiveAudioBus::instance().setActive(false);
}

void GuitarInputCaptureMode::captureThreadMain(std::string deviceId, std::shared_ptr<std::promise<bool>> opened) {
    ComInit com;
    IMMDeviceEnumerator* en = nullptr;
    IMMDevice*           dev = nullptr;
    IAudioClient*        ac = nullptr;
    IAudioCaptureClient* cap = nullptr;
    HANDLE               evt = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    WAVEFORMATEX*        mix = nullptr;
    WAVEFORMATEXTENSIBLE chosen{};
    bool openedOk = false;

    auto fail = [&](const std::string& why) { setError(why); };
    auto activate = [&]() -> bool {
        safeRelease(ac);
        return SUCCEEDED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&ac)) && ac;
    };
    auto setProps = [&](bool raw) {
        IAudioClient2* ac2 = nullptr;
        if (SUCCEEDED(ac->QueryInterface(__uuidof(IAudioClient2), (void**)&ac2)) && ac2) {
            AudioClientProperties p{};
            p.cbSize = sizeof(p);
            p.bIsOffload = FALSE;
            p.eCategory = AudioCategory_Other;   // not "Communications": no AEC/ducking side effects
            p.Options = raw ? AUDCLNT_STREAMOPTIONS_RAW : AUDCLNT_STREAMOPTIONS_NONE;
            ac2->SetClientProperties(&p);
            ac2->Release();
        }
    };

    do {
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en)) || !en) { fail("MMDeviceEnumerator failed"); break; }
        if (FAILED(en->GetDevice(utf8ToWide(deviceId).c_str(), &dev)) || !dev) { fail("device not found"); break; }
        if (!activate()) { fail("Activate(IAudioClient) failed"); break; }
        if (FAILED(ac->GetMixFormat(&mix)) || !mix) { fail("GetMixFormat failed"); break; }

        const DWORD panelRate = mix->nSamplesPerSec;
        const WORD  ch        = std::max<WORD>(1, mix->nChannels);
        const DWORD chMask    = (mix->wFormatTag == WAVE_FORMAT_EXTENSIBLE) ? reinterpret_cast<WAVEFORMATEXTENSIBLE*>(mix)->dwChannelMask
                                                                            : (ch == 1 ? SPEAKER_FRONT_CENTER : (SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT));
        m_deviceRate = (double)panelRate;
        const double forced = m_captureSr.load();
        const DWORD  rate   = forced > 0 ? (DWORD)forced : panelRate;
        const bool   raw    = m_rawMode.load() && rawSupported(dev);

        REFERENCE_TIME defP = 0, minP = 0;
        ac->GetDevicePeriod(&defP, &minP);
        HRESULT hr = E_FAIL;
        bool exclusive = false, autoConv = false, lowLat = false;

        // ── 1. EXCLUSIVE: the hardware runs at `rate`, our format, no mixer ──
        if (m_wasapiExclusive.load()) {
            struct Cand { WORD bits, valid; bool f; int id; };   // id = the "Sample format" choice (0 = auto: try all, best first)
            const Cand cands[] = { {32, 32, true, 1}, {32, 24, false, 3}, {24, 24, false, 4}, {32, 32, false, 2}, {16, 16, false, 5} };
            const int wantFmt = m_captureFormat.load();
            for (const auto& c : cands) {
                if (wantFmt != 0 && c.id != wantFmt) continue;
                WAVEFORMATEXTENSIBLE f = makeFormat(rate, ch, c.bits, c.valid, c.f, chMask);
                if (ac->IsFormatSupported(AUDCLNT_SHAREMODE_EXCLUSIVE, &f.Format, nullptr) != S_OK) continue;
                const int bufFrames = m_bufferSize.load();
                REFERENCE_TIME per = bufFrames > 0 ? (REFERENCE_TIME)(1e7 * bufFrames / rate + 0.5) : minP;
                per = std::max(per, minP);
                setProps(false);
                hr = ac->Initialize(AUDCLNT_SHAREMODE_EXCLUSIVE, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, per, per, &f.Format, nullptr);
                if (hr == AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED) {
                    UINT32 aligned = 0; ac->GetBufferSize(&aligned);
                    if (aligned && activate()) {
                        per = (REFERENCE_TIME)(1e7 * aligned / rate + 0.5);
                        setProps(false);
                        hr = ac->Initialize(AUDCLNT_SHAREMODE_EXCLUSIVE, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, per, per, &f.Format, nullptr);
                    }
                }
                if (SUCCEEDED(hr)) { chosen = f; exclusive = true; break; }
                if (!activate()) break;
            }
            if (!exclusive) std::cerr << "[GuitarInput] exclusive mode refused at " << rate << " Hz -> shared mode (same rate)\n";
        }

        // ── 2. SHARED at the panel rate: the mixer's own format, no conversion ──
        if (!exclusive && rate == panelRate) {
            if (!ac && !activate()) { fail("Activate failed"); break; }
            std::memcpy(&chosen, mix, std::min<size_t>(sizeof(chosen), sizeof(WAVEFORMATEX) + mix->cbSize));
            IAudioClient3* ac3 = nullptr;
            if (SUCCEEDED(ac->QueryInterface(__uuidof(IAudioClient3), (void**)&ac3)) && ac3) {
                UINT32 defF = 0, fundF = 0, minF = 0, maxF = 0;
                if (SUCCEEDED(ac3->GetSharedModeEnginePeriod(mix, &defF, &fundF, &minF, &maxF)) && fundF) {
                    UINT32 want = m_bufferSize.load() > 0 ? (UINT32)m_bufferSize.load() : minF;
                    want = std::clamp(((want + fundF - 1) / fundF) * fundF, minF, maxF);
                    setProps(raw);
                    hr = ac3->InitializeSharedAudioStream(AUDCLNT_STREAMFLAGS_EVENTCALLBACK, want, mix, nullptr);
                    lowLat = SUCCEEDED(hr);
                }
                ac3->Release();
            }
            if (!lowLat) {
                if (!activate()) { fail("Activate failed"); break; }
                setProps(raw);
                hr = ac->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, 0, 0, mix, nullptr);
            }
            if (FAILED(hr) && raw) {   // some drivers advertise RAW but refuse it
                if (!activate()) { fail("Activate failed"); break; }
                setProps(false);
                hr = ac->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, 0, 0, mix, nullptr);
                lowLat = false;
            }
        }

        // ── 3. SHARED at a FORCED rate != panel: Windows converts (debug path) ──
        if (!exclusive && rate != panelRate) {
            if (!activate()) { fail("Activate failed"); break; }
            chosen = makeFormat(rate, ch, 32, 32, true, chMask);
            setProps(raw);
            hr = ac->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                                0, 0, &chosen.Format, nullptr);
            autoConv = SUCCEEDED(hr);
        }

        if (FAILED(hr)) { fail("Initialize failed " + hrHex(hr)); break; }
        if (FAILED(ac->SetEventHandle(evt))) { fail("SetEventHandle failed"); break; }
        if (FAILED(ac->GetService(__uuidof(IAudioCaptureClient), (void**)&cap)) || !cap) { fail("GetService(IAudioCaptureClient) failed"); break; }

        UINT32 bufFrames = 0;
        ac->GetBufferSize(&bufFrames);
        REFERENCE_TIME streamLat = 0;
        int periodFrames = (int)bufFrames;
        if (!exclusive) {   // shared: the engine period, not the whole buffer
            IAudioClient3* ac3 = nullptr;
            UINT32 curF = 0;
            WAVEFORMATEX* cf = nullptr;
            if (SUCCEEDED(ac->QueryInterface(__uuidof(IAudioClient3), (void**)&ac3)) && ac3) {
                if (SUCCEEDED(ac3->GetCurrentSharedModeEnginePeriod(&cf, &curF)) && curF) periodFrames = (int)curF;
                if (cf) CoTaskMemFree(cf);
                ac3->Release();
            } else if (SUCCEEDED(ac->GetDevicePeriod(&streamLat, nullptr))) {
                periodFrames = (int)(streamLat * (double)rate / 1e7 + 0.5);
            }
        }

        // ── format bookkeeping + every buffer sized BEFORE the loop ──
        const WAVEFORMATEX* fmt = &chosen.Format;
        m_srcFloat     = isFloatFmt(fmt);
        m_srcBits      = fmt->wBitsPerSample;
        m_srcValidBits = validBitsOf(fmt);
        m_srcChannels  = fmt->nChannels;
        m_srcRate      = (double)fmt->nSamplesPerSec;

        const size_t maxIn = std::max<size_t>(bufFrames, 64) * 2;
        m_mono.assign(maxIn * std::max(1, m_srcChannels), 0.0f);   // also holds the float-interleaved copy
        // m_out holds the float-interleaved copy of non-float packets
        m_out.assign(maxIn * (size_t)std::max(1, m_srcChannels) + 64, 0.0f);
        {
            auto& bus = LiveAudioBus::instance();
            bus.setQuality(m_bridgeQuality.load());
            bus.setAlwaysConvert(m_bridgeAlwaysOn.load());
            bus.setMarginMs(m_marginMs.load());
            bus.setInputRate(m_srcRate);       // the bus converts this -> the universal rate
        }
        {
            std::lock_guard<std::mutex> lk(m_graphicsMutex);
            m_graphicsSnapshot.clear();
            m_graphicsSnapshot.reserve(maxIn);
        }
        m_chanEnergy[0] = m_chanEnergy[1] = 0.0;
        m_autoPick = 0;
        m_runSeconds = 0.0;
        m_baselineDepth = -1.0;
        m_baselineLearnAt = 3.0;
        m_packets = 0;
        m_lastUnderrunEvents = LiveAudioBus::instance().underrunEvents();

        m_exclusiveActive  = exclusive;
        m_autoConvert      = autoConv;
        m_lowLatencyShared = lowLat;
        m_rawActive        = raw && !exclusive;
        m_openedRate       = m_srcRate;
        m_openedChannels   = m_srcChannels;
        m_openedBits       = m_srcValidBits;
        m_openedFloat      = m_srcFloat;
        m_periodFrames     = periodFrames;
        openedOk = true;
    } while (false);

    if (mix) { CoTaskMemFree(mix); mix = nullptr; }
    opened->set_value(openedOk);

    if (openedOk) {
        DWORD taskIdx = 0;
        HANDLE mmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIdx);
        if (mmcss) AvSetMmThreadPriority(mmcss, AVRT_PRIORITY_CRITICAL);
        else SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);

        auto& bus = LiveAudioBus::instance();
        bus.setActive(true);
        m_running = true;
        ac->Start();
        HANDLE waits[2] = { evt, (HANDLE)m_stopEvent };
        while (m_keepRunning.load(std::memory_order_relaxed)) {
            DWORD w = WaitForMultipleObjects(2, waits, FALSE, 200);
            if (w == WAIT_OBJECT_0 + 1 || !m_keepRunning.load(std::memory_order_relaxed)) break;
            for (;;) {
                BYTE* data = nullptr; UINT32 frames = 0; DWORD flags = 0;
                HRESULT hr = cap->GetBuffer(&data, &frames, &flags, nullptr, nullptr);
                if (hr == AUDCLNT_S_BUFFER_EMPTY) break;
                if (FAILED(hr)) {
                    setError(hr == AUDCLNT_E_DEVICE_INVALIDATED ? "device removed / format changed in the driver panel -- press APPLY & RESTART"
                                                                : "GetBuffer failed " + hrHex(hr));
                    m_keepRunning = false;
                    break;
                }
                if (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY) m_discontinuities.fetch_add(1, std::memory_order_relaxed);
                processPacket(data, frames, (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0);
                cap->ReleaseBuffer(frames);
            }
        }
        ac->Stop();
        bus.setActive(false);
        m_running = false;
        if (mmcss) AvRevertMmThreadCharacteristics(mmcss);
    }

    safeRelease(cap);
    safeRelease(ac);
    safeRelease(dev);
    safeRelease(en);
    if (evt) CloseHandle(evt);
}

// Capture thread only. No allocation, no locks (try_lock for the snapshot), no I/O.
void GuitarInputCaptureMode::processPacket(const unsigned char* data, uint32_t frames, bool silent) {
    auto& bus = LiveAudioBus::instance();
    const int ch = std::max(1, m_srcChannels);
    if (frames == 0) return;
    const size_t maxFrames = m_mono.size() / (size_t)ch;
    if (frames > maxFrames) frames = (uint32_t)maxFrames;   // cannot happen (buffer-sized), but never overrun

    // m_mono doubles as scratch: interleaved float lives in its tail end when
    // the source isn't already float.
    float* mono = m_mono.data();
    const float trim = m_inputTrim.load(std::memory_order_relaxed);
    int pick = m_inputChannel.load(std::memory_order_relaxed);

    if (silent || !data) {
        std::fill(mono, mono + frames, 0.0f);
    } else {
        // 1) source format -> float interleaved
        const float* inter = nullptr;
        float* tmp = m_out.data();
        const size_t need = (size_t)frames * ch;
        if (m_srcFloat && m_srcBits == 32) {
            inter = reinterpret_cast<const float*>(data);
        } else if (need <= m_out.size()) {
            if (m_srcBits == 16) {
                const int16_t* p = reinterpret_cast<const int16_t*>(data);
                for (size_t i = 0; i < need; ++i) tmp[i] = p[i] * (1.0f / 32768.0f);
            } else if (m_srcBits == 24) {
                for (size_t i = 0; i < need; ++i) {
                    const unsigned char* b = data + i * 3;
                    int32_t v = (int32_t)((uint32_t)b[0] << 8 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 24) >> 8;
                    tmp[i] = v * (1.0f / 8388608.0f);
                }
            } else if (m_srcBits == 32) {   // 24-in-32 or 32-bit PCM: MSB-aligned
                const int32_t* p = reinterpret_cast<const int32_t*>(data);
                size_t i = 0;
#if defined(__AVX2__)
                const __m256 sc = _mm256_set1_ps(1.0f / 2147483648.0f);
                for (; i + 8 <= need; i += 8)
                    _mm256_storeu_ps(tmp + i, _mm256_mul_ps(_mm256_cvtepi32_ps(_mm256_loadu_si256((const __m256i*)(p + i))), sc));
#endif
                for (; i < need; ++i) tmp[i] = p[i] * (1.0f / 2147483648.0f);
            } else {
                std::fill(tmp, tmp + need, 0.0f);
            }
            inter = tmp;
        }

        if (!inter) {
            std::fill(mono, mono + frames, 0.0f);
        } else {
            // 2) auto channel: smoothed per-channel energy, switch only on a clear (6 dB) winner
            if (pick < 0) {
                if (ch >= 2) {
                    double e0 = 0, e1 = 0;
                    for (uint32_t i = 0; i < frames; ++i) { float a = inter[i * ch], b = inter[i * ch + 1]; e0 += a * a; e1 += b * b; }
                    const double k = 1.0 - std::exp(-(double)frames / (0.3 * m_srcRate));
                    m_chanEnergy[0] += k * (e0 / frames - m_chanEnergy[0]);
                    m_chanEnergy[1] += k * (e1 / frames - m_chanEnergy[1]);
                    const int other = 1 - m_autoPick;
                    if (m_chanEnergy[other] > 4.0 * m_chanEnergy[m_autoPick] && m_chanEnergy[other] > 1e-8) m_autoPick = other;
                } else m_autoPick = 0;
                pick = m_autoPick;
            }
            if (pick >= ch && pick != 2) pick = 0;
            m_activeChannel.store(pick, std::memory_order_relaxed);

            // 3) channel -> mono with trim (AVX for the common stereo-float case)
            if (ch == 1) {
                for (uint32_t i = 0; i < frames; ++i) mono[i] = inter[i] * trim;
            } else if (pick == 2) {
                const float g = trim / (float)ch;
                for (uint32_t i = 0; i < frames; ++i) { float s = 0.f; for (int c = 0; c < ch; ++c) s += inter[i * ch + c]; mono[i] = s * g; }
            } else if (ch == 2) {
                pickStereoFloat(inter, mono, frames, pick, trim);
            } else {
                for (uint32_t i = 0; i < frames; ++i) mono[i] = inter[i * ch + pick] * trim;
            }
        }
    }

    // peak meters (panel reads + clears them)
    {
        float pk = 0.f;
        for (uint32_t i = 0; i < frames; ++i) pk = std::max(pk, std::fabs(mono[i]));
        const float rawPk = trim > 1e-9f ? pk / trim : 0.f;
        if (rawPk > m_peakRaw.load(std::memory_order_relaxed)) m_peakRaw.store(rawPk, std::memory_order_relaxed);
        if (pk > m_peakOut.load(std::memory_order_relaxed)) m_peakOut.store(pk, std::memory_order_relaxed);
    }

    // graphics snapshot (pre-conversion, capture rate)
    if (m_graphicsCacheEnabled.load(std::memory_order_relaxed)) {
        std::unique_lock<std::mutex> lk(m_graphicsMutex, std::try_to_lock);
        if (lk.owns_lock()) {
            size_t n = std::min<size_t>(frames, m_graphicsSnapshot.capacity());
            m_graphicsSnapshot.assign(mono, mono + n);
        }
    }

    // ASIO full duplex is already delivering the guitar in its render callback:
    // keep metering, never push a second copy.
    if (bus.hasDirectProducer()) { m_packets.fetch_add(1, std::memory_order_relaxed); return; }

    // 4) hand it to the bus AT THE CAPTURE RATE -- the bus converts to the
    //    universal rate where the engine pulls (one fixed point, LiveAudioBus.h)
    // How much sound is kept in hand (live, no restart): packets + margin.
    bus.setPacketsAhead(m_packetsAhead.load(std::memory_order_relaxed));
    bus.setMarginMs(m_marginMs.load(std::memory_order_relaxed));
    bus.setMaxDepth(m_monitorCap.load(std::memory_order_relaxed));
    bus.push(mono, frames);

    // status for the panel (the bus owns the converter now)
    m_bridgeMode.store(bus.converterMode(), std::memory_order_relaxed);
    m_bridgeTaps.store(bus.converterTaps(), std::memory_order_relaxed);
    m_bridgeLatencyMs.store(bus.converterLatencyMs(), std::memory_order_relaxed);
    m_driftPpm.store(bus.driftPpm(), std::memory_order_relaxed);
    m_targetDepth.store(bus.targetDepthNow(), std::memory_order_relaxed);

    m_packets.fetch_add(1, std::memory_order_relaxed);
}


// ─── Raylib screen: lepp_fxui.exe "soundcard" ────────────────────────────────
// Every option, stat and tool of GuitarInputSettingsPanel. It writes the same
// members the classic window writes, so the audio path cannot tell them apart.
bool GuitarInputCaptureMode::createRaylibScreen() {
    using namespace fxpanel;
    static const std::vector<double> srVals = { 0, 44100, 48000, 88200, 96000, 176400, 192000 };
    static const std::vector<int> bufVals = { 0, 32, 48, 64, 96, 128, 192, 256, 512, 1024 };
    static const std::vector<int> qVals = { 6, 12, 24 };
    auto indexOf = [](const auto& list, auto v) { for (size_t i = 0; i < list.size(); ++i) if (std::fabs((double)list[i] - (double)v) < 1.0) return (float)i; return 0.f; };
    std::vector<Row> rows = {
        selector("Sample rate", "A", { "Device", "44100", "48000", "88200", "96000", "176400", "192000" },
                 [this, indexOf] { return indexOf(srVals, m_captureSr.load()); }, [this](float v) { m_captureSr = srVals[(size_t)std::lround(v)]; }),
        selector("Buffer", "A", { "Auto (min)", "32", "48", "64", "96", "128", "192", "256", "512", "1024" },
                 [this, indexOf] { return indexOf(bufVals, m_bufferSize.load()); }, [this](float v) { m_bufferSize = bufVals[(size_t)std::lround(v)]; }),
        selector("Channel", "A", { "Auto", "1 (left)", "2 (right)", "Mix" }, [this] { return (float)m_inputChannel.load() + 1.f; }, [this](float v) { m_inputChannel = (int)std::lround(v) - 1; }),
        toggle("Exclusive", "A", [this] { return m_wasapiExclusive.load() ? 1.f : 0.f; }, [this](float v) { m_wasapiExclusive = v > 0.5f; }),
        toggle("RAW", "A", [this] { return m_rawMode.load() ? 1.f : 0.f; }, [this](float v) { m_rawMode = v > 0.5f; }),
        selector("Quality", "A", { "6", "12", "24" }, [this, indexOf] { return indexOf(qVals, m_bridgeQuality.load()); }, [this](float v) { m_bridgeQuality = qVals[(size_t)std::lround(v)]; }),
        toggle("Drift always", "A", [this] { return m_bridgeAlwaysOn.load() ? 1.f : 0.f; }, [this](float v) { m_bridgeAlwaysOn = v > 0.5f; }),
        knob("In hand", "A", 1.f, 4.f, [this] { return (float)m_packetsAhead.load(); }, [this](float v) { m_packetsAhead = std::clamp((double)v, 1.0, 4.0); }),
        knob("Margin", "A", 0.f, 50.f, [this] { return (float)m_marginMs.load(); }, [this](float v) { m_marginMs = v; }),
        knob("Cap", "A", 0.f, 32768.f, [this] { return (float)m_monitorCap.load(); }, [this](float v) { m_monitorCap = (size_t)v; }),
        knob("TRIM", "A", -12.f, 36.f, [this] { return 20.f * std::log10(std::max(m_inputTrim.load(), 1e-6f)); }, [this](float v) { m_inputTrim = std::pow(10.f, v / 20.f); }),
        button("Apply", "A", [this] { restartStream(); }),
    };
    struct Tools { std::vector<float> buf; PitchDetector pitch; int frame = 0; float hz = 0.f; bool have = false, paused = false; int a4 = 440; std::vector<DeviceInfo> devs; };
    auto tools = std::make_shared<Tools>();
    refreshDevices();
    tools->devs = enumerateInputs();
    return open(m_ui, this, "soundcard", "LEPP Sound Card Input", std::move(rows),
        [this, tools](fxui::Shared& s) {
            s.textCount = std::min<int>((int)tools->devs.size(), 12);
            s.textSelected = m_chosenDevice.load();
            for (int i = 0; i < s.textCount; ++i) {
                const DeviceInfo& d = tools->devs[(size_t)i];
                s.deviceIndex[i] = d.index;
                copyText(s.text[i], sizeof(s.text[i]), d.name + "  (" + std::to_string(d.maxInputCh) + " ch, " + std::to_string(d.mixRate) + " Hz)");
            }
            s.meterIn = m_peakRaw.exchange(0.f); s.meterOut = m_peakOut.exchange(0.f);
            s.sampleRate = (float)m_openedRate.load();

            // Status: the same four lines as the classic window
            char b[200];
            const bool on = m_running.load();
            if (on) {
                const char* mode = m_exclusiveActive.load() ? "EXCLUSIVE" : m_autoConvert.load() ? "shared + Windows SRC" : m_lowLatencyShared.load() ? "shared (low-latency)" : "shared";
                const double r = m_openedRate.load(); const int per = m_periodFrames.load();
                sprintf_s(b, "RUNNING  %s%s  |  %.0f Hz  %dch %d-bit %s  |  period %d fr = %.2f ms", mode, m_rawActive.load() ? " RAW" : "", r,
                          m_openedChannels.load(), m_openedBits.load(), m_openedFloat.load() ? "float" : "int", per, r > 0 ? 1000.0 * per / r : 0.0);
            } else sprintf_s(b, "STOPPED  %s", lastError().c_str());
            copyText(s.status[0], sizeof(s.status[0]), b); s.statusBad[0] = !on;
            const bool mismatch = on && std::fabs(m_openedRate.load() - m_deviceRate.load()) > 0.5;
            sprintf_s(b, "Driver panel rate: %.0f Hz%s", m_deviceRate.load(), mismatch ? "   <-- different from the stream rate (Windows is converting)" : "   (matches)");
            copyText(s.status[1], sizeof(s.status[1]), b); s.statusBad[1] = mismatch;
            static const char* bm[] = { "copy (bypass)", "drift-correct", "convert" };
            auto& bus = LiveAudioBus::instance();
            sprintf_s(b, "Converter: %.0f -> %.0f Hz  %s  taps %d  delay %.3f ms  drift %+.1f ppm", m_openedRate.load(), bus.outputRate(),
                      bm[std::clamp(m_bridgeMode.load(), 0, 2)], m_bridgeTaps.load(), m_bridgeLatencyMs.load(), m_driftPpm.load());
            copyText(s.status[2], sizeof(s.status[2]), b); s.statusBad[2] = 0;
            const double es = std::max(1.0, m_openedRate.load());
            sprintf_s(b, "Bus: depth %zu / target %zu (%.1f ms)  gaps %llu  cap-skips %llu  drops %llu  dev-overruns %llu  pads %llu", bus.depth(), m_targetDepth.load(),
                      1000.0 * bus.depth() / es, (unsigned long long)bus.underrunEvents(), (unsigned long long)bus.capSkipCount(), (unsigned long long)bus.dropCount(),
                      (unsigned long long)m_discontinuities.load(), (unsigned long long)m_silencePads.load());
            copyText(s.status[3], sizeof(s.status[3]), b);
            s.statusBad[3] = !(bus.underrunEvents() <= 1 && bus.capSkipCount() == 0 && bus.dropCount() == 0 && m_discontinuities.load() == 0);

            // Waveform + tuner, from the same non-consuming tap
            s.tunePaused = tools->paused; s.tuneA4 = tools->a4;
            if (!tools->paused) {
                const size_t N = 4096;
                if (tools->buf.size() < N) tools->buf.assign(N, 0.f);
                bus.peekLatest(tools->buf.data(), N);
                for (int i = 0; i < fxui::kScopePoints; ++i) s.scope[i] = tools->buf[N - (size_t)fxui::kScopePoints * 2 + (size_t)i * 2];
                if (++tools->frame >= 3) {
                    tools->frame = 0;
                    float sq = 0.f; for (size_t i = 0; i < N; ++i) sq += tools->buf[i] * tools->buf[i];
                    const float rms = std::sqrt(sq / (float)N); float f;
                    if (rms > 0.004f && tools->pitch.detect(tools->buf.data(), N, std::max(8000.0, m_openedRate.load()), f)) { tools->hz = f; tools->have = true; }
                    else if (rms <= 0.004f) tools->have = false;
                }
            }
            s.tuneHave = tools->have; s.tuneHz = tools->hz;
            if (tools->have) {
                std::string name; int octave; float cents;
                freqToNote(tools->hz, (float)tools->a4, name, octave, cents);
                s.tuneCents = cents;
                copyText(s.tuneNote, sizeof(s.tuneNote), name + std::to_string(octave));
            }
        },
        [this, tools](const fxui::Cmd& c) {
            if (c.kind == fxui::ScDevice) m_chosenDevice = c.a;
            else if (c.kind == fxui::ScRefresh) { refreshDevices(); tools->devs = enumerateInputs(); }
            else if (c.kind == fxui::ScResetStats) { LiveAudioBus::instance().resetStats(); m_discontinuities = 0; m_silencePads = 0; }
            else if (c.kind == fxui::ScPause) tools->paused = !tools->paused;
            else if (c.kind == fxui::ScA4) tools->a4 = tools->a4 == 440 ? 432 : 440;
        });
}
