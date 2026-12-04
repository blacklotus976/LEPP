# noise_check.py -- the noise controls: silent at 0 (the output bit-identical to no keys), and each one heard when on.
#   python noise_check.py <dll dir>
import os, sys, numpy as np
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import fit_amp
SR = fit_amp.SR; A = fit_amp.Amp(sys.argv[1])
base = {"amp_model": "hi_gain", "drive": "8", "cabinet_on": "0"}
sil = np.zeros(SR); x, _, _ = fit_amp.test_signal()
db = lambda y: 20 * np.log10(np.sqrt(np.mean(y[SR // 2:] ** 2)) + 1e-12)
def spec_tilt(y):   # dB 4-8 kHz minus 200-400 Hz
    S = np.abs(np.fft.rfft(y[SR // 2:])) ** 2; f = np.fft.rfftfreq(len(y) - SR // 2, 1 / SR)
    return 10 * np.log10(S[(f > 4000) & (f < 8000)].mean() / S[(f > 200) & (f < 400)].mean())
r0 = A.run(base, x); z = A.run({**base, "hum": "0", "hiss": "0", "buzz": "0", "noise_floor": "0", "mains": "0", "hiss_color": "0.9"}, x)
print("all noise at 0 vs no keys, guitar: max diff", float(np.max(np.abs(r0 - z))))
print("silence, nothing on:", f"{db(A.run(base, sil)):.1f} dB")
for k in ("hum", "hiss", "buzz", "noise_floor"):
    for v in ("0.3", "1"):
        print(f"silence, {k}={v}: {db(A.run({**base, k: v}, sil)):.1f} dB")
for d in ("1", "8"):
    print(f"hiss=1 at GAIN {d}: {db(A.run({**base, 'drive': d, 'hiss': '1'}, sil)):.1f} dB   floor=1 at GAIN {d}: {db(A.run({**base, 'drive': d, 'noise_floor': '1'}, sil)):.1f} dB")
for c in ("0", "0.33", "0.67", "1"):
    print(f"hiss colour {c}: tilt {spec_tilt(A.run({**base, 'hiss': '1', 'hiss_color': c}, sil)):+.1f} dB (4-8k vs 200-400)")
for m in ("0", "1"):
    y = A.run({**base, "hum": "1", "mains": m}, sil)[SR // 2:]; S = np.abs(np.fft.rfft(y)); f = np.fft.rfftfreq(len(y), 1 / SR)
    print(f"mains {m}: hum peak at {f[np.argmax(S * (f < 80))]:.0f} Hz")
