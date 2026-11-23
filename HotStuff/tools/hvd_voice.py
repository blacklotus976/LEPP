'''Read a voice from the 12 Hillenbrand words: heed hid hayed head had hod hawed hoed hood who'd hud heard.
  hvd_voice.py <dir> <name>   dir has name.wav + name.txt (phoneme log); writes dir/name.csv for hotstuff_voicefit one
Each vowel: median LPC F1 F2 F3 over the middle of the vowel.
'''
import sys, os, numpy as np, soundfile as sf
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import speech_copy as C
d, name = sys.argv[1:3]
x, sr = sf.read(f'{d}/{name}.wav'); x = x.mean(1) if x.ndim > 1 else x
log = C.read_log(f'{d}/{name}.txt'); F = C.formant_frames(x, sr); f0, med = C.f0_track(x, sr)
want = {10: 'A', 11: '{', 12: 'V', 13: 'O', 15: 'V', 21: 'E', 22: "3'", 23: 'e', 27: 'I', 28: 'i', 35: 'o', 43: 'U', 44: 'u'}
acc = {}
for i, (t, dur, c) in enumerate(log):
    if c not in want: continue
    end = log[i + 1][0] if i + 1 < len(log) else t + dur
    a, b = int((t + .3 * (end - t)) / 1000 / C.HOP), int((t + .7 * (end - t)) / 1000 / C.HOP)
    if b > a and b <= len(F): acc.setdefault(want[c], []).append(np.median(F[a:b], axis=0))
with open(f'{d}/{name}.csv', 'w') as o:
    o.write('type,speaker,vowel,dur,f0,f1,f2,f3\n')
    for v, rows in acc.items():
        m = np.median(rows, axis=0); o.write(f'w,{name},{v},200,{med:.0f},{m[0]:.0f},{m[1]:.0f},{m[2]:.0f}\n'); print(v, m.round())
print('vowels found', len(acc), 'of 12', 'f0', round(med))
