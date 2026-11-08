'''Every number in one place, no listener needed.
  final_report.py <vosk model> <h95.csv> <out dir>
'''
import sys, os, json, numpy as np, soundfile as sf, scipy.signal as sg, subprocess, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import speech_copy as C, make_phrase as M, validate_voice as V, validate_audio as A
ROOT = M.ROOT; FS = 48000
def main():
    mdl = C.Model(sys.argv[1]); h95, out = sys.argv[2:4]; os.makedirs(out, exist_ok=True); ref_dir = sys.argv[4] if len(sys.argv) > 4 else ROOT + '/renders/phys/ref'; scale = float(sys.argv[5]) if len(sys.argv) > 5 else 1.08; flags = sys.argv[6:]
    print('== Vowels in real audio, through the whole engine (independent LPC) ==')
    for w, name in (('w', 'woman'), ('m', 'man'), ('g', 'girl'), ('b', 'boy')):
        tg = A.targets(w, h95); import io, contextlib
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf): e, hit, n = A.vowel_check(ROOT + f'/assets/voices/mean_{w}.voice', tg, out + '/val', [])
        print(f'  {name:6s} {100 - e:.1f}% formant accuracy, {hit}/{n} vowels heard as themselves')
    print('== Words: speech recogniser, same sentences, word match ==')
    texts = dict(l.strip().split('|') for l in open(ref_dir + '/sentences.txt', encoding='utf-8') if '|' in l)
    g, gsr = sf.read(ROOT + '/renders/guitar/melody.wav'); g = g.mean(1) if g.ndim > 1 else g
    if gsr != FS: g = sg.resample_poly(g, FS, gsr)
    sf.write(out + '/_g.wav', g, FS, subtype='FLOAT'); t = np.arange(FS * 5); sf.write(out + '/_sine.wav', .35 * np.sin(2 * np.pi * 220 * t / FS), FS, subtype='FLOAT')
    tot = {}; pitch = []; lt = []; ltr = []; peaks = {}
    for name, text in texts.items():
        ref, sr = sf.read(f'{ref_dir}/{name}.wav'); ref = ref.mean(1) if ref.ndim > 1 else ref; log = C.read_log(f'{ref_dir}/{name}.txt')
        tot['real voice'] = tot.get('real voice', 0) + C.score(C.heard(mdl, ref, sr).lower(), text.lower())
        M.make(name, None, ref, sr, log, out, 'x', ROOT + '/assets/voices/mean_w.cb', scale)
        f0, med = C.f0_track(ref, sr); sf.write(f'{out}/_{name}_flat.wav', C.saw_from(np.full(len(f0), med)), FS, subtype='FLOAT')
        show = []
        for tag, src in (('flat tone', f'{out}/_{name}_flat.wav'), ('pure sine', out + '/_sine.wav'), ('guitar', out + '/_g.wav')):
            o = f'{out}/{name}_{tag.replace(" ", "_")}.wav'
            subprocess.run([ROOT + '/build/Release/hotstuff_render.exe', f'{out}/{name}.hot', name, o, '--in', src, '--mode', 'B', '--voice', ROOT + '/assets/voices/mean_w.voice', '--char', '1', '--top', '12000', '--no-natural-timing'] + flags, capture_output=True, check=True)
            y, _ = sf.read(o); hh = C.heard(mdl, y, FS); s = C.score(hh, text.lower()); show.append(f'{tag}: {hh}'); tot[tag] = tot.get(tag, 0) + s; peaks[tag] = max(peaks.get(tag, 0), float(np.max(np.abs(y))))
            if tag == 'guitar':
                i, _ = sf.read(src); m = min(len(y), len(i)); fi, fy = V.f0track(i[:m], FS), V.f0track(y[:m], FS); ok = (fi > 0) & (fy > 0); pitch += list(np.abs(1200 * np.log2(fy[ok] / fi[ok])))
            if tag == 'flat tone': lt.append(A.ltas(y, FS)); ltr.append(A.ltas(ref, sr))
    print('  last line heard:', show)
    for k, v in tot.items(): print(f'  {k:11s} {v / len(texts) * 100:3.0f}%   (peak {peaks.get(k, 0):.2f})')
    print(f'  guitar pitch kept: median {np.median(pitch):.1f} cents off')
    L, R = np.mean(lt, 0), np.mean(ltr, 0); print('== Brightness: bands 125 250 500 1k 2k 3k 4k 5.5k Hz, dB ==\n  real ', np.round(R).astype(int).tolist(), '\n  mouth', np.round(L).astype(int).tolist(), f'\n  mean difference {np.mean(np.abs(L - R)[1:]):.1f} dB above 250 Hz')
    print('== Real people (Hillenbrand 1995, tube fit) ==')
    import csv
    rows = list(csv.DictReader(open(ROOT + '/renders/phys/talkers/talkers.csv'))); best = {r['id']: float(r['mean_err']) for r in rows}
    p2 = ROOT + '/renders/phys/talkers2/talkers.csv'
    if os.path.exists(p2):
        for r in csv.DictReader(open(p2)): best[r['id']] = min(best[r['id']], float(r['mean_err']))
    e = np.array(list(best.values())); print(f'  {len(e)} talkers: mean {100 - e.mean():.1f}%, median {100 - np.median(e):.1f}%, worst {100 - e.max():.1f}%, at or above 95%: {(e <= 5).sum()} of {len(e)}')
if __name__ == '__main__': main()
