// GameLogic.h -- the rules of Learn Your Notes WeedReaper, with NO graphics,
// audio or LEPP dependencies: time is injected, input arrives as HeardNote
// events, output leaves as Actions. That is what lets the self-test play whole
// rounds (piano events or synthesized guitar audio) and check the verdicts.
//
// Flow:  Demo -> "Your turn" -> Countdown (5..1) -> [Hard: 4 count-in beats]
//        -> Listening -> Success (bpm up) | Fail (redo this bpm)
//
// Judging is by PITCH CLASS and tolerant of detector ghosts (see judge*()).
#pragma once
#include "Theory.h"
#include <cstdint>
#include <string>
#include <vector>

namespace wr {

struct HeardNote {
    int    midi = 0;
    bool   on = false;
    float  strength = 1.0f;     // 0..1 confidence (piano: always 1)
    double t = 0;               // game-clock seconds, latency already compensated by the caller
};

struct Settings {
    Mode       mode = Mode::Scales;
    Instrument instrument = Instrument::Piano;
    Difficulty difficulty = Difficulty::Easy;
    Direction  direction = Direction::Up;
    int  root = 0, scaleIndex = 0, chordIndex = 0, progIndex = 0;
    int  startBpm = 60, bpmStep = 5, minBpm = 30, maxBpm = 240;
    int  countdownSec = 5;
    bool metronomeAudible = true;       // Easy mode may silence it; Hard always ticks
    bool randomKey = false;             // new key after every success
};

enum class Phase { Setup, Demo, YourTurn, Countdown, CountIn, Listening, Success, Fail, Paused };

// What the logic asks the outside world to do. The game layer maps these to
// the host engine (NoteSink), the GameAudio stream, and visual effects.
struct Action {
    enum Type { PlayNotes, StopNotes, MetronomeStart, MetronomeStop, MetronomeSetAudible,
                Tick, Chime, Buzz, StepLit } type = Tick;
    std::vector<int> midi;      // PlayNotes / StopNotes / StepLit
    double dur = 0.4;           // PlayNotes
    double bpm = 0;             // MetronomeStart
    double startAt = 0;         // MetronomeStart: game-clock time of beat 0
    bool   flag = false;        // MetronomeSetAudible / Tick(accent)
    int    index = -1;          // StepLit: which step
};

enum class Verdict { None, Ok, Wrong, Missing, Early, Late };

struct Stats {
    int64_t score = 0;
    int     streak = 0, bestStreak = 0;
    int     attempts = 0, successes = 0;
    int     bestBpm = 0;
    double  avgTimingMs = 0; int timingSamples = 0;
};

class GameLogic {
public:
    GameLogic();

    // ── Control ──────────────────────────────────────────────────────────
    void configure(const Settings& s);                 // may be called in Setup or while running (restarts)
    void start(double now);                            // builds the exercise, enters Demo
    void restart(double now);                          // bpm + score back to the start, Demo again
    void replayDemo(double now);
    void pause(double now);
    void resume(double now);
    void backToSetup();
    void skipCountdown(double now);
    void setMetronomeAudible(bool audible);

    // ── Per-frame ────────────────────────────────────────────────────────
    void onHeard(const HeardNote& n);                  // events from the cache (or the test)
    void update(double now);
    std::vector<Action> takeActions();

    // Latency compensation (seconds): events are stamped t - inputLatency; beats
    // are audible audioLatency after their scheduled time.
    void setLatencies(double inputLatency, double audioLatency) { inLat_ = inputLatency; outLat_ = audioLatency; }

    // ── View (for the renderer) ──────────────────────────────────────────
    Phase phase() const { return phase_; }
    const Settings& settings() const { return set_; }
    const Exercise& exercise() const { return ex_; }
    const Stats& stats() const { return stats_; }
    int  bpm() const { return bpm_; }
    int  stepIndex() const { return idx_; }                   // next step to play
    const std::vector<uint8_t>& stepDone() const { return done_; }
    int  demoStep() const { return demoStep_; }
    double countdownLeft() const { return countdownEnd_ - lastNow_; }
    int  countdownNumber() const;
    double phaseTime() const { return lastNow_ - phaseStart_; }
    Verdict verdict() const { return verdict_; }
    const std::string& message() const { return message_; }
    double verdictAge() const { return lastNow_ - verdictAt_; }
    float heardStrength(int pc) const { return heardPc_[pc]; }
    int   heardMidi(int pc) const { return heardMidi_[pc]; }
    double beatPeriod() const { return 60.0 / (double)bpm_; }
    double beatPhase(double now) const;                       // 0..1 within the current beat (Listening/CountIn)
    int    beatIndex(double now) const;                       // beats since beat 0, -1 before
    double lastTimingErrMs() const { return lastTimingErr_; }
    bool   timed() const { return set_.difficulty == Difficulty::Hard && ex_.usesBpm; }
    bool   metronomeOn() const { return metroRunning_; }
    uint64_t successCounter() const { return successCtr_; }
    uint64_t failCounter() const { return failCtr_; }

private:
    void buildExercise();
    void enterPhase(Phase p, double now);
    void scheduleDemo(double now);
    void beginAttempt(double now);
    void startMetronome(double now, double startAt);
    void stopMetronome();
    void succeedStep(double now, double timingErrSec);
    void completeRound(double now);
    void failRound(double now, Verdict v, const std::string& msg);
    void judgeScaleCluster(double now);
    void judgeChord(double now);
    double expectedTime(int step) const;
    double tolerance() const;
    std::string pcList(uint16_t mask) const;
    void act(const Action& a) { actions_.push_back(a); }

    Settings set_;
    Exercise ex_;
    Phase phase_ = Phase::Setup, resumePhase_ = Phase::Setup;
    Stats stats_;
    std::vector<Action> actions_;
    std::vector<uint8_t> done_;

    int  bpm_ = 60, idx_ = 0, demoStep_ = -1;
    double lastNow_ = 0, phaseStart_ = 0, countdownEnd_ = 0, lastTick_ = 0;
    int  lastCountNumber_ = 0;
    double inLat_ = 0.0, outLat_ = 0.0;
    double beat0_ = 0;                 // audible time of beat 0 while the metronome runs
    bool   metroRunning_ = false;

    struct DemoItem { double t; std::vector<int> midi; double dur; int step; };
    std::vector<DemoItem> demo_;
    size_t demoNext_ = 0;
    double demoEnd_ = 0;

    // listening
    struct Ev { int pc; int midi; float str; double t; };
    std::vector<Ev> cluster_;          // scales: onsets within the cluster window
    std::vector<Ev> fresh_;            // chords: onsets since the step began
    double attemptStart_ = 0, firstFreshT_ = 0, lastFreshT_ = 0;
    bool   haveFresh_ = false;

    Verdict verdict_ = Verdict::None;
    std::string message_;
    double verdictAt_ = -100, lastTimingErr_ = 0;
    float  heardPc_[12] = {};
    int    heardMidi_[12];
    double heardT_[12] = {};
    bool   sounding_[12] = {};      // pitch classes the detector currently holds "on" (drops attack ghosts)
    double soundingSince_[12] = {}; // when each one switched on
    double roundTimingSum_ = 0; int roundTimingN_ = 0;
    uint64_t successCtr_ = 0, failCtr_ = 0;
    uint32_t rng_ = 2463534242u;
};

} // namespace wr
