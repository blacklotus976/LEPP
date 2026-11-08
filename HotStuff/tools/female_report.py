'''Is it a woman? Every number in one place, with judges that were never tuned on these sentences.
  female_report.py <out dir> [--libri <LibriSpeech folder>] [--voice bf_emma] [--render-flag ...]
These ten sentences were never used to choose any setting. Judge: tools/judge_voice.py. Words: Vosk small English.
With --libri: real women and men (LibriSpeech dev-clean, CC BY 4.0) go through the same path, guitar in.
Guitar: LEPP's GuitarStringEngine through tests/ab_render (AB_GUITAR_NOTES).
'''
import sys, os, glob, json, difflib, subprocess, tempfile, argparse, numpy as np, soundfile as sf, scipy.signal as sg
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import shape_analysis as A, judge_voice as J, voice_measures as M, make_phrase as P
from vosk import Model, KaldiRecognizer, SetLogLevel
SetLogLevel(-1)
ROOT = A.ROOT; ABR = os.path.join(os.path.dirname(ROOT), 'build', 'Release', 'ab_render.exe')
TEXTS = {'k': 'the night is young and so are we', 'l': 'i can see the stars above the city', 'm': 'hold my hand and do not let it go', 'n': 'she sells flowers by the old bridge', 'o': 'every morning i wake up next to you', 'p': 'the summer wind blows through her hair', 'q': 'nobody knows how much i miss you', 'r': 'we drove all night to reach the ocean', 's': 'your voice is the sweetest sound i know', 't': 'come back home before the rain begins'}
GUITAR = {'low strings E2-E3': '40,43,45,47,50,52,50,47,45,43,40,43,45,47,50,52@0.7', 'middle A3-E4': '57,60,62,64,62,60,57,55,57,60,64,62,60,57,57,55@0.8', 'wide run E3-C5': '52,55,57,59,62,64,67,69,72,69,67,64,62,59,57,55@0.45', 'high G4-E5': '69,72,74,76,74,72,69,67,69,72,76,74,72,69,69,67@0.8'}
def heard(model, y, sr):
    rec = KaldiRecognizer(model, 16000); z = sg.resample_poly(y, 16000, sr) if sr != 16000 else y; z = z / max(1e-6, np.max(np.abs(z))) * .8
    rec.AcceptWaveform((z * 32767).astype('<i2').tobytes()); return json.loads(rec.FinalResult())['text']
def score(a, b): return difflib.SequenceMatcher(None, a.split(), b.split()).ratio()
def guitar(out, name, notes):
    p = f'{out}/_g{abs(hash(name)) % 9999}.wav'; e = dict(os.environ); e['AB_GUITAR_NOTES'] = notes
    subprocess.run([ABR, '--guitar', p.replace('/', '\\')], capture_output=True, env=e, cwd=os.path.dirname(ABR), check=True)
    x, sr = sf.read(p); x = x.mean(1) if x.ndim > 1 else x; x = sg.resample_poly(x, 48000, sr) if sr != 48000 else x; sf.write(p, x, 48000, subtype='FLOAT'); return p
def event(d, n, x, sr, Xv, Xu):
    x = np.asarray(x, float) * (P.LEVEL / max(P.level_of(x), 1e-6)); E, v, f, _ = A.analyse(x, sr); rows = A.shapes(E, v, Xv, Xu); A.write_shapes(f'{d}/{n}.shapes', rows)
    with open(f'{d}/{n}.hot', 'w') as o: o.write(f'event {n}\n duration {len(rows) * A.STEP * 1000:.0f}\n shapes {n}.shapes\n')
    return len(rows)
def say(d, n, src, frames, flags):
    o = f'{d}/{n}_o.wav'; subprocess.run([A.EXE, f'{d}/{n}.hot', n, o, '--in', src] + P.RENDER + flags, capture_output=True, check=True); y, _ = sf.read(o); os.remove(o); return y[:int(frames * A.STEP * 48000)]
def row(label, R, W, D=None):
    r = np.mean(R, 0); return f'  {label:30s} woman {r[0]:.2f}  man {r[1]:.2f}  child {r[2]:.2f}  age {r[3]:3.0f}  words {np.mean(W) * 100:3.0f}%'
