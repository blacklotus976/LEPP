# amp_knob_zipper.py -- turning a knob WHILE playing: does the amp click or zipper? A held chord plays; one knob sweeps end to end in
# 1 s in 40 steps (a hand on a knob, as the screen sends it). The sweep's output is compared with the same sweep done smoothly offline:
# what is left above 6 kHz, in short windows, beyond the smooth version is the click/zipper energy. Worst window reported, dB under the signal.
#   python amp_knob_zipper.py <dll dir>
import ctypes, os, sys, numpy as np
os.environ.setdefault("LEPP_NO_AUDIO_IN", "1")   # tests never open the sound card's input (the RPM pedal's foot switch)
sys.path.insert(0, os.path.dirname(__file__)); import amp_basics_check as A
SR = 48000; B = 256
KN = { "drive": (1, 9), "master": (2, 8), "bass": (0, 10), "mid": (0, 10), "treble": (0, 10), "presence": (0, 10), "resonance": (0, 10),
       "tight": (0, 10), "sag": (0, 1), "preamp_stages": (1, 5), "tube_type": (0, 4), "mic_pos": (0, 1), "mic_dist": (1, 30), "cab_speaker": (0, 11),
       "room": (0, 1), "output_volume": (0.5, 2), "input_trim": (-6, 6), "cut": (0, 10), "scoop": (0, 10), "power_bias": (0.2, 0.8) }
def hp(y):   # 4th-order-ish high-pass at 6 kHz: a difference of two one-pole lowpasses is enough to see clicks
    a = np.exp(-2 * np.pi * 6000 / SR); z = 0.0; lo = np.empty_like(y)
    for i, v in enumerate(y): z = (1 - a) * v + a * z; lo[i] = z
    h = y - lo; z = 0.0
    for i, v in enumerate(h): z = (1 - a) * v + a * z; lo[i] = z
    return h - lo
def sweep(amp, base, k, lo, hi, x, steps):
    d = amp.d; a = d.lepp_amp_create(";".join(f"{q}={v}" for q, v in {**base, k: lo}.items()).encode(), SR)
    st = np.zeros(2 * len(x), np.float32); st[0::2] = x; st[1::2] = x; n = len(x) // B; t0, t1 = n // 4, n // 4 + SR // B
    for b in range(n):
        if t0 <= b < t1 and steps:
            j = (b - t0) * steps // (t1 - t0)
            if (b - t0) * steps % (t1 - t0) < steps or True: d.lepp_amp_apply(a, f"{k}={lo + (hi - lo) * j / max(1, steps - 1)}".encode())
        d.lepp_amp_process(a, st[2 * B * b:].ctypes.data_as(ctypes.POINTER(ctypes.c_float)), B)
    d.lepp_amp_destroy(a); return st[0::2].astype(float), t0 * B, t1 * B
def spikes(y, s0, s1):   # the worst short burst of treble against the treble around it (a click is a burst; a fade is not)
    h = hp(y)[s0:s1 + SR // 10]; w = 96; e = np.array([np.mean(h[i:i + w] ** 2) for i in range(0, len(h) - w, w)]) + 1e-20
    r = [e[i] / np.median(e[max(0, i - 12):i + 13]) for i in range(len(e))]
    return 10 * np.log10(max(r))
def main():
    amp = A.Amp(sys.argv[1]); t = np.arange(3 * SR) / SR
    x = 0.12 * sum(np.sin(2 * np.pi * f * t + i) for i, f in enumerate((110, 164.8, 220, 277.2)))   # a held A chord
    if "new" in sys.argv[2:]:   # (2026-12-16) the keys of 12-15 / 12-16, each in a setting where it acts (python amp_knob_zipper.py <dll> new)
        NEW = {"stack_morph": ((0, 1), {"tone_stack": "0", "stack_model": "0", "stack_to": "1"}), "treb_taper": ((0, 1), {"treble": "3"}),
               "load_q": ((-1, 1), {"power_model": "1", "spk_load": "1", "master": "9"}), "stage_hp": ((10, 80), {"tight": "0"}),
               "xfmr_hyst": ((0, 1), {"power_model": "1", "xfmr_drive": "0.8", "master": "9"})}
        runs = [(dict(b0, **en), {k: lh}) for b0 in ({}, {"drive": "7"}) for k, (lh, en) in NEW.items()]
    else:
        runs = [(b0, KN) for b0 in ({}, {"drive": "7"})]
    for base, table in runs:
        print("== amp", base or "fresh")
        for k, (lo, hi) in table.items():   # the same sweep in 375 fine steps is the sound itself changing; what 40 hand-sized steps add is the click
            y, s0, s1 = sweep(amp, base, k, lo, hi, x, 40); yf, _, _ = sweep(amp, base, k, lo, hi, x, 375); r = spikes(y, s0, s1) - spikes(yf, s0, s1)
            print("   %-15s treble bursts beyond a smooth turn %+5.1f dB  %s" % (k, r, "CLICKS" if r > 4 else ""), flush=True)
if __name__ == "__main__": main()
