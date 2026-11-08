"""Fit the physical mouth to a voice: which body makes these vowel formants?
  fit_mouth.py proof              recover hidden mouths, then fit man / woman / child
  fit_mouth.py table a.json       {"IY":[F1,F2,F3], "AE":[...], "AA":[...], "UW":[...]} -> body settings
  fit_mouth.py length voice.wav   vocal tract length from a recording's formant spacing (dF = c / 2L)
The poses stay fixed: this fits the anatomy only. Reference means: Hillenbrand et al. 1995.
"""
import sys, os, json, subprocess, tempfile, itertools, numpy as np, soundfile as sf, scipy.signal as sg
from scipy.linalg import solve_toeplitz
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__))); EXE = ROOT + '/build/Release/hotstuff_render.exe'; FS = 48000
REF = {'man': {'IY': (342, 2322, 3000), 'AE': (588, 1952, 2601), 'AA': (768, 1333, 2522), 'UW': (378, 997, 2343)},
       'woman': {'IY': (437, 2761, 3372), 'AE': (669, 2349, 2972), 'AA': (936, 1551, 2815), 'UW': (459, 1105, 2735)},
       'child': {'IY': (452, 3081, 3702), 'AE': (690, 2501, 3239), 'AA': (1002, 1688, 2950), 'UW': (494, 1345, 2988)}}
TMP = tempfile.mkdtemp(); LIB = TMP + '/v.hot'; SRC = TMP + '/s.wav'
open(LIB, 'w').write(''.join(f'event {v}\n duration 700\n clock free\n phonemes {v}:1\n\n' for v in REF['man']))
t = np.arange(FS); sf.write(SRC, .35 * (2 * ((t * 110 / FS) % 1) - 1), FS, subtype='FLOAT')
def formants(x, sr, order=14):
    y = sg.resample_poly(x, 11000, sr); y = y * np.hanning(len(y)); y = sg.lfilter([1, -.97], [1], y)
    r = np.correlate(y, y, 'full')[len(y) - 1:len(y) + order]; r[0] *= 1.0001
    rt = np.roots(np.r_[1, solve_toeplitz(r[:order], -r[1:order + 1])]); rt = rt[rt.imag > 0]
    f = np.angle(rt) * 11000 / 2 / np.pi; b = -np.log(np.abs(rt)) * 11000 / np.pi
    return sorted(f[(b < 600) & (f > 200) & (f < 5200)])
def measure(body):
    out = {}
    for v in REF['man']:
        o = TMP + '/o.wav'
        subprocess.run([EXE, LIB, v, o, '--in', SRC, '--mode', 'B', '--speak', '1', '--char', '1', '--folds', '0', '--len', str(body[0]), '--pharynx', str(body[1]), '--mouthw', str(body[2])], capture_output=True, check=True)
        y, _ = sf.read(o); f = formants(y[int(.3 * FS):int(.65 * FS)], FS); out[v] = (f + [5000] * 3)[:3]
    return out
CACHE = {}
def m(body):
    if body not in CACHE: CACHE[body] = measure(body)
    return CACHE[body]
def err(a, ref): return float(np.mean([abs(np.log(a[v][k] / ref[v][k])) for v in ref for k in range(3)])) * 100
def fit(ref):
    best = min(itertools.product(np.arange(11., 20., 1.), (.45, .55, .65), (.85, 1., 1.15)), key=lambda b: err(m(tuple(map(float, b))), ref))
    best = tuple(map(float, best))
    for l in np.arange(best[0] - .75, best[0] + .76, .25):      # refine the length
        c = (float(l), best[1], best[2])
        if err(m(c), ref) < err(m(best), ref): best = c
    return best, err(m(best), ref)
