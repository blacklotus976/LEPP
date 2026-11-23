'''Speech -> tube shapes for the words' tube (core/include/hotstuff/WordTube.h), knowing our own larynx.
 1. Pitch by dynamic programming over autocorrelation candidates (after Boersma 1993).
 2. A spectral envelope free of the speaker's pitch (CheapTrick, Morise 2015): window 3 periods,
    smooth 2/3 f0, lifter. So the speaker's harmonics are not imprinted on the tube.
 3. Divide by what our own larynx emits, measured through a straight tube (calibrate): what is left
    is the mouth. The balance of vowels and consonants then needs no tone controls.
 4. All-pole fit -> reflection coefficients -> areas (Wakita 1973), and the frame's strength.
'''
import os, subprocess, numpy as np, soundfile as sf, scipy.signal as sg
FS = 24000; NFFT = 2048; STEP = .005; SECTIONS = 21
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__))); EXE = ROOT + '/build/Release/hotstuff_render.exe'
FR = np.fft.rfftfreq(NFFT, 1 / FS); TAU = np.minimum(np.arange(NFFT), NFFT - np.arange(NFFT)) / FS

def track_pitch(x, fs, hop=STEP, win=.04, lo=70., hi=800., octave_cost=.01, jump_cost=.35, ncand=8):
    '''f0 and periodicity for every hop: no octave jumps.'''
    n = int(win * fs); h = int(round(hop * fs)); w = np.hanning(n); wc = np.fft.irfft(np.abs(np.fft.rfft(w, 2 * n)) ** 2)[:n]; a0 = max(2, int(fs / hi)); b0 = min(int(fs / lo), n - 2)
    pad = np.r_[np.zeros(n // 2), np.asarray(x, float), np.zeros(n)]; frames = (len(x) + h) // h + 1; L = []; S = []; R = []
    for t in range(frames):
        s = pad[t * h:t * h + n]
        if len(s) < n: s = np.r_[s, np.zeros(n - len(s))]
        s = s - s.mean(); c = np.fft.irfft(np.abs(np.fft.rfft(s * w, 2 * n)) ** 2)[:n] / np.maximum(wc, 1e-9)
        if c[0] < 1e-10: L.append(np.array([a0 + 1.])); S.append(np.array([0.])); R.append(np.array([0.])); continue
        c = c / c[0]; seg = c[a0 - 1:b0 + 2]; pk = np.where((seg[1:-1] > seg[:-2]) & (seg[1:-1] >= seg[2:]))[0] + a0
        if len(pk) == 0: L.append(np.array([a0 + 1.])); S.append(np.array([0.])); R.append(np.array([0.])); continue
        d = c[pk - 1] - 2 * c[pk] + c[pk + 1]; off = np.where(np.abs(d) > 1e-12, .5 * (c[pk - 1] - c[pk + 1]) / d, 0.); lag = pk + off; val = np.clip(c[pk], 0, 1)
        st = val - octave_cost * np.log2(lo * lag / fs); o = np.argsort(-st)[:ncand]; L.append(lag[o]); S.append(st[o]); R.append(val[o])
    best = S[0]; back = []
    for t in range(1, frames):
        J = jump_cost * np.abs(np.log2(L[t][:, None] / L[t - 1][None, :])); tot = S[t][:, None] + best[None, :] - J; b = np.argmax(tot, 1); best = tot[np.arange(len(b)), b]; back.append(b)
    i = int(np.argmax(best)); f = np.zeros(frames); r = np.zeros(frames)
    for t in range(frames - 1, -1, -1):
        f[t] = fs / L[t][i]; r[t] = R[t][i]
        if t > 0: i = back[t - 1][i]
    return f, r

def smooth_pitch(f, rho, thr=.6):
    v = rho > thr
    if not v.any(): return np.full(len(f), 200.)
    t = np.arange(len(f)); return sg.medfilt(np.interp(t, t[v], f[v]), 9)

def envelope(x, tc, f0):
    '''The log power envelope around sample tc (CheapTrick).'''
    f0 = float(np.clip(f0, 70, 700)); L = int(round(1.5 * FS / f0)) * 2 + 1; h = L // 2
    a = tc - h; s = np.zeros(L); i0 = max(a, 0); i1 = min(a + L, len(x))
    if i1 > i0: s[i0 - a:i1 - a] = x[i0:i1]
    t = (np.arange(L) - h) / FS; w = .5 + .5 * np.cos(2 * np.pi * f0 * t / 3); w = w / np.sqrt(np.sum(w * w))
    sw = s * w; sw = sw - w * (np.sum(sw) / max(np.sum(w), 1e-9))
    P = np.abs(np.fft.rfft(sw, NFFT)) ** 2
    df = FS / NFFT; m = FR < f0; P[m] += np.interp(f0 - FR[m], FR, P)        # what lies below f0 folds back
    W = 2 / 3 * f0 / df; ext = int(W) + 2; Pe = np.r_[P[ext:0:-1], P, P[-2:-ext - 2:-1]]; C = np.r_[0, np.cumsum(Pe)]; x0 = np.arange(len(P)) + ext
    Sm = (np.interp(x0 + W / 2 + .5, np.arange(len(C)), C) - np.interp(x0 - W / 2 + .5, np.arange(len(C)), C)) / W
    c = np.fft.irfft(np.log(np.maximum(Sm, 1e-14)), NFFT); q1 = -.15
    return np.fft.rfft(c * np.sinc(f0 * TAU) * (1 - 2 * q1 + 2 * q1 * np.cos(2 * np.pi * f0 * TAU)), NFFT).real

def levinson(r, order):
    a = np.zeros(order + 1); a[0] = 1.; E = r[0]; k = np.zeros(order)
    for m in range(order):
        kk = -np.dot(a[:m + 1], r[m + 1:0:-1]) / E; k[m] = kk
        a2 = a.copy(); a2[1:m + 2] = a[1:m + 2] + kk * a[m::-1]; a = a2; E *= 1 - kk * kk
    return k, E, a

def areas_from_k(k):
    A = np.zeros(len(k) + 1); A[0] = 3.
    for m in range(len(k)): A[m + 1] = A[m] * (1 + k[m]) / (1 - k[m])
    return np.clip(A / np.exp(np.mean(np.log(np.maximum(A, 1e-6)))) * 3, .02, 80.)

def voiced_amount(rho, lo=.45, hi=.75): return np.clip((rho - lo) / (hi - lo), 0, 1)

def analyse(x, sr, scale=1.):
    '''Envelopes (frames x bins), voiced amount, pitch. scale > 1: every resonance higher, a smaller mouth.'''
    x24 = sg.resample_poly(x, FS, sr) if sr != FS else np.asarray(x, float)
    f, rho = track_pitch(x24, FS); g = smooth_pitch(f, rho); n = len(g); E = np.zeros((n, len(FR)))
    for i in range(n): E[i] = envelope(x24, int(round(i * STEP * FS)), g[i])
    if scale != 1.: E = np.array([np.interp(FR / scale, FR, e) for e in E])
    return E, voiced_amount(rho), g, x24

def steady_voicing(v, min_frames=6):
    '''The folds do not flicker: on above .65, off under .35, no run shorter than 30 ms, soft edges.'''
    on = np.zeros(len(v), bool); st = v[0] > .5
    for i, x in enumerate(v):
        if x > .65: st = True
        elif x < .35: st = False
        on[i] = st
    i = 0
    while i < len(on):
        j = i
        while j < len(on) and on[j] == on[i]: j += 1
        if j - i < min_frames and i > 0: on[i:j] = on[i - 1]
        i = j
    return np.convolve(np.r_[on[0], on[0], on.astype(float), on[-1], on[-1]], np.ones(5) / 5, 'valid')

def shapes(E, v, Xv, Xu, quiet_db=(-50., -38.), fade_from=-22., fade=.6):
    '''[(strength, voiced amount, areas)]: the tube is energy-preserving, so a frame's strength is its level.
    Where the speaker is nearly silent there is nothing to read: a fit there is noise, and a tube jumping
    between noise shapes rings. So the mouth glides from the last real shape to the next instead.'''
    order = SECTIONS - 1; lvl = 10 * np.log10(np.mean(np.exp(E), 1) + 1e-14); lvl -= np.percentile(lvl, 95)
    w = np.clip((lvl - quiet_db[0]) / (quiet_db[1] - quiet_db[0]), 0, 1); on = np.where(lvl < quiet_db[0] + 4, -1., v); keep = v.copy(); last = v[0]
    for i in range(len(v)):
        if lvl[i] < quiet_db[1]: keep[i] = last                # no voicing decisions in near silence
        else: last = v[i]
    sv = steady_voicing(keep); G = []; L = []
    for i in range(len(E)):
        X = np.log(sv[i] * np.exp(Xv) + (1 - sv[i]) * np.exp(Xu)); r = np.fft.irfft(np.exp(E[i] - X), NFFT)[:order + 1]; r[0] *= 1.0003
        k, _, _ = levinson(r, order); G.append(float(np.sqrt(max(r[0], 0)))); L.append(np.log(areas_from_k(k)))
    L = np.array(L); t = np.arange(len(L)); good = w >= 1.
    if good.any():
        H = np.array([np.interp(t, t[good], L[good, c]) for c in range(SECTIONS)]).T; L = w[:, None] * L + (1 - w[:, None]) * H
    c = np.array([.25, .5, .25]); L = np.array([np.convolve(np.r_[L[0, q], L[:, q], L[-1, q]], c, 'valid') for q in range(SECTIONS)]).T
    # The tube rings on after its strength falls, so word endings would fade slower than the speaker's:
    # below fade_from each dB of the speaker's fall counts for a little more.
    trim = 10 ** (np.minimum(lvl - fade_from, 0) * fade / 20)
    return [(G[i] * float(trim[i]), float(sv[i]), np.exp(L[i])) for i in range(len(L))]

def write_shapes(path, rows, mult=1.):
    with open(path, 'w') as o:
        o.write(f'{STEP * 1000:g}\n')
        for g, v, A in rows: o.write(f'{g * mult:.5f} {v:.3f} ' + ' '.join(f'{a:.4f}' for a in A) + '\n')

def calibrate(d, flags=(), f0=220., sec=2.5):
    '''What our larynx emits through a straight tube: log power, voiced and voiceless.'''
    os.makedirs(d, exist_ok=True); t = np.arange(int(48000 * (sec + .5))); src = d + '/_cal_in.wav'; sf.write(src, .3 * np.sin(2 * np.pi * f0 * t / 48000), 48000, subtype='FLOAT'); X = []
    for nm, vv in (('_calv', 1.), ('_calu', 0.)):
        rows = [(1., vv, np.full(SECTIONS, 3.))] * int(sec / STEP); write_shapes(f'{d}/{nm}.shapes', rows)
        with open(f'{d}/{nm}.hot', 'w') as o: o.write(f'event {nm}\n duration {len(rows) * STEP * 1000:.0f}\n shapes {nm}.shapes\n')
        out = f'{d}/{nm}.wav'; subprocess.run([EXE, f'{d}/{nm}.hot', nm, out, '--in', src, '--mode', 'B', '--glottis', '--char', '1', '--top', '12000', '--no-natural-timing'] + list(flags), capture_output=True, check=True)
        y, _ = sf.read(out); y24 = sg.resample_poly(y, FS, 48000); X.append(np.mean([envelope(y24, int(.3 * FS) + j * 300, f0) for j in range(int((sec - .5) * FS / 300))], 0))
        for e in ('.shapes', '.hot', '.wav'): os.remove(f'{d}/{nm}{e}')
    os.remove(src); return X[0], X[1]
