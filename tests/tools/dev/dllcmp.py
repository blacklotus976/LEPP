# dllcmp.py -- the installed preset, played exactly as fit_super2 plays it, scored with two DLL folders
import json, os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from multiprocessing import Pool
import numpy as np, fit_super2 as F2
if __name__ == "__main__":
    specf = sys.argv[1]; spec = json.load(open(specf)); init = json.load(open(spec["init"]))
    caps = [(fn, F2.settings_of(spec, fn)) for fn in spec["train"]][:12]
    T = dict(zip([f for f, _ in caps], F2.targets(spec, [f for f, _ in caps], os.path.join(os.path.dirname(os.path.abspath(specf)), "cache"))))
    kvf = F2.kv_maker(init, spec)[0]
    for d in sys.argv[2:]:
        with Pool(8, initializer=F2._init, initargs=(d, None, 8192)) as pool:
            r = pool.map(F2._cost, [(kvf(s), {}, T[fn], "amp") for fn, s in caps])
        print(f"{d:12s} {np.mean([q[0] for q in r]):.3f}", flush=True)
