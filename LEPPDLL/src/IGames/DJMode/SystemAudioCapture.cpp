// M_PI is a non-standard extension MSVC only defines when this is set
// BEFORE <cmath> is included — this file apparently never got compiled in
// a from-scratch build before now (unrelated to any change in this
// session), so this was a latent, pre-existing bug just never hit yet.
#define _USE_MATH_DEFINES
#include "SystemAudioCapture.h"
#include "PitchDetector.h"     // existing YIN — src/PitchDetector.h, already header-only
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <set>

static const char* kPcNames[12] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};

std::string SystemAudioCapture::midiToNoteName(int midi) {
    return "note_" + std::string(kPcNames[((midi % 12) + 12) % 12]) + std::to_string(midi / 12 - 1);
}

namespace {
struct ChordTemplate { const char* suffix; std::vector<int> intervals; };
const std::vector<ChordTemplate>& chordTemplates() {
    static const std::vector<ChordTemplate> t = {
        {"maj",  {0,4,7}},   {"min",  {0,3,7}},   {"dim",  {0,3,6}},
        {"aug",  {0,4,8}},   {"sus2", {0,2,7}},   {"sus4", {0,5,7}},
        {"maj7", {0,4,7,11}},{"min7", {0,3,7,10}},{"7",    {0,4,7,10}},
        {"m7b5", {0,3,6,10}},{"dim7", {0,3,6,9}},
    };
    return t;
}
} // namespace

SystemAudioCapture::SystemAudioCapture() {
    m_noteEnergy.assign(128, 0.0f);
    m_noteActive.assign(128, false);
    m_noteHold.assign(128, 0);
}
SystemAudioCapture::~SystemAudioCapture() { stop(); }

bool SystemAudioCapture::start(int sampleRate, int bufferFrames,
                               std::function<void(const std::string&, bool)> onNote) {
    if (m_running.load()) return false;
    m_sampleRate   = sampleRate;
    m_bufferFrames = bufferFrames;
    m_onNote       = std::move(onNote);

    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);   // no-op if already init'd

    IMMDeviceEnumerator* pEnum = nullptr;
    hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr,
                          CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&pEnum);
    if (FAILED(hr)) { std::cerr << "[SysAudio] No enumerator\n"; return false; }
    hr = pEnum->GetDefaultAudioEndpoint(eRender, eConsole, &m_device);
    pEnum->Release();
    if (FAILED(hr)) { std::cerr << "[SysAudio] No default output\n"; return false; }

    hr = m_device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&m_audioClient);
    if (FAILED(hr)) return false;

    WAVEFORMATEX* pFmt = nullptr;
    hr = m_audioClient->GetMixFormat(&pFmt);
    if (FAILED(hr)) return false;

    hr = m_audioClient->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                   AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                   0, 0, pFmt, nullptr);
    CoTaskMemFree(pFmt);
    if (FAILED(hr)) { std::cerr << "[SysAudio] Initialize failed\n"; return false; }

    m_event = CreateEvent(nullptr, FALSE, FALSE, nullptr);
    m_audioClient->SetEventHandle(m_event);
    hr = m_audioClient->GetService(__uuidof(IAudioCaptureClient), (void**)&m_captureClient);
    if (FAILED(hr)) return false;

    m_fftInput  = (float*)fftwf_malloc(sizeof(float) * m_fftSize);
    m_fftOutput = (fftwf_complex*)fftwf_malloc(sizeof(fftwf_complex) * (m_fftSize / 2 + 1));
    m_fftPlan   = fftwf_plan_dft_r2c_1d(m_fftSize, m_fftInput, m_fftOutput, FFTW_ESTIMATE);
    if (!m_fftPlan) return false;

    m_ring.assign(m_fftSize, 0.0f);
    m_ringHead = 0;
    m_ringFull = false;

    hr = m_audioClient->Start();
    if (FAILED(hr)) return false;

    m_running.store(true);
    m_thread = std::thread(&SystemAudioCapture::captureLoop, this);
    std::cout << "[SystemAudioCapture] Started (loopback)\n";
    return true;
}

void SystemAudioCapture::stop() {
    if (!m_running.exchange(false)) return;
    if (m_event) SetEvent(m_event);
    if (m_thread.joinable()) m_thread.join();
    if (m_audioClient) m_audioClient->Stop();
    if (m_captureClient) { m_captureClient->Release(); m_captureClient = nullptr; }
    if (m_audioClient)   { m_audioClient->Release();   m_audioClient   = nullptr; }
    if (m_device)        { m_device->Release();        m_device        = nullptr; }
    if (m_event)         { CloseHandle(m_event);       m_event         = nullptr; }
    if (m_fftPlan)   fftwf_destroy_plan(m_fftPlan);
    if (m_fftInput)  fftwf_free(m_fftInput);
    if (m_fftOutput) fftwf_free(m_fftOutput);
    m_fftPlan = nullptr; m_fftInput = nullptr; m_fftOutput = nullptr;
}

