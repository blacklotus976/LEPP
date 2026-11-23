'''Voice measures, the same code for real people and the mouth (voiced and voiceless frames apart):
H1-H2 ~ how long the folds stay open, H1-A1, H1-A3 ~ spectral tilt (Hanson 1997; Hanson & Chuang 1999),
CPP ~ how clean the periodicity is, and the level of each band.'''
import numpy as np, soundfile as sf, scipy.signal as sg
FS = 16000
def load(p, fs=FS):
    x, sr = sf.read(p); x = x.mean(1) if x.ndim > 1 else x
    return sg.resample_poly(x, fs, sr) if sr != fs else x
def frames(x, fs=FS, win=.04, hop=.01, lo=70, hi=700):
    n = int(win * fs); h = int(hop * fs); w = np.hanning(n); wc = np.fft.irfft(np.abs(np.fft.rfft(w, 2 * n)) ** 2)[:n]; out = []; a0, b0 = int(fs / hi), min(int(fs / lo), n - 2)
    for a in range(0, len(x) - n, h):
        s = x[a:a + n] - x[a:a + n].mean(); en = np.sqrt(np.mean(s * s)); c = np.fft.irfft(np.abs(np.fft.rfft(s * w, 2 * n)) ** 2)[:n] / np.maximum(wc, 1e-9)
        if c[0] <= 1e-14: out.append((0., 0., en)); continue
        c = c / c[0]; seg = c[a0:b0]; pk = seg.max(); idx = np.where((seg[1:-1] > seg[:-2]) & (seg[1:-1] >= seg[2:]) & (seg[1:-1] > pk * .85))[0]
        k = a0 + 1 + idx[0] if len(idx) else a0 + int(np.argmax(seg)); d = c[k - 1] - 2 * c[k] + c[k + 1]; kk = k + (.5 * (c[k - 1] - c[k + 1]) / d if abs(d) > 1e-12 else 0); out.append((fs / kk, c[k], en))
    return np.array(out)
def measure(x, fs=FS):
    x = np.asarray(x, float); x = x / max(np.max(np.abs(x)), 1e-9); F = frames(x, fs); n = int(.04 * fs); h = int(.01 * fs); w = np.hanning(n)
    rms = F[:, 2]; lvl = np.percentile(rms, 95); act = rms > lvl * .1; voiced = (F[:, 1] > .7) & (rms > lvl * .2); unv = act & (F[:, 1] < .45) & ~voiced; H = []; V = []; U = []
    fr = np.fft.rfftfreq(8 * n, 1 / fs); bands = [(177, 354), (354, 707), (707, 1414), (1414, 2828), (2828, 4000), (4000, 5657), (5657, 8000)]; bm = [(fr >= a) & (fr < b) for a, b in bands]
    for i in range(len(F)):
        s = x[i * h:i * h + n]
        if len(s) < n: break
        if not (voiced[i] or unv[i]): continue
        S2 = np.abs(np.fft.rfft(s * w, 8 * n)) ** 2; L = [10 * np.log10(S2[m].sum() + 1e-14) for m in bm]
        if unv[i]: U.append(L); continue
        f = F[i, 0]
        if not (60 < f < 900): continue
        V.append(L); db = 10 * np.log10(S2 + 1e-14)
        def pk(c, wd=.2):
            m = (fr > c * (1 - wd)) & (fr < c * (1 + wd)); return db[m].max()
        m1 = (fr > max(300, 1.5 * f)) & (fr < 1000); m3 = (fr > 2000) & (fr < 3200); H1, H2 = pk(f), pk(2 * f)
        ld = 20 * np.log10(np.sqrt(S2) + 1e-7); ce = np.fft.irfft(ld); q = np.arange(len(ce)) / fs; qm = (q > 1 / 750) & (q < 1 / 60); y = ce[qm]; xq = q[qm]; pi = int(np.argmax(y)); cp = y[pi] - np.polyval(np.polyfit(xq, y, 1), xq)[pi]
        H.append((f, H1 - H2, H1 - db[m1].max() if m1.any() else 0, H1 - db[m3].max(), cp))
    H = np.array(H) if H else np.zeros((1, 5)); V = np.array(V) if V else np.zeros((1, 7)); U = np.array(U) if U else np.zeros((1, 7)); vb = np.median(V, 0); ub = np.median(U, 0)
    return dict(f0=np.median(H[:, 0]), f0lo=np.percentile(H[:, 0], 10), f0hi=np.percentile(H[:, 0], 90), h12=np.median(H[:, 1]), h1a1=np.median(H[:, 2]), h1a3=np.median(H[:, 3]), cpp=np.median(H[:, 4]), vb=vb - vb[1], ub=ub - vb[1])
def show(label, D):
    k = lambda n: np.mean([d[n] for d in D], 0)
    return f'{label:26s} f0 {k("f0lo"):4.0f} {k("f0"):4.0f} {k("f0hi"):4.0f} | H1-H2 {k("h12"):5.1f} H1-A1 {k("h1a1"):5.1f} H1-A3 {k("h1a3"):5.1f} CPP {k("cpp"):4.1f} | voiced 250..7k {np.round(k("vb")).astype(int)} | voiceless {np.round(k("ub")).astype(int)}'
