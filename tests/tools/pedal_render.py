# pedal_render.py -- one pedal of lepp_pedals.dll on a guitar-like take: its output (.npy) and how long it took.
#   python pedal_render.py <dll dir> <pedal key> <out.npy> [rate=its own] [key=value ...]
# Controls: its defaults, its footswitch on, then the key=value given. The take: plucked notes 82..330 Hz with harmonics, 6 s.
# compare:  python pedal_render.py compare a.npy b.npy   -> third-octave band difference (dB) and the null (difference / signal, dB)
import ctypes as C, numpy as np, os, sys, time
os.environ.setdefault("LEPP_NO_AUDIO_IN", "1")   # tests never open the sound card's input (the RPM pedal's foot switch)

class Control(C.Structure): _fields_ = [("key", C.c_char_p), ("label", C.c_char_p), ("lo", C.c_float), ("hi", C.c_float), ("defv", C.c_float), ("kind", C.c_int32), ("optionCount", C.c_int32), ("options", C.c_void_p)]
class Info(C.Structure): _fields_ = [("apiVersion", C.c_uint32), ("key", C.c_char_p), ("name", C.c_char_p), ("category", C.c_char_p), ("color", C.c_uint32), ("footswitch", C.c_int32), ("controlCount", C.c_int32), ("controls", C.POINTER(Control))]
P = C.c_void_p
class Funcs(C.Structure): _fields_ = [("create", C.CFUNCTYPE(P, C.c_double, C.c_int32)), ("destroy", C.CFUNCTYPE(None, P)), ("reset", C.CFUNCTYPE(None, P)),
    ("setControl", C.CFUNCTYPE(None, P, C.c_int32, C.c_float)), ("getControl", C.CFUNCTYPE(C.c_float, P, C.c_int32)), ("setRunning", C.CFUNCTYPE(None, P, C.c_int32)),
    ("busy", C.CFUNCTYPE(C.c_int32, P)), ("process", C.CFUNCTYPE(None, P, C.POINTER(C.c_float), C.POINTER(C.c_float), C.c_int32)),
    ("saveState", C.c_void_p), ("loadState", C.c_void_p), ("rateNeed", C.CFUNCTYPE(None, C.POINTER(C.c_float), C.POINTER(C.c_int32), C.POINTER(C.c_float)))]

def take(sr, secs=6.0):
    t = np.arange(int(sr * secs)) / sr; notes = [82.41, 110.0, 146.83, 196.0, 246.94, 329.63]; k = (t * 2).astype(int) % 6; tn = np.fmod(t, 0.5)
    f = np.array(notes)[k]; v = sum(np.sin(2 * np.pi * f * h * t) / (h * h) for h in range(1, 7)) * 0.35 * np.exp(-tn * 4.0)
    return v.astype(np.float32)

def bands(x, sr):
    N = 8192; w = np.hanning(N); E = np.zeros(N // 2 + 1)
    for o in range(0, len(x) - N, N // 2): E += np.abs(np.fft.rfft(x[o:o + N] * w)) ** 2
    f = np.fft.rfftfreq(N, 1 / sr); out = []; fc = 40.0
    while fc < 16000: m = (f >= fc / 2 ** (1 / 6)) & (f < fc * 2 ** (1 / 6)); out.append(10 * np.log10(E[m].sum() + 1e-30)); fc *= 2 ** (1 / 3)
    return np.array(out)

if sys.argv[1] == "compare":
    a, b = np.load(sys.argv[2]), np.load(sys.argv[3]); sr = float(sys.argv[4]) if len(sys.argv) > 4 else 48000.0
    n = min(len(a), len(b)); a, b = a[:n], b[:n]
    Ba, Bb = bands(a[:, 0], sr), bands(b[:, 0], sr); top = max(Ba.max(), Bb.max()); m = np.maximum(Ba, Bb) > top - 50
    null = 10 * np.log10(np.sum((a - b) ** 2) / (np.sum(a ** 2) + 1e-30) + 1e-30)
    print(f"band difference {np.abs(Ba - Bb)[m].max():.2f} dB (worst third-octave), null {null:.1f} dB"); sys.exit(0)

dll, key, out = sys.argv[1:4]; rest = sys.argv[4:]
d = C.CDLL(os.path.join(dll, "lepp_pedals.dll"))
d.lepp_pedal_count.restype = C.c_int32; d.lepp_pedal_info.restype = C.POINTER(Info); d.lepp_pedal_info.argtypes = [C.c_int32]; d.lepp_pedal_funcs.restype = C.POINTER(Funcs); d.lepp_pedal_funcs.argtypes = [C.c_int32]
for i in range(d.lepp_pedal_count()):
    inf = d.lepp_pedal_info(i).contents
    if inf.key.decode() == key: break
else: sys.exit(f"no pedal {key}")
fn = d.lepp_pedal_funcs(i).contents
kind = C.c_int32(); val = C.c_float(); fn.rateNeed(None, C.byref(kind), C.byref(val))
sr = 48000.0
if rest and "=" not in rest[0]: sr = float(rest[0]); rest = rest[1:]
p = fn.create(sr, 64)
keys = [inf.controls[c].key.decode() for c in range(inf.controlCount)]
for c in range(inf.controlCount): fn.setControl(p, c, fn.getControl(p, c))
fn.setControl(p, inf.footswitch, 1.0)
for kv in rest: k, v = kv.split("=", 1); fn.setControl(p, keys.index(k), float(v))
x = take(sr); st = np.repeat(x[:, None], 2, axis=1).copy(); o = np.empty_like(st); B = 64
t0 = time.perf_counter()
for s in range(0, len(x) - B + 1, B):
    a = st[s:s + B]; fn.process(p, a.ctypes.data_as(C.POINTER(C.c_float)), o[s:s + B].ctypes.data_as(C.POINTER(C.c_float)), B)
dt = time.perf_counter() - t0; fn.destroy(p)
np.save(out, o); print(f"{inf.name.decode()} at {sr:.0f} Hz: {dt / (len(x) / B) * 1e6:.1f} us per 64-frame block, peak {np.abs(o).max():.3f}")
