'''Copy a reference voice with the mouth, frame by frame, and let a speech recogniser judge it.
  speech_copy.py <vosk model> <ref dir> <voice file> <codebook.bin> <out dir> [render flags...]
<ref dir> holds name.wav + name.txt from tts_reference.ps1 (or any phoneme log) and sentences.txt.
Levels, for each sentence:
  ref     : the reference itself (what the recogniser can do at best)
  vocoder : the reference's own filter on the same flat base tone (the best any filter can do)
  rules   : the mouth from phonemes alone, with the reference's timing
  track   : the mouth following the reference's formants and level, frame by frame
'''
import sys, os, json, difflib, subprocess, numpy as np, soundfile as sf, scipy.signal as sg
from scipy.linalg import solve_toeplitz
from vosk import Model, KaldiRecognizer, SetLogLevel
SetLogLevel(-1)
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__))); EXE = ROOT + '/build/Release/hotstuff_render.exe'; FS = 48000
CODES = {10: ['AA'], 11: ['AE'], 12: ['AH'], 13: ['AO'], 14: ['AA', 'UH'], 15: ['AH'], 16: ['AA', 'IY'], 17: ['B'], 18: ['T', 'SH'], 19: ['D'], 20: ['DH'], 21: ['EH'], 22: ['ER'], 23: ['EY'], 24: ['F'], 25: ['G'], 26: ['HH'], 27: ['IH'], 28: ['IY'], 29: ['D', 'ZH'], 30: ['K'], 31: ['L'], 32: ['M'], 33: ['N'], 34: ['NG'], 35: ['OW'], 36: ['AO', 'IY'], 37: ['P'], 38: ['R'], 39: ['S'], 40: ['SH'], 41: ['T'], 42: ['TH'], 43: ['UH'], 44: ['UW'], 45: ['V'], 46: ['W'], 47: ['Y'], 48: ['Z'], 49: ['ZH']}
SIL = '_'; HOP = .005
VOWEL = {'AA', 'AE', 'AH', 'AO', 'EH', 'ER', 'EY', 'IH', 'IY', 'OW', 'UH', 'UW'}
OPEN = VOWEL | {'W', 'Y', 'R', 'L'}
ART = 13
def read_log(path):
    rows = [l.split('\t') for l in open(path, encoding='utf-8').read().splitlines() if l.strip()]
    return [(float(a), float(b), int(c)) for a, b, c in rows]
def segments(rows, total_ms):
    out = []
    for i, (t, d, c) in enumerate(rows):
        end = rows[i + 1][0] if i + 1 < len(rows) else min(t + d, total_ms)
        names = CODES.get(c, [SIL])
        for n in names: out.append((n, (end - t) / len(names)))
    return out
def f0_track(x, sr):
    n = int(.04 * sr); hop = int(.01 * sr); out = []
    for i in range(0, len(x) - n, hop):
        s = x[i:i + n] - np.mean(x[i:i + n]); c = np.correlate(s, s, 'full')[n - 1:]
        lo, hi = int(sr / 400), int(sr / 70); k = lo + int(np.argmax(c[lo:hi]))
        out.append(sr / k if c[k] > .4 * c[0] and c[0] > 1e-4 * n else 0.)
    o = np.array(out); v = o > 0; med = np.median(o[v]) if v.any() else 200.
    t = np.arange(len(o)); o = np.interp(t, t[v], o[v]) if v.any() else np.full(len(o), med)
    return sg.medfilt(o, 9), med
def saw_from(f, sec=None):
    fs = np.interp(np.arange(int(len(f) * .01 * FS)), np.arange(len(f)) * .01 * FS, f)
    ph = np.cumsum(fs / FS) % 1; x = 2 * ph - 1; dt = fs / FS
    a = ph < dt; u = ph[a] / dt[a]; x[a] -= u + u - u * u - 1; b = ph > 1 - dt; u = (ph[b] - 1) / dt[b]; x[b] -= u * u + u + u + 1
    return .35 * x
def heard(model, y, sr):
    rec = KaldiRecognizer(model, 16000); z = sg.resample_poly(y, 16000, sr); z = z / max(1e-6, np.max(np.abs(z))) * .8
    rec.AcceptWaveform((z * 32767).astype('<i2').tobytes()); return json.loads(rec.FinalResult())['text']
def score(a, b):
    return difflib.SequenceMatcher(None, a.split(), b.split()).ratio()
