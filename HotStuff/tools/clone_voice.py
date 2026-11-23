'''Fit a mouth to a person, from one recording.
  clone_voice.py <recording> <name> [--words 12]
Read these 12 words, in this order, with a short pause between them, in your normal voice:
    heed  hid  hayed  head  had  hod  hawed  hoed  hood  who'd  hud  heard
(the same words Hillenbrand et al. 1995 measured). Any format soundfile reads; WhatsApp .ogg works.
Each word's vowel is measured (F1 F2 F3), hotstuff_voicefit finds the anatomy and the mouth shape for
each vowel, and assets/voices/<name>.voice appears: pick it under "voice" in the plugin.
'''
import sys, os, subprocess, numpy as np, soundfile as sf, scipy.signal as sg
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import speech_copy as C
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ORDER = ['i', 'I', 'e', 'E', '{', 'A', 'O', 'o', 'U', 'u', 'V', "3'"]
def words(x, sr, n=12):
    h = int(.01 * sr); e = np.array([np.sqrt(np.mean(x[i:i + h] ** 2)) for i in range(0, len(x) - h, h)])
    e = sg.medfilt(e, 5); db = 20 * np.log10(e + 1e-7); floor = np.percentile(db, 10); peak = np.percentile(db, 98)
    on = db > floor + .35 * (peak - floor)
    out = []; i = 0
    while i < len(on):
        if on[i]:
            j = i
            while j < len(on) and on[j]: j += 1
            out.append((i, j)); i = j
        else: i += 1
    # join pieces of one word split by a stop; keep the n longest separated runs
    merged = []
    for a, b in out:
        if merged and a - merged[-1][1] < 12: merged[-1] = (merged[-1][0], b)
        else: merged.append((a, b))
    merged = [m for m in merged if m[1] - m[0] >= 8]
    if len(merged) > n: merged = sorted(sorted(merged, key=lambda m: m[0] - m[1])[:n])
    return merged, e, h
def main():
    path, name = sys.argv[1:3]
    x, sr = sf.read(path); x = x.mean(1) if x.ndim > 1 else x; x = x / max(1e-6, np.max(np.abs(x)))
    w, e, h = words(x, sr)
    if len(w) != 12: print(f'found {len(w)} words, need 12: read them with a clear pause between each'); sys.exit(1)
    F = C.formant_frames(x, sr); f0, med = C.f0_track(x, sr); rows = []
    for v, (a, b) in zip(ORDER, w):
        # the vowel: the loud middle of the word
        seg = e[a:b]; top = np.where(seg > .6 * seg.max())[0]; a2, b2 = a + top[0], a + top[-1] + 1; m = (a2 + b2) // 2; d = max(2, (b2 - a2) // 4)
        fa, fb = int((m - d) * .01 / C.HOP), int((m + d) * .01 / C.HOP); r = np.median(F[fa:fb], axis=0); rows.append((v, r)); print(f'{v:3s} {r[0]:5.0f} {r[1]:5.0f} {r[2]:5.0f}')
    csv = ROOT + f'/assets/voices/{name}.csv'
    with open(csv, 'w') as o:
        o.write('type,speaker,vowel,dur,f0,f1,f2,f3\n')
        for v, r in rows: o.write(f'u,{name},{v},200,{med:.0f},{r[0]:.0f},{r[1]:.0f},{r[2]:.0f}\n')
    out = subprocess.run([ROOT + '/build/Release/hotstuff_voicefit.exe', 'one', csv, ROOT + f'/assets/voices/{name}.voice'], capture_output=True, text=True).stdout
    print(out.splitlines()[0] if out else 'fit failed'); print(f'your voice sits near {med:.0f} Hz; the voice profile is assets/voices/{name}.voice')
if __name__ == '__main__': main()
