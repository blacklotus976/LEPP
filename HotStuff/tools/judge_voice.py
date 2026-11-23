'''An independent judge: does this audio sound like a woman, a man or a child, and how old?
  judge_voice.py <wav or folder> ...
Model: audEERING wav2vec2 age/gender, 6 layers (Burkhardt et al. 2023, CC BY-NC-SA 4.0, for testing only,
never shipped): zenodo.org/records/7761387, w2v2-L-robust-6-age-gender.25c844af-1.1.1.zip. Unzip it into
tools/models/judge or point HOTSTUFF_JUDGE at the folder. pip install onnxruntime soundfile scipy.
On LibriSpeech dev-clean it gets 20 of 20 real women right (mean 0.97) and 18 of 20 real men.
It hears gender and age, not beauty, and it was never used to train anything here: only to choose settings.
'''
import os, sys, glob, numpy as np, soundfile as sf, scipy.signal as sg, onnxruntime as ort
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
_s = None
def session():
    global _s
    if _s is None:
        o = ort.SessionOptions(); o.intra_op_num_threads = 4; o.log_severity_level = 3
        _s = ort.InferenceSession(os.environ.get('HOTSTUFF_JUDGE', ROOT + '/tools/models/judge') + '/model.onnx', o, providers=['CPUExecutionProvider'])
    return _s
def load(p):
    x, sr = sf.read(p); x = x.mean(1) if x.ndim > 1 else x
    return (sg.resample_poly(x, 16000, sr) if sr != 16000 else x).astype(np.float32)
def trim(x, keep=.02):
    h = 160; e = np.array([np.sqrt(np.mean(x[i:i + h] ** 2)) for i in range(0, max(1, len(x) - h), h)]); on = np.where(e > e.max() * keep)[0]
    return x[on[0] * h:(on[-1] + 2) * h] if len(on) else x
def judge(x):
    '''x at 16 kHz -> P(woman), P(man), P(child), age in years.'''
    x = trim(np.asarray(x, np.float32))[:16000 * 12]; x = (x - x.mean()) / max(x.std(), 1e-7); s = session(); i = s.get_inputs()[0]
    out = {o.name: v for o, v in zip(s.get_outputs(), s.run(None, {i.name: x[None, :] if len(i.shape) == 2 else x[None, None, :]}))}
    g = out['logits_gender'][0]; p = np.exp(g - g.max()); p /= p.sum(); return float(p[0]), float(p[1]), float(p[2]), float(out['logits_age'][0, 0] * 100)
def main():
    files = []
    for a in sys.argv[1:]: files += sorted(glob.glob(a + '/*.wav')) if os.path.isdir(a) else glob.glob(a)
    R = []
    for f in files:
        r = judge(load(f)); R.append(r); print(f'{os.path.basename(f):44s} woman {r[0]:.2f}  man {r[1]:.2f}  child {r[2]:.2f}  age {r[3]:3.0f}')
    if R: R = np.array(R); print(f'{"MEAN":44s} woman {R[:, 0].mean():.2f}  man {R[:, 1].mean():.2f}  child {R[:, 2].mean():.2f}  age {R[:, 3].mean():3.0f}')
if __name__ == '__main__': main()
