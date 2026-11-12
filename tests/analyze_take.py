"""Analyse a recorded card track: level, noise floor, hum, clipping, gaps.
python tests/analyze_take.py file.wav"""
import sys, numpy as np, wave, struct
from scipy.io import wavfile
sr, x = wavfile.read(sys.argv[1]); x = x.astype(np.float64)
if x.ndim == 1: x = x[:, None]
db = lambda v: 20*np.log10(max(v, 1e-12))
print(f"file: {sys.argv[1]}  {sr} Hz, {x.shape[0]/sr:.1f} s, {x.shape[1]} ch")
for c in range(x.shape[1]):
    v = x[:, c]; pk = np.abs(v).max()
    # flat tops: 4+ equal samples at >= -0.2 dBFS
    hi = np.abs(v) >= 0.977; eq = np.r_[False, np.abs(np.diff(v)) < 1e-7] & hi
    runs = 0; n = 0
    for e in eq:
        n = n + 1 if e else 0
        if n == 3: runs += 1
    over = int((np.abs(v) > 1.0).sum())
    # noise floor: quietest 10% of 50 ms windows
    w = int(0.05*sr); m = len(v)//w
    rms = np.sqrt((v[:m*w].reshape(m, w)**2).mean(1)) if m else np.array([0.0])
    floor = np.percentile(rms, 10); loud = np.percentile(rms, 99)
    # hum: 50 Hz family vs everything, in the quiet part
    q = v[:m*w].reshape(m, w)[rms <= np.percentile(rms, 30)].ravel() if m > 3 else v
    if len(q) > sr // 2:
        Q = np.abs(np.fft.rfft(q * np.hanning(len(q))))**2; f = np.fft.rfftfreq(len(q), 1/sr); tot = Q.sum()
        hum = {h: db(np.sqrt(Q[(f > h-3) & (f < h+3)].sum() / tot)) for h in (50, 100, 150, 60, 120)}
        top = f[np.argsort(Q)[-5:]][::-1]
    else: hum, top = {}, []
    # gaps: sudden drop to exact zero for >= 32 samples inside sound
    z = (v == 0); gaps = 0; n = 0
    for i, e in enumerate(z):
        n = n + 1 if e else 0
        if n == 32 and i > int(0.1*sr) and i < len(v) - int(0.1*sr) and np.abs(v[max(0, i-200):i-40]).max() > 0.01: gaps += 1   # not the take's silent edges
    print(f" ch{c+1}: peak {db(pk):6.1f} dBFS | loudest 50ms {db(loud):6.1f} dBFS | noise floor {db(floor):6.1f} dBFS | "
          f"DC {np.mean(v):+.5f} | flat-top clips {runs} | samples over 0 dBFS {over} | gaps {gaps}")
    if hum: print("      hum share of the quiet parts (dB of total): " + ", ".join(f"{k}Hz {vv:.0f}" for k, vv in hum.items()) +
                  "   strongest bins: " + ", ".join(f"{t:.0f}" for t in top))
