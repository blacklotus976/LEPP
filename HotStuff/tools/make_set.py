'''Build the ready-to-play set: events/sing.hot = spoken lines (shape tracks) + the mouth effects.
  make_set.py [--tts kokoro:bf_emma] [--formants 1.0]
'''
import os, re, sys, subprocess, shutil
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LINES = [('hello', 'hello how are you'), ('love', 'I love you baby'), ('van_halen', 'I want Van Halen'), ('sing_song', 'sing a song for me tonight'),
         ('come_dance', 'come on and dance with me'), ('fire', 'you set my heart on fire'), ('morning', 'good morning everybody'), ('count', 'one two three four five'),
         ('oh_yeah', 'oh yeah baby'), ('kiss_me', 'kiss me now'), ('rock', 'rock and roll all night'), ('wild', 'wild wild woman')]
arg = lambda name, default: sys.argv[sys.argv.index(name) + 1] if name in sys.argv else default
scale = arg('--formants', '1.0'); tts = arg('--tts', 'kokoro:bf_emma')
out = ROOT + '/events/phrases'; os.makedirs(out, exist_ok=True)
parts = ['# The ready set. One pedal press = the next line. The notes are yours: the words come from the tube shapes.\n\n']
for name, text in LINES:
    subprocess.run([sys.executable, ROOT + '/tools/make_phrase.py', name, '--text', text, '--tts', tts, '--formants', scale], check=True)
    body = open(f'{out}/{name}.hot').read()
    parts.append(re.sub(r'^( (?:track|shapes) )', r'\1phrases/', body, flags=re.M) + '\n')
parts.append(open(ROOT + '/events/mouth_effects.hot').read())
open(ROOT + '/events/sing.hot', 'w').write(''.join(parts))
shutil.rmtree(out + '/_tts', ignore_errors=True)
print('events/sing.hot:', len(LINES), 'lines + effects')