def main():
    a = argparse.ArgumentParser(); a.add_argument('out'); a.add_argument('--libri'); a.add_argument('--voice', default='bf_emma'); a.add_argument('--render-flag', action='append', default=[]); o = a.parse_args(); d = os.path.abspath(o.out).replace('\\', '/'); os.makedirs(d, exist_ok=True)
    model = Model(ROOT + '/tools/models/vosk/vosk-model-small-en-us-0.15'); flags = o.render_flag; Xv, Xu = P.larynx(flags); lines = []
    def log(s): print(s, flush=True); lines.append(s)
    src = {k: guitar(d, k, v) for k, v in GUITAR.items()}; t = np.arange(48000 * 7); src['pure sine 220 Hz'] = d + '/_sine.wav'; sf.write(src['pure sine 220 Hz'], .35 * np.sin(2 * np.pi * 220 * t / 48000), 48000, subtype='FLOAT')
    log(f'Ten sentences never used to choose any setting. Voice {o.voice} (Kokoro, text to speech) gives the shapes.\n== The voice the shapes come from, itself =='); R = []; W = []; refs = {}
    for n, tx in TEXTS.items():
        x, sr = P.kokoro_say(tx, o.voice); x = np.asarray(x, float); refs[n] = (x, sr); y16 = sg.resample_poly(x, 16000, sr); R.append(J.judge(y16)); W.append(score(heard(model, y16, 16000), tx))
    log(row(f'{o.voice} (external)', R, W)); mref = [M.measure(sg.resample_poly(refs[n][0], 16000, refs[n][1])) for n in TEXTS]
    log('== The mouth: those 10 sentences, on your note =='); L = {n: event(d, n, *refs[n], Xv, Xu) for n in TEXTS}; D2 = []
    for k, s in src.items():
        R = []; W = []; D = []
        for n, tx in TEXTS.items():
            y = say(d, n, s, L[n], flags); y16 = sg.resample_poly(y, 16000, 48000); R.append(J.judge(y16)); W.append(score(heard(model, y16, 16000), tx)); D.append(M.measure(y16))
        log(row(k, R, W)); D2.append((k, D))
    log('== Against real women ==');
    if o.libri:
        sex = {}
        for line in open(o.libri + '/SPEAKERS.TXT', encoding='utf-8'):
            if not line.startswith(';'):
                p = [q.strip() for q in line.split('|')]
                if len(p) > 2 and p[2] == 'dev-clean': sex[p[0]] = p[1]
        trans = {}
        for f in glob.glob(o.libri + '/dev-clean/*/*/*.trans.txt'):
            for l in open(f, encoding='utf-8'):
                u, v = l.strip().split(' ', 1); trans[u] = v.lower()
        g = src['middle A3-E4']
        for S, name in (('F', 'women'), ('M', 'men')):
            RA = []; WA = []; RB = []; WB = []; DA = []
            for spk in [q for q, w in sex.items() if w == S]:
                c = 0
                for f in sorted(glob.glob(f'{o.libri}/dev-clean/{spk}/*/*.flac')):
                    x, sr = sf.read(f)
                    if not 3. < len(x) / sr < 7.: continue
                    tx = trans[os.path.basename(f)[:-5]]; y16 = sg.resample_poly(x, 16000, sr); RA.append(J.judge(y16)); WA.append(score(heard(model, y16, 16000), tx)); DA.append(M.measure(y16)); n = f'r{spk}{c}'; fr = event(d, n, x, sr, Xv, Xu); y = say(d, n, g, fr, flags); z = sg.resample_poly(y, 16000, 48000); RB.append(J.judge(z)); WB.append(score(heard(model, z, 16000), tx)); c += 1
                    for e in ('.hot', '.shapes'): os.remove(f'{d}/{n}{e}')
                    if c >= 2: break
            log(row(f'real {name}: the recording', RA, WA)); log(row(f'real {name}: mouth, guitar in', RB, WB))
            if S == 'F': mreal = DA
        log('== Voice measures (real women are the target) =='); log('  ' + M.show('real women', mreal))
    log('  ' + M.show(o.voice, mref))
    for k, D in D2: log('  ' + M.show('mouth, ' + k, D))
    log('Voice 2 of the last message, for comparison: woman 0.21, man 0.13, child 0.66, age 23.')
    open(d + '/scorecard.txt', 'w', encoding='utf-8').write('\n'.join(lines) + '\n')
    for f in glob.glob(d + '/_*.wav') + glob.glob(d + '/?.hot') + glob.glob(d + '/?.shapes'): os.remove(f)
if __name__ == '__main__': main()
