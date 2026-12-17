# drums_speed.py -- the DRUMS pedal's own CPU cost (lepp_pedals.dll, no amp): % of one core at 48 kHz, best of 5, for each kit file given.
#   python drums_speed.py <dir with lepp_pedals.dll> <kit.json> ...
import ctypes, json, os, sys, time
os.environ.setdefault("LEPP_NO_AUDIO_IN", "1")   # tests never open the sound card's input (the RPM pedal's foot switch)
import numpy as np
exec(open(os.path.join(os.path.dirname(__file__), "drums_direct.py")).read().split("def render")[0].replace("out = sys.argv[2]", ""))
names = [c for c in []]
class Ctl(ctypes.Structure): _fields_ = [("key", ctypes.c_char_p)]
# control index by key from the info table: walk lepp_pedal_info(idx) controls
class LCtl(ctypes.Structure):
    _fields_ = [("key", ctypes.c_char_p), ("label", ctypes.c_char_p), ("lo", ctypes.c_float), ("hi", ctypes.c_float), ("def_", ctypes.c_float), ("kind", ctypes.c_int32), ("nopt", ctypes.c_int32), ("opts", ctypes.c_void_p)]
class Info2(ctypes.Structure):
    _fields_ = [("apiVersion", ctypes.c_int32), ("key", ctypes.c_char_p), ("name", ctypes.c_char_p), ("group", ctypes.c_char_p), ("colour", ctypes.c_uint32), ("flags", ctypes.c_int32), ("n", ctypes.c_int32), ("ctl", ctypes.POINTER(LCtl))]
d.lepp_pedal_info.restype = ctypes.POINTER(Info2)
inf = d.lepp_pedal_info(idx).contents
keys = {inf.ctl[i].key.decode(): i for i in range(inf.n)}
for f in sys.argv[2:]:
    kit = json.load(open(f)); best = 1e9
    for rep in range(5):
        p = F.create(48000, 256)
        for k, v in kit.items():
            if k in keys: F.setControl(p, keys[k], float(v))
        n = 10 * 48000; st = np.zeros(2 * 256, np.float32); ptr = st.ctypes.data_as(ctypes.POINTER(ctypes.c_float))
        t0 = time.perf_counter()
        for at in range(0, n, 256): st[:] = 0; F.process(p, ptr, ptr, 256)
        best = min(best, time.perf_counter() - t0); F.destroy(p)
    print(f"{os.path.basename(f)[:50]:50s} {best / 10 * 100:5.2f}% of one core")
