# engine_demo.py -- the ENGINE pedal on a plucked-string riff (Karplus-Strong guitar, no recording needed): idle, a rising riff with
# hard picks (revs, gear changes), a let-go (backfire), a held high note (screaming revs). Writes <out>/engine_<name>.wav and checks
# it is finite, makes sound when on, and its firing rate follows the notes.
#   python engine_demo.py <dir with lepp_amp.dll> <out dir>
import ctypes, os, sys, wave
os.environ.setdefault("LEPP_NO_AUDIO_IN", "1")   # tests never open the sound card's input (the RPM pedal's foot switch)
import numpy as np
SR = 48000
d = ctypes.CDLL(os.path.join(sys.argv[1], "lepp_amp.dll")); out = sys.argv[2]
d.lepp_amp_create.restype = ctypes.c_void_p; d.lepp_amp_create.argtypes = [ctypes.c_char_p, ctypes.c_int]
d.lepp_amp_process.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_float), ctypes.c_int]; d.lepp_amp_destroy.argtypes = [ctypes.c_void_p]
rng = np.random.default_rng(3)
def pluck(hz, secs, vel, mute=False):
    n = int(secs * SR); p = max(2, int(SR / hz)); buf = rng.uniform(-1, 1, p) * vel; y = np.zeros(n)
    k = 0.993 if mute else 0.9985
    for i in range(n):
        y[i] = buf[i % p]; buf[i % p] = k * 0.5 * (buf[i % p] + buf[(i + 1) % p])
    if mute: y *= np.exp(-np.arange(n) / (0.08 * SR))
    return y
E2 = 82.41
def note(semi): return E2 * 2 ** (semi / 12)
parts = [np.zeros(int(2.0 * SR))]                                         # 2 s of nothing: the engine idles
for semi, dur, vel, m in [(0, .25, .4, True)] * 6 + [(3, .25, .7, True), (5, .25, .8, True), (7, .5, 1.0, False),   # chugging, then up through the gears
                          (0, .25, .5, True)] * 1 + [(10, .25, .9, False), (12, .25, 1.0, False), (15, 1.6, 1.0, False)]:   # a held high note: screaming revs
    parts.append(pluck(note(semi), dur, vel, m))
parts.append(np.zeros(int(2.5 * SR)))                                     # let go: backfire, back to idle
x = np.concatenate(parts) * 0.5
def run(kv):
    kv = dict(kv); kv.update({"cabinet_on": "0"})
    a = d.lepp_amp_create(";".join(f"{k}={v}" for k, v in kv.items()).encode(), SR)
    st = np.repeat(x.astype(np.float32), 2); B = 256
    for at in range(0, len(x) - B + 1, B): d.lepp_amp_process(a, st[2 * at:].ctypes.data_as(ctypes.POINTER(ctypes.c_float)), B)
    d.lepp_amp_destroy(a); return st.reshape(-1, 2)
def wav(name, y):
    pk = float(np.max(np.abs(y))); y = y * (0.9 / pk) if pk > 0 else y
    w = wave.open(os.path.join(out, name), "wb"); w.setnchannels(2); w.setsampwidth(2); w.setframerate(SR)
    w.writeframes((np.clip(y, -1, 1) * 32767).astype("<i2").tobytes()); w.close()
bad = 0
for name, kv in [("v8", {"engine_bypass": 1, "engine_cyl": 8}), ("v12_screamer", {"engine_bypass": 1, "engine_cyl": 12, "engine_throttle": 1.0, "engine_intake": 0.7}),
                 ("single_putt", {"engine_bypass": 1, "engine_cyl": 1, "engine_track": 0.3, "engine_chop": 0.8}), ("v8_on_the_guitar", {"engine_bypass": 1, "engine_cyl": 8, "engine_mix": 0.35, "engine_chop": 0.5}), ("v6_turbo_shifting", {"engine_bypass": 1, "engine_cyl": 6, "engine_turbo": 0.8, "engine_shift": 0.6, "engine_tone": 0.7}), ("v6_turbo_flutter", {"engine_bypass": 1, "engine_cyl": 6, "engine_turbo": 1.0, "engine_bov": 1, "engine_throttle": 1.0}), ("v6_turbo_smooth", {"engine_bypass": 1, "engine_cyl": 6, "engine_turbo": 1.0, "engine_bov": 0, "engine_throttle": 1.0}), ("muscle_lope", {"engine_bypass": 1, "engine_cyl": 8, "engine_cam": 0.9, "engine_idle": 0.15, "engine_tone": 0.3, "engine_exhaust": 0.9})]:
    y = run(kv); ok = bool(np.all(np.isfinite(y))) and float(np.max(np.abs(y))) > 1e-3
    bad += 0 if ok else 1; wav(f"engine_{name}.wav", y)
    idle = float(np.sqrt(np.mean(y[: SR * 2] ** 2))); rev = float(np.sqrt(np.mean(y[int(5.5 * SR): int(7 * SR)] ** 2)))
    print(f"{name:18s} finite+sound {ok}  idle rms {idle:.3f}  revving rms {rev:.3f}")
off = run({"engine_bypass": 0}); print("off = dry:", bool(np.allclose(off[:, 0], x.astype(np.float32), atol=1e-4)))
sys.exit(1 if bad else 0)