def vocode(ref, sr, src):
    x = sg.resample_poly(ref, 16000, sr); s = sg.resample_poly(src, 16000, FS); n = 400; hop = 160; o = np.zeros(len(x) + n); w = np.hanning(n); s = np.resize(s, len(x) + n)
    s = sg.lfilter([1, -.97], [1], s); xp = sg.lfilter([1, -.97], [1], x)
    for i in range(0, len(x) - n, hop):
        f = xp[i:i + n] * w; r = np.correlate(f, f, 'full')[n - 1:n + 16]
        if r[0] < 1e-8: continue
        r[0] *= 1.001; a = np.r_[1, solve_toeplitz(r[:16], -r[1:17])]
        e = s[i:i + n] * w; y = sg.lfilter([1], a, e); y *= np.sqrt(r[0]) / (np.sqrt(np.sum(y * y)) + 1e-9); o[i:i + n] += y
    return o
def formant_frames(x, sr):
    # LPC poles every 5 ms: F1 F2 F3, with a continuity search over the candidates.
    y = sg.resample_poly(x, 11000, sr); y = sg.lfilter([1, -.97], [1], y); n = 275; hop = int(HOP * 11000); w = np.hamming(n); cands = []
    for i in range(0, max(1, len(y) - n), hop):
        f = y[i:i + n] * w; r = np.correlate(f, f, 'full')[n - 1:n + 14]
        if r[0] < 1e-9: cands.append(np.array([[500, 1500, 2800.]])); continue
        r[0] *= 1.0005
        rt = np.roots(np.r_[1, solve_toeplitz(r[:14], -r[1:15])]); rt = rt[rt.imag > 0]
        fr = np.angle(rt) * 11000 / 2 / np.pi; bw = -np.log(np.abs(rt)) * 11000 / np.pi
        p = np.sort(fr[(bw < 700) & (fr > 180) & (fr < 4800)])
        opts = []
        for a in range(len(p)):
            for b in range(a + 1, len(p)):
                for c in range(b + 1, len(p)):
                    if p[a] < 1300 and 550 < p[b] < 3400 and 1400 < p[c] < 4200: opts.append((p[a], p[b], p[c]))
        cands.append(np.array(opts[:30]) if opts else np.array([[np.nan] * 3]))
    bark = lambda f: 26.81 * f / (1960 + f) - .53
    # viterbi; a frame with nothing usable carries over
    prev = None; back = []; costs = None
    for c in cands:
        c2 = np.nan_to_num(c, nan=0.0); local = np.where(np.isnan(c).any(1), 5.0, 0.0)
        if prev is None: costs = local; back.append(np.zeros(len(c), int))
        else:
            d = np.sum((bark(np.maximum(c2[:, None], 1.)) - bark(np.maximum(prev[None, :], 1.))) ** 2 * np.array([1, 1, .5]), axis=2)
            d = np.where((c2[:, None, 0] == 0) | (prev[None, :, 0] == 0), 1.0, d)
            t = costs[None, :] + d; j = np.argmin(t, axis=1); back.append(j); costs = t[np.arange(len(c)), j] + local
        prev = c2
    j = int(np.argmin(costs)); path = []
    for k in range(len(cands) - 1, -1, -1):
        c = cands[k]; path.append(c[j]); j = back[k][j]
    F = np.array(path[::-1])
    bad = np.isnan(F).any(1)
    if (~bad).any():
        t = np.arange(len(F))
        for k in range(3): F[:, k] = np.interp(t, t[~bad], F[~bad, k])
    return sg.medfilt2d(F, (7, 1))
def level_db(x, sr, n_frames):
    h = int(HOP * sr); w = int(.02 * sr); e = np.array([np.sqrt(np.mean(x[i:i + w] ** 2) + 1e-10) for i in np.arange(n_frames) * h if i < len(x) - w] or [1e-5])
    return 20 * np.log10(np.resize(e, n_frames))
