# amp_dep_audit.py -- HIDDEN DEPENDENCIES in the amp and cabinet: does every knob act whatever the selectors are set to?
# Each continuous control K (amp_controls.json) is turned from its lowest to its highest value (effect = the larger of the level change
# and the worst third-octave TONE change, level taken out, dB: dead_knobs.py's measure) in a set of CONTEXTS: the plain crunch amp, a
# clean and a high-gain one, and every option of every selector / switch (amp family, stack, tube, power mode, enclosure, speaker, mic,
# the mode switches). Then:
#   NEEDS     K does nothing in the plain amp (under 0.3 dB) but acts in some context: it depends on that setting;
#   GOES DEAD K acts in the plain amp but does nothing in that context.
# The section levers and on/off switches (*_bypass, cab_on, mic2_mode, sec_*) are EXPECTED to silence knobs: listed apart.
#   python amp_dep_audit.py <dir with lepp_amp.dll> <amp_controls.json> [out.json] [workers=3] [only=key,key]
import ctypes, json, os, sys
from multiprocessing import Pool
os.environ.setdefault("LEPP_NO_AUDIO_IN", "1")
import numpy as np
SR = 48000; DEAD = 0.3
SELECT = {"amp_family": 6, "stack_model": 10, "stack_to": 10, "pre_tube": 4, "tube_type": 5, "power_mode": 3, "cab_enclosure": 8, "cab_speaker": 13, "mic_type": 4,
          "mic2_type": 4, "preamp_stages": 5, "cab_mode": 3, "mic2_mode": 3}
SWITCH = ["tone_stack", "tube_model", "power_model", "triode", "rectifier", "stage_voice", "bright_bypass", "aa_mode", "fx_order",
          "stage_invert", "mic1_flip", "mic2_flip", "mic_align", "cab_on", "preamp_bypass", "amp_bypass", "ampstage_bypass", "eq_bypass", "power_bypass"]
LEVERS = ("cab_on", "preamp_bypass", "amp_bypass", "ampstage_bypass", "eq_bypass", "power_bypass", "mic2_mode")
BASE = {"amp_model": "crunch", "drive": "4", "cabinet_on": "1", "master": "5", "output_volume": "1"}

def setup(dll):
    global d, X
    d = ctypes.CDLL(os.path.join(dll, "lepp_amp.dll"))
    d.lepp_amp_create.restype = ctypes.c_void_p; d.lepp_amp_create.argtypes = [ctypes.c_char_p, ctypes.c_int]
    d.lepp_amp_process.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_float), ctypes.c_int]; d.lepp_amp_destroy.argtypes = [ctypes.c_void_p]
    rng = np.random.default_rng(5)
    def pluck(hz, secs, vel, mute=False):   # dead_knobs.py's take: strums, palm mutes, a held note, gaps
        n = int(secs * SR); p = max(2, int(SR / hz)); buf = rng.uniform(-1, 1, p) * vel; y = np.zeros(n); k = 0.993 if mute else 0.9985
        for i in range(n): y[i] = buf[i % p]; buf[i % p] = k * 0.5 * (buf[i % p] + buf[(i + 1) % p])
        return y * (np.exp(-np.arange(n) / (0.08 * SR)) if mute else 1.0)
    def chord(root, secs, vel): return sum(pluck(root * r, secs, vel / 3) for r in (1, 1.5, 2))
    parts = [chord(82.4, 0.6, 0.9), np.zeros(int(0.15 * SR))] + [pluck(82.4, 0.18, 0.7, True) for _ in range(6)] + \
            [np.zeros(int(0.3 * SR)), chord(110, 0.6, 1.0), pluck(330, 0.9, 0.8), np.zeros(int(0.4 * SR))]
    X = (np.concatenate(parts) * 0.35).astype(np.float32)

def render(kv):
    a = d.lepp_amp_create(";".join(f"{k}={v}" for k, v in kv.items()).encode(), SR)
    st = np.repeat(X, 2).astype(np.float32); B = 256; n = len(X)
    for at in range(0, n - B + 1, B): d.lepp_amp_process(a, st[2 * at:].ctypes.data_as(ctypes.POINTER(ctypes.c_float)), B)
    d.lepp_amp_destroy(a); y = st.reshape(-1, 2)
    m = y.mean(1); S = np.abs(np.fft.rfft(m)) ** 2; f = np.fft.rfftfreq(len(m), 1 / SR); edges = 20 * 2 ** (np.arange(0, 31) / 3)
    b = 10 * np.log10(np.array([S[(f >= lo) & (f < hi)].sum() + 1e-20 for lo, hi in zip(edges[:-1], edges[1:])]))
    return 10 * np.log10(np.mean(y ** 2) + 1e-20), b

def diff(p, q):
    keep = (p[1] > p[1].max() - 60) | (q[1] > q[1].max() - 60)
    return float(max(abs(p[0] - q[0]), float(np.max(np.abs((p[1] - p[0]) - (q[1] - q[0]))[keep])) if keep.any() else 0.0))

def job(args):   # one knob in every context
    k, lo, hi, contexts = args
    out = {}
    for name, ctx in contexts:
        base = {**BASE, **ctx}
        out[name] = round(diff(render({**base, k: str(lo)}), render({**base, k: str(hi)})), 2)
    return k, out

if __name__ == "__main__":
    dll, ctlf = sys.argv[1], sys.argv[2]; out = next((a for a in sys.argv[3:] if a.endswith(".json")), None)
    workers = int(next((a[8:] for a in sys.argv[3:] if a.startswith("workers=")), "3"))
    only = next((a[5:].split(",") for a in sys.argv[3:] if a.startswith("only=")), None)
    ctl = json.load(open(ctlf))
    knobs = [c for c in ctl if c["key"] not in SELECT and c["key"] not in SWITCH and (only is None or c["key"] in only)]
    contexts = [("plain", {}), ("clean", {"amp_model": "clean", "drive": "2"}), ("hi_gain", {"amp_model": "hi_gain", "drive": "8"})]
    for s, n in SELECT.items():
        for v in range(n): contexts.append(("%s=%d" % (s, v + (1 if s == "preamp_stages" else 0)), {s: str(v + (1 if s == "preamp_stages" else 0))}))
    for s in SWITCH:
        for v in (0, 1): contexts.append(("%s=%d" % (s, v), {s: str(v)}))
    with Pool(workers, initializer=setup, initargs=(dll,)) as pool:
        res = dict(pool.map(job, [(c["key"], c["lo"], c["hi"], contexts) for c in knobs], chunksize=1))
    report = {"needs": [], "dead": [], "lever": []}
    for k, r in res.items():
        b = r["plain"]
        for name, e in r.items():
            if name == "plain": continue
            lever = name.split("=")[0] in LEVERS
            if b < DEAD <= e: (report["lever"] if lever else report["needs"]).append("%s needs %s (%.1f dB there, %.1f in the plain amp)" % (k, name, e, b))
            if e < DEAD <= b: (report["lever"] if lever else report["dead"]).append("%s goes dead at %s (%.1f dB in the plain amp)" % (k, name, b))
    for s in report["needs"]: print("NEEDS     " + s)
    for s in report["dead"]: print("GOES DEAD " + s)
    print("(%d more expected, from on/off levers)" % len(report["lever"]))
    if out: json.dump({"effects": res, **report}, open(out, "w"), indent=1)
