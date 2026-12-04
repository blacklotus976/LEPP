# key_probe.py -- the audible loss of a fitted SUPER on chosen captures as ONE key moves (everything else as fitted)
#   python key_probe.py <dll dir> <spec.json> <result.json> <key> <lo> <hi> <n> <lin|log> <capture substring> [...]
import json, math, os, sys
import numpy as np
from multiprocessing import Pool
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fit_amp, fit_super2 as f2

def _job(a):
    kv, t = a; y = f2._W["amp"].run(kv, f2._W["x"]); fo = fit_amp.features(y, f2._W["marks"], f2._W["seg"])
    (Bo, Ho), (Bt, Ht) = fo, t
    w = f2.weights(Bt); d = Bo - Bt; d = d - np.sum(w * d) / np.sum(w)
    return f2.loss_aud(fo, t), math.sqrt(np.sum(w * d * d) / np.sum(w)), math.sqrt(np.mean((np.maximum(Ho, -60) - np.maximum(Ht, -60)) ** 2)), Ho[1].tolist()

def main():
    dll, specf, resf, key, lo, hi, n, sc = sys.argv[1:9]; pats = sys.argv[9:]; lo, hi, n = float(lo), float(hi), int(n)
    spec = json.load(open(specf)); res = json.load(open(resf)); kvf, _ = f2.kv_maker(res, spec)
    caps = [c for c in spec["train"] + spec["holdout"] if any(p in c for p in pats)]
    T = f2.targets(spec, caps, os.path.join(os.path.dirname(os.path.abspath(specf)), "cache")); T = [t[-1] for t in T]
    grid = [lo * (hi / lo) ** (i / (n - 1)) if sc == "log" else lo + (hi - lo) * i / (n - 1) for i in range(n)]
    with Pool(8, initializer=f2._init, initargs=(dll, None, 8192)) as pool:
        for fn, t in zip(caps, T):
            kv0 = kvf(f2.settings_of(spec, fn)); jobs = []
            for g in grid: kv = dict(kv0); kv[key] = str(g); jobs.append((kv, t))
            out = pool.map(_job, [(kv0, t)] + jobs)
            print(f"\n{fn[-40:-4]}  real H2..H7 @0.2: " + " ".join(f"{v:6.1f}" for v in t[1][1]))
            print(f"   fitted {key} {kv0.get(key, '?')}: aud {out[0][0]:5.2f} (bands {out[0][1]:4.2f}, harm {out[0][2]:4.1f})  ours " + " ".join(f"{v:6.1f}" for v in out[0][3]))
            for g, o in zip(grid, out[1:]): print(f"   {key} {g:8.3f}: aud {o[0]:5.2f} (bands {o[1]:4.2f}, harm {o[2]:4.1f})  ours " + " ".join(f"{v:6.1f}" for v in o[3]))

if __name__ == "__main__": main()
