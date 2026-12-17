# make_drum_kits.py -- writes the two Hot for Teacher drum kits (the intro as a written song from the MIDI; the engine) and renders them.
#   python make_drum_kits.py <midi of the song> <dir with lepp_amp.dll> <presets dir> <render dir>
import ctypes, json, os, sys, wave
os.environ.setdefault("LEPP_NO_AUDIO_IN", "1")   # tests never open the sound card's input (the RPM pedal's foot switch)
import mido, numpy as np
midi, dlldir, pdir, rdir = sys.argv[1:5]
SR = 48000
# the WIP file's drum track, beats 0..139 (the guitar comes in at 139): triplets, 12 steps a bar of 4
m = mido.MidiFile(midi, clip=True); tpb = m.ticks_per_beat
BARS, GRID = 35, 12
slots = {   # note -> (slot, kind, drum note, level, decay, tone, snap)
    32: (1, 9, 66, 0.55, 1.0, 0.0, 1.0),    # the count-in: pedal hat on the quarters
    41: (2, 7, 45, 1.0, 0.6, 0.15, 1.5),    # floor tom: the solo
    36: (3, 1, 36, 1.0, 0.3, 0.2, 1.9),   # kick: tight, the beater up front
    45: (4, 6, 50, 0.9, 0.6, 0.15, 1.5),     # rack tom
    40: (5, 2, 57, 0.9, 0.8, 0.15, 1.5),    # snare
    53: (6, 13, 74, 0.45, 0.35, -0.1, 1.0),    # ride bell
    52: (7, 11, 64, 0.7, 0.9, 0.0, 1.0),    # crash
}
seq = {s[0]: [0] * 32 for s in slots.values()}
tk = 0
for e in m.tracks[1]:
    tk += e.time
    if e.type == "note_on" and e.velocity and e.note in slots:
        st = round(tk / (tpb / 3))
        if st >= BARS * GRID: continue
        sl = slots[e.note][0]; seq[sl][st // 24] |= 1 << (st % 24)
kit = {"drums_bypass": "1", "drums_bpm": "240", "drums_grid": str(GRID), "drums_div": "3", "drums_level": "0.6", "drums_click": "0",
       "drums_revs": "0", "drums_room": "0.35", "drums_punch": "0.35", "drums_bars": str(BARS), "drums_exhaust": "0"}
for n in range(1, 9):
    kit.update({f"drum{n}_kind": "0", f"drum{n}_note": "60", f"drum{n}_hits": "0", f"drum{n}_pat": "0", f"drum{n}_level": "1",
                f"drum{n}_decay": "1", f"drum{n}_tone": "0", f"drum{n}_snap": "1"})
    for k in range(32): kit[f"drum{n}_s{k}"] = "0"
for note, (sl, kind, dn, lv, dc, tn, sn) in slots.items():
    kit.update({f"drum{sl}_kind": str(kind), f"drum{sl}_note": str(dn), f"drum{sl}_level": str(lv),
                f"drum{sl}_decay": str(dc), f"drum{sl}_tone": str(tn), f"drum{sl}_snap": str(sn)})
    for k, w in enumerate(seq[sl]): kit[f"drum{sl}_s{k}"] = str(w)
# the engine: the old kit, the snare now the exhaust (it pops as the revs fall), tighter and punchier drums
eng_p = os.path.join(pdir, "Engine take-off (inspired by Hot for Teacher).json")
eng = json.load(open(eng_p))
eng.update({"drums_level": "0.55", "drums_room": "0.3", "drums_punch": "0.35", "drums_bars": "0", "drums_exhaust": "7", "drum7_level": "1.0", "drum7_tone": "-0.15", "drum7_snap": "0.9", "drum7_decay": "0.5", "drum7_note": "45", "drum1_note": "35", "drum5_note": "31", "drum2_note": "44", "drum3_note": "49", "drum4_note": "54"})
for n, (dc, tn, sn) in {1: (0.35, 0.15, 1.8), 2: (0.7, 0.1, 1.4), 3: (0.7, 0.1, 1.4), 4: (0.7, 0.1, 1.4), 5: (0.7, 0.0, 1.2), 6: (1, 0, 1), 8: (1, 0, 1)}.items():
    eng.update({f"drum{n}_decay": str(dc), f"drum{n}_tone": str(tn), f"drum{n}_snap": str(sn)})
hft_p = os.path.join(pdir, "Inspired by Hot for Teacher intro (loop).json")
json.dump(kit, open(hft_p, "w"), indent=2); json.dump(eng, open(eng_p, "w"), indent=2)
d = ctypes.CDLL(os.path.join(dlldir, "lepp_amp.dll"))
d.lepp_amp_create.restype = ctypes.c_void_p; d.lepp_amp_create.argtypes = [ctypes.c_char_p, ctypes.c_int]
d.lepp_amp_process.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_float), ctypes.c_int]; d.lepp_amp_destroy.argtypes = [ctypes.c_void_p]
def render(kv, secs, name):
    kv = dict(kv); kv.update({"cabinet_on": "0", "drums_bypass": "1"})
    a = d.lepp_amp_create(";".join(f"{k}={v}" for k, v in kv.items()).encode(), SR)
    n = int(secs * SR); st = np.zeros(2 * n, np.float32); B = 256
    for at in range(0, n - B + 1, B): d.lepp_amp_process(a, st[2 * at:].ctypes.data_as(ctypes.POINTER(ctypes.c_float)), B)
    d.lepp_amp_destroy(a); y = st.reshape(-1, 2)
    pk = float(np.max(np.abs(y))); y = y * (0.9 / pk) if pk > 0 else y   # listening copies: peaks at -1 dB
    w = wave.open(os.path.join(rdir, name), "wb"); w.setnchannels(2); w.setsampwidth(2); w.setframerate(SR)
    w.writeframes((np.clip(y, -1, 1) * 32767).astype("<i2").tobytes()); w.close()
    print(name, "peak", round(pk, 2), "finite", bool(np.all(np.isfinite(y))))
render(kit, 140 / 4 * 4 * 60 / 240 + 6, "hft.wav")   # the whole intro once, then it loops
render(eng, 30, "eng.wav")
print("hits per drum:", {sl: sum(bin(w).count("1") for w in v) for sl, v in seq.items()})