def invert(F, cb_F, cb_P, K=30, lam=3.0):
    bark = lambda f: 26.81 * f / (1960 + f) - .53
    bF = bark(cb_F); bT = bark(F); W = np.array([1., 1., .4])
    idx = []; loc = []
    for t in range(len(F)):
        d = np.sum((bF - bT[t]) ** 2 * W, axis=1); k = np.argpartition(d, K)[:K]; idx.append(k); loc.append(d[k])
    cost = loc[0].copy(); back = []
    for t in range(1, len(F)):
        A = cb_P[idx[t]]; B = cb_P[idx[t - 1]]
        tr = lam * np.sum((A[:, None, :] - B[None, :, :]) ** 2, axis=2)
        m = cost[None, :] + tr; j = np.argmin(m, axis=1); back.append(j); cost = m[np.arange(K), j] + loc[t]
    j = int(np.argmin(cost)); P = np.zeros((len(F), ART))
    for t in range(len(F) - 1, -1, -1):
        P[t] = cb_P[idx[t][j]]
        if t > 0: j = back[t - 1][j]
    # smooth like tissue
    for a in range(ART): P[:, a] = sg.savgol_filter(P[:, a], 11, 2)
    return P
def mfcc(x, sr):
    y = sg.resample_poly(x, 16000, sr); n = 400; hop = 80; w = np.hamming(n); nf = 26; K = 513
    mel = lambda f: 2595 * np.log10(1 + f / 700); imel = lambda m: 700 * (10 ** (m / 2595) - 1)
    pts = imel(np.linspace(mel(60), mel(7600), nf + 2)); bins = pts / 8000 * (K - 1); fb = np.zeros((nf, K)); k = np.arange(K)
    for i in range(nf): fb[i] = np.maximum(0, np.minimum((k - bins[i]) / (bins[i + 1] - bins[i]), (bins[i + 2] - k) / (bins[i + 2] - bins[i + 1])))
    fr = [y[i:i + n] * w for i in range(0, max(1, len(y) - n), hop)]
    S = np.abs(np.fft.rfft(np.array(fr), 1024)) ** 2; E = np.log(np.maximum(S @ fb.T, 1e-10))
    c = np.cos(np.pi / nf * (np.arange(nf)[None, :] + .5) * np.arange(14)[:, None]); return E @ c.T * np.sqrt(2 / nf), 10 * np.log10(np.maximum(S.sum(1), 1e-10))
def mcd(ref, sr, y, sry):
    # standard mel-cepstral distance on speech frames, dB, time-aligned one to one
    A, ea = mfcc(ref, sr); B, _ = mfcc(y, sry); n = min(len(A), len(B)); act = ea[:n] > ea.max() - 35
    d = A[:n, 1:14] - B[:n, 1:14]; return float(np.mean(10 / np.log(10) * np.sqrt(2 * np.sum(d[act] ** 2, axis=1))))
def write_track(path, lvl, P):
    with open(path, 'w') as f:
        f.write(f'{HOP * 1000:g}\n')
        for l, p in zip(lvl, P): f.write(f'{l:.2f} ' + ' '.join(f'{v:.4f}' for v in p) + '\n')
def render(lib, o, src, voice, flags):
    subprocess.run([EXE, lib, 's', o, '--in', src, '--mode', 'B', '--voice', voice, '--char', '1', '--top', '12000', '--no-natural-timing'] + flags, capture_output=True, check=True)
    y, _ = sf.read(o); return y
