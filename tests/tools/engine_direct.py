# engine_direct.py -- the ENGINE pedal alone (lepp_pedals.dll, at 192 kHz as the host runs it), on the same plucked riff as engine_demo,
# the guitar's own sound removed (MIX 1: only the engine): its spectrum, the flutter's rhythm, and engine_direct_<name>.wav at 48 kHz.
#   python engine_direct.py <dir with lepp_pedals.dll> <out dir>
import ctypes, os, sys, wave
os.environ.setdefault("LEPP_NO_AUDIO_IN", "1")   # tests never open the sound card's input (the RPM pedal's foot switch)
import numpy as np
from scipy.signal import resample_poly
SR = 192000
exec(open(os.path.join(os.path.dirname(__file__), "drums_direct.py")).read().split("def render")[0].replace("out = sys.argv[2]", "out = sys.argv[2]; SR = 192000").replace('b"drums"', 'b"engine"'))
class LCtl(ctypes.Structure):
    _fields_ = [("key", ctypes.c_char_p), ("label", ctypes.c_char_p), ("lo", ctypes.c_float), ("hi", ctypes.c_float), ("def_", ctypes.c_float), ("kind", ctypes.c_int32), ("nopt", ctypes.c_int32), ("opts", ctypes.c_void_p)]
class Info2(ctypes.Structure):
    _fields_ = [("apiVersion", ctypes.c_int32), ("key", ctypes.c_char_p), ("name", ctypes.c_char_p), ("group", ctypes.c_char_p), ("colour", ctypes.c_uint32), ("flags", ctypes.c_int32), ("n", ctypes.c_int32), ("ctl", ctypes.POINTER(LCtl))]
d.lepp_pedal_info.restype = ctypes.POINTER(Info2); inf = d.lepp_pedal_info(idx).contents
keys = {inf.ctl[i].key.decode(): i for i in range(inf.n)}
rng = np.random.default_rng(3)
def pluck(hz, secs, vel, mute=False):
    n = int(secs * 48000); p = max(2, int(48000 / hz)); buf = rng.uniform(-1, 1, p) * vel; y = np.zeros(n); k = 0.993 if mute else 0.9985
    for i in range(n): y[i] = buf[i % p]; buf[i % p] = k * 0.5 * (buf[i % p] + buf[(i + 1) % p])
    if mute: y *= np.exp(-np.arange(n) / (0.08 * 48000))
    return y
E2 = 82.41; note = lambda s: E2 * 2 ** (s / 12)
parts = [np.zeros(96000)]
for s_, du, v, m in [(0, .25, .4, True)] * 6 + [(3, .25, .7, True), (5, .25, .8, True), (7, .5, 1.0, False), (0, .25, .5, True), (10, .25, .9, False), (12, .25, 1.0, False), (15, 1.6, 1.0, False)]:
    parts.append(pluck(note(s_), du, v, m))
parts.append(np.zeros(int(2.5 * 48000)))
x = resample_poly(np.concatenate(parts) * 0.5, 4, 1).astype(np.float32)   # to 192 kHz
def run(kv):
    p = F.create(SR, 512)
    for k_, v_ in kv.items(): F.setControl(p, keys[k_], float(v_))
    st = np.repeat(x, 2).astype(np.float32); B = 512
    for at in range(0, len(x) - B + 1, B): ptr = st[2 * at:].ctypes.data_as(ctypes.POINTER(ctypes.c_float)); F.process(p, ptr, ptr, B)
    F.destroy(p); return resample_poly(st.reshape(-1, 2), 1, 4, axis=0)   # back to 48 kHz
for name, kv in [("v8", {"engine_cyl": 8}), ("v6_turbo_flutter", {"engine_cyl": 6, "engine_turbo": 1, "engine_bov": 1, "engine_throttle": 1}),
                 ("v6_turbo_smooth", {"engine_cyl": 6, "engine_turbo": 1, "engine_bov": 0, "engine_throttle": 1}), ("flutter_fast_long", {"engine_cyl": 6, "engine_turbo": 1, "engine_bov": 1, "engine_throttle": 1, "engine_fl_rate": 1, "engine_fl_len": 1, "engine_fl_stu": 1}), ("flutter_slow_short", {"engine_cyl": 6, "engine_turbo": 1, "engine_bov": 1, "engine_throttle": 1, "engine_fl_rate": 0, "engine_fl_len": 0.2, "engine_fl_stu": 0, "engine_fl_breath": 0.1}), ("muscle_lope", {"engine_cyl": 8, "engine_cam": 0.9, "engine_idle": 0.15, "engine_tone": 0.3})]:
    kv = dict(kv); kv.update({"engine_bypass": 1, "engine_mix": 1.0})
    y = run(kv); m = y[:, 0]; X = np.abs(np.fft.rfft(m)) ** 2; f = np.fft.rfftfreq(len(m), 1 / 48000)
    bands = [round(float(10 * np.log10(X[(f >= a) & (f < b)].sum() / X.sum())), 1) for a, b in [(0, 150), (150, 600), (600, 2000), (2000, 6000), (6000, 24000)]]
    print(f"{name:18s} peak {20*np.log10(np.abs(y).max()):6.1f} dBFS  bands <150 / -600 / -2k / -6k / >6k: {bands}")
    pk = np.abs(y).max(); w = wave.open(os.path.join(out, f"engine_direct_{name}.wav"), "wb"); w.setnchannels(2); w.setsampwidth(2); w.setframerate(48000)
    w.writeframes((np.clip(y / pk * 0.9, -1, 1) * 32767).astype("<i2").tobytes()); w.close()
    if False:   # the let-go: the 1-4 kHz air after the last note
        seg = m[-int(2.6 * 48000):]; S = np.fft.rfft(seg); ff = np.fft.rfftfreq(len(seg), 1 / 48000); S[(ff < 1000) | (ff > 4000)] = 0
        e = np.convolve(np.abs(np.fft.irfft(S, len(seg))), np.ones(240) / 240, "same"); on = (e > e.max() * 0.25).astype(int)
        ups = np.where(np.diff(on) == 1)[0] / 48000
        print(f"   after the let-go: {len(ups)} bursts, gaps ms {[int(1000 * g) for g in np.diff(ups)[:14]]}")
