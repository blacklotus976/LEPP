# ir_compare.py -- compares our cabinet (amp_bench cabcurve) with real cabinet IRs, by shape: both curves 1/6-octave smoothed and
# levelled on the 300 Hz - 3 kHz band, then the difference in dB over 80 Hz - 8 kHz (where a guitar cabinet lives).
#   python ir_compare.py <amp_bench.exe> <out.png> <case> ...      case = "label|ir.wav|pos|distcm|enclosure|speaker|mictype|angle"
import sys, os, subprocess, tempfile, wave, struct, math
import numpy as np
import matplotlib; matplotlib.use("Agg"); import matplotlib.pyplot as plt

F = np.geomspace(40, 12000, 300)

def read_ir(path):
    with wave.open(path, "rb") as w:
        n, ch, sw, sr = w.getnframes(), w.getnchannels(), w.getsampwidth(), w.getframerate()
        raw = w.readframes(n)
    if sw == 3:
        b = np.frombuffer(raw, np.uint8).reshape(-1, 3)
        x = (b[:, 0].astype(np.int32) | (b[:, 1].astype(np.int32) << 8) | (b[:, 2].astype(np.int32) << 16))
        x = np.where(x >= 1 << 23, x - (1 << 24), x) / float(1 << 23)
    elif sw == 2: x = np.frombuffer(raw, np.int16) / 32768.0
    elif sw == 4: x = np.frombuffer(raw, np.int32) / 2147483648.0
    else: raise ValueError(sw)
    x = x.reshape(-1, ch)[:, 0]
    return x, sr

def mag_db(x, sr):
    N = 1 << 16
    X = np.abs(np.fft.rfft(x, N)); f = np.fft.rfftfreq(N, 1 / sr)
    return np.interp(F, f, 20 * np.log10(X + 1e-12))

def smooth(db, frac=6):
    out = np.empty_like(db); lf = np.log2(F)
    for i in range(len(F)):
        m = np.abs(lf - lf[i]) <= 0.5 / frac
        out[i] = 10 * np.log10(np.mean(10 ** (db[m] / 10)))
    return out

def level(db):
    band = (F >= 300) & (F <= 3000)
    return db - np.mean(db[band])

def ours(exe, pos, dist, enc, spk, mic, ang):
    fd, tmp = tempfile.mkstemp(suffix=".csv"); os.close(fd)
    subprocess.run([exe, ".", "cabcurve", str(pos), str(dist), tmp, str(enc), str(spk), str(mic), str(ang)], check=True, cwd=os.path.dirname(exe))
    d = np.loadtxt(tmp, delimiter=","); os.remove(tmp)
    return np.interp(np.log(F), np.log(d[:, 0]), d[:, 1])

def main():
    exe, png = sys.argv[1], sys.argv[2]
    cases = [c.split("|") for c in sys.argv[3:]]
    fig, axs = plt.subplots(len(cases), 1, figsize=(9, 2.6 * len(cases)), squeeze=False)
    eval_band = (F >= 80) & (F <= 8000)
    for ax, (label, ir, pos, dist, enc, spk, mic, ang) in zip(axs[:, 0], cases):
        x, sr = read_ir(ir)
        real = level(smooth(mag_db(x, sr)))
        mine = level(smooth(ours(exe, pos, dist, enc, spk, mic, ang)))
        diff = mine - real
        rms = math.sqrt(float(np.mean(diff[eval_band] ** 2)))
        bands = [(80, 200), (200, 600), (600, 1500), (1500, 3500), (3500, 6000), (6000, 8000)]
        bd = "  ".join(f"{a}-{b}:{np.mean(diff[(F >= a) & (F < b)]):+.1f}" for a, b in bands)
        print(f"{label:34s} RMS {rms:4.1f} dB | ours minus real by band: {bd}")
        ax.semilogx(F, real, "k", lw=1.6, label="real IR"); ax.semilogx(F, mine, "r", lw=1.2, label="LEPP cabinet")
        ax.set_xlim(40, 12000); ax.set_ylim(-36, 14); ax.grid(True, which="both", alpha=0.3)
        ax.set_title(f"{label}   (shape difference {rms:.1f} dB RMS, 80 Hz - 8 kHz)", fontsize=9); ax.legend(fontsize=8, loc="lower left")
    plt.tight_layout(); plt.savefig(png, dpi=80)

if __name__ == "__main__": main()
