# startcheck.py -- does fit_gd_amp's start sound as the installed preset? Its score at full quality vs the preset's own recorded fit.
import json, os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from multiprocessing import Pool
import fit_super2 as F2, fit_gd_amp as G
if __name__ == "__main__":
    dll = sys.argv[1]
    for spec in sys.argv[2:]:
        S = G.setup(dll, spec); fit = json.load(open(S.spec["init"])).get("fit", {})
        with Pool(8, initializer=F2._init, initargs=(dll, None, 8192)) as pool:
            L = G.make_losses(pool, S); tr = L(S.M, [S.v], S.tr_all, False)[0]; ho = L(S.M, [S.v], S.ho, False)[0]
        print(f"{S.spec['name'][:30]:30s} start train {tr:.2f} held {ho:.2f}   installed train {fit.get('train', 0):.2f} held {fit.get('holdout', 0):.2f}", flush=True)
