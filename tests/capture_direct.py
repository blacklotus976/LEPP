"""Capture from the UGM bypassing Windows' audio engine.
python tests/capture_direct.py <seconds> <out.wav> [ks|excl] [rate]"""
import sys, numpy as np, sounddevice as sd
from scipy.io import wavfile
sec = float(sys.argv[1]); out = sys.argv[2]; mode = sys.argv[3] if len(sys.argv) > 3 else "ks"; rate = int(sys.argv[4]) if len(sys.argv) > 4 else 44100
apis = [h['name'] for h in sd.query_hostapis()]
want = "Windows WDM-KS" if mode == "ks" else "Windows WASAPI"
dev = [i for i, d in enumerate(sd.query_devices()) if d['name'].startswith('UGM192 (UGM192') and apis[d['hostapi']] == want and d['max_input_channels'] > 0][0]
extra = sd.WasapiSettings(exclusive=True) if mode == "excl" else None
print(f"capturing {sec}s from device {dev} via {want}{' exclusive' if extra else ''} at {rate} Hz, float32")
x = sd.rec(int(sec * rate), samplerate=rate, channels=2, dtype='float32', device=dev, extra_settings=extra, blocking=True)
wavfile.write(out, rate, x); print("saved", out, "peak", float(np.abs(x).max()))
