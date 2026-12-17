# amp_knob_strength.py -- how much each main amp knob does, from its default to each end, on a fresh amp (clean and driven).
# A knob a player turns end to end should be HEARD: we report the change of the spectrum (dB, average over octave bands) and of the level.
#   python amp_knob_strength.py <dll dir>
import sys, os, numpy as np
sys.path.insert(0, os.path.dirname(__file__)); import amp_basics_check as A
SR = 48000
KNOBS = { "drive": (0, 10), "bass": (0, 10), "mid": (0, 10), "treble": (0, 10), "presence": (0, 10), "resonance": (0, 10), "master": (0, 10),
          "sag": (0, 1), "tight": (0, 10), "bloom": (0, 1), "input_trim": (-12, 12), "scoop": (0, 10), "cut": (0, 10), "preamp_stages": (1, 5),
          "preamp_bias": (0, 0.5), "tube_type": (0, 4), "power_bias": (0, 1), "negative_feedback": (0, 10), "mic_pos": (0, 1), "mic_dist": (0, 30),
          "mic_angle": (0, 90), "cab_speaker": (0, 11), "cab_enclosure": (0, 3), "room": (0, 1), "pick": (-1, 1), "clarity": (0, 1) }
def bands(y):
    S = np.abs(np.fft.rfft(y * np.hanning(len(y)))) ** 2; f = np.fft.rfftfreq(len(y), 1 / SR); out = []
    lo = 62.5
    while lo < 12000: m = (f >= lo) & (f < 2 * lo); out.append(10 * np.log10(S[m].sum() + 1e-20)); lo *= 2
    return np.array(out)
def main():
    amp = A.Amp(sys.argv[1]); rng = np.random.default_rng(2); n = SR // 2
    x = np.concatenate([A.pluck(f, n, rng) * np.exp(-np.arange(n) / (0.35 * SR)) for f in (82.41, 110, 146.8, 196, 246.9, 329.6)]); x = 0.3 * x / abs(x).max()
    fresh = amp.fresh()
    for base in ({}, {"drive": "7"}):
        y0 = amp.run(base, x); b0 = bands(y0); l0 = A.lv(y0)
        print("== amp", base or "fresh", " level %.1f dBFS" % l0)
        for k, (lo, hi) in KNOBS.items():
            row = []
            for v in (lo, hi):
                y = amp.run({**base, k: str(v)}, x); b = bands(y) - bands(y).mean() - (b0 - b0.mean())
                row.append((np.sqrt(np.mean(b ** 2)), A.lv(y) - l0))
            sh = max(r[0] for r in row); lvd = max(abs(r[1]) for r in row)
            tag = "WEAK" if sh < 1.0 and lvd < 1.5 else ""
            print("   %-18s default %-8s  tone change %4.1f / %4.1f dB   level %+5.1f / %+5.1f dB  %s" % (k, fresh.get(k, "?")[:8], row[0][0], row[1][0], row[0][1], row[1][1], tag))
if __name__ == "__main__": main()
