# amp_determinism.py -- does the shipped amp (lepp_amp.dll, with its pedals) give the same sound
#   1. twice in a row (same core, same block size): must be bit-identical
#   2. at other block sizes (a DAW changes them; 37 = odd, 1 = sample by sample): reported as the error level below the signal
#   3. on the plain x64 core (LEPP_CPU_PRETEND_OLD=1, what a CPU without AVX2 gets) against the AVX2 core: error level and band dB
# over every saved preset (as amp_basics_check.py). Each run is its own process (one loaded core per process).
#   python amp_determinism.py <dll dir> [max_presets]
import os, subprocess, sys, tempfile
os.environ.setdefault("LEPP_NO_AUDIO_IN", "1")
import numpy as np
here = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, here)
import amp_basics_check as ab

SR = ab.SR

def render(dll, out, B, files):
    import ctypes
    amp = ab.Amp(dll); d = amp.d
    d.lepp_amp_core.restype = ctypes.c_int
    rng = np.random.default_rng(5); n = SR // 2
    x = np.concatenate([ab.pluck(f, n, rng) * np.exp(-np.arange(n) / (0.3 * SR)) for f in (82.41, 146.8, 246.9, 329.6)]); x = 0.3 * x / abs(x).max()
    res = []
    for p in files:
        kv = ab.ini(p)
        for k, v in ab.LEGACY.items(): kv.setdefault(k, v)
        a = d.lepp_amp_create(";".join(f"{k}={v}" for k, v in kv.items()).encode(), SR)
        pre = 12032; N = pre + len(x); st = np.zeros(2 * N, np.float32); st[2 * pre::2] = x; st[2 * pre + 1::2] = x
        at = 0
        while at < N:
            m = min(B, N - at)
            d.lepp_amp_process(a, st[2 * at:].ctypes.data_as(ctypes.POINTER(ctypes.c_float)), m); at += m
        d.lepp_amp_destroy(a); res.append(st[2 * pre::2].astype(np.float64))
    np.save(out, np.array(res)); print("core", d.lepp_amp_core())

def bands(y):
    Y = np.abs(np.fft.rfft(y * np.hanning(len(y)))) ** 2; f = np.fft.rfftfreq(len(y), 1 / SR)
    e = [56 * 2 ** (i / 1.5) for i in range(14)]
    return np.array([10 * np.log10(Y[(f >= lo) & (f < hi)].sum() + 1e-20) for lo, hi in zip(e[:-1], e[1:])])

def main():
    if sys.argv[1] == "--render":
        render(sys.argv[2], sys.argv[3], int(sys.argv[4]), sys.argv[5:]); return 0
    dll = sys.argv[1]; cap = int(sys.argv[2]) if len(sys.argv) > 2 else 0
    files = [p for p in sorted(ab.glob.glob(os.path.join(ab.ROOT, "data", "presets", "**", "*.ini"), recursive=True)
             + ab.glob.glob(os.path.join(ab.ROOT, "user_settings", "amp_presets", "*.ini"))) if ab.ini(p)]
    if cap: files = files[:cap]
    runs = {"avx2": ({}, 256), "avx2_again": ({}, 256), "avx2_B37": ({}, 37), "avx2_B1024": ({}, 1024), "avx2_B1": ({}, 1),
            "x64": ({"LEPP_CPU_PRETEND_OLD": "1"}, 256)}
    Y = {}
    for name, (env, B) in runs.items():
        o = os.path.join(tempfile.gettempdir(), "amp_det_%s.npy" % name)
        r = subprocess.run([sys.executable, __file__, "--render", dll, o, str(B)] + files, env={**os.environ, **env}, capture_output=True, text=True)
        if r.returncode: print(r.stdout, r.stderr); return 1
        Y[name] = np.load(o); print("%-11s B=%-4d %s" % (name, B, r.stdout.strip()))
    bad = 0; ref = Y["avx2"]
    print("%d presets. error level = 10 log10(sum diff^2 / sum ref^2) per preset; worst shown; band = worst 2/3-octave dB difference over bands within 20 dB of the loudest" % len(files))
    for name in runs:
        if name == "avx2": continue
        worst, wp, wb = -999.0, "", 0.0; same = 0; bmax = 0.0
        for p, a, b in zip(files, ref, Y[name]):
            dd = np.sum((a - b) ** 2)
            if dd == 0: same += 1; continue
            e = 10 * np.log10(dd / (np.sum(a ** 2) + 1e-30) + 1e-30)
            ba, bb = bands(a), bands(b); loud = ba > ba.max() - 20   # bands within 20 dB of the loudest: the ones heard
            bd = float(np.max(np.abs(ba - bb)[loud])); bmax = max(bmax, bd)
            if e > worst: worst, wp, wb = e, os.path.basename(p), bd
        must = name == "avx2_again"
        # other cores: FMA vs two roundings, amplified by high gain (a chaotic system): the SOUND must agree, band <= 0.1 dB
        ok = (same == len(files)) if must else (bmax <= 0.1)
        bad += not ok
        print("  %-11s bit-identical %3d/%d   worst %7.1f dB (%s, band %.3f dB)  max band %.3f dB  %s" % (name, same, len(files), worst if worst > -999 else float("nan"), wp[:40], wb, bmax, "ok" if ok else "FAIL"))
    print("RESULT:", "ok" if not bad else "%d FAIL" % bad); return 1 if bad else 0

if __name__ == "__main__": sys.exit(main())
