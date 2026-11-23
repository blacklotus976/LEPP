'''Turn speech into words the mouth can say: any recording, or text through a speech voice.
  make_phrase.py <name> --text "I love you baby"   [--tts kokoro:af_heart | sapi:"Microsoft Zira Desktop"]
  make_phrase.py <name> --wav my_voice_message.ogg [--formants 1.0]
Writes events/phrases/<name>.hot (plus .shapes and .trk). In the plugin, load it under Events.
Every 5 ms of speech becomes a tube shape and a strength, knowing what our own larynx emits
(shape_analysis.py). Your guitar then gives the note. --formants scales the tube's resonances:
above 1 a smaller mouth, below 1 a bigger one.
The 3D mouth follows the same speech: the closest mouth shape to each frame's formants.
Kokoro voices (Apache 2.0): pip install kokoro-onnx, and put kokoro-v1.0.onnx and voices-v1.0.bin
in tools/models/kokoro or point HOTSTUFF_KOKORO at them (github.com/thewh1teagle/kokoro-onnx).
'''
import sys, os, argparse, subprocess, tempfile, numpy as np, soundfile as sf, scipy.signal as sg
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import speech_copy as C, shape_analysis as A
ROOT = A.ROOT; LEVEL = .12; PEAK = .72
VOICE_FILE = ROOT + '/assets/voices/mean_w.voice'
RENDER = ['--mode', 'B', '--voice', VOICE_FILE, '--char', '1', '--top', '12000', '--no-natural-timing']
_cal = {}
def larynx(flags=()):
    '''What the larynx emits, measured once per run.'''
    key = tuple(flags)
    if key not in _cal:
        with tempfile.TemporaryDirectory() as d: _cal[key] = A.calibrate(d, list(flags) + ['--voice', VOICE_FILE])
    return _cal[key]
def level_of(x):
    h = 160; e = np.array([np.sqrt(np.mean(x[i:i + h] ** 2)) for i in range(0, max(1, len(x) - h), h)]); a = e > e.max() * .1
    return np.sqrt(np.mean(e[a] ** 2)) if a.any() else 1.
def make(name, wav, x, sr, log, out, voice, cbf, scale, flags=()):
    x = np.asarray(x, float) * (LEVEL / max(level_of(x), 1e-6)); Xv, Xu = larynx(flags)
    E, v, f, x24 = A.analyse(x, sr, scale); rows = A.shapes(E, v, Xv, Xu); dur = len(rows) * A.STEP * 1000
    A.write_shapes(f'{out}/{name}.shapes', rows)
    F = C.formant_frames(x, sr); n = len(F); phon = None
    if log:
        segs = C.segments(log, 1000 * len(x) / sr); keep = np.zeros(n, bool); at = 0.
        for pn, d in segs:
            a, b = int(at / 1000 / C.HOP), int((at + d) / 1000 / C.HOP); at += d
            if pn in C.OPEN: keep[a:b] = True
        t = np.arange(n)
        if keep.any():
            for k in range(3): F[:, k] = np.interp(t, t[keep], F[keep, k])
        phon = ' '.join(f'{p}:{d:.0f}' for p, d in segs)
    cb = np.fromfile(cbf, dtype=np.float32).reshape(-1, 3 + C.ART); P = C.invert(F * scale, cb[:, :3].astype(float), cb[:, 3:].astype(float))
    C.write_track(f'{out}/{name}.trk', np.zeros(n), P)
    with open(f'{out}/{name}.hot', 'w') as o:
        o.write(f'event {name}\n duration {dur:.0f}\n')
        if phon: o.write(f' phonemes {phon}\n')
        o.write(f' track {name}.trk\n shapes {name}.shapes\n')
    # Keep the loudest moment under the limiter, whatever the note.
    t = np.arange(int((dur / 1000 + 1) * 48000)); src = f'{out}/_{name}_lvl.wav'; test = f'{out}/_{name}_lvl_out.wav'; sf.write(src, .35 * (2 * ((t * 220 / 48000) % 1) - 1), 48000, subtype='FLOAT')
    subprocess.run([A.EXE, f'{out}/{name}.hot', name, test, '--in', src] + RENDER + list(flags), capture_output=True, check=True)
    y, _ = sf.read(test); pk = np.max(np.abs(y[:int(dur / 1000 * 48000)]))
    if pk > PEAK: A.write_shapes(f'{out}/{name}.shapes', rows, PEAK / pk)
    for p in (src, test): os.remove(p)
    return dur
def kokoro_say(text, voice, speed=1.):
    from kokoro_onnx import Kokoro
    d = os.environ.get('HOTSTUFF_KOKORO', ROOT + '/tools/models/kokoro'); k = Kokoro(d + '/kokoro-v1.0.onnx', d + '/voices-v1.0.bin')
    return k.create(text, voice=voice, speed=speed, lang='en-gb' if voice[0] == 'b' else 'en-us')
def sapi_say(name, text, voice, out):
    d = out + '/_tts'; os.makedirs(d, exist_ok=True); open(d + '/sentences.txt', 'w', encoding='utf-8').write(f'{name}|{text}\n')
    subprocess.run([os.path.join(os.environ.get('SystemRoot', 'C:/Windows'), 'System32/WindowsPowerShell/v1.0/powershell.exe'), '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', ROOT + '/tools/tts_reference.ps1', d.replace('/', '\\'), voice], check=True, capture_output=True)
    x, sr = sf.read(f'{d}/{name}.wav'); return x, sr, C.read_log(f'{d}/{name}.txt')
def say(name, text, tts, out):
    kind, _, who = tts.partition(':')
    if kind == 'kokoro': x, sr = kokoro_say(text, who or 'af_heart'); return np.asarray(x, float), sr, None
    return sapi_say(name, text, who or 'Microsoft Zira Desktop', out)
def main():
    a = argparse.ArgumentParser(); a.add_argument('name'); a.add_argument('--text'); a.add_argument('--wav'); a.add_argument('--tts', default='kokoro:af_heart'); a.add_argument('--formants', type=float, default=1.0)
    a.add_argument('--codebook', default=ROOT + '/assets/voices/mean_w.cb'); a.add_argument('--out', default=ROOT + '/events/phrases'); o = a.parse_args(); os.makedirs(o.out, exist_ok=True)
    if o.text: x, sr, log = say(o.name, o.text, o.tts, o.out)
    else:
        x, sr = sf.read(o.wav); x = x.mean(1) if x.ndim > 1 else x; log = None
    print('wrote', o.name, round(make(o.name, o.wav, x, sr, log, o.out, o.tts, o.codebook, o.formants)), 'ms')
if __name__ == '__main__': main()
