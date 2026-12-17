# pedal_check.py -- one pedal of lepp_pedals.dll checked as OVERNIGHT_PLAN.md Part 2 asks, on pedal_render's guitar take:
#   OUTPUT  ON (defaults) against the dry take: level, worst third-octave change; at MIX 50 % (a control named *mix*): level against dry
#           (within +-3 dB); NaN/Inf; denormals; DC; the TAIL: after the take stops, how long until the output is 60 dB under the take
#   KNOBS   each control from its lowest to its highest value: level and worst band change (DEAD under 0.5 dB on both and a null under -30)
#   SPEED   microseconds per 64-frame block at 48 kHz (a 64-frame block lasts 1333 us)
#   RATE    the pedal's transfer (its bands less the dry bands) at 44.1, 48, 96 and 192 kHz against 48 kHz: worst third-octave difference
#           (40 Hz - 16 kHz), the tail at each rate, and the rate the pedal asks for (rateNeed: 0 any, 1 at least, 2 pinned)
#   python pedal_check.py <dll dir> <pedal key> [key=value ...]     (the key=values are set on every render, e.g. a context it needs)
import ctypes as C, numpy as np, os, sys, time
os.environ.setdefault("LEPP_NO_AUDIO_IN", "1")   # tests never open the sound card's input (the RPM pedal's foot switch)
here = os.path.dirname(os.path.abspath(__file__))
src = open(os.path.join(here, "pedal_render.py"), encoding="utf8").read().split('if sys.argv[1] == "compare"')[0]
ns = {}; exec(src, ns)
Info, Funcs, take = ns["Info"], ns["Funcs"], ns["take"]
def bands(x, sr):   # third-octave energies 40 Hz - 16 kHz, the FFT as long in TIME at every rate (pedal_render's fixed 8192 left the lowest bands empty above 48 kHz)
    N = int(2 ** round(np.log2(8192 * sr / 48000.0))); w = np.hanning(N); E = np.zeros(N // 2 + 1)
    for o in range(0, len(x) - N, N // 2): E += np.abs(np.fft.rfft(x[o:o + N] * w)) ** 2
    f = np.fft.rfftfreq(N, 1 / sr); out = []; fc = 40.0
    while fc < 16000: m = (f >= fc / 2 ** (1 / 6)) & (f < fc * 2 ** (1 / 6)); out.append(10 * np.log10(E[m].sum() + 1e-30)); fc *= 2 ** (1 / 3)
    return np.array(out)
d = C.CDLL(os.path.join(sys.argv[1], "lepp_pedals.dll"))
d.lepp_pedal_count.restype = C.c_int32; d.lepp_pedal_info.restype = C.POINTER(Info); d.lepp_pedal_info.argtypes = [C.c_int32]
d.lepp_pedal_funcs.restype = C.POINTER(Funcs); d.lepp_pedal_funcs.argtypes = [C.c_int32]
key = sys.argv[2]; ctx = [a.split("=", 1) for a in sys.argv[3:]]
for i in range(d.lepp_pedal_count()):
    inf = d.lepp_pedal_info(i).contents
    if inf.key.decode() == key: break
else: sys.exit("no pedal " + key)
fn = d.lepp_pedal_funcs(i).contents
keys = [inf.controls[c].key.decode() for c in range(inf.controlCount)]
ctxi = [(keys.index(k), float(v)) for k, v in ctx]

def render(sr, sets=(), tail=6.0, timed=False):
    p = fn.create(sr, 64)
    for c in range(inf.controlCount): fn.setControl(p, c, fn.getControl(p, c))
    if inf.footswitch >= 0: fn.setControl(p, inf.footswitch, 1.0)
    for c, v in list(ctxi) + list(sets): fn.setControl(p, c, v)
    x = take(sr); x = np.concatenate([x, np.zeros(int(tail * sr), np.float32)])
    st = np.repeat(x[:, None], 2, axis=1).copy(); o = np.zeros_like(st); B = 64
    t0 = time.perf_counter()
    for s in range(0, len(x) - B + 1, B):
        fn.process(p, st[s:s + B].ctypes.data_as(C.POINTER(C.c_float)), o[s:s + B].ctypes.data_as(C.POINTER(C.c_float)), B)
    dt = (time.perf_counter() - t0) / (len(x) // B) * 1e6
    fn.destroy(p); return x, o.astype(np.float64), dt

def lv(a): return 10 * np.log10(np.mean(np.asarray(a, float) ** 2) + 1e-20)
def tail_ms(x, o, sr):   # after the take: how long until a 50 ms window is 60 dB under the take's level
    n = len(take(sr)); ref = lv(o[:n]); w = int(0.05 * sr); m = o[n:, 0] + o[n:, 1]
    for k in range(0, len(m) - w, w):
        if lv(m[k:k + w] / 2) < ref - 60: return 1000.0 * k / sr
    return float("inf")

print("== %s (%s)" % (key, inf.name.decode()))
kind = C.c_int32(); val = C.c_float(); fn.rateNeed(None, C.byref(kind), C.byref(val))
SR = 48000.0
x, on, us = render(SR, timed=True); n = len(take(SR))
dry = np.repeat(x[:, None], 2, axis=1).astype(float)
Bd, Bo = bands(dry[:n, 0] + dry[:n, 1], SR), bands(on[:n, 0] + on[:n, 1], SR); top = max(Bd.max(), Bo.max()); m = np.maximum(Bd, Bo) > top - 50
bad = []
if not np.all(np.isfinite(on)): bad.append("NaN/Inf")
nz = np.abs(on[np.abs(on) > 0]); den = int(np.sum(nz < 1.2e-38))
if den: bad.append("%d denormals" % den)
dc = abs(np.mean(on[:n]) - np.mean(dry[:n])); rms = np.sqrt(np.mean(on[:n] ** 2)) + 1e-12
if dc > 0.01 * rms: bad.append("DC %.1e (%.1f %% of rms)" % (dc, 100 * dc / rms))
tl = tail_ms(x, on, SR)
print("OUTPUT  ON vs dry: level %+5.1f dB, worst band %4.1f dB, peak %.2f; tail %s%s" % (lv(on[:n]) - lv(dry[:n]), np.abs(Bd - Bo)[m].max(), np.abs(on).max(),
      "%.0f ms" % tl if np.isfinite(tl) else "DOES NOT END within 6 s", ("   PROBLEMS: " + ", ".join(bad)) if bad else ""))
if lv(on[:n]) < -80: print("        SILENT at its defaults")
mix = [c for c in range(inf.controlCount) if "mix" in keys[c] or "blend" in keys[c]]
for c in mix:
    ct = inf.controls[c]; _, o5, _ = render(SR, [(c, ct.lo + 0.5 * (ct.hi - ct.lo))], tail=0.5)
    dl = lv(o5[:n]) - lv(dry[:n]); print("        %s at 50 %%: level %+5.1f dB against dry%s" % (keys[c], dl, "   OUT OF +-3 dB" if abs(dl) > 3 else ""))
print("SPEED   %.1f us per 64-frame block at 48 kHz (%.2f %% of the block)" % (us, us / 1333.3 * 100))
print("KNOBS")
for c in range(inf.controlCount):
    if c == inf.footswitch: continue
    ct = inf.controls[c]
    _, lo, _ = render(SR, [(c, ct.lo)], tail=0.2); _, hi, _ = render(SR, [(c, ct.hi)], tail=0.2)
    lo, hi = lo[:n], hi[:n]; Ba, Bb = bands(lo[:, 0] + lo[:, 1], SR), bands(hi[:, 0] + hi[:, 1], SR); top = max(Ba.max(), Bb.max()); mm = np.maximum(Ba, Bb) > top - 50
    dl = lv(hi) - lv(lo); db = np.abs(Ba - Bb)[mm].max() if mm.any() else 0.0
    nl = 10 * np.log10(np.sum((lo - hi) ** 2) / (np.sum(lo ** 2) + 1e-20) + 1e-20)
    tag = "DEAD" if abs(dl) < 0.5 and db < 0.5 and nl < -30 else ""
    if lv(lo) < -80 or lv(hi) < -80: tag += " SILENT-at-" + ("lo" if lv(lo) < -80 else "hi")
    print("   %-16s %8.2f..%-8.2f level %+6.1f  bands %5.1f  null %6.1f  %s" % (keys[c], ct.lo, ct.hi, dl, db, nl, tag))
print("RATE    asks for kind %d value %g" % (kind.value, val.value))
T48 = Bo - Bd
mo = m & (Bo > Bo.max() - 40)   # the rate check looks only where the pedal's OUTPUT is (a filter's stop band, 90 dB down, is numerical dust)
for sr in (44100.0, 96000.0, 192000.0):
    xs, o, us2 = render(sr); ns_ = len(take(sr)); dr = xs[:ns_]
    T = bands(o[:ns_, 0] + o[:ns_, 1], sr) - bands(2 * dr, sr); k = min(len(T), len(T48)); mm = mo[:k]
    tl2 = tail_ms(xs, o, sr)
    ib = int(np.argmax(np.abs(T[:k] - T48[:k]) * mm)); fcb = 40.0 * 2 ** (ib / 3)
    print("   %6.1f kHz: transfer vs 48 kHz worst %4.1f dB (at %.0f Hz), level %+5.1f dB, tail %s, %.1f us per block" % (sr / 1000, np.abs(T[:k] - T48[:k])[mm].max(), fcb, lv(o[:ns_]) - lv(on[:n]),
          "%.0f ms" % tl2 if np.isfinite(tl2) else "never", us2))
