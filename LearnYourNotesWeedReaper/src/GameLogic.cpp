// GameLogic.cpp
#include "GameLogic.h"
#include <algorithm>
#include <bit>
#include <cmath>

namespace wr {

namespace {
constexpr double kClusterGuitar   = 0.12;   // onsets this close together are one "event" (a strum / a note + its ghosts)
constexpr double kSettleGuitar    = 0.22;   // chord judged this long after the last new onset
constexpr double kSettlePiano     = 0.12;
constexpr double kChordWaitGuitar = 1.9;    // give up on an incomplete chord after this long
constexpr double kChordWaitPiano  = 1.6;
constexpr double kGhostPersist    = 0.30;   // a foreign note must ring this long to count as played
constexpr double kMinRing         = 0.14;   // a required guitar note must ring this long to count as played
constexpr float  kJunk            = 0.12f;  // weaker onsets than this are never considered
constexpr float  kWrongGuitar     = 0.55f;  // an unexpected note must be this strong to be "wrong"
constexpr float  kWrongPiano      = 0.20f;
constexpr int    kCountInBeats    = 4;
constexpr double kSuccessShow     = 1.35;
constexpr double kFailShow        = 1.5;

inline bool keyUsesFlats(int r) { return r == 5 || r == 10 || r == 3 || r == 8 || r == 1; }
} // namespace

GameLogic::GameLogic() {
    for (int& m : heardMidi_) m = -1;
    ex_.steps.clear();
}

void GameLogic::configure(const Settings& s) {
    set_ = s;
    bpm_ = std::clamp(s.startBpm, s.minBpm, s.maxBpm);
}

void GameLogic::buildExercise() {
    ExerciseRequest rq;
    rq.mode = set_.mode; rq.instrument = set_.instrument; rq.root = set_.root;
    rq.scaleIndex = set_.scaleIndex; rq.chordIndex = set_.chordIndex; rq.progIndex = set_.progIndex;
    rq.direction = set_.direction;
    ex_ = makeExercise(rq);
    done_.assign(ex_.steps.size(), 0);
    idx_ = 0;
}

void GameLogic::start(double now) {
    stats_ = Stats();
    bpm_ = std::clamp(set_.startBpm, set_.minBpm, set_.maxBpm);
    buildExercise();
    verdict_ = Verdict::None; message_.clear();
    enterPhase(Phase::Demo, now);
}

void GameLogic::restart(double now) { start(now); }

void GameLogic::replayDemo(double now) {
    if (phase_ == Phase::Setup) return;
    stopMetronome();
    idx_ = 0; std::fill(done_.begin(), done_.end(), 0);
    enterPhase(Phase::Demo, now);
}

void GameLogic::backToSetup() {
    stopMetronome();
    Action a; a.type = Action::StopNotes; act(a);
    phase_ = Phase::Setup; demoStep_ = -1;
}

void GameLogic::pause(double now) {
    if (phase_ == Phase::Setup || phase_ == Phase::Paused) return;
    resumePhase_ = phase_;
    stopMetronome();
    Action a; a.type = Action::StopNotes; act(a);
    phase_ = Phase::Paused; phaseStart_ = now; demoStep_ = -1;
}

void GameLogic::resume(double now) {
    if (phase_ != Phase::Paused) return;
    idx_ = 0; std::fill(done_.begin(), done_.end(), 0);
    switch (resumePhase_) {
        case Phase::Demo: case Phase::YourTurn: enterPhase(Phase::Demo, now); break;
        default: enterPhase(Phase::Countdown, now); break;      // always a fresh run-up after a pause
    }
}

void GameLogic::skipCountdown(double now) {
    if (phase_ == Phase::Countdown || phase_ == Phase::YourTurn || phase_ == Phase::Demo) {
        Action a; a.type = Action::StopNotes; act(a);
        enterPhase(timed() ? Phase::CountIn : Phase::Listening, now);
    }
}

void GameLogic::setMetronomeAudible(bool audible) {
    set_.metronomeAudible = audible;
    Action a; a.type = Action::MetronomeSetAudible; a.flag = audible; act(a);
}

int GameLogic::countdownNumber() const {
    return std::max(1, (int)std::ceil(countdownEnd_ - lastNow_ - 1e-9));
}

double GameLogic::beatPhase(double now) const {
    if (!metroRunning_) return 0.0;
    const double b = (now - beat0_) / beatPeriod();
    return b - std::floor(b);
}
int GameLogic::beatIndex(double now) const {
    if (!metroRunning_ || now < beat0_) return -1;
    return (int)std::floor((now - beat0_) / beatPeriod());
}

double GameLogic::expectedTime(int step) const {
    return beat0_ + (double)(kCountInBeats + step * std::max(1, ex_.beatsPerStep)) * beatPeriod();
}
double GameLogic::tolerance() const {
    return std::clamp(0.30 * beatPeriod(), 0.10, 0.24);
}

std::string GameLogic::pcList(uint16_t mask) const {
    std::string s; const bool fl = keyUsesFlats(set_.root);
    for (int pc = 0; pc < 12; ++pc) if (mask & (1u << pc)) { if (!s.empty()) s += ", "; s += pcName(pc, fl); }
    return s;
}

// ── phases ───────────────────────────────────────────────────────────────
void GameLogic::startMetronome(double now, double startAt) {
    (void)now;
    if (!ex_.usesBpm) return;
    Action a; a.type = Action::MetronomeSetAudible; a.flag = set_.metronomeAudible; act(a);
    Action b; b.type = Action::MetronomeStart; b.bpm = bpm_; b.startAt = startAt; act(b);
    beat0_ = startAt + outLat_;
    metroRunning_ = true;
}
void GameLogic::stopMetronome() {
    if (!metroRunning_) return;
    Action a; a.type = Action::MetronomeStop; act(a);
    metroRunning_ = false;
}

void GameLogic::scheduleDemo(double now) {
    demo_.clear(); demoNext_ = 0;
    const double t0 = now + 0.45;
    if (ex_.usesBpm) {
        const double period = 60.0 / (double)std::clamp(bpm_, 50, 100);
        const double stepLen = period * (double)std::max(1, ex_.beatsPerStep);
        for (size_t i = 0; i < ex_.steps.size(); ++i)
            demo_.push_back({ t0 + (double)i * stepLen, ex_.steps[i].midi, stepLen * 0.92, (int)i });
        demoEnd_ = t0 + (double)ex_.steps.size() * stepLen + 0.35;
    } else {
        demo_.push_back({ t0, ex_.steps[0].midi, 1.7, 0 });
        demoEnd_ = t0 + 2.1;
    }
}

void GameLogic::beginAttempt(double now) {
    idx_ = 0; std::fill(done_.begin(), done_.end(), 0);
    cluster_.clear(); fresh_.clear(); haveFresh_ = false;
    attemptStart_ = now;
    roundTimingSum_ = 0; roundTimingN_ = 0;
}

void GameLogic::enterPhase(Phase p, double now) {
    phase_ = p; phaseStart_ = now; lastNow_ = now;
    switch (p) {
        case Phase::Demo:
            stopMetronome();
            scheduleDemo(now);
            demoStep_ = -1;
            break;
        case Phase::YourTurn:
            demoStep_ = -1;
            break;
        case Phase::Countdown:
            stopMetronome();
            demoStep_ = -1;
            countdownEnd_ = now + (double)set_.countdownSec;
            lastCountNumber_ = set_.countdownSec + 1;
            break;
        case Phase::CountIn:
            demoStep_ = -1;
            beginAttempt(now);
            startMetronome(now, now + 0.10);
            break;
        case Phase::Listening:
            demoStep_ = -1;
            beginAttempt(now);
            if (ex_.usesBpm && !metroRunning_) startMetronome(now, now + 0.10);   // Easy: free-running click
            break;
        case Phase::Success:
        case Phase::Fail:
            stopMetronome();
            break;
        default: break;
    }
}

void GameLogic::onHeard(const HeardNote& n) {
    const int pc = pcOf(n.midi);
    if (n.on) {
        heardPc_[pc] = std::max(0.25f, n.strength); heardMidi_[pc] = n.midi; heardT_[pc] = n.t;
        if (!sounding_[pc]) soundingSince_[pc] = n.t;
        sounding_[pc] = true;
    }
    else { sounding_[pc] = false; if (heardMidi_[pc] == n.midi) heardPc_[pc] = 0.0f; }

    if (!n.on || phase_ != Phase::Listening) return;
    if (n.strength < kJunk) return;
    const double t = n.t - inLat_;
    if (t < attemptStart_) return;                                  // before this attempt (or the demo's own echo)
    const Ev e{ pc, n.midi, n.strength, t };
    if (ex_.mode == Mode::Scales) cluster_.push_back(e);
    else {
        fresh_.push_back(e);
        if (!haveFresh_) { haveFresh_ = true; firstFreshT_ = t; }
        lastFreshT_ = t;
    }
}

void GameLogic::update(double now) {
    const double dt = std::max(0.0, now - lastNow_);
    lastNow_ = now;
    for (int pc = 0; pc < 12; ++pc) if (heardPc_[pc] > 0) heardPc_[pc] = std::max(0.0f, heardPc_[pc] - (float)(dt * 0.9));
    if (ex_.steps.empty() || phase_ == Phase::Setup || phase_ == Phase::Paused) return;

    switch (phase_) {
    case Phase::Demo: {
        while (demoNext_ < demo_.size() && now >= demo_[demoNext_].t) {
            const DemoItem& d = demo_[demoNext_];
            Action a; a.type = Action::PlayNotes; a.midi = d.midi; a.dur = d.dur; act(a);
            demoStep_ = d.step;
            ++demoNext_;
        }
        if (now >= demoEnd_) enterPhase(Phase::YourTurn, now);
        break;
    }
    case Phase::YourTurn:
        if (now - phaseStart_ >= 1.1) enterPhase(Phase::Countdown, now);
        break;
    case Phase::Countdown: {
        const int num = countdownNumber();
        if (num != lastCountNumber_ && now < countdownEnd_) {
            lastCountNumber_ = num;
            Action a; a.type = Action::Tick; a.flag = false; act(a);
        }
        if (now >= countdownEnd_) enterPhase(timed() ? Phase::CountIn : Phase::Listening, now);
        break;
    }
    case Phase::CountIn:
        if (beatIndex(now) >= kCountInBeats) {
            phase_ = Phase::Listening; phaseStart_ = now;
            attemptStart_ = beat0_ + (double)kCountInBeats * beatPeriod() - tolerance() - 0.05;   // a hair early still counts
            cluster_.clear(); fresh_.clear(); haveFresh_ = false;
        }
        break;
    case Phase::Listening: {
        if (ex_.mode == Mode::Scales) {
            const double win = (set_.instrument == Instrument::Guitar) ? kClusterGuitar : 0.0;
            if (!cluster_.empty() && now - cluster_.front().t >= win) judgeScaleCluster(now);
        } else if (haveFresh_) {
            judgeChord(now);
        }
        // Hard: the beat for this step has come and gone with nothing played
        if (phase_ == Phase::Listening && timed() && idx_ < (int)ex_.steps.size()) {
            const bool started = (ex_.mode == Mode::Scales) ? !cluster_.empty() : haveFresh_;
            if (!started && now > expectedTime(idx_) + tolerance() + 0.04)
                failRound(now, Verdict::Late, "Too slow - you missed the beat");
        }
        break;
    }
    case Phase::Success:
        if (now - phaseStart_ >= kSuccessShow) {
            if (set_.randomKey) {
                set_.root = (int)((rng_ = rng_ * 1664525u + 1013904223u) >> 24) % 12;
                buildExercise();
                enterPhase(Phase::Demo, now);
            } else if (ex_.usesBpm) enterPhase(Phase::Countdown, now);
            else enterPhase(Phase::Listening, now);
        }
        break;
    case Phase::Fail:
        if (now - phaseStart_ >= kFailShow) {
            if (timed()) enterPhase(Phase::CountIn, now);            // redo this bpm from a count-in
            else enterPhase(Phase::Listening, now);
        }
        break;
    default: break;
    }
}

// ── judging ──────────────────────────────────────────────────────────────
void GameLogic::succeedStep(double now, double timingErrSec) {
    done_[(size_t)idx_] = 1;
    if (timed()) { roundTimingSum_ += std::fabs(timingErrSec); ++roundTimingN_; lastTimingErr_ = timingErrSec * 1000.0; }
    ++idx_;
    cluster_.clear(); fresh_.clear(); haveFresh_ = false;
    attemptStart_ = now;
    Action a; a.type = Action::StepLit; a.index = idx_ - 1; act(a);
    if (idx_ >= (int)ex_.steps.size()) completeRound(now);
}

void GameLogic::completeRound(double now) {
    ++stats_.attempts; ++stats_.successes;
    ++stats_.streak; stats_.bestStreak = std::max(stats_.bestStreak, stats_.streak);
    double pts = 100.0 * (ex_.usesBpm ? (double)bpm_ / 60.0 : 1.0) * (1.0 + 0.1 * std::min(stats_.streak - 1, 10));
    if (set_.difficulty == Difficulty::Hard) pts *= 1.5;
    if (roundTimingN_ > 0) {
        const double avg = roundTimingSum_ / roundTimingN_;
        pts += std::max(0.0, 60.0 * (1.0 - avg / std::max(0.05, tolerance())));
        stats_.avgTimingMs = (stats_.avgTimingMs * stats_.timingSamples + avg * 1000.0 * roundTimingN_) / (stats_.timingSamples + roundTimingN_);
        stats_.timingSamples += roundTimingN_;
    }
    stats_.score += (int64_t)std::llround(pts);
    stats_.bestBpm = std::max(stats_.bestBpm, bpm_);
    verdict_ = Verdict::Ok; verdictAt_ = now;
    message_ = ex_.usesBpm ? "Nice!  BPM " + std::to_string(bpm_) + " -> " + std::to_string(std::min(set_.maxBpm, bpm_ + set_.bpmStep))
                           : "Nice!  Chord nailed";
    if (ex_.usesBpm) bpm_ = std::min(set_.maxBpm, bpm_ + set_.bpmStep);
    ++successCtr_;
    Action a; a.type = Action::Chime; act(a);
    enterPhase(Phase::Success, now);
}

void GameLogic::failRound(double now, Verdict v, const std::string& msg) {
    ++stats_.attempts; stats_.streak = 0;
    verdict_ = v; verdictAt_ = now; message_ = msg;
    ++failCtr_;
    Action a; a.type = Action::Buzz; act(a);
    enterPhase(Phase::Fail, now);
}

void GameLogic::judgeScaleCluster(double now) {
    std::vector<Ev> c; c.swap(cluster_);
    const int expPc = (int)std::countr_zero((unsigned)ex_.steps[(size_t)idx_].pcMask);
    float maxStr = 0; const Ev* best = nullptr; const Ev* expected = nullptr;
    for (const auto& e : c) {
        if (e.str > maxStr) { maxStr = e.str; best = &e; }
        if (e.pc == expPc && (!expected || e.str > expected->str)) expected = &e;
    }
    if (!best) return;
    const bool guitar = set_.instrument == Instrument::Guitar;

    if (expected && expected->str >= 0.4f * maxStr) {
        double err = 0;
        if (timed()) {
            err = expected->t - expectedTime(idx_);
            if (err < -tolerance()) { failRound(now, Verdict::Early, "Too early - wait for the beat"); return; }
            if (err >  tolerance()) { failRound(now, Verdict::Late,  "Too late - stay on the beat");  return; }
        }
        succeedStep(now, err);
        return;
    }
    const float wrong = guitar ? kWrongGuitar : kWrongPiano;
    if (best->pc != expPc && best->str >= wrong) {
        const bool fl = keyUsesFlats(set_.root);
        failRound(now, Verdict::Wrong, "Wrong note - wanted " + pcName(expPc, fl) + ", heard " + pcName(best->pc, fl));
    }
    // otherwise: weak junk, keep listening
}

void GameLogic::judgeChord(double now) {
    const bool guitar = set_.instrument == Instrument::Guitar;
    const double settle = guitar ? kSettleGuitar : kSettlePiano;
    const Step& st = ex_.steps[(size_t)idx_];
    const uint16_t req = st.pcMask, opt = st.optionalMask;

    float have[12] = {};
    for (const auto& e : fresh_) have[e.pc] = std::max(have[e.pc], e.str);

    // What counts as "played". On a guitar the detector flashes phantom notes
    // up during the attack (up to ~0.1-0.2 s) that switch off again; a note
    // that was really played keeps ringing. So a pitch class only counts once
    // it has been ringing for a moment.
    uint16_t haveMask = 0;
    for (int pc = 0; pc < 12; ++pc) {
        if (have[pc] <= 0) continue;
        if (guitar && !(sounding_[pc] && now - soundingSince_[pc] >= kMinRing)) continue;
        haveMask |= (uint16_t)(1u << pc);
    }
    const uint16_t missing = (uint16_t)(req & ~haveMask);

    // partials of the required notes can show up as phantom notes on a guitar
    uint16_t ghostable = 0;
    if (guitar)
        for (int r = 0; r < 12; ++r) if (req & (1u << r))
            for (int iv : {7, 4, 10, 2}) ghostable |= (uint16_t)(1u << ((r + iv) % 12));

    uint16_t wrongMask = 0;
    bool undecided = false;
    const float wrongT = guitar ? kWrongGuitar : kWrongPiano;
    for (int pc = 0; pc < 12; ++pc) {
        if (have[pc] <= 0 || ((req | opt) & (1u << pc))) continue;
        float t = wrongT;
        if (ghostable & (1u << pc)) t = 0.92f;
        if (have[pc] < t) continue;
        if (guitar) {
            if (!sounding_[pc]) continue;                                   // gone again: it was a ghost
            if (now - soundingSince_[pc] < kGhostPersist) { undecided = true; continue; }   // not sure yet
        }
        wrongMask |= (uint16_t)(1u << pc);
    }
    const bool settled = now - lastFreshT_ >= settle;
    if (wrongMask && (settled || !guitar)) { failRound(now, Verdict::Wrong, "Wrong note: " + pcList(wrongMask) + " is not in " + st.label); return; }
    if (!missing && settled && !undecided) {
        double err = 0;
        if (timed()) {
            err = firstFreshT_ - expectedTime(idx_);
            if (err < -tolerance()) { failRound(now, Verdict::Early, "Too early - wait for the beat"); return; }
            if (err >  tolerance()) { failRound(now, Verdict::Late,  "Too late - stay on the beat");  return; }
        }
        succeedStep(now, err);
        return;
    }
    if (missing && now - firstFreshT_ > (guitar ? kChordWaitGuitar : kChordWaitPiano))
        failRound(now, Verdict::Missing, "Missing: " + pcList(missing));
}

std::vector<Action> GameLogic::takeActions() {
    std::vector<Action> out; out.swap(actions_);
    return out;
}

} // namespace wr
