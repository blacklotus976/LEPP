# amp_floor.py -- how low can each amp's loss go? Per amp: the installed SUPER's loss per capture, and the YARDSTICK: the loss between
# two neighbouring captures of the real amp (one knob step apart) -- what "one notch of the knob" costs on this scale.
import sys, os, json, numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from multiprocessing import Pool
import fit_gd_amp as A, fit_super2 as F2
def main():
    dll, jobs, sup, out = sys.argv[1:5]; rows = []
    for line in open(jobs):
        n, specf, inst = [x.strip() for x in line.split("|")]
        sp = json.load(open("data/super2/" + specf)); sp["init"] = os.path.join(sup, inst); sp["_dir"] = "data/super2"
        S = A.setup(dll, sp); every = S.tr_all + S.ho; fns = [f for f, _ in every]
        with Pool(8, initializer=F2._init, initargs=(dll, None, 8192)) as pool:
            L = A.make_losses(pool, S); per = [L(S.M, [S.v], [c], False)[0] for c in every]
        nb = [F2.loss_aud(S.T[fns[i]][0], S.T[fns[i + 1]][0]) for i in range(len(fns) - 1)]
        r = dict(amp=n, all=float(np.mean(per)), best=float(min(per)), worst=float(max(per)), worst_cap=fns[int(np.argmax(per))],
                 neighbour=float(np.median(nb)), n=len(per), per=dict(zip(fns, per)))
        rows.append(r); json.dump(rows, open(out, "w"), indent=1)
        print(f"{n:11s} ALL {r['all']:.2f}  best {r['best']:.2f}  worst {r['worst']:.2f}  one-notch {r['neighbour']:.2f}   worst: {r['worst_cap']}", flush=True)
if __name__ == "__main__": main()
