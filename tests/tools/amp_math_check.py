# amp_math_check.py -- does every amp/cabinet control behave (A) safely and (B) the way physics says it must?
#   python amp_math_check.py <dll dir>
# A ROBUSTNESS: every numeric control at its lo / middle / hi, in a CLEAN and a HIGH-GAIN amp: the output must be finite, below a sane
#   peak, without DC, and not silent (unless the control is a switch that turns the sound off).
# B DIRECTION: ~30 controls, each moved low -> high on a fixed guitar-like take, with the measurement physics predicts: a band level,
#   distortion (THD-like: energy outside the played partials), compression (crest factor), or low-end tightness.
import ctypes, json, os, sys
os.environ.setdefault("LEPP_NO_AUDIO_IN", "1")   # tests never open the sound card's input (the RPM pedal's foot switch)
import numpy as np
SR = 48000
HERE = os.path.dirname(os.path.abspath(__file__))
dll = sys.argv[1]
d = ctypes.CDLL(os.path.join(dll, "lepp_amp.dll"))
d.lepp_amp_create.restype = ctypes.c_void_p; d.lepp_amp_create.argtypes = [ctypes.c_char_p, ctypes.c_int]
d.lepp_amp_process.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_float), ctypes.c_int]; d.lepp_amp_destroy.argtypes = [ctypes.c_void_p]

def take(sec=1.6):   # a low E then an A chord-ish blend, plucked, with a quiet tail: enough to show gain, tone and dynamics
    t = np.arange(int(sec * SR)) / SR; x = np.zeros_like(t)
    for st, f0, a in [(0.05, 82.41, 0.35), (0.6, 110.0, 0.25), (0.6, 164.8, 0.2), (0.6, 220.0, 0.15)]:
        n = int(st * SR); tt = t[n:] - st
        x[n:] += a * sum(np.sin(2 * np.pi * f0 * h * tt) / h ** 1.1 * np.exp(-tt * (2 + h)) for h in range(1, 10))
    return x.astype(np.float32)
