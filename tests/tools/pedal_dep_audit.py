# pedal_dep_audit.py -- HIDDEN DEPENDENCIES between a pedal's controls: is every knob free to turn, whatever the others are set to?
# For each control K: its effect = the larger of the level change and the worst third-octave change (dB) from K's lowest to its highest
# value (a selector: the largest over its options). Measured with the rest at defaults, and again with every OTHER control J at its
# lowest and its highest value (a selector J: at each of its options).
#   NEEDS    K does nothing at the defaults (under 0.5 dB) but acts once J is moved: K depends on J and the defaults hide it;
#   GOES DEAD K acts at the defaults but does nothing with J at that value.
# A J setting that turns the whole effect OFF (the pedal's output is then the dry take within -40 dB, or silence: MIX 0, DEPTH 0,
# LEVEL 0 ...) is EXPECTED to silence every knob: those are listed apart, as levers. Skips *_ext controls and the drums' step data.
#   python pedal_dep_audit.py <dll dir> [out.json] [only=key,key] [workers=3]
import ctypes as C, json, numpy as np, os, sys
from multiprocessing import Pool
os.environ.setdefault("LEPP_NO_AUDIO_IN", "1")   # tests never open the sound card's input (the RPM pedal's foot switch)
here = os.path.dirname(os.path.abspath(__file__))
SR = 48000.0; DEAD = 0.5

def setup(dll):
    global d, Info, Funcs, x, st0, fc
    src = open(os.path.join(here, "pedal_render.py"), encoding="utf8").read().split('if sys.argv[1] == "compare"')[0]
    ns = {}; exec(src, ns); Info, Funcs = ns["Info"], ns["Funcs"]
    d = C.CDLL(os.path.join(dll, "lepp_pedals.dll"))
    d.lepp_pedal_count.restype = C.c_int32; d.lepp_pedal_info.restype = C.POINTER(Info); d.lepp_pedal_info.argtypes = [C.c_int32]
    d.lepp_pedal_funcs.restype = C.POINTER(Funcs); d.lepp_pedal_funcs.argtypes = [C.c_int32]
    t = ns["take"](SR); t = t[: int(3.0 * SR)]   # the first 3 s of the take (6 notes), then 1 s for tails
    x = np.concatenate([t, np.zeros(int(1.0 * SR), np.float32)]); st0 = np.repeat(x[:, None], 2, axis=1).astype(np.float32)

def bands(y):
    N = 8192; w = np.hanning(N); E = np.zeros(N // 2 + 1)
    for o in range(0, len(y) - N, N // 2): E += np.abs(np.fft.rfft(y[o:o + N] * w)) ** 2
    f = np.fft.rfftfreq(N, 1 / SR); out = []; c = 50.0
    while c < 16000: m = (f >= c / 2 ** (1 / 6)) & (f < c * 2 ** (1 / 6)); out.append(10 * np.log10(E[m].sum() + 1e-30)); c *= 2 ** (1 / 3)
    return np.array(out)

def lv(y): return 10 * np.log10(np.mean(y ** 2) + 1e-20)

def pedal(i):
    inf = d.lepp_pedal_info(i).contents; fn = d.lepp_pedal_funcs(i).contents
    ctl = [inf.controls[c] for c in range(inf.controlCount)]
    def render(sets):
        p = fn.create(SR, 64)
        for c in range(inf.controlCount): fn.setControl(p, c, fn.getControl(p, c))
        if inf.footswitch >= 0: fn.setControl(p, inf.footswitch, 1.0)
        for c, v in sets.items(): fn.setControl(p, c, v)
        st = st0.copy(); o = np.zeros_like(st)
        for s in range(0, len(x) - 63, 64): fn.process(p, st[s:s + 64].ctypes.data_as(C.POINTER(C.c_float)), o[s:s + 64].ctypes.data_as(C.POINTER(C.c_float)), 64)
        fn.destroy(p); return o[:, 0].astype(float)
    def values(c):   # the values a control is tried at: lowest and highest; a selector: every option
        k = ctl[c]
        if k.kind == 2 and k.optionCount > 1: return [k.lo + j * (k.hi - k.lo) / (k.optionCount - 1) for j in range(k.optionCount)]
        return [k.lo, k.hi]
    cache = {}
    def feat(sets):
        key = tuple(sorted(sets.items()))
        if key not in cache: y = render(sets); cache[key] = (lv(y), np.maximum(bands(y), bands(y).max() - 60), y)
        return cache[key]
    def effect(K, ctx):
        fs = [feat({**ctx, K: v}) for v in values(K)]
        e = 0.0
        for a in fs[1:]: e = max(e, abs(a[0] - fs[0][0]), float(np.max(np.abs(a[1] - fs[0][1]))))
        return e
    use = [c for c in range(inf.controlCount) if c != inf.footswitch and "_ext" not in ctl[c].key.decode()
           and not (inf.key.decode() == "drums")]
    dry = x.astype(float); dryL = lv(dry)
    res = {"key": inf.key.decode(), "controls": {}, "off": [], "needs": [], "dead": []}
    offs = set()
    for J in use:   # which settings turn the whole effect off (a lever)
        for v in values(J):
            y = feat({J: v})[2]
            if lv(y - dry) - dryL < -40 or lv(y) < -70: offs.add((J, v)); res["off"].append("%s=%g" % (ctl[J].key.decode(), v))
    for K in use:
        base = effect(K, {}); row = {"default": round(base, 2), "with": {}}
        for J in use:
            if J == K: continue
            for v in values(J):
                e = effect(K, {J: v}); row["with"]["%s=%g" % (ctl[J].key.decode(), v)] = round(e, 2)
                if (J, v) in offs: continue
                if base < DEAD <= e: res["needs"].append("%s needs %s=%g (%.1f dB there, %.1f at defaults)" % (ctl[K].key.decode(), ctl[J].key.decode(), v, e, base))
                if e < DEAD <= base: res["dead"].append("%s goes dead at %s=%g (%.1f dB at defaults)" % (ctl[K].key.decode(), ctl[J].key.decode(), v, base))
        res["controls"][ctl[K].key.decode()] = row
    return res

if __name__ == "__main__":
    dll = sys.argv[1]; out = next((a for a in sys.argv[2:] if a.endswith(".json")), None)
    only = next((a[5:].split(",") for a in sys.argv[2:] if a.startswith("only=")), None)
    workers = int(next((a[8:] for a in sys.argv[2:] if a.startswith("workers=")), "3"))
    setup(dll); n = d.lepp_pedal_count()
    idx = [i for i in range(n) if (only is None or d.lepp_pedal_info(i).contents.key.decode() in only) and d.lepp_pedal_info(i).contents.key.decode() != "drums"]
    with Pool(workers, initializer=setup, initargs=(dll,)) as pool: results = pool.map(pedal, idx, chunksize=1)
    for r in results:
        print("%-8s off-levers: %s" % (r["key"], ", ".join(r["off"]) or "-"))
        for s in r["needs"]: print("   NEEDS     " + s)
        for s in r["dead"]: print("   GOES DEAD " + s)
    if out: json.dump(results, open(out, "w"), indent=1)
