# dead_knobs.py -- is any amp or cabinet control dead? Every control of the amp head (BASIC, ADVANCED, VOICING) and the cabinet
# (main and CAB+) is turned from its lowest to its highest value, in the setup where it is meant to work (its CONTEXT: mic 2 on for the
# mic 2 controls, an IR loaded for the IR controls, the voiced stages on for the voicing controls, ...), on a guitar-like take
# (strums, palm mutes, a held note, gaps), through the amp and the cabinet. The change is measured as the level difference and the
# largest 1/3-octave band difference (dB). Under 0.3 dB on both: DEAD.
#   python dead_knobs.py <dir with lepp_amp.dll> <amp_controls.json> [out.json]
import ctypes, json, os, sys
os.environ.setdefault("LEPP_NO_AUDIO_IN", "1")   # tests never open the sound card's input (the RPM pedal's foot switch)
import numpy as np
SR = 48000
d = ctypes.CDLL(os.path.join(sys.argv[1], "lepp_amp.dll"))
d.lepp_amp_create.restype = ctypes.c_void_p; d.lepp_amp_create.argtypes = [ctypes.c_char_p, ctypes.c_int]
d.lepp_amp_process.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_float), ctypes.c_int]; d.lepp_amp_destroy.argtypes = [ctypes.c_void_p]
ctl = json.load(open(sys.argv[2]))
IR = os.path.abspath("data/cabs/Fender_Twin_2x12_Open/" + sorted(os.listdir("data/cabs/Fender_Twin_2x12_Open"))[0]).replace("\\", "/")

# the take: Karplus-Strong strings (E power chords strummed, palm-muted chugs, a held high note), gaps for the gate, at a DI level
rng = np.random.default_rng(5)
def pluck(hz, secs, vel, mute=False):
    n = int(secs * SR); p = max(2, int(SR / hz)); buf = rng.uniform(-1, 1, p) * vel; y = np.zeros(n); k = 0.993 if mute else 0.9985
    for i in range(n): y[i] = buf[i % p]; buf[i % p] = k * 0.5 * (buf[i % p] + buf[(i + 1) % p])
    return y * (np.exp(-np.arange(n) / (0.08 * SR)) if mute else 1.0)
def chord(root, secs, vel): return sum(pluck(root * r, secs, vel / 3) for r in (1, 1.5, 2))
parts = [chord(82.4, 0.6, 0.9), np.zeros(int(0.15 * SR))] + [pluck(82.4, 0.18, 0.7, True) for _ in range(6)] + \
        [np.zeros(int(0.3 * SR)), chord(110, 0.6, 1.0), pluck(330, 0.9, 0.8), np.zeros(int(0.4 * SR))]
X = (np.concatenate(parts) * 0.35).astype(np.float32)

def render(kv):
    a = d.lepp_amp_create(";".join(f"{k}={v}" for k, v in kv.items()).encode(), SR)
    st = np.repeat(X, 2).astype(np.float32); B = 256; n = len(X)
    for at in range(0, n - B + 1, B): d.lepp_amp_process(a, st[2 * at:].ctypes.data_as(ctypes.POINTER(ctypes.c_float)), B)
    r = n % B
    if r: d.lepp_amp_process(a, st[2 * (n - r):].ctypes.data_as(ctypes.POINTER(ctypes.c_float)), r)
    d.lepp_amp_destroy(a); return st.reshape(-1, 2)
edges = 20 * 2 ** (np.arange(0, 31) / 3)   # 1/3 octaves 20 Hz .. 20 kHz
def profile(y):
    m = y.mean(1); S = np.abs(np.fft.rfft(m)) ** 2; f = np.fft.rfftfreq(len(m), 1 / SR)
    bands = np.array([S[(f >= a) & (f < b)].sum() + 1e-20 for a, b in zip(edges[:-1], edges[1:])])
    return 10 * np.log10(np.mean(y ** 2) + 1e-20), 10 * np.log10(bands), y
def diff(p, q):
    lvl = abs(p[0] - q[0]); keep = (p[1] > p[1].max() - 60) | (q[1] > q[1].max() - 60)   # bands that carry sound
    shape = np.max(np.abs((p[1] - p[0]) - (q[1] - q[0]))[keep]) if keep.any() else 0.0   # the tone, level taken out
    side = 20 * np.log10(np.sqrt(np.mean((p[2][:, 0] - p[2][:, 1] - q[2][:, 0] + q[2][:, 1]) ** 2)) + 1e-12) - 20 * np.log10(np.sqrt(np.mean(p[2] ** 2)) + 1e-12)
    return lvl, shape, side   # side: the stereo difference that changed, re the level (dB; for pan / width / polarity)

