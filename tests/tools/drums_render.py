# drums_render.py -- renders the DRUMS pedal through lepp_amp.dll (silent guitar, cabinet off) and checks each drum and the click:
# every kind must sound, stay finite and sit in a sane level range. Writes a WAV of each kit to the out folder.
#   python drums_render.py <dir with lepp_amp.dll> <out dir>
import ctypes, os, sys, wave
os.environ.setdefault("LEPP_NO_AUDIO_IN", "1")   # tests never open the sound card's input (the RPM pedal's foot switch)
import numpy as np
SR = 48000
d = ctypes.CDLL(os.path.join(sys.argv[1], "lepp_amp.dll")); out = sys.argv[2]
d.lepp_amp_create.restype = ctypes.c_void_p; d.lepp_amp_create.argtypes = [ctypes.c_char_p, ctypes.c_int]
d.lepp_amp_process.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_float), ctypes.c_int]; d.lepp_amp_destroy.argtypes = [ctypes.c_void_p]
def render(kv, secs):
    kv = dict(kv); kv.update({"cabinet_on": "0", "drums_bypass": "1"})
    a = d.lepp_amp_create(";".join(f"{k}={v}" for k, v in kv.items()).encode(), SR)
    n = int(secs * SR); st = np.zeros(2 * n, np.float32); B = 256
    for at in range(0, n - B + 1, B): d.lepp_amp_process(a, st[2 * at:].ctypes.data_as(ctypes.POINTER(ctypes.c_float)), B)
    d.lepp_amp_destroy(a); return st.reshape(-1, 2)
def wav(name, y):
    y = np.clip(y, -1, 1); w = wave.open(os.path.join(out, name), "wb"); w.setnchannels(2); w.setsampwidth(2); w.setframerate(SR)
    w.writeframes((y * 32767).astype("<i2").tobytes()); w.close()
names = ["", "KICK", "SNARE", "RIMSHOT", "SIDE STICK", "HIGH TOM", "MID TOM", "FLOOR TOM", "HAT CLOSED", "HAT PEDAL", "HAT OPEN", "CRASH", "RIDE", "RIDE BELL", "COWBELL", "CLAP"]
notes = [60, 31, 55, 55, 60, 50, 45, 40, 67, 67, 67, 65, 62, 74, 73, 60]
bad = 0
for k in range(1, 16):   # each kind alone: one hit a bar of 4 at 60 bpm
    y = render({"drums_bpm": 60, "drums_grid": 4, "drum1_kind": k, "drum1_note": notes[k], "drum1_hits": 1, "drum1_pat": 0}, 2.0)
    pk = float(np.max(np.abs(y))); ok = np.all(np.isfinite(y)) and 0.02 < pk < 1.5
    bad += 0 if ok else 1
    print(f"{names[k]:11s} peak {pk:5.2f}  {'ok' if ok else 'BAD'}")
# a rock beat: kick 1+3, snare 2+4, closed hats on every step (grid 8 at 220 bpm = eighths at 110), click with an accent on one
rock = {"drums_bpm": 220, "drums_grid": 8, "drums_click": 1, "drums_click_hits": 1, "drums_click_pat": 0,
        "drum1_kind": 1, "drum1_note": 31, "drum1_hits": 2, "drum1_pat": 0,
        "drum2_kind": 2, "drum2_note": 55, "drum2_hits": 2, "drum2_pat": 1,
        "drum3_kind": 8, "drum3_note": 67, "drum3_hits": 8, "drum3_pat": 0, "drum3_level": 0.7}
y = render(rock, 6.0); wav("rock_beat.wav", y); print("rock beat peak", round(float(np.max(np.abs(y))), 2))
six = {"drums_bpm": 110, "drums_grid": 6, "drums_click": 1, "drums_click_hits": 2, "drums_click_pat": 0, "drum1_kind": 1, "drum1_hits": 3, "drum1_pat": 0}
wav("six_grid_click.wav", render(six, 6.0))
print(f"{bad} bad")
sys.exit(1 if bad else 0)