void SystemAudioCapture::captureLoop() {
    while (m_running.load()) {
        if (WaitForSingleObject(m_event, 50) == WAIT_TIMEOUT) continue;
        if (!m_running.load()) break;

        BYTE*  pData      = nullptr;
        UINT32 framesRead = 0;
        DWORD  flags      = 0;
        HRESULT hr = m_captureClient->GetBuffer(&pData, &framesRead, &flags, nullptr, nullptr);
        if (FAILED(hr) || !pData || framesRead == 0) {
            if (SUCCEEDED(hr)) m_captureClient->ReleaseBuffer(0);
            continue;
        }

        // The shared-mode mix format is float32 stereo on every Windows box
        // that has a real output device — average to mono. Non-stereo formats
        // are rare enough here that "take the first channel" is fine.
        auto* f = reinterpret_cast<float*>(pData);
        std::vector<float> mono(framesRead);
        for (UINT32 i = 0; i < framesRead; ++i) mono[i] = f[i * 2];
        m_captureClient->ReleaseBuffer(framesRead);

        {
            std::lock_guard<std::mutex> lk(m_dataMutex);
            m_waveform = mono;
            if (m_waveform.size() > 4096) m_waveform.resize(4096);
        }

        for (float s : mono) {
            m_ring[m_ringHead] = s;
            m_ringHead = (m_ringHead + 1) % m_fftSize;
            if (m_ringHead == 0) m_ringFull = true;
        }

        if (m_ringFull) analyseBuffer();
    }
}