BASE = {"amp_model": "crunch", "drive": "4", "cabinet_on": "1", "master": "5", "output_volume": "1"}
ctx = {   # what a control needs to be heard
    "gate_release": {"noise_gate": "0.3"}, "gate_hold": {"noise_gate": "0.3"},
    "mid_freq_hz": {"tone_stack": "1"}, "scoop": {}, "tone_stack": {},
    "pickup_h": {"cable_pf": "800"}, "load_k": {"cable_pf": "800"},
    "clean_headroom": {"preamp_bypass": "0"},
    "ir_a": {}, "ir_mix": {"cab_mode": "1", "ir_a": IR, "ir_b": IR}, "ir_ab": {"cab_mode": "1", "ir_a": IR, "ir_b": IR},
    "cab_mode": {"ir_a": IR},
    "mic2_type": {"mic2_mode": "1"}, "mic2_level": {"mic2_mode": "1"}, "mic2_dist": {"mic2_mode": "1"}, "mic2_angle": {"mic2_mode": "1"},
    "mic2_pol": {"mic2_mode": "1", "mic2_level": "1"}, "auto_align": {"mic2_mode": "1"}, "mic2_delay": {"mic2_mode": "1", "mic2_level": "1"},
    "mic2_pan": {"mic2_mode": "1", "mic2_level": "1"}, "mic1_pan": {"mic2_mode": "1"},
}
IR2 = os.path.abspath("data/cabs/Marshall_1960TV_Greenback/" + sorted(f for f in os.listdir("data/cabs/Marshall_1960TV_Greenback") if f.endswith(".wav"))[0]).replace("\\", "/")
ctx.update({   # the right setup for each (the real keys)
    "width": {"room": "0.6"}, "room_size": {"air": "0.7"},
    "mic1_flip": {"mic2_mode": "1", "mic2_level": "1"}, "mic2_flip": {"mic2_mode": "1", "mic2_level": "1"},
    "mic_align": {"mic2_mode": "1", "mic2_level": "1", "mic2_dist": "60"},
    "mic1_pan": {"mic2_mode": "2"}, "mic2_pan": {"mic2_mode": "2"},
    "ir_blend": {"cab_mode": "1", "ir_a": IR, "ir_b": IR2}, "ir_mix": {"cab_mode": "2", "ir_a": IR},
    "pres_post": {"power_model": "1", "presence": "9"}, "res_post": {"power_model": "1", "resonance": "9"},
    "fx_order": {"reverb_bypass": "1", "reverb_mix": "0.6"},
    "gate_release": {"noise_gate": "0.6"}, "gate_hold": {"noise_gate": "0.6"},
    "power_mode": {"power_model": "1", "drive": "1", "master": "10"},
    "aa_mode": {"drive": "10", "master": "9"},
})
VOICED = {"stage_voice": "1"}
for k in ["gain_pos", "in_gain", "stage_gain", "stage_invert", "last_bias", "miller_hz", "last_miller_hz", "gain_split", "stack_pos", "post_gain",
          "cath_hz", "cath_db", "bleed_hz", "bleed_db", "pot_bright_hz", "pot_lp_hz"]: ctx[k] = dict(VOICED)
ctx["cath_hz"] = {**VOICED, "cath_db": "-12"}; ctx["bleed_hz"] = {**VOICED, "bleed_db": "9"}; ctx["post_gain"] = {**VOICED, "stack_pos": "1"}
ctx["gain_split"] = {**VOICED, "gain_pos": "1", "drive": "2"}
ctx["pot_lp_hz"] = {**VOICED, "drive": "2"}; ctx["pot_bright_hz"] = {**VOICED, "drive": "2"}
for k in ["pwr_bias", "power_bias", "bplus_time", "bias_x", "ripple", "rectifier", "power_mode", "pi_balance", "xfmr_drive", "xfmr_low", "xfmr_high",
          "xfmr_q", "pi_hz", "pres_hz", "pres_post", "res_post", "spk_load", "spk_imp", "hum"]:
    ctx.setdefault(k, {}); ctx[k] = {"power_model": "1", "drive": "6", "master": "8", **ctx[k]}
ctx["power_mode"] = {"power_model": "1", "drive": "1", "master": "10"}

RENAME = {"neg_feedback": "negative_feedback", "output_vol": "output_volume", "cab_on": "cabinet_on"}   # the panel's names vs the settings' names
def val(x): return str(int(x)) if float(x).is_integer() else f"{x:g}"   # switches are read as exact text ("1", not "1.0")
STRINGS = {"amp_family": ("amp_model", ["clean", "hi_gain"]), "stack_model": ("tone_model", ["american", "deluxe"])}   # panel-only selectors: the preset key
res = []
for c in ctl:
    k = c["key"]
    if k in ("cab_on", "amp_bypass"):   # the whole thing off: obviously not dead (measured anyway)
        pass
    kv = {**BASE, **ctx.get(k, {})}
    lo, hi = c["lo"], c["hi"]
    if k.endswith("_hz") or k in ("miller_hz",): lo = max(lo, 1.0)
    key = RENAME.get(k, k)
    if k in STRINGS: key, (lo, hi) = STRINGS[k]
    else: lo, hi = val(lo), val(hi)
    p = profile(render({**kv, key: lo})); q = profile(render({**kv, key: hi}))
    lvl, shape, side = diff(p, q)
    dead = lvl < 0.3 and shape < 0.3 and side < -40
    res.append({**c, "lvl": round(lvl, 2), "tone": round(shape, 2), "stereo": round(side, 1), "dead": bool(dead), "ctx": ctx.get(k, {})})
    print(f"{'DEAD' if dead else '    '} {c['group']:12s} {c['label']:14s} {k:16s} level {lvl:6.2f} dB  tone {shape:6.2f} dB  stereo {side:6.1f} dB", flush=True)
if len(sys.argv) > 3: json.dump(res, open(sys.argv[3], "w"), indent=1)
print(f"\n{sum(r['dead'] for r in res)} dead of {len(res)}")
