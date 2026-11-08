'''Proof: the physical tube can say anything, given the right shape over time.
Each 10 ms of a recording -> LPC -> reflection coefficients -> tube areas (Wakita 1973).
Those areas, a flat base tone and nothing else go through the Tract class; a recogniser judges it.
  tube_proof.py <vosk model> <ref dir> <out dir>
'''
import sys, os, subprocess, numpy as np, soundfile as sf, scipy.signal as sg
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import speech_copy as C
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__))); EXE = ROOT + '/build/Release/hotstuff_tubecopy.exe'; FS = 48000; ORDER = 14
def frames(ref, sr):
    x = sg.resample_poly(ref, 16000, sr); xp = sg.lfilter([1, -.97], [1], x); n = 400; hop = 160; w = np.hanning(n); rows = []
    for i in range(0, len(x) - n, hop):
        f = xp[i:i + n] * w; r = np.correlate(f, f, 'full')[n - 1:n + ORDER]
        if r[0] < 1e-7: rows.append((0., np.ones(ORDER) * 3.)); continue
        r[0] *= 1.002
        # Levinson: reflection coefficients
        a = np.zeros(ORDER + 1); a[0] = 1.; E = r[0]; k = np.zeros(ORDER)
        for m in range(ORDER):
            kk = -np.dot(a[:m + 1], r[m + 1:0:-1]) / E; k[m] = kk
            a2 = a.copy(); a2[1:m + 2] = a[1:m + 2] + kk * a[m::-1]; a = a2; E *= 1 - kk * kk
        # lips are section 0 of k; ratio per junction; areas from the lips back
        A = np.zeros(ORDER); A[0] = 3.0
        for m in range(ORDER - 1): A[m + 1] = A[m] * (1 + k[m]) / (1 - k[m])
        A = np.clip(A / np.sqrt(np.prod(np.maximum(A, 1e-6)) ** (2 / ORDER)) * 3, .02, 80.)
        rows.append((float(np.sqrt(E / n)), A))             # this order: the first LPC section sits at the source end of the tube
    return rows
def main():
    mdl = C.Model(sys.argv[1]); ref_dir, out = sys.argv[2:4]; os.makedirs(out, exist_ok=True)
    texts = dict(l.strip().split('|') for l in open(ref_dir + '/sentences.txt', encoding='utf-8') if '|' in l); tot = 0; tr = 0
    for name, text in texts.items():
        ref, sr = sf.read(f'{ref_dir}/{name}.wav'); ref = ref.mean(1) if ref.ndim > 1 else ref
        rows = frames(ref, sr); f0, med = C.f0_track(ref, sr); src = C.saw_from(np.full(len(f0), med)).astype(np.float32)
        p = f'{out}/{name}.txt'
        with open(p, 'w') as o:
            o.write(f'{ORDER} 10\n')
            for g, A in rows: o.write(f'{g * 300:.4f} ' + ' '.join(f'{v:.4f}' for v in A) + '\n')
        src.tofile(f'{out}/{name}.src'); r = subprocess.run([EXE, p, f'{out}/{name}.src', f'{out}/{name}.f32'], capture_output=True, text=True)
        y = np.fromfile(f'{out}/{name}.f32', dtype=np.float32).astype(float); y = sg.lfilter(*sg.butter(6, 7800 / 24000), y); y = np.nan_to_num(y)
        y = y / max(1e-9, np.max(np.abs(y))) * .7; sf.write(f'{out}/{name}.wav', y, FS, subtype='PCM_16')
        h = C.heard(mdl, y, FS); s = C.score(h, text.lower()); s0 = C.score(C.heard(mdl, ref, sr), text.lower()); tot += s; tr += s0
        print(f'{name:14s} reference {s0:.2f}  tube {s:.2f}  | {h}', flush=True)
    print(f'MEAN reference {tr / len(texts):.2f}  tube {tot / len(texts):.2f}')
if __name__ == '__main__': main()
