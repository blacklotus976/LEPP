# pedal_knob_audit.py -- every pedal of lepp_pedals.dll, every control: from its lowest to its highest value (the rest at defaults, the pedal on),
# on the guitar take of pedal_render. Reported per control: the level change and the worst third-octave change (dB). Under 0.5 dB on both: DEAD.
# Also per pedal: ON (defaults) against the dry take -- does the pedal do anything at its defaults? Skips *_ext pedals (they open a real input).
#   python pedal_knob_audit.py <dll dir> [only=key,key]
import ctypes as C, numpy as np, os, sys
os.environ.setdefault("LEPP_NO_AUDIO_IN", "1")   # tests never open the sound card's input (the RPM pedal's foot switch)
here = os.path.dirname(os.path.abspath(__file__))
src = open(os.path.join(here, "pedal_render.py"), encoding="utf8").read().split('if sys.argv[1] == "compare"')[0]
ns = {}; exec(src, ns)   # borrow the take, the bands and the API structs
Info, Funcs, take, bands = ns["Info"], ns["Funcs"], ns["take"], ns["bands"]
SR = 48000.0
d = C.CDLL(os.path.join(sys.argv[1], "lepp_pedals.dll"))
d.lepp_pedal_count.restype = C.c_int32; d.lepp_pedal_info.restype = C.POINTER(Info); d.lepp_pedal_info.argtypes = [C.c_int32]
d.lepp_pedal_funcs.restype = C.POINTER(Funcs); d.lepp_pedal_funcs.argtypes = [C.c_int32]
only = set(sys.argv[2].split(",")) if len(sys.argv) > 2 else None
x = take(SR); st0 = np.repeat(x[:, None], 2, axis=1).astype(np.float32)

def run(fn, inf, sets):
    p = fn.create(SR, 64)
    for c in range(inf.controlCount): fn.setControl(p, c, fn.getControl(p, c))
    if inf.footswitch >= 0: fn.setControl(p, inf.footswitch, 1.0)
    for c, v in sets: fn.setControl(p, c, v)
    st = st0.copy(); o = np.zeros_like(st); B = 64
    for s in range(0, len(x) - B + 1, B):
        fn.process(p, st[s:s + B].ctypes.data_as(C.POINTER(C.c_float)), o[s:s + B].ctypes.data_as(C.POINTER(C.c_float)), B)
    fn.destroy(p); return o

def lv(o): return 10 * np.log10(np.mean(o.astype(float) ** 2) + 1e-20)

def diff(a, b):
    Ba, Bb = bands(a[:, 0] + a[:, 1], SR), bands(b[:, 0] + b[:, 1], SR); top = max(Ba.max(), Bb.max()); m = np.maximum(Ba, Bb) > top - 50
    nl = 10 * np.log10(np.sum((a.astype(float) - b) ** 2) / (np.sum(a.astype(float) ** 2) + 1e-20) + 1e-20)
    return lv(b) - lv(a), (np.abs(Ba - Bb)[m].max() if m.any() else 0.0), nl

for i in range(d.lepp_pedal_count()):
    inf = d.lepp_pedal_info(i).contents; key = inf.key.decode()
    if key.endswith("_ext") or (only and key not in only): continue
    fn = d.lepp_pedal_funcs(i).contents
    on = run(fn, inf, []); dl, db, nl = diff(st0, on)
    flag = "   DOES NOTHING AT DEFAULTS" if db < 0.5 and nl < -40 else ""
    if lv(on) < -80: flag += "   SILENT"
    print(f"== {key:12s} {inf.name.decode():24s} ON vs dry: level {dl:+5.1f} dB, bands {db:4.1f} dB, null {nl:6.1f} dB{flag}", flush=True)
    for c in range(inf.controlCount):
        if c == inf.footswitch: continue
        ct = inf.controls[c]; k = ct.key.decode()
        lo, hi = run(fn, inf, [(c, ct.lo)]), run(fn, inf, [(c, ct.hi)])
        dl, db, nl = diff(lo, hi)
        tag = "DEAD" if abs(dl) < 0.5 and db < 0.5 and nl < -30 else ""
        if lv(lo) < -80 or lv(hi) < -80: tag += " SILENT-at-" + ("lo" if lv(lo) < -80 else "hi")
        print(f"   {k:14s} {ct.lo:8.2f}..{ct.hi:<8.2f} level {dl:+6.1f}  bands {db:5.1f}  null {nl:6.1f}  {tag}", flush=True)
