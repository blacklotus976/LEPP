'''Score the words path: the recogniser on make_phrase events, with any base tone.
  phrase_check.py <vosk model> <ref dir> <out dir> <scale> <base: tone|guitar|sine|both> [render flags...]
'''
import sys, os, numpy as np, soundfile as sf, scipy.signal as sg, subprocess
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import speech_copy as C, make_phrase as M, validate_voice as V
ROOT = M.ROOT; FS = 48000
def main():
    mdl = C.Model(sys.argv[1]); ref_dir, out, scale, base = sys.argv[2:6]; scale = float(scale); flags = sys.argv[6:]; os.makedirs(out, exist_ok=True)
    texts = dict(l.strip().split('|') for l in open(ref_dir + '/sentences.txt', encoding='utf-8') if '|' in l)
    g, gsr = sf.read(ROOT + '/renders/guitar/melody.wav'); g = g.mean(1) if g.ndim > 1 else g
    if gsr != FS: g = sg.resample_poly(g, FS, gsr)
    sf.write(out + '/_g.wav', g, FS, subtype='FLOAT'); t = np.arange(FS * 5); sf.write(out + '/_sine.wav', .35 * np.sin(2 * np.pi * 220 * t / FS), FS, subtype='FLOAT')
    tot = {}; n = 0
    for name, text in texts.items():
        ref, sr = sf.read(f'{ref_dir}/{name}.wav'); ref = ref.mean(1) if ref.ndim > 1 else ref; log = C.read_log(f'{ref_dir}/{name}.txt')
        M.make(name, None, ref, sr, log, out, 'x', ROOT + '/assets/voices/mean_w.cb', scale)
        f0, med = C.f0_track(ref, sr); sf.write(f'{out}/_{name}_flat.wav', C.saw_from(np.full(len(f0), med)), FS, subtype='FLOAT')
        row = []
        for tag, src in (('tone', f'{out}/_{name}_flat.wav'), ('sine', out + '/_sine.wav'), ('guitar', out + '/_g.wav')):
            o = f'{out}/{name}_{tag}.wav'
            p = subprocess.run([ROOT + '/build/Release/hotstuff_render.exe', f'{out}/{name}.hot', name, o, '--in', src, '--mode', 'B', '--glottis', '--voice', ROOT + '/assets/voices/mean_w.voice', '--char', '1', '--top', '12000', '--no-natural-timing'] + flags, capture_output=True, text=True)
            y, _ = sf.read(o); h = C.heard(mdl, y, FS); s = C.score(h, text.lower()); tot[tag] = tot.get(tag, 0) + s; row.append(f'{tag} {s:.2f} [{h}]')
            i, _ = sf.read(src); m = min(len(y), len(i)); tot[tag + '_peak'] = max(tot.get(tag + '_peak', 0), float(np.max(np.abs(y))))
        n += 1; print(f'{name:13s} ' + ' '.join(row), flush=True)
    print('MEAN ' + ' '.join(f'{k}={v / n:.2f}' for k, v in tot.items() if 'peak' not in k) + ' | peaks ' + ' '.join(f'{k}={v:.2f}' for k, v in tot.items() if 'peak' in k))
if __name__ == '__main__': main()
