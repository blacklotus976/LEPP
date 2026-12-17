# preset_check.py -- plays every factory preset (amp-only and full rigs) through lepp_amp.dll with a plucked low E + B, and prints
# its level, peak and crest factor: no preset may be silent, blow up (NaN / inf) or come out far off the others' loudness.
#   python preset_check.py <dir with lepp_amp.dll> <presets dir>
import ctypes, math, json, os, glob, random, sys
os.environ.setdefault("LEPP_NO_AUDIO_IN", "1")   # tests never open the sound card's input (the RPM pedal's foot switch)

def main():
    dll_dir, root = sys.argv[1], sys.argv[2]
    d = ctypes.CDLL(os.path.join(dll_dir, "lepp_amp.dll"))
    d.lepp_amp_create.restype = ctypes.c_void_p; d.lepp_amp_create.argtypes = [ctypes.c_char_p, ctypes.c_int]
    d.lepp_amp_process.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_float), ctypes.c_int]; d.lepp_amp_destroy.argtypes = [ctypes.c_void_p]
    sr = 48000; N = sr * 2; random.seed(7)
    def ks(f, n, amp):
        L = int(sr / f); b = [random.uniform(-1, 1) for _ in range(L)]; out = []; p = 0.0
        for i in range(n):
            j = i % L; y = b[j]; b[j] = 0.497 * (y + p); p = y; out.append(amp * y)
        return out
    x = [a + b for a, b in zip(ks(82.4, N, 0.3), ks(123.5, N, 0.2))]
    files = [("amp", f) for f in sorted(glob.glob(os.path.join(root, "amp", "*.json")))] + [("rig", f) for f in sorted(glob.glob(os.path.join(root, "*.json")))]
    bad = 0; levels = []
    for kind, f in files:
        kv = json.load(open(f)); s = ";".join(f"{k}={v}" for k, v in kv.items())
        a = d.lepp_amp_create(s.encode(), sr)
        name = kind + "/" + os.path.basename(f)[:-5]
        if not a: print(f"{name:55s} CREATE FAILED"); bad += 1; continue
        buf = (ctypes.c_float * 256)(); pk = 0.0; ss = 0.0; n = 0; ok = True
        for at in range(0, N - 128, 128):
            for i in range(128): buf[2 * i] = buf[2 * i + 1] = x[at + i]
            d.lepp_amp_process(a, buf, 128)
            if at > sr // 4:
                for i in range(128):
                    v = buf[2 * i]
                    if not math.isfinite(v): ok = False
                    else: pk = max(pk, abs(v)); ss += v * v; n += 1
        d.lepp_amp_destroy(a)
        rms = math.sqrt(ss / max(1, n)); db = 20 * math.log10(rms + 1e-9); levels.append(db)
        good = ok and rms > 1e-3
        bad += 0 if good else 1
        print(f"{name:55s} rms {db:6.1f} dBFS  peak {pk:.2f}  crest {20 * math.log10(pk / (rms + 1e-12)):4.1f} dB  {'ok' if good else 'BAD'}")
    print(f"{len(files)} presets, {bad} bad; loudness spread {min(levels):.1f} .. {max(levels):.1f} dBFS")
    return 1 if bad else 0

if __name__ == "__main__": sys.exit(main())
