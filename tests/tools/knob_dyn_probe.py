# knob_dyn_probe.py -- the amp knobs the spectrum audit (knob_audit.py) cannot hear: time (gate, supply) and noise (hum, hiss, ...),
# and a few that need a special signal (a hot input, GAIN POS). Each is played with a signal that can show it -- decaying plucks,
# bursts, silence -- at the knob's two ends, and the output envelope (10 ms frames, dB) is compared. A knob passes when some frame moves
# by at least MIN_DB. NFB is also swept in 10 steps on a fresh (V2) amp: a step that changes nothing is a flat stretch of the knob.
#   python knob_dyn_probe.py <dll dir>        (LEPP_NO_AUDIO_IN=1 is set here: the tests never open a real input)
import os, sys, numpy as np
os.environ["LEPP_NO_AUDIO_IN"] = "1"
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from amp_basics_check import Amp, SR
amp = Amp(sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "..", "..", "build", "Release"))
MIN_DB = 0.5

def pluck(f0=110.0, n=2, gap=1.6, tau=0.35, lvl=0.3):
    t = np.arange(int(SR * gap * n)) / SR; x = np.zeros_like(t)
    for k in range(n):
        tt = t - k * gap; m = tt >= 0
        x[m] += lvl * np.exp(-tt[m] / tau) * sum(np.sin(2 * np.pi * f0 * h * tt[m]) / h for h in (1, 2, 3, 4))
    return x + 1e-4 * np.sin(2 * np.pi * 1234.5 * t)   # a faint floor (deterministic): the gate has something to close on

def bursts(lvl=0.5):
    t = np.arange(int(SR * 3.0)) / SR; env = ((t % 0.75) < 0.3).astype(float)
    return lvl * env * (np.sin(2 * np.pi * 82.4 * t) + 0.6 * np.sin(2 * np.pi * 123.5 * t) + 0.4 * np.sin(2 * np.pi * 164.8 * t))

def env_db(y):
    F = 480; n = len(y) // F; r = np.sqrt(np.mean(y[: n * F].reshape(n, F) ** 2, 1)) + 1e-12; return 20 * np.log10(r)

fails = []
def cmp(key, ctx, base, lo, hi, sig, floor=-70.0):
    a = env_db(amp.run({**base, key: lo}, sig)); b = env_db(amp.run({**base, key: hi}, sig))
    m = np.maximum(a, b) > floor; d = np.abs(a - b)[m] if m.any() else np.array([0.0])
    ok = d.max() >= MIN_DB; fails.extend([] if ok else [f"{key} ({ctx})"])
    print(f"  {key:16s} {ctx:34s} {lo:>5s} -> {hi:<5s} largest frame change {d.max():6.2f} dB  {'ok' if ok else 'DEAD'}")

HG = {"amp_model": "hi_gain", "drive": "7", "cabinet_on": "0", "voice_v2": "1"}
CL = {"amp_model": "clean", "drive": "3", "cabinet_on": "0", "voice_v2": "1"}
P, B, S = pluck(), bursts(), np.zeros(SR * 2)
print("time and supply:")
cmp("gate_release", "hi_gain, GATE 0.9", {**HG, "noise_gate": "0.9"}, "10", "500", P)
cmp("gate_hold", "hi_gain, GATE 0.9", {**HG, "noise_gate": "0.9"}, "0", "200", P)
cmp("bplus_time", "clean, SAG 0.8, MASTER 9, bursts", {**CL, "sag": "0.8", "master": "9"}, "2", "100", B)
cmp("ripple", "hi_gain, SAG 0.6, MASTER 9, bursts", {**HG, "sag": "0.6", "master": "9"}, "0", "1", B)
print("noise (NOISE section on, silence in):")
N = {**HG, "sec_noise": "1", "noise_gate": "0"}
for k in ("hum", "hiss", "buzz", "noise_floor"): cmp(k, "hi_gain, silence", N, "0", "1", S, floor=-140.0)
cmp("hiss_color", "hi_gain, silence, HISS 0.9", {**N, "hiss": "0.9"}, "0", "1", S, floor=-140.0)
print("special signals:")
cmp("clean_headroom", "PREAMP off, +12 dB in", {**CL, "preamp_bypass": "0", "input_trim": "12"}, "1", "40", P)
cmp("gain_split", "VOICED 3 stages, GAIN POS 2", {**CL, "stage_voice": "1", "preamp_stages": "3", "gain_pos": "2"}, "0", "1", P)
print("NFB in 10 steps (fresh amp, V2): level per step, and the step sizes")
for name, base in (("clean", CL), ("hi_gain", HG)):
    L = [10 * np.log10(np.mean(amp.run({**base, "negative_feedback": f"{v:.1f}"}, P) ** 2) + 1e-20) for v in np.linspace(0, 1, 11)]
    st = np.diff(L); flat = int(np.sum(np.abs(st) < 0.02))
    if flat > 2: fails.append(f"negative_feedback ({name}: {flat} flat steps)")
    print(f"  {name:8s} " + " ".join(f"{x:+.2f}" for x in st) + f"   flat steps {flat}")
print("RESULT: ok" if not fails else "RESULT: " + str(len(fails)) + " FAIL: " + ", ".join(fails))
