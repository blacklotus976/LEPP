"""Scores the mouth without a listener. Run: validate_voice.py <vosk model> <guitar.wav> <outdir> [render flags...]
  words  : speech recogniser vs the sentence, 0-1 (same-letters ratio, all sentences averaged)
  pitch  : cents between guitar and output on held notes (flutter included); median and worst
  power  : output level vs the dry guitar, dB; share of samples at the limiter
  female : LPC F1/F2 of held AA, IY, UW vs adult-female means (Hillenbrand et al. 1995), mean error %
  metal  : energy above 3.5 kHz vs total, dB, and how peaky that region is (dB over its median)
These are proxies. They do not measure pretty, young or musical: that stays with the ear.
"""
import sys, os, json, difflib, subprocess, numpy as np, soundfile as sf, scipy.signal as sg
from scipy.linalg import solve_toeplitz
from vosk import Model, KaldiRecognizer, SetLogLevel
SetLogLevel(-1)
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
EXE = ROOT + '/build/Release/hotstuff_render.exe'
SENT = {'one_two': (2600, 'W:1 AH:2 N:1 T:1 UW:3 TH:1 R:1 IY:3 F:1 AO:3 R:1 F:1 AH:2 IY:1 V:1', 'one two three four five'),
        'van_halen': (2200, 'AA:2 IY:1 W:1 AA:3 N:1 T:1 V:1 AE:3 N:1 HH:1 AA:3 L:1 EH:2 N:2', 'i want van halen'),
        'hello': (2000, 'HH:1 EH:2 L:1 OW:3 HH:1 AA:2 UW:1 AA:2 R:1 Y:1 UW:3', 'hello how are you'),
        'good_morning': (2000, 'G:1 UH:2 D:1 M:2 AO:3 R:1 N:1 IH:2 NG:1', 'good morning')}
VOW = {'AA': (936, 1551), 'IY': (437, 2761), 'UW': (459, 1105)}
def lib(path):
    with open(path, 'w') as f:
        for k, (d, p, _) in SENT.items(): f.write(f'event {k}\n duration {d}\n phonemes {p}\n\n')
        for v in VOW: f.write(f'event v{v}\n duration 1500\n clock free\n phonemes {v}:1\n\n')
def f0track(x, sr):
    out = []; n = int(.05 * sr)
    for i in range(0, len(x) - n, n):
        s = x[i:i + n] - x[i:i + n].mean()
        if np.max(np.abs(s)) < .02: out.append(0.); continue
        c = np.correlate(s, s, 'full')[n - 1:]; lo, hi = int(sr / 1000), int(sr / 70)
        k = lo + int(np.argmax(c[lo:hi]))
        if c[k] < .5 * c[0]: out.append(0.); continue
        a, b, d = c[k - 1], c[k], c[k + 1]; out.append(sr / (k + .5 * (a - d) / (a - 2 * b + d + 1e-12)))
    return np.array(out)
def formants(x, sr):
    y = sg.resample_poly(x, 10000, sr); y = y[len(y) // 2:len(y) // 2 + 3000] * np.hanning(3000); y = sg.lfilter([1, -.97], [1], y)
    r = np.correlate(y, y, 'full')[len(y) - 1:len(y) + 12]; r[0] *= 1.0001
    a = np.r_[1, solve_toeplitz(r[:12], -r[1:13])]; rt = np.roots(a); rt = rt[rt.imag > 0]
    f = sorted(np.angle(rt) * 10000 / 2 / np.pi); return [v for v in f if v > 200]
def run(model, guitar, out, flags, tag):
    os.makedirs(out, exist_ok=True); L = out + '/_lib.hot'; lib(L)
    g, sr = sf.read(guitar); g = g.mean(1) if g.ndim > 1 else g
    R = {}; sc = []; ptch = []; gain = []; lim = []; hi = []; peak = []; takes = []
    for k, (_, _, text) in SENT.items():
        o = f'{out}/{tag}_{k}.wav'; subprocess.run([EXE, L, k, o, '--in', guitar] + flags, capture_output=True, check=True)
        y, _ = sf.read(o); n = min(len(y), len(g)); takes.append(y)
        rec = KaldiRecognizer(model, 16000); z = sg.resample_poly(y, 16000, sr); z = z / max(1e-6, np.max(np.abs(z))) * .8
        rec.AcceptWaveform((z * 32767).astype('<i2').tobytes()); heard = json.loads(rec.FinalResult())['text']
        sc.append(difflib.SequenceMatcher(None, heard, text).ratio()); R['heard_' + k] = heard
        fg, fy = f0track(g[:n], sr), f0track(y[:n], sr); m = (fg > 0) & (fy > 0)
        if m.any(): ptch += list(1200 * np.log2(fy[m] / fg[m]))
        def rms(v): h = 2400; return np.array([np.sqrt(np.mean(v[i:i + h] ** 2)) for i in range(0, n - h, h)])
        ry, rg = rms(y), rms(g); a = rg > rg.max() * .1
        gain.append(20 * np.log10(np.median(ry[a]) / np.median(rg[a]))); lim.append(np.mean(np.abs(y) > .8))
        f, P = sg.welch(y[:n], sr, nperseg=2048); t = f > 3500; hi.append(10 * np.log10(P[t].sum() / P.sum())); pd = 10 * np.log10(P[t] + 1e-14); peak.append(np.max(pd) - np.median(pd))
    errs = []
    for v, (f1, f2) in VOW.items():
        o = f'{out}/{tag}_v{v}.wav'; subprocess.run([EXE, L, 'v' + v, o, '--in', guitar] + flags, capture_output=True, check=True)
        y, _ = sf.read(o); F = formants(y, sr)
        if len(F) >= 2: errs += [abs(F[0] - f1) / f1, abs(F[1] - f2) / f2]; R['F_' + v] = [int(F[0]), int(F[1])]
    p = np.abs(ptch) if ptch else np.array([9999.])
    # A pitch jump of ~1200 cents means the note heard an octave off (formant on the 2nd harmonic).
    R.update(words=round(float(np.mean(sc)), 3), pitch_med=round(float(np.median(p)), 1), pitch_p95=round(float(np.percentile(p, 95)), 1),
             power=round(float(np.mean(gain)), 1), limiter=round(float(np.mean(lim)), 4), female_err=round(100 * float(np.mean(errs)), 1) if errs else None,
             hf=round(float(np.mean(hi)), 1), peak=round(float(np.mean(peak)), 1))
    return R, takes, sr
if __name__ == '__main__':
    mdl = Model(sys.argv[1]); r, _, _ = run(mdl, sys.argv[2], sys.argv[3], sys.argv[4:], 'val')
    print(json.dumps(r, indent=1))
