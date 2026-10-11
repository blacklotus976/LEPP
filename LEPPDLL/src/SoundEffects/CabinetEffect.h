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
// ZERO added latency, constant CPU per block:
//   head : the first kP taps are a direct FIR (AVX2), so the output responds on
//          the very same sample;
//   tail : the rest is a uniformly-partitioned FFT convolution (overlap-save,
//          partition kP, FFTW) whose result is due exactly one partition later
//          -- by construction it never needs future input.
//
// Params (apiconfig SOUND_EFFECTS "cabinet"):
//   ir_path        the IR .wav
//   mix            0..1 dry/wet
//   output_db      output gain
//   max_length_ms  longer IRs are cut (with a short fade) -- cab IRs live in
//                  the first ~20-100 ms; the rest is room and CPU
#pragma once
#include "ISoundEffect.h"
#include <vector>
#include <string>
#include <memory>

class CabinetEffect : public ISoundEffect {
public:
    CabinetEffect();
    ~CabinetEffect() override;
    bool init(const std::map<std::string, std::string>& params, int sampleRate) override;
    bool init(const std::map<std::string, std::string>& params) override { return init(params, 48000); }
    void process(float* buffer, size_t frameCount) override;
    void reset() override;
    const char* name() const override { return "cabinet"; }

private:
    static constexpr int kP = 128;   // partition = direct-FIR head length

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
        int blockPos = 0;
        void build(const std::vector<float>& ir, void* planFwd, void* planInv, float* fftIn, void* fftOut, float* ifftOut);
        void clear();
        float processSample(float x, void* planFwd, void* planInv, float* fftIn, void* fftOut, float* ifftOut);
    };

    Convolver m_conv[2];
    bool  m_stereoIR = false;
    bool  m_wasMono = true;
    float m_mix = 1.0f, m_gain = 1.0f;
    double m_sr = 48000.0;

    // FFTW (opaque here so this header needs no fftw3.h); plans made once in init().
    void*  m_planFwd = nullptr;
    void*  m_planInv = nullptr;
    float* m_fftIn = nullptr;     // 2*kP real
    void*  m_fftOut = nullptr;    // kP+1 complex
    float* m_ifftOut = nullptr;   // 2*kP real
};