X = take()
def run(cfg, x=X):
    a = d.lepp_amp_create(cfg.encode(), SR); y = np.zeros(len(x), np.float32)
    pre = np.zeros(SR // 2, np.float32)
    for o in range(0, len(pre) - 255, 256): b = np.repeat(pre[o:o + 256], 2).copy();   # (whole blocks only: a short last block made the amp write past the array) d.lepp_amp_process(a, b.ctypes.data_as(ctypes.POINTER(ctypes.c_float)), 256)
    for o in range(0, len(x) - 255, 256):
        b = np.repeat(x[o:o + 256], 2).astype(np.float32); d.lepp_amp_process(a, b.ctypes.data_as(ctypes.POINTER(ctypes.c_float)), 256); y[o:o + 256] = b[::2]
    d.lepp_amp_destroy(a); return y
def band(y, lo, hi):
    S = np.abs(np.fft.rfft(y * np.hanning(len(y)))) ** 2; f = np.fft.rfftfreq(len(y), 1 / SR)
    return 10 * np.log10(S[(f >= lo) & (f < hi)].sum() + 1e-30)
def tilt(y): return band(y, 2000, 6000) - band(y, 100, 400)
def crest(y): s = y[int(0.1 * SR):]; return 20 * np.log10(np.abs(s).max() / (np.sqrt(np.mean(s ** 2)) + 1e-12) + 1e-12)
def dist(y):   # how much is NOT the played partials (82.4/110/164.8/220 Hz families): rises with distortion
    S = np.abs(np.fft.rfft(y * np.hanning(len(y)))) ** 2; f = np.fft.rfftfreq(len(y), 1 / SR); harm = np.zeros_like(f, bool)
    for f0 in (82.41, 110.0, 164.8, 220.0):
        for h in range(1, 10): harm |= np.abs(f - f0 * h) < 3.0
    return 10 * np.log10(S[~harm & (f > 60) & (f < 8000)].sum() / (S[harm].sum() + 1e-30) + 1e-30)
def level(y): return 20 * np.log10(np.sqrt(np.mean(y ** 2)) + 1e-12)

CLEAN = "amp_model=clean;drive=2;preamp_stages=2;cabinet_on=0;cab_on=0;noise_gate=0"
HIGH = "amp_model=hi_gain;drive=7;preamp_stages=4;cabinet_on=0;cab_on=0;noise_gate=0"
ctl = json.load(open(os.path.join(HERE, "amp_controls.json")))
REN = {"neg_feedback": "negative_feedback", "output_vol": "output_volume", "cab_on": "cabinet_on"}

if "--skip-a" not in sys.argv:
    print("A. ROBUSTNESS (every control lo / mid / hi, clean and high gain)")
    bad = 0
    for c in ctl:
        k = REN.get(c["key"], c["key"]); lo, hi = float(c["lo"]), float(c["hi"])
        for base, nm in ((CLEAN, "clean"), (HIGH, "high")):
            for v in (lo, 0.5 * (lo + hi), hi):
                cfg = base + (";cabinet_on=1;cab_on=1" if c["group"] in ("CABINET", "CAB+") else "") + f";{k}={v:g}"
                y = run(cfg); pk = float(np.abs(y).max()) if np.all(np.isfinite(y)) else float("inf"); dc = float(abs(np.mean(y)))
                silent = level(y) < -90 and not ("bypass" in k or k in ("cabinet_on", "output_volume", "master", "amp_bypass"))
                if not np.isfinite(pk) or pk > 8.0 or dc > 0.05 or silent:
                    bad += 1; print(f"  !! {k:16} = {v:<10g} ({nm}): peak {pk:.3g}, dc {dc:.3g}, level {level(y):.1f} dB")
    print(f"  {bad} problems\n")

print("B. DIRECTION (low -> high; what physics says must happen)")
tests = [  # key, lo, hi, base, measure, expected sign (+ rises, - falls), what
    ("treble", 0, 10, CLEAN, tilt, +1, "highs vs lows"), ("bass", 0, 10, CLEAN, lambda y: band(y, 60, 200) - band(y, 800, 2000), +1, "lows"),
    ("mid", 0, 10, CLEAN, lambda y: band(y, 400, 1200) - (band(y, 80, 200) + band(y, 3000, 6000)) / 2, +1, "mids"),
    ("presence", 0, 10, HIGH, lambda y: band(y, 2500, 6000) - band(y, 200, 800), +1, "upper mids / highs"),
    ("resonance", 0, 10, HIGH, lambda y: band(y, 60, 160) - band(y, 400, 1500), +1, "low punch"),
    ("drive", 1, 9, CLEAN, dist, +1, "distortion"), ("preamp_stages", 1, 5, CLEAN.replace("drive=2", "drive=5"), dist, +1, "distortion"),
    ("master", 2, 10, HIGH, dist, +1, "power-amp distortion"), ("neg_feedback", 0, 1, HIGH.replace("drive=7", "drive=3"), dist, -1, "distortion (NFB cleans)"),
    ("sag", 0, 1, HIGH, crest, -1, "crest factor (sag compresses)"), ("tight", 0, 10, HIGH, lambda y: band(y, 60, 160) - band(y, 800, 2000), -1, "low end into the clipper"),
    ("scoop", 0, 10, CLEAN, lambda y: band(y, 400, 1200) - (band(y, 80, 200) + band(y, 3000, 6000)) / 2, -1, "mids (scoop cuts)"),
    ("cut", 0, 10, CLEAN, lambda y: band(y, 60, 200) - band(y, 1000, 3000), -1, "lows (CUT trims lows)"),
    ("power_scale", 0.1, 1.0, HIGH.replace("drive=7", "drive=3"), dist, -1, "distortion (more watts = more headroom)"),
    ("output_volume", 0.3, 2.0, CLEAN, level, +1, "level"), ("input_trim", -12, 12, CLEAN, dist, +1, "distortion (hotter input)"),
    ("bloom", 0, 1, HIGH, crest, +1, "crest (blocking lets the hit through, then chokes)"), ("cf_comp", 0, 1, HIGH, crest, -1, "crest (compression)"),
    ("pick", -1, 1, CLEAN, crest, +1, "pick attack"), ("clarity", 0, 1, HIGH, lambda y: band(y, 1000, 4000) - band(y, 100, 300), +1, "chord clarity"),
    ("xfmr_drive", 0, 1, HIGH, lambda y: band(y, 40, 120) - band(y, 400, 1200), +1, "transformer low saturation"),
    ("damping", 0.25, 4.0, HIGH, lambda y: band(y, 60, 140) - band(y, 400, 1200), -1, "speaker resonance bump (more damping = less)"),
    ("variac", 0.6, 1.2, HIGH.replace("drive=7", "drive=3"), dist, -1, "distortion (more voltage = more headroom)"),
    ("low_cut", 20, 300, CLEAN + ";cabinet_on=1;cab_on=1", lambda y: band(y, 60, 150), -1, "lows"),
    ("high_cut", 2000, 12000, CLEAN + ";cabinet_on=1;cab_on=1", lambda y: band(y, 5000, 10000), +1, "highs"),
    ("mic_dist", 2, 80, CLEAN + ";cabinet_on=1;cab_on=1", lambda y: band(y, 60, 200) - band(y, 1000, 3000), -1, "proximity bass (farther = less)"),
    ("mic_pos", 0, 1, CLEAN + ";cabinet_on=1;cab_on=1", lambda y: band(y, 3000, 8000) - band(y, 200, 800), -1, "brightness (centre bright -> edge dark; pos 0 = centre?)"),
    ("mic_angle", 0, 70, CLEAN + ";cabinet_on=1;cab_on=1", lambda y: band(y, 3000, 8000) - band(y, 200, 800), -1, "highs off-axis"),
    ("thump", 0, 1, CLEAN + ";cabinet_on=1;cab_on=1", lambda y: band(y, 60, 160) - band(y, 500, 1500), +1, "low thump"),
    ("hiss_color", 0, 1, None, None, 0, "(checked separately)"),
]
fails = 0
for key, lo, hi, base, meas, sign, what in tests:
    if base is None: continue
    a, b = meas(run(base + f";{key}={lo}")), meas(run(base + f";{key}={hi}")); dlt = b - a
    ok = (dlt > 0.3) if sign > 0 else (dlt < -0.3)
    if not ok: fails += 1
    print(f"  {'ok ' if ok else '!! '} {key:14} {lo:>6} -> {hi:<6}  {what:44} change {dlt:+7.2f}")
print(f"  {fails} of {len([t for t in tests if t[3]])} do not move the way physics says")
