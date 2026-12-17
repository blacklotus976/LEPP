# clean_proof.py -- can the amp play clean, and does a pushed clean break up like a tube (2nd harmonic first)?
#   python clean_proof.py <dir with lepp_amp.dll>
# 1. the chain alone (amp stage off): THD must be ~0 at any level
# 2. the CLEAN family at low DRIVE: THD under 0.5% at a normal pick level, the 2nd harmonic above the 3rd
# 3. a sweep of input level for each preamp curve (soft clip / triode): THD and H2-H3 (dB); a tube clean has H2 > H3 until ~3-5% THD
import os; os.environ.setdefault("LEPP_NO_AUDIO_IN", "1")   # tests never open the sound card's input (the RPM pedal's foot switch)
import ctypes, sys
import numpy as np
d = ctypes.CDLL(sys.argv[1] + "/lepp_amp.dll")
d.lepp_amp_create.restype = ctypes.c_void_p; d.lepp_amp_create.argtypes = [ctypes.c_char_p, ctypes.c_int]
d.lepp_amp_process.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_float), ctypes.c_int]; d.lepp_amp_destroy.argtypes = [ctypes.c_void_p]
SR = 48000
def meas(kv, amp, f0=440):
    a = d.lepp_amp_create(";".join(f"{k}={v}" for k, v in kv.items()).encode(), SR); t = np.arange(SR * 2) / SR
    st = np.repeat((amp * np.sin(2 * np.pi * f0 * t)).astype(np.float32), 2)
    for at in range(0, len(t) - 255, 256): d.lepp_amp_process(a, st[2 * at:].ctypes.data_as(ctypes.POINTER(ctypes.c_float)), 256)
    d.lepp_amp_destroy(a); y = st[0::2][SR:-256]   # the last part-block is never processed: left out
    X = np.abs(np.fft.rfft(y * np.hanning(len(y)))); fr = np.fft.rfftfreq(len(y), 1 / SR); h = [X[np.argmin(abs(fr - k * f0))] for k in range(1, 8)]
    return 100 * np.sqrt(sum(v * v for v in h[1:])) / h[0], 20 * np.log10((h[1] + 1e-30) / (h[2] + 1e-30)), bool(np.all(np.isfinite(y)))
ok = True
base = {"cabinet_on": "0", "amp_model": "clean", "master": "3", "sag": "0.2"}
thd, _, fin = meas({**base, "ampstage_bypass": "0", "preamp_bypass": "0", "power_bypass": "0", "eq_bypass": "0"}, 0.5)
print(f"1. chain alone at 0.5: THD {thd:.4f}%  {'ok' if thd < 0.01 and fin else 'FAIL'}"); ok &= thd < 0.01 and fin
thd, h23, fin = meas({**base, "drive": "0.3"}, 0.3)
print(f"2. clean, DRIVE 0.3, pick 0.3: THD {thd:.2f}%  H2-H3 {h23:+.1f} dB  {'ok' if thd < 0.5 and h23 > 0 else 'FAIL'}"); ok &= thd < 0.5 and h23 > 0
print("3. pushing a clean: input -> THD %, H2-H3 dB")
for name, kv in [("soft clip", {}), ("triode", {"tube_model": "0"})]:
    row = []
    for lv in [0.03, 0.1, 0.3]:
        thd, h23, _ = meas({**base, "drive": "1.5", **kv}, lv); row.append(f"{lv}: {thd:6.2f}% {h23:+5.1f}")
    print(f"   {name:9s} " + " | ".join(row))
# 4. a clean BOOST with no overdrive: louder, the distortion the same. After the amp (OUTPUT volume x4 = +12 dB) and a clean boost
#    pedal in the effects loop (BOOST after AMP, +12 dB): THD must stay under 0.5% while the level rises ~12 dB
def lvl(kv, amp):
    a = d.lepp_amp_create(";".join(f"{k}={v}" for k, v in kv.items()).encode(), SR); t = np.arange(SR) / SR
    st = np.repeat((amp * np.sin(2 * np.pi * 440 * t)).astype(np.float32), 2)
    for at in range(0, len(t) - 255, 256): d.lepp_amp_process(a, st[2 * at:].ctypes.data_as(ctypes.POINTER(ctypes.c_float)), 256)
    d.lepp_amp_destroy(a); return 20 * np.log10(np.sqrt(np.mean(st[0::2][SR // 2:-256] ** 2)))   # the last part-block is never processed: left out
cl = {**base, "drive": "0.3", "output_volume": "0.25"}
l0 = lvl(cl, 0.3); t0, _, _ = meas(cl, 0.3)
for name, kv in [("OUTPUT x4", {"output_volume": "1.0"}), ("BOOST pedal in the loop +12 dB", {"cboost_bypass": "1", "cboost_db": "12", "chain_order": "tuner,amp,cboost"})]:
    l1 = lvl({**cl, **kv}, 0.3); t1, _, _ = meas({**cl, **kv}, 0.3); good = t1 < 0.5 and l1 - l0 > 9
    print(f"4. clean boost, {name:30s}: +{l1 - l0:4.1f} dB, THD {t0:.2f}% -> {t1:.2f}%  {'ok' if good else 'FAIL'}"); ok &= good
print("PASS" if ok else "FAIL"); sys.exit(0 if ok else 1)
