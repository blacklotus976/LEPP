'''Sweep throat settings against the recogniser (no listener).
  speech_sweep.py <vosk model> <ref dir> <voice> <codebook> <out> -- "flags A" "flags B" ...
'''
import sys, subprocess, re
a = sys.argv; i = a.index('--'); base = a[1:i]; here = __file__.replace('speech_sweep', 'speech_copy')
for fl in a[i + 1:]:
    o = subprocess.run([sys.executable, here] + base + ['--fast'] + fl.split(), capture_output=True, text=True).stdout
    m = [l for l in o.splitlines() if l.startswith('MEAN')]
    print(f'{fl:50s}', m[0] if m else o[-300:], flush=True)
