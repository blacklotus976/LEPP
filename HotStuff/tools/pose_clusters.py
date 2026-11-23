'''Where does the mouth really go? Run every line of a set through the engine, record its poses
and cluster them: those clusters get an exact bake (bake_poses --correct ... poses.txt).
  pose_clusters.py <events.hot> <out.txt> [clusters=40]
'''
import sys, os, re, subprocess, numpy as np, tempfile
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__))); ev, out = sys.argv[1:3]; K = int(sys.argv[3]) if len(sys.argv) > 3 else 40
names = re.findall(r'^event (\S+)', open(ev).read(), re.M); d = tempfile.mkdtemp(); X = []
FS = 48000; t = np.arange(FS * 8); import soundfile as sf; sf.write(d + '/s.wav', .35 * (2 * ((t * 220 / FS) % 1) - 1), FS, subtype='FLOAT')
for n in names:
    subprocess.run([ROOT + '/build/Release/hotstuff_render.exe', ev, n, d + '/o.wav', '--in', d + '/s.wav', '--mode', 'B', '--voice', ROOT + '/assets/voices/mean_w.voice', '--dump-poses', d + '/p.txt', '--no-natural-timing'], capture_output=True, check=True)
    p = np.loadtxt(d + '/p.txt'); w = 3 if open(ev).read().split('event ' + n, 1)[1].split('event ')[0].find('shapes') >= 0 else 1; X.append(p[np.linspace(0, len(p) - 1, 150 * w).astype(int)])     # the sung lines count more than the held effects
X = np.vstack(X); print(len(X), 'poses from', len(names), 'lines')
rng = np.random.default_rng(3); C = X[rng.choice(len(X), K, replace=False)].copy()
span = np.maximum(X.max(0) - X.min(0), .05)
for _ in range(30):
    a = np.argmin(np.sum(((X[:, None, :] - C[None, :, :]) / span) ** 2, axis=2), axis=1)
    for k in range(K):
        if (a == k).any(): C[k] = X[a == k].mean(0)
np.savetxt(out, C, fmt='%.4f'); print('wrote', K, 'clusters')
