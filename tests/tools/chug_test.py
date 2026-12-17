# chug_test.py -- does the amp keep palm mutes apart? A drop-D palm-mute riff (73 Hz, short hard hits, 8th notes at 180 bpm, with gaps)
# through the amp; for each hit: how far the sound falls in the gap before the next hit (ARTICULATION, dB: bigger = tighter chug),
# and how fast the hit's attack rises. The same take straight (no amp) is the reference: an amp should keep most of its articulation.
#   python chug_test.py <dll dir> "<settings k=v;...>" [label]
import os; os.environ.setdefault("LEPP_NO_AUDIO_IN", "1")   # tests never open the sound card's input (the RPM pedal's foot switch)
import ctypes, numpy as np, sys
SR = 48000
def riff(seconds=4.0):
    t = np.arange(int(SR * seconds)) / SR; x = np.zeros_like(t); step = 60.0 / 180 / 2
    f0 = 73.42; k = 0
    for start in np.arange(0.2, seconds - 0.3, step):
        n = int(start * SR); L = int(0.14 * SR); tt = np.arange(L) / SR
        env = np.exp(-tt / 0.045) * (1 - np.exp(-tt / 0.0015))                     # a palm mute: fast attack, choked in ~50 ms
        note = sum(np.sin(2 * np.pi * f0 * h * tt + h) / h ** 1.2 * np.exp(-tt * h * 6) for h in range(1, 12))
        x[n:n + L] += 0.5 * env * note; k += 1
    return x.astype(np.float32), step
def run(dll, cfg):
    d = ctypes.CDLL(dll + "/lepp_amp.dll"); d.lepp_amp_create.restype = ctypes.c_void_p; d.lepp_amp_create.argtypes = [ctypes.c_char_p, ctypes.c_int]
    d.lepp_amp_process.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_float), ctypes.c_int]; d.lepp_amp_destroy.argtypes = [ctypes.c_void_p]
    x, step = riff(); a = d.lepp_amp_create(cfg.encode(), SR); y = np.zeros_like(x)
    pre = np.zeros(SR, np.float32)   # one silent second first: the amp settles
    for o in range(0, len(pre) - 255, 256): b = np.repeat(pre[o:o + 256], 2).copy(); d.lepp_amp_process(a, b.ctypes.data_as(ctypes.POINTER(ctypes.c_float)), 256)   # (whole blocks only: a short last block made the amp write past the array) (2026-12-15: this call sat inside the comment: the silent second never ran)
    for o in range(0, len(x) - 255, 256): b = np.repeat(x[o:o + 256], 2).astype(np.float32); d.lepp_amp_process(a, b.ctypes.data_as(ctypes.POINTER(ctypes.c_float)), 256); y[o:o + 256] = b[::2]
    d.lepp_amp_destroy(a); return x, y, step
def articulation(y, step):
    env = np.sqrt(np.convolve(y ** 2, np.ones(240) / 240, "same")) + 1e-9   # 5 ms RMS
    S = int(step * SR); vals = []
    for start in np.arange(0.2, 3.6, step):
        n = int(start * SR); hit = env[n:n + int(0.03 * SR)].max(); gap = env[n + S - int(0.02 * SR):n + S].mean()
        vals.append(20 * np.log10(hit / gap))
    return float(np.median(vals[2:]))
if __name__ == "__main__":
    dll, cfg = sys.argv[1], sys.argv[2]; x, y, step = run(dll, cfg)
    print(f"{(sys.argv[3] if len(sys.argv) > 3 else cfg)[:44]:44}  articulation {articulation(y, step):5.1f} dB   (the dry riff: {articulation(x, step):.1f} dB)")
