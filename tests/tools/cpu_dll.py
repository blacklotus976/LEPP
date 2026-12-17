# cpu_dll.py -- CPU (% of one core at 48 kHz) of fitted SUPER presets through lepp_amp.dll (the product's own path: the gate picks the
# AVX2 or plain core), amp without the cabinet; amp_bench costsplit's input (a 110 Hz sine at 0.3 plus a little noise), 4 s in blocks
# of 128; median of 7 runs per case; the cases interleaved over several rounds, then the median and range of those medians.
#   python cpu_dll.py <dll dir> <rounds> <out.txt> "name=spec.json|result.json[|capture substring]" ...
import ctypes, json, os, statistics, sys, time
os.environ.setdefault("LEPP_NO_AUDIO_IN", "1")   # tests never open the sound card's input (the RPM pedal's foot switch)
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fit_super2 as f2

SR = 48000

def kv_of(specf, resf, pat):
    spec = json.load(open(specf)); res = json.load(open(resf)); kvf, _ = f2.kv_maker(res, spec)
    caps = spec["train"] + spec["holdout"]; fn = next((c for c in caps if pat and pat in c), caps[0])
    kv = kvf(f2.settings_of(spec, fn)); kv["cabinet_on"] = "0"; return kv

def main():
    dll_dir, rounds, out = sys.argv[1], int(sys.argv[2]), sys.argv[3]
    d = ctypes.CDLL(os.path.join(dll_dir, "lepp_amp.dll"))
    d.lepp_amp_create.restype = ctypes.c_void_p; d.lepp_amp_create.argtypes = [ctypes.c_char_p, ctypes.c_int]
    d.lepp_amp_process.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_float), ctypes.c_int]; d.lepp_amp_destroy.argtypes = [ctypes.c_void_p]
    rng = np.random.default_rng(2); n = SR * 4; t = np.arange(n) / SR
    x = (0.3 * np.sin(2 * np.pi * 110 * t) + 0.01 * rng.uniform(-1, 1, n)).astype(np.float32)
    cases = []
    for a in sys.argv[4:]:
        name, rest = a.split("=", 1); b = rest.split("|"); cases.append((name, kv_of(b[0], b[1], b[2] if len(b) > 2 else "")))
    def cost(kv):
        T = []
        for rep in range(7):
            a = d.lepp_amp_create(";".join(f"{k}={v}" for k, v in kv.items()).encode(), SR)
            st = np.repeat(x, 2).astype(np.float32); B = 128; ptr = st.ctypes.data
            t0 = time.perf_counter()
            for at in range(0, n - B + 1, B): d.lepp_amp_process(a, ctypes.cast(ptr + 8 * at, ctypes.POINTER(ctypes.c_float)), B)
            T.append((time.perf_counter() - t0) / 4.0 * 100.0); d.lepp_amp_destroy(a)
        return statistics.median(T)
    R = {nm: [] for nm, _ in cases}
    for r in range(rounds):
        for nm, kv in cases: R[nm].append(cost(kv)); print(f"round {r + 1}  {nm}: {R[nm][-1]:.2f}", flush=True)
    with open(out, "w") as f:
        f.write(f"CPU, % of one core at 48 kHz, amp without the cabinet, through lepp_amp.dll ({'AVX2' if d.lepp_amp_core() == 2 else 'plain'} core), "
                f"median of 7 runs, {rounds} interleaved rounds: median (min-max)\n")
        for nm, _ in cases: f.write(f"  {nm:44s} {statistics.median(R[nm]):5.2f}  ({min(R[nm]):.2f}-{max(R[nm]):.2f})\n")
    print(open(out).read())

if __name__ == "__main__": main()
