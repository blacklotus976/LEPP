// CabinetEffect.h
// Speaker-cabinet impulse-response (IR) convolution.
//
// A real guitar sound is an amp driving a SPEAKER in a wooden box, recorded by
// a microphone. That speaker + box + mic shapes the tone more than anything
// else (it removes the fizz above ~5 kHz and adds body). An IR is a recording
// of how one real cab + mic responds; convolving the signal with it makes the
// signal sound as if it came out of that cab. Load any cab IR .wav (mono or
// stereo, any sample rate -- it is converted to the engine rate once, at load).
//
// Using it: add "cabinet" AFTER the amp, press its UI button, pick an IR .wav.
// Without an IR it passes audio through untouched. The last IR picked is
// remembered (%APPDATA%\LEPP\cabinet_ir.txt) and reloaded next time;
// "ir_path" in the params overrides it.
//
// ZERO added latency, constant CPU per block:
//   head : the first kP taps are a direct FIR (AVX2), so the output responds on
//          the very same sample;
//   tail : the rest is a uniformly-partitioned FFT convolution (overlap-save,
//          partition kP, FFTW) whose result is due exactly one partition later
//          -- by construction it never needs future input.
// A new IR is built off the audio thread and swapped in atomically.
//
// Params (apiconfig SOUND_EFFECTS "cabinet"):
//   ir_path        the IR .wav ("" = the remembered one, or pass-through)
//   mix            0..1 dry/wet
//   output_db      output gain
//   max_length_ms  longer IRs are cut (with a short fade) -- cab IRs live in
//                  the first ~20-100 ms; the rest is room and CPU
#pragma once
#include "ISoundEffect.h"
#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <vector>

class CabinetEffect : public ISoundEffect {
public:
    CabinetEffect();
    ~CabinetEffect() override;
    bool init(const std::map<std::string, std::string>& params, int sampleRate) override;
    bool init(const std::map<std::string, std::string>& params) override { return init(params, 48000); }
    void process(float* buffer, size_t frameCount) override;
    void reset() override;
    const char* name() const override { return "cabinet"; }

    // Loads an IR (non-real-time thread) and swaps it in. False = kept the old one.
    bool loadIR(const std::string& path);
    int onset() const { return m_onset.load(); }   // the loaded IR's first strong sample (its arrival), at the engine rate
    std::map<std::string, std::string> currentSettings() const override;

protected:
    // The UI button: a file picker for the IR (there is no other screen). It
    // runs on its own thread so the caller (the host's UI) never blocks; the
    // destructor closes a picker that is still open.
    bool createScreen() override;

private:
    static constexpr int kP = 128;   // partition = direct-FIR head length

    struct Fft;   // FFTW plans + scratch (opaque: this header needs no fftw3.h)

    // One mono convolver (one IR channel).
    struct Convolver {
        std::vector<float> head;          // kP taps, time-reversed for the dot product
        std::vector<float> hist;          // 2*kP: input history, duplicated for contiguous AVX loads
        int histPos = 0;
        int K = 0;                        // tail partitions
        std::vector<float> Hre, Him;      // K x (kP+1) tail partition spectra (split complex)
        std::vector<float> Xre, Xim;      // K x (kP+1) frequency-domain delay line
        int fdlPos = 0;
        std::vector<float> olsIn;         // 2*kP overlap-save input (previous + current block)
        std::vector<float> tailOut;       // kP: tail samples for the current output block
        std::vector<float> yr, yi;        // kP+1 accumulators
        int blockPos = 0;
        void build(const std::vector<float>& ir, Fft& fft);
        void clear();
        float processSample(float x, Fft& fft);
    };

    // Everything that depends on the IR: built off-thread, swapped atomically.
    struct Kernel {
        Convolver conv[2];
        bool stereoIR = false;
        bool wasMono = true;
        size_t taps = 0;
    };

    std::unique_ptr<Fft> m_fft;
    std::atomic<Kernel*> m_live{ nullptr };     // audio thread only reads/uses this
    std::atomic<Kernel*> m_next{ nullptr };     // published by loadIR(), taken by process()
    std::atomic<Kernel*> m_trash{ nullptr };    // retired by process(), freed by loadIR()/dtor
    std::thread m_picker;                        // the open IR file picker, if any
    std::atomic<unsigned long> m_pickerTid{ 0 }; // its thread id (to close its dialog)
    std::atomic<bool> m_picking{ false };
    float  m_mix = 1.0f, m_gain = 1.0f;
    double m_sr = 48000.0, m_maxMs = 100.0;
    std::string m_irPath;   // the IR currently loaded (persisted)
    std::atomic<int> m_onset{ 0 };
};