void SystemAudioCapture::analyseBuffer() {
    // 1. Windowed FFT
    for (int i = 0; i < m_fftSize; ++i) {
        int idx = (m_ringHead + i) % m_fftSize;
        float w = 0.5f * (1.0f - std::cos(2.0f * (float)M_PI * i / (m_fftSize - 1)));
        m_fftInput[i] = m_ring[idx] * w;
    }
    fftwf_execute(m_fftPlan);

    int numBins = m_fftSize / 2 + 1;
    std::vector<float> mag(numBins);
    for (int i = 0; i < numBins; ++i)
        mag[i] = std::sqrt(m_fftOutput[i][0] * m_fftOutput[i][0] +
                           m_fftOutput[i][1] * m_fftOutput[i][1]);
    { std::lock_guard<std::mutex> lk(m_dataMutex); m_magnitudes = mag; }

    // 2. RMS from spectrum
    double rmsSum = 0.0;
    for (int i = 1; i < numBins; ++i) rmsSum += (double)mag[i] * mag[i];
    float rms = (float)std::sqrt(rmsSum / numBins) * 0.01f;
    m_rms.store(rms);

    // 3. YIN on the time-domain ring buffer for the dominant pitch — fast,
    //    accurate for monophonic melody lines (the main "what note is this"
    //    readout). Silence gate stops it chasing noise floor.
    {
        std::vector<float> time(m_fftSize);
        for (int i = 0; i < m_fftSize; ++i) time[i] = m_ring[(m_ringHead + i) % m_fftSize];
        static PitchDetector yin;
        float hz = 0.0f;
        if (rms > 0.003f && yin.detect(time.data(), time.size(), (double)m_sampleRate, hz, 55.0f, 1200.0f)) {
            m_pitchHz.store(hz);
            int midi = (int)std::lround(69.0 + 12.0 * std::log2(hz / 440.0));
            std::lock_guard<std::mutex> lk(m_dataMutex);
            m_dominantNote = (midi >= 0 && midi < 128) ? midiToNoteName(midi) : "";
        } else {
            m_pitchHz.store(0.0f);
            std::lock_guard<std::mutex> lk(m_dataMutex);
            m_dominantNote.clear();
        }
    }

    // 4. Harmonic scoring per MIDI note → chromagram (for polyphonic / chords)
    static const float hw[] = {1.0f, 0.55f, 0.35f, 0.25f, 0.18f};
    std::vector<float> chroma(12, 0.0f);
    std::vector<float> scores(128, 0.0f);
    float maxScore = 1e-9f;
    for (int midi = 21; midi <= 108; ++midi) {
        float f0 = 440.0f * std::pow(2.0f, (midi - 69) / 12.0f);
        float score = 0.0f;
        for (int h = 1; h <= 5; ++h) {
            float fh = f0 * h;
            if (fh >= m_sampleRate * 0.5f) break;
            int bin = (int)std::round(fh * m_fftSize / m_sampleRate);
            if (bin >= numBins) break;
            float e = mag[bin];
            if (bin > 0)            e = std::max(e, mag[bin - 1]);
            if (bin + 1 < numBins)  e = std::max(e, mag[bin + 1]);
            score += e * hw[h - 1];
        }
        score *= 0.0015f;
        scores[midi] = score;
        if (score > maxScore) maxScore = score;
        chroma[midi % 12] += score;
    }

    // 5. Silence gate
    if (maxScore < 0.003f) {
        for (int m = 21; m <= 108; ++m) {
            if (m_noteActive[m]) {
                m_noteActive[m] = false;
                if (m_onNote) m_onNote(midiToNoteName(m), false);
            }
        }
        std::lock_guard<std::mutex> lk(m_dataMutex);
        m_activeNotes.clear();
        m_activeChords.clear();
        return;
    }

    // 6. Smooth per-note energy (fast attack, slower release)
    static const float ATK = 0.55f, REL = 0.30f;
    for (int m = 21; m <= 108; ++m) {
        float a = (scores[m] > m_noteEnergy[m]) ? ATK : REL;
        m_noteEnergy[m] = m_noteEnergy[m] * (1.0f - a) + scores[m] * a;
    }

    // 7. Peak-pick active notes (NMS within ±2 semitones)
    std::vector<std::pair<int,float>> cands;
    for (int m = 21; m <= 108; ++m)
        if (m_noteEnergy[m] >= maxScore * 0.20f) cands.push_back({m, m_noteEnergy[m]});
    std::sort(cands.begin(), cands.end(),
              [](auto& a, auto& b){ return a.second > b.second; });
    std::vector<int> filtered;
    for (auto& c : cands) {
        bool dominated = false;
        for (int f : filtered) if (std::abs(c.first - f) <= 2) { dominated = true; break; }
        if (!dominated) { filtered.push_back(c.first); if (filtered.size() >= 6) break; }
    }
    std::set<int> want(filtered.begin(), filtered.end());

    // 8. Note-on/off with min hold
    for (int m = 21; m <= 108; ++m) if (m_noteHold[m] > 0) --m_noteHold[m];
    for (int m = 21; m <= 108; ++m) {
        bool w = want.count(m) > 0;
        if (!m_noteActive[m] && w) {
            m_noteActive[m] = true; m_noteHold[m] = 3;
            if (m_onNote) m_onNote(midiToNoteName(m), true);
        } else if (m_noteActive[m] && !w && m_noteHold[m] == 0) {
            m_noteActive[m] = false;
            if (m_onNote) m_onNote(midiToNoteName(m), false);
        }
    }

    // 9. Chord detection: from chroma, take pitch classes over 35 % of the
    //    loudest, match the exact set against chord templates, one candidate
    //    per possible root.
    std::vector<int> activePcs;
    float chromaMax = *std::max_element(chroma.begin(), chroma.end());
    if (chromaMax > 1e-9f)
        for (int i = 0; i < 12; ++i)
            if (chroma[i] / chromaMax > 0.35f) activePcs.push_back(i);

    std::vector<std::string> chords;
    if (activePcs.size() >= 3) {
        for (int root : activePcs) {
            std::vector<int> rel;
            for (int pc : activePcs) rel.push_back(((pc - root) + 12) % 12);
            std::sort(rel.begin(), rel.end());
            for (auto& tmpl : chordTemplates()) {
                std::vector<int> ti = tmpl.intervals;
                std::sort(ti.begin(), ti.end());
                if (rel == ti) {
                    std::string n = std::string(kPcNames[root]) + tmpl.suffix;
                    if (std::find(chords.begin(), chords.end(), n) == chords.end())
                        chords.push_back(n);
                }
            }
        }
    }

    { std::lock_guard<std::mutex> lk(m_dataMutex);
      m_activeNotes = filtered; m_activeChords = chords; }
}

// ─── snapshot accessors ────────────────────────────────────────────────────
std::string SystemAudioCapture::getDominantNote() const
    { std::lock_guard<std::mutex> lk(m_dataMutex); return m_dominantNote; }
std::vector<int> SystemAudioCapture::getActiveNotes() const
    { std::lock_guard<std::mutex> lk(m_dataMutex); return m_activeNotes; }
std::vector<std::string> SystemAudioCapture::getActiveChords() const
    { std::lock_guard<std::mutex> lk(m_dataMutex); return m_activeChords; }
void SystemAudioCapture::getMagnitudes(std::vector<float>& out) const
    { std::lock_guard<std::mutex> lk(m_dataMutex); out = m_magnitudes; }
void SystemAudioCapture::getWaveform(std::vector<float>& out) const
    { std::lock_guard<std::mutex> lk(m_dataMutex); out = m_waveform; }