ARTS = ['jaw', 'tb_x', 'tb_y', 'tip_up', 'tip_fwd', 'lip_round', 'lip_spread', 'lip_protrude', 'lip_upper', 'lip_lower']
RANGE = {'jaw': (0, 1), 'tb_x': (-1.5, 1.5), 'tb_y': (-1.5, 1.5), 'tip_up': (-1, 1.2), 'tip_fwd': (-1, 1), 'lip_round': (0, 1), 'lip_spread': (0, 1), 'lip_protrude': (0, 1), 'lip_upper': (-1, 1), 'lip_lower': (-1, 1)}
def pose_formants(pose, body):
    open(TMP + '/p.hot', 'w').write('event p\n duration 700\n clock free\n pose ' + ' '.join(f'{k}={v:.3f}' for k, v in pose.items()) + '\n')
    o = TMP + '/p.wav'
    subprocess.run([EXE, TMP + '/p.hot', 'p', o, '--in', SRC, '--mode', 'B', '--speak', '1', '--char', '1', '--folds', '0', '--len', str(body[0]), '--pharynx', str(body[1]), '--mouthw', str(body[2])], capture_output=True, check=True)
    y, _ = sf.read(o); return (formants(y[int(.3 * FS):int(.65 * FS)], FS) + [5000] * 3)[:3]
def fit_pose(v, ref, body):
    sys.path.insert(0, ROOT)
    start = {'IY': dict(jaw=.25, tb_x=1.2, tb_y=1.3, lip_spread=.9), 'AE': dict(jaw=.9, tb_x=.5, tb_y=-.3, lip_spread=.5), 'AA': dict(jaw=.9, tb_x=-.6, tb_y=-.7, lip_spread=.3), 'UW': dict(jaw=.15, tb_x=-.7, tb_y=1., lip_round=.9, lip_protrude=.8)}[v]
    p = {k: start.get(k, 0.) for k in ARTS}
    E = lambda q: float(np.mean([abs(np.log(a / b)) for a, b in zip(pose_formants(q, body), ref)])) * 100
    e = before = E(p)
    for step in (.3, .15, .07):
        for k in ARTS:
            for sg_ in (1, -1):
                while True:
                    q = dict(p); q[k] = float(np.clip(p[k] + sg_ * step, *RANGE[k]))
                    if q[k] == p[k]: break
                    t = E(q)
                    if t < e - .02: e, p = t, q
                    else: break
    return p, before, e, pose_formants(p, body)
if __name__ == '__main__':
    cmd = sys.argv[1]
    if cmd == 'proof':
        print('A. Hidden mouths: formants measured from the mouth itself, then recovered')
        for h in [(12.3, .5, .93), (14.5, .55, 1.), (16.7, .6, 1.08), (18.4, .62, 1.1)]:
            b, e = fit(measure(h)); print(f'  hidden len {h[0]} phar {h[1]} width {h[2]} -> found len {b[0]:.2f} phar {b[1]} width {b[2]}  ({e:.1f}% formant error)', flush=True)
        print('B. Real group means: how close the anatomy alone gets (poses not refitted)')
        for n, ref in REF.items():
            b, e = fit(ref); print(f'  {n:6s} -> len {b[0]:.2f} phar {b[1]} width {b[2]}: {e:.1f}% mean error'); print('        ', {v: [int(x) for x in m(b)[v]] for v in ref}, flush=True)
    elif cmd == 'voices':
        for n, ref in REF.items():
            prof = {}; e0 = []; e1 = []
            b, _ = fit(ref)
            for v in ref:
                pose, before, after, F = fit_pose(v, ref[v], b); prof[v] = pose; e0.append(before); e1.append(after)
                print(f'  {n} {v}: target {ref[v]} got {[int(x) for x in F]}  error {before:.1f}% -> {after:.1f}%', flush=True)
            print(f'{n}: body len {b[0]:.2f} phar {b[1]} width {b[2]}: {np.mean(e0):.1f}% -> {np.mean(e1):.1f}%', flush=True)
            json.dump({'body': b, 'poses': prof}, open(f'{sys.argv[2]}/voice_{n}.json', 'w'), indent=1)
    elif cmd == 'table': print(fit({k: tuple(v) for k, v in json.load(open(sys.argv[2])).items()}))
    elif cmd == 'length':
        x, sr = sf.read(sys.argv[2]); x = x.mean(1) if x.ndim > 1 else x; n = int(.04 * sr); ds = []
        for i in range(0, len(x) - n, n // 2):
            s = x[i:i + n]
            if np.sqrt(np.mean(s ** 2)) < .02: continue
            f = formants(s, sr)
            if len(f) >= 4: ds.append((f[3] - f[1]) / 2)
        d = np.median(ds); print(f'{len(ds)} frames, formant spacing {d:.0f} Hz -> vocal tract {35000 / (2 * d):.1f} cm')