def main():
    mdl = Model(sys.argv[1]); ref_dir, voice, cbf, out = sys.argv[2:6]; flags = sys.argv[6:]; os.makedirs(out, exist_ok=True)
    fast = '--fast' in flags
    if fast: flags.remove('--fast')
    cb = np.fromfile(cbf, dtype=np.float32).reshape(-1, 3 + ART); cb_F = cb[:, :3].astype(float); cb_P = cb[:, 3:].astype(float)
    texts = dict(l.strip().split('|') for l in open(ref_dir + '/sentences.txt', encoding='utf-8') if '|' in l)
    tot = {}; rows = []
    for name, text in texts.items():
        ref, sr = sf.read(f'{ref_dir}/{name}.wav'); ref = ref.mean(1) if ref.ndim > 1 else ref
        log = read_log(f'{ref_dir}/{name}.txt'); segs = segments(log, 1000 * len(ref) / sr); dur = sum(d for _, d in segs)
        phon = ' '.join(f'{p}:{d:.0f}' for p, d in segs)
        lib0 = f'{out}/_{name}_rules.hot'; open(lib0, 'w').write(f'event s\n duration {dur:.0f}\n phonemes {phon}\n')
        f0, med = f0_track(ref, sr); src = saw_from(np.full(len(f0), med)); p = f'{out}/_{name}_flat.wav'; sf.write(p, src, FS, subtype='FLOAT')
        r = {'ref': score(heard(mdl, ref, sr).lower(), text.lower())}; got = {}
        v = vocode(ref, sr, src); r['vocoder'] = score(heard(mdl, v, 16000), text.lower())
        y = render(lib0, f'{out}/{name}_rules.wav', p, voice, flags); got['rules'] = heard(mdl, y, FS); r['rules'] = score(got['rules'], text.lower())
        F = formant_frames(ref, sr); n = len(F)
        # Formants only mean something in voiced open sounds. Across stops, fricatives
        # and nasals the mouth glides from vowel to vowel (the gesture sits on top).
        keep = np.zeros(n, bool); vowelF = np.zeros(n, bool); at = 0.
        for pn, d in segs:
            a, b = int(at / 1000 / HOP), int((at + d) / 1000 / HOP); at += d
            if pn in OPEN: keep[a:b] = True
            if pn in VOWEL: vowelF[a + (b - a) // 4:b - (b - a) // 4] = True
        if keep.any():
            t = np.arange(n)
            for k in range(3): F[:, k] = np.interp(t, t[keep], F[keep, k])
        P = invert(F, cb_F, cb_P) if not fast else np.zeros((n, ART))
        lvlR = level_db(ref, sr, n); lvl = np.zeros(n)
        trk = f'{out}/{name}.trk'; lib = f'{out}/_{name}.hot'; open(lib, 'w').write(f'event s\n duration {dur:.0f}\n phonemes {phon}\n track {trk}\n')
        for it in range(0 if fast else 3):       # analysis by synthesis: match the level, frame by frame
            write_track(trk, lvl, P)
            y = render(lib, f'{out}/{name}_track.wav', p, voice, flags)
            lvlY = level_db(y, FS, n); act = lvlR > lvlR.max() - 35
            err = (lvlR - lvlR[act].mean()) - (lvlY - lvlY[act].mean())
            lvl = np.clip(lvl + .7 * np.where(act, sg.medfilt(err, 5), 0.), -18, 12)
        y = None
        if not fast:
            write_track(trk, lvl, P); y = render(lib, f'{out}/{name}_track.wav', p, voice, flags)
        got['track'] = heard(mdl, y, FS) if y is not None else ''; r['track'] = score(got['track'], text.lower())
        # the same level movement on the rule-based gestures
        libL = f'{out}/_{name}_lvl.hot'; open(libL, 'w').write(f'event s\n duration {dur:.0f}\n phonemes {phon}\n track {trk} level\n')
        keepLvl = lvl.copy(); lvl2 = np.zeros(n); trk2 = trk + 'l'
        open(libL, 'w').write(f'event s\n duration {dur:.0f}\n phonemes {phon}\n track {trk2} level\n')
        for it in range(3):
            write_track(trk2, lvl2, P); y2 = render(libL, f'{out}/{name}_rl.wav', p, voice, flags)
            lvlY = level_db(y2, FS, n); act = lvlR > lvlR.max() - 35
            err = (lvlR - lvlR[act].mean()) - (lvlY - lvlY[act].mean()); lvl2 = np.clip(lvl2 + .7 * np.where(act, sg.medfilt(err, 5), 0.), -18, 12)
        write_track(trk2, lvl2, P); y2 = render(libL, f'{out}/{name}_rl.wav', p, voice, flags); got['rl'] = heard(mdl, y2, FS); r['rl'] = score(got['rl'], text.lower())
        Fm = formant_frames(y2, FS)[:n]; m = min(len(Fm), n); act = vowelF[:m]
        r['F_err%'] = float(np.mean(np.abs(np.log(Fm[:m][act] / F[:m][act]))) * 100) if act.any() else 0.
        r['MCD'] = mcd(ref, sr, y2, FS); r['MCD_voc'] = mcd(ref, sr, v, 16000)
        # how far the chosen shapes are from the formants asked for, by the tube's own measure
        rows.append(name)
        for k, v in r.items(): tot[k] = tot.get(k, 0) + v
        print(f'{name:14s} ' + ' '.join(f'{k}={v:.2f}' for k, v in r.items()) + f'  | R {got["rules"]} | T {got["track"]} | RL {got["rl"]}', flush=True)
    print('MEAN ' + ' '.join(f'{k}={v / len(rows):.2f}' for k, v in tot.items()))
if __name__ == '__main__': main()
