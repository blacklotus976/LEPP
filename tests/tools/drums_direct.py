# drums_direct.py -- drives the DRUMS pedal straight from lepp_pedals.dll (no amp, no limiter): each kind's peak and loudness,
# so the kit can be balanced. Also writes each kind's single hit to <out>/hit_<kind>.wav.
#   python drums_direct.py <dir with lepp_pedals.dll> <out dir>
import ctypes, os, sys, wave
os.environ.setdefault("LEPP_NO_AUDIO_IN", "1")   # tests never open the sound card's input (the RPM pedal's foot switch)
import numpy as np
SR = 48000
d = ctypes.CDLL(os.path.join(sys.argv[1], "lepp_pedals.dll")); out = sys.argv[2]
VP = ctypes.c_void_p
class Funcs(ctypes.Structure):
    _fields_ = [("create", ctypes.CFUNCTYPE(VP, ctypes.c_double, ctypes.c_int32)), ("destroy", ctypes.CFUNCTYPE(None, VP)),
                ("reset", ctypes.CFUNCTYPE(None, VP)), ("setControl", ctypes.CFUNCTYPE(None, VP, ctypes.c_int32, ctypes.c_float)),
                ("getControl", ctypes.CFUNCTYPE(ctypes.c_float, VP, ctypes.c_int32)), ("setRunning", ctypes.CFUNCTYPE(None, VP, ctypes.c_int32)),
                ("busy", ctypes.CFUNCTYPE(ctypes.c_int32, VP)),
                ("process", ctypes.CFUNCTYPE(None, VP, ctypes.POINTER(ctypes.c_float), ctypes.POINTER(ctypes.c_float), ctypes.c_int32))]
class Info(ctypes.Structure):
    _fields_ = [("apiVersion", ctypes.c_int32), ("key", ctypes.c_char_p)]
d.lepp_pedal_info.restype = ctypes.POINTER(Info); d.lepp_pedal_funcs.restype = ctypes.POINTER(Funcs)
idx = [i for i in range(d.lepp_pedal_count()) if d.lepp_pedal_info(i).contents.key == b"drums"][0]
F = d.lepp_pedal_funcs(idx).contents
def render(ctl, secs):
    p = F.create(SR, 256)
    for i, v in ctl.items(): F.setControl(p, i, float(v))
    F.setControl(p, 0, 1.0)
    n = int(secs * SR); st = np.zeros(2 * n, np.float32); B = 256
    for at in range(0, n - B + 1, B):
        ptr = st[2 * at:].ctypes.data_as(ctypes.POINTER(ctypes.c_float)); F.process(p, ptr, ptr, B)
    F.destroy(p); return st.reshape(-1, 2)
names = ["", "KICK", "SNARE", "RIMSHOT", "SIDE STICK", "HIGH TOM", "MID TOM", "FLOOR TOM", "HAT CLOSED", "HAT PEDAL", "HAT OPEN", "CRASH", "RIDE", "RIDE BELL", "COWBELL", "CLAP"]
notes = [60, 31, 55, 55, 60, 50, 45, 40, 67, 67, 67, 65, 62, 74, 73, 60]
for k in range(1, 16):
    y = render({1: 30, 2: 1, 8: k, 9: notes[k], 10: 1, 11: 0}, 2.0)
    m = y.mean(1); pk = float(np.max(np.abs(m)))
    e = np.convolve(m * m, np.ones(480) / 480, "same"); loud = 10 * np.log10(e.max() + 1e-12)   # 10 ms loudness peak
    w = wave.open(os.path.join(out, f"hit_{names[k].lower().replace(' ', '_')}.wav"), "wb"); w.setnchannels(2); w.setsampwidth(2); w.setframerate(SR)
    w.writeframes((np.clip(y, -1, 1) * 32767).astype("<i2").tobytes()); w.close()
    print(f"{names[k]:11s} peak {pk:6.2f}  10ms loudness {loud:6.1f} dB  finite {np.all(np.isfinite(y))}")
