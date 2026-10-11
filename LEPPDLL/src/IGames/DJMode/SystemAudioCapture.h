// SystemAudioCapture.h
// WASAPI loopback capture of whatever the PC is playing (Spotify, YouTube,
// any app, all mixed) + FFT chromagram + YIN pitch + chord-template match.
// Self-contained: no GameEngine, no IGame, no ImGui dependency at all —
// DJModeGame just owns one and reads snapshots from the UI thread.
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <Audioclient.h>
#include <mmdeviceapi.h>
#include <fftw3.h>
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class SystemAudioCapture {
public:
    SystemAudioCapture();
    ~SystemAudioCapture();

    // `onNote` fires on the capture thread whenever a note transitions
    // active->inactive or vice versa. It is called for BOTH edges regardless
    // of whether routing is enabled — the caller decides what to do with it.
    bool start(int sampleRate, int bufferFrames,
               std::function<void(const std::string&, bool)> onNote);
    void stop();
    bool isRunning() const { return m_running.load(); }

    // Snapshots (thread-safe, cheap to call every frame).
    float getRMS() const { return m_rms.load(); }
    float getPitchHz() const { return m_pitchHz.load(); }
    std::string getDominantNote() const;               // "note_A4"-style, "" if silent
    std::vector<int> getActiveNotes() const;           // MIDI note numbers
    std::vector<std::string> getActiveChords() const;  // "Cmaj", "Am7", ...
    void getMagnitudes(std::vector<float>& out) const;
    void getWaveform(std::vector<float>& out) const;
    int getSampleRate() const { return m_sampleRate; }
    int getFFTSize() const { return m_fftSize; }
    uint64_t getDropCount() const { return m_drops.load(); }

    static std::string midiToNoteName(int midi);

private:
    void captureLoop();
    void analyseBuffer();

    // WASAPI loopback
    IMMDevice*           m_device        = nullptr;
    IAudioClient*        m_audioClient   = nullptr;
    IAudioCaptureClient* m_captureClient = nullptr;
    HANDLE               m_event         = nullptr;

    // FFT
    int             m_fftSize   = 4096;
    float*          m_fftInput  = nullptr;
    fftwf_complex*  m_fftOutput = nullptr;
    fftwf_plan      m_fftPlan   = nullptr;

    // Ring buffer (capture thread only)
    std::vector<float> m_ring;
    int                m_ringHead = 0;
    bool               m_ringFull = false;

    // Threading
    std::thread       m_thread;
    std::atomic<bool> m_running{false};
    int               m_sampleRate   = 44100;
    int               m_bufferFrames = 512;

    // Snapshot data (guarded by m_dataMutex — written on capture thread,
    // read on UI thread)
    std::atomic<float>    m_rms{0.0f};
    std::atomic<float>    m_pitchHz{0.0f};
    std::atomic<uint64_t> m_drops{0};
    mutable std::mutex         m_dataMutex;
    std::vector<float>         m_magnitudes;
    std::vector<float>         m_waveform;
    std::vector<int>           m_activeNotes;
    std::vector<std::string>   m_activeChords;
    std::string                m_dominantNote;

    // Per-note state (capture thread only)
    std::vector<float> m_noteEnergy;
    std::vector<bool>  m_noteActive;
    std::vector<int>   m_noteHold;

    std::function<void(const std::string&, bool)> m_onNote;
};