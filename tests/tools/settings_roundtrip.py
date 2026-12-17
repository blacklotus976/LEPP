# settings_roundtrip.py -- every setting the rig has survives a freeze and a reload (nothing is lost).
#   python settings_roundtrip.py <dll dir> [preset.ini]
# 1. A fresh amp (cabinet on): its settings S0. Every numeric setting is moved off its default (inside its range), the pedals' too.
# 2. Those settings go into a NEW amp (create) and onto a fresh one (apply): each reads back what it was given (within rounding).
# 3. With a preset .ini (written by the plugin's FREEZE): every key the rig has is in it, and loading it gives the same settings back.
import ctypes, json, os, sys
os.environ.setdefault("LEPP_NO_AUDIO_IN", "1")   # tests never open the sound card's input (the RPM pedal's foot switch)
HERE = os.path.dirname(os.path.abspath(__file__))
dll = sys.argv[1]; d = ctypes.CDLL(os.path.join(dll, "lepp_amp.dll"))
d.lepp_amp_create.restype = ctypes.c_void_p; d.lepp_amp_create.argtypes = [ctypes.c_char_p, ctypes.c_int]
d.lepp_amp_apply.argtypes = [ctypes.c_void_p, ctypes.c_char_p]; d.lepp_amp_settings.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_int]; d.lepp_amp_destroy.argtypes = [ctypes.c_void_p]
def read(a):
    b = ctypes.create_string_buffer(1 << 21); d.lepp_amp_settings(a, b, 1 << 21)
    return dict(p.split("=", 1) for p in b.value.decode().replace("\n", ";").split(";") if "=" in p)
def enc(kv): return ";".join(f"{k}={v}" for k, v in kv.items()).encode()
def num(v):
    try: return float(v)
    except ValueError: return None
a = d.lepp_amp_create(b"cabinet_on=1", 48000); S0 = read(a); d.lepp_amp_destroy(a)
rng = {c["key"].replace("output_vol", "output_volume").replace("neg_feedback", "negative_feedback").replace("cab_on", "cabinet_on"): (float(c["lo"]), float(c["hi"]), c.get("kind")) for c in json.load(open(os.path.join(HERE, "amp_controls.json")))}
SKIP = {"frozen", "sample_rate"}
S1 = dict(S0)
for k, v in S0.items():
    x = num(v)
    if x is None or k in SKIP: continue
    if k in rng:
        lo, hi, _ = rng[k]; isint = float(x).is_integer() and float(lo).is_integer() and float(hi).is_integer() and hi - lo <= 16
        y = lo + 0.37 * (hi - lo) if not isint else (int(x) + 1 if x + 1 <= hi else int(lo))
        S1[k] = f"{y:.6g}" if not isint else str(int(y))
    elif "bypass" in k: S1[k] = "1" if x < 0.5 else "0"
    else: S1[k] = f"{x * 0.9 + 0.01:.6g}" if not float(x).is_integer() else (str(int(x) + 1) if x == 0 else str(int(x) - 1))   # a pedal knob: moved a little; a choice: the next one down (or 1)
bad = {}
for how in ("create", "apply"):
    if how == "create": a = d.lepp_amp_create(enc(S1), 48000)
    else: a = d.lepp_amp_create(b"cabinet_on=1", 48000); d.lepp_amp_apply(a, enc(S1))
    R = read(a); d.lepp_amp_destroy(a)
    for k, v in S1.items():
        if k in SKIP: continue
        r = R.get(k)
        if r is None: bad.setdefault(k, []).append(f"{how}: missing"); continue
        x, y = num(v), num(r)
        if x is not None and y is not None:
            if abs(x - y) > 1e-3 * max(1.0, abs(x)): bad.setdefault(k, []).append(f"{how}: gave {v} got {r}")
        elif v != r: bad.setdefault(k, []).append(f"{how}: gave {v!r} got {r!r}")
print(f"{len(S0)} settings; moved {sum(1 for k in S1 if S1[k] != S0[k])}; lost or changed: {len(bad)}")
for k, m in sorted(bad.items()): print(f"  {k}: {'; '.join(m)}")
if len(sys.argv) > 2:   # a FREEZE file: every key is in it, and loading it gives it back
    kv, sec = {}, ""
    for line in open(sys.argv[2], encoding="utf-8"):
        line = line.rstrip("\r\n")
        if not line or line[0] in ";#": continue
        if line[0] == "[": sec = line[1:line.index("]")]; continue
        if sec == "settings" and "=" in line: k, v = line.split("=", 1); kv[k] = v
    miss = sorted(k for k in S0 if k not in kv and k not in SKIP)
    a = d.lepp_amp_create(enc(kv), 48000); R = read(a); d.lepp_amp_destroy(a)
    diff = sorted(k for k in kv if k in R and kv[k] != R[k] and not (num(kv[k]) is not None and num(R[k]) is not None and abs(num(kv[k]) - num(R[k])) <= 1e-3 * max(1, abs(num(kv[k])))))
    print(f"ini {os.path.basename(sys.argv[2])}: {len(kv)} keys; missing from it: {len(miss)} {miss[:20]}; not given back: {len(diff)} {diff[:20]}")
