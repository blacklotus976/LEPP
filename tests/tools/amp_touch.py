# amp_touch.py -- does the amp answer the hands? The same chord picked at 6 strengths (-30 .. 0 dB). For each amp setting: how much louder the
# output gets per 6 dB harder (a real amp: clean ~5-6 dB, crunch 2-4 dB, high gain ~1 dB), and how the distortion grows: brightness (energy
# above 2 kHz relative to 80-2000 Hz) in the ATTACK (0-30 ms) and in the SUSTAIN (200-500 ms), each window on its own.
# (2026-12-15) Brightness used to be taken over the whole note: a compressing amp lifts the dark sustain against the bright attack (the pluck's
# treble lives in its first milliseconds), so the whole note read darker when picked harder although every window was as bright or brighter.
# Also SAG: the same with SAG 0 and 1 at MASTER 8 (the supply droop should squeeze hard hits).
#   python amp_touch.py <dll dir>
import os, sys, numpy as np
sys.path.insert(0, os.path.dirname(__file__)); import amp_basics_check as A
SR = 48000
def bright(y):
    S = np.abs(np.fft.rfft(y * np.hanning(len(y)))) ** 2; f = np.fft.rfftfreq(len(y), 1 / SR); return 10 * np.log10(S[f > 2000].sum() / (S[(f > 80) & (f < 2000)].sum() + 1e-20) + 1e-20)
def main():
    amp = A.Amp(sys.argv[1]); rng = np.random.default_rng(4); n = SR
    ch = sum(A.pluck(f, n, rng) for f in (82.41, 123.5, 164.8)) * np.exp(-np.arange(n) / (0.5 * SR)); ch = ch / abs(ch).max()
    att, sus = slice(0, int(0.03 * SR)), slice(int(0.2 * SR), int(0.5 * SR))
    for name, kv in (("clean (GAIN 1)", {"drive": "1"}), ("edge (GAIN 2)", {"drive": "2"}), ("crunch", {"drive": "5"}), ("high gain", {"drive": "8", "preamp_stages": "4"}),
                     ("crunch, MASTER 8, SAG 0", {"drive": "5", "master": "8", "sag": "0"}), ("crunch, MASTER 8, SAG 1", {"drive": "5", "master": "8", "sag": "1"})):
        lv, ba, bs = [], [], []
        for d in (-30, -24, -18, -12, -6, 0):
            y = amp.run(kv, ch * 10 ** (d / 20) * 0.5); lv.append(A.lv(y)); ba.append(bright(y[att])); bs.append(bright(y[sus]))
        slope = (lv[-1] - lv[0]) / 5
        print("%-24s out per +6 dB picked: %4.1f dB   level %s   attack bright %s   sustain bright %s" % (name, slope, " ".join("%5.1f" % v for v in lv),
              " ".join("%5.1f" % v for v in ba), " ".join("%5.1f" % v for v in bs)))
if __name__ == "__main__": main()
