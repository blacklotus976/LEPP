# amp_basics_check.py -- the amp's basics, through the shipped lepp_amp.dll (no sound card):
#   1. GAIN behaves like an amp: on a fresh amp, from GAIN 2 to GAIN 10 the output never drops by more than 6 dB
#   2. every saved preset that names its keys (START, "Inspired by", rigs) renders bit-identically with a reference DLL folder (optional)
#   3. a fresh amp's controls: the ones that change nothing are listed (the screen dims them: FxUiMain.cpp inertNow)
#   python amp_basics_check.py <dll dir> [reference dll dir]
import ctypes, glob, json, os, re, sys
os.environ.setdefault("LEPP_NO_AUDIO_IN", "1")   # tests never open the sound card's input (the RPM pedal's foot switch)
import numpy as np

SR = 48000
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))

class Amp:
    def __init__(self, d):
        self.d = ctypes.CDLL(os.path.join(d, "lepp_amp.dll"))
        self.d.lepp_amp_create.restype = ctypes.c_void_p; self.d.lepp_amp_create.argtypes = [ctypes.c_char_p, ctypes.c_int]
        self.d.lepp_amp_apply.argtypes = [ctypes.c_void_p, ctypes.c_char_p]
        self.d.lepp_amp_process.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_float), ctypes.c_int]
        self.d.lepp_amp_destroy.argtypes = [ctypes.c_void_p]; self.d.lepp_amp_settings.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_int]
        a = self.d.lepp_amp_create(b"", SR)
        if not a: sys.exit("the amp did not load from " + d + " (a core DLL or fftw3f.dll missing next to lepp_amp.dll?)")
        self.d.lepp_amp_destroy(a)
    def run(self, kv, x, change=None):
        a = self.d.lepp_amp_create(";".join(f"{k}={v}" for k, v in kv.items()).encode(), SR)
        pre = 256 * 47; st = np.zeros(2 * (pre + len(x)), np.float32); st[2 * pre::2] = x; st[2 * pre + 1::2] = x; B = 256
        for at in range(0, len(st) // 2 - B + 1, B):
            if at == pre and change: self.d.lepp_amp_apply(a, change.encode())
            self.d.lepp_amp_process(a, st[2 * at:].ctypes.data_as(ctypes.POINTER(ctypes.c_float)), B)
        self.d.lepp_amp_destroy(a); return st[2 * pre::2].astype(np.float64)
    def fresh(self):
        a = self.d.lepp_amp_create(b"", SR); b = ctypes.create_string_buffer(400000); self.d.lepp_amp_settings(a, b, 400000); self.d.lepp_amp_destroy(a)
        return dict(p.split("=", 1) for p in b.value.decode().split(";") if "=" in p)

LEGACY = {"voice_v2": "0", "small_tri": "0", "pwr_se": "0", "boost_lvl": "0", "wah_lvl": "0", "fuzz_lvl": "0", "delay_tlaw": "0", "dist_cap": "0", "bells_strike": "0", "zpl_dyn": "0", "reverb_tlaw": "0", "crush_hold": "0", "talk_edge": "0", "stack_morph": "0", "stack_to": "0", "pre_tube": "0", "xfmr_hyst": "0", "boost_tstage": "0", "fuzz_bpre": "0", "boost_kdiode": "0", "bias_x": "0.3", "xfmr_drive": "0.3", "bass_taper": "0", "treb_taper": "0", "load_q": "0", "stage_hp": "0", "pres_post": "0", "res_post": "0"}   # what a saved preset without these keys was made with

def ini(p):
    kv, sec = {}, ""
    for l in open(p, encoding="utf8", errors="replace"):
        l = l.strip()
        if l.startswith("["): sec = l
        elif sec == "[settings]" and "=" in l: k, v = l.split("=", 1); kv[k.strip()] = v.strip()
    return kv

def pluck(f, n, rng, damp=0.497):
    L = max(2, int(SR / f)); b = rng.uniform(-1, 1, L); out = np.empty(n); p = 0.0
    for i in range(n): j = i % L; y = b[j]; b[j] = damp * (y + p); p = y; out[i] = y
    return out

def lv(y): return 10 * np.log10(np.mean(y ** 2) + 1e-20)

def main():
    if sys.argv[1] == "--render":
        amp = Amp(sys.argv[2]); rng = np.random.default_rng(5); n = SR // 2
        x = np.concatenate([pluck(f, n, rng) * np.exp(-np.arange(n) / (0.3 * SR)) for f in (82.41, 146.8, 246.9, 329.6)]); x = 0.3 * x / abs(x).max()
        out = []
        for p in sys.argv[4:]:
            kv = ini(p)
            for k, v in LEGACY.items(): kv.setdefault(k, v)
            out.append(amp.run(kv, x))
        np.save(sys.argv[3], np.array(out)); return 0
    amp = Amp(sys.argv[1]); ref = len(sys.argv) > 2; bad = 0
    t = np.arange(SR) / SR
    print("1. GAIN on a fresh amp (sine at -20 dBFS): output dBFS at GAIN 1 2 5 10")
    for f in (82.41, 110.0, 196.0):
        s = 0.1 * np.sin(2 * np.pi * f * t); r = [lv(amp.run({"drive": str(d)}, s)[SR // 2:]) for d in (1, 2, 5, 10)]
        ok = r[3] - r[1] > -6.0; bad += not ok
        print("   %6.1f Hz  %s   2->10 %+5.1f dB  %s" % (f, "  ".join("%6.1f" % v for v in r), r[3] - r[1], "ok" if ok else "FAIL"))
    if ref:   # each DLL folder in its own process: two amp builds in one process share one loaded core and compare equal by mistake
        import subprocess, tempfile
        files = sorted(glob.glob(os.path.join(ROOT, "data", "presets", "**", "*.ini"), recursive=True) + glob.glob(os.path.join(ROOT, "user_settings", "amp_presets", "*.ini")))
        files = [p for p in files if ini(p)]
        print("2. saved presets, this DLL against the reference: %d files" % len(files)); outs = []
        for d in (sys.argv[1], sys.argv[2]):
            o = os.path.join(tempfile.gettempdir(), "amp_basics_%d.npy" % len(outs)); outs.append(o)
            subprocess.run([sys.executable, __file__, "--render", d, o] + files, check=True)
        A, B = np.load(outs[0]), np.load(outs[1]); diff = 0
        for p, a, b in zip(files, A, B):
            m = float(np.max(np.abs(a - b)))
            if m > 0: diff += 1; print("   DIFFERENT %-60s max %.2e" % (os.path.relpath(p, ROOT)[:60], m))
        bad += diff; print("   %d differ" % diff)
    print("3. a fresh amp's controls that change nothing (dimmed on the screen):")
    src = open(os.path.join(ROOT, "LEPPDLL", "src", "SoundEffects", "GuitarAmp", "AmpEffect.cpp"), encoding="utf8").read()
    rngs = {m.group(1): (float(m.group(2).rstrip("f")), float(m.group(3).rstrip("f"))) for m in re.finditer(r'\{\s*"(\w+)",\s*&\w+(?:\[\d+\])?,\s*(-?[\d.]+f?),\s*(-?[\d.]+f?)\s*\}', src)}
    K = json.load(open(os.path.join(ROOT, "docs", "manual", "knobs.json"), encoding="utf8"))
    cur = amp.fresh(); rng = np.random.default_rng(3); n = SR // 2
    x = np.concatenate([pluck(f, n, rng) * np.exp(-np.arange(n) / (0.3 * SR)) for f in (82.41, 196, 329.6)]); x = 0.3 * x / abs(x).max()
    y0 = amp.run({}, x); dead = []
    for k in [k["key"] for k in K if k["group"] not in ("PEDALS", "EFFECTS")]:
        if k not in rngs or k not in cur: continue
        try: v = float(cur[k])
        except ValueError: continue
        lo, hi = rngs[k]; tv = hi if abs(hi - v) >= abs(v - lo) else lo
        if np.max(np.abs(amp.run({}, x, f"{k}={tv}") - y0)) < 1e-5: dead.append(k)
    print("   " + ", ".join(dead))
    print("RESULT:", "ok" if not bad else "%d FAIL" % bad); return 1 if bad else 0

if __name__ == "__main__": sys.exit(main())
