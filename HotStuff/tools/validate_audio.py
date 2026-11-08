'''Does a voice profile hold up in real audio, through the whole engine?
  validate_audio.py <voice file> <targets.csv|mean:w> <out dir> [render flags...]
Vowel accuracy: F1 F2 F3 of the rendered sound (independent LPC, not the fit's own measure) on a low
base tone (LPC needs close harmonics), against the voice's targets. Then each vowel is classified
against all 12 targets in Bark space: would it be heard as itself?
Long-term spectrum: band levels of a sentence against a reference recording, for brightness.
'''
import sys, os, csv, subprocess, numpy as np, soundfile as sf, scipy.signal as sg
from scipy.linalg import solve_toeplitz
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__))); EXE = ROOT + '/build/Release/hotstuff_render.exe'; FS = 48000
VOW = ['IY', 'IH', 'EY', 'EH', 'AE', 'AA', 'AO', 'OW', 'UH', 'UW', 'AH', 'ER']; SAMPA = ['i', 'I', 'e', 'E', '{', 'A', 'O', 'o', 'U', 'u', 'V', "3'"]
bark = lambda f: 26.81 * np.asarray(f) / (1960 + np.asarray(f)) - .53
def lpc_formants(x, sr, order=14, fs=11000):
    y = sg.resample_poly(x, fs, sr); y = sg.lfilter([1, -.97], [1], y * np.hanning(len(y)))
    r = np.correlate(y, y, 'full')[len(y) - 1:len(y) + order]; r[0] *= 1.00001
    rt = np.roots(np.r_[1, solve_toeplitz(r[:order], -r[1:order + 1])]); rt = rt[rt.imag > 0]
    f = np.angle(rt) * fs / 2 / np.pi; b = -np.log(np.abs(rt)) * fs / np.pi
    return np.sort(f[(b < 500) & (f > 150) & (f < 5000)])
def targets(spec, csv_path=None):
    rows = list(csv.DictReader(open(csv_path)))
    out = {}
    for s in SAMPA:
        v = [r for r in rows if r['vowel'] == s and (spec is None or r['type'] == spec)]
        if v: out[s] = np.mean([[float(r['f1']), float(r['f2']), float(r['f3'])] for r in v], axis=0)
    return out
def vowel_check(voice, tg, out, flags, f0=100.):
    os.makedirs(out, exist_ok=True); lib = out + '/_v.hot'
    open(lib, 'w').write(''.join(f'event {v}\n duration 900\n clock free\n phonemes {v}:1\n\n' for v in VOW))
    t = np.arange(FS); src = out + '/_src.wav'; sf.write(src, .35 * (2 * ((t * f0 / FS) % 1) - 1), FS, subtype='FLOAT')
    res = {}
    for v, s in zip(VOW, SAMPA):
        if s not in tg: continue
        o = f'{out}/_{v}.wav'
        subprocess.run([EXE, lib, v, o, '--in', src, '--mode', 'B', '--voice', voice, '--char', '1', '--top', '12000', '--folds', '0', '--fold-low', '0'] + flags, capture_output=True, check=True)
        y, _ = sf.read(o); f = lpc_formants(y[int(.35 * FS):int(.8 * FS)], FS); res[s] = (list(f) + [5000.] * 3)[:3]
    errs = []; hit = 0
    for s, f in res.items():
        e = np.abs(np.log(np.array(f) / tg[s])) * 100; errs.append(e)
        d = {k: np.sum((bark(f) - bark(tg[k])) ** 2 * np.array([1, 1, .3])) for k in tg}
        best = min(d, key=d.get); hit += best == s
        print(f'  {VOW[SAMPA.index(s)]:3s} got {f[0]:5.0f} {f[1]:5.0f} {f[2]:5.0f}  want {tg[s][0]:5.0f} {tg[s][1]:5.0f} {tg[s][2]:5.0f}  err {e.mean():5.1f}%  heard as {VOW[SAMPA.index(best)]}')
    m = float(np.mean(errs)) if errs else 99.
    print(f'  AUDIO: {100 - m:.1f}% formant accuracy, {hit}/{len(res)} vowels heard as themselves')
    return m, hit, len(res)
def ltas(x, sr):
    f, P = sg.welch(x, sr, nperseg=2048); bands = [(125, 250), (250, 500), (500, 1000), (1000, 2000), (2000, 3000), (3000, 4000), (4000, 5500), (5500, 8000)]
    L = np.array([10 * np.log10(P[(f >= a) & (f < b)].mean() + 1e-14) for a, b in bands]); return L - L[2]
if __name__ == '__main__':
    voice, spec, out = sys.argv[1:4]; flags = sys.argv[4:]
    path, _, who = spec.partition('@')
    tg = targets(who or None, path); vowel_check(voice, tg, out, flags)
