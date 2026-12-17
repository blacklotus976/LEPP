# rev_demos.py -- two listening demos. (1) the "Engine take-off" drums song with the RPM pedal: mid-song the gas is pressed
# (fast rise of MULT), held, then let go (MULT falls back like an engine dropping revs). (2) a guitar riff through the ENGINE pedal
# with the turbo: bursts of playing spool it up, every stop lets it blow off (first half SMOOTH, second half FLUTTER).
#   python rev_demos.py <dir with lepp_amp.dll> <drums preset json> <out dir>
import ctypes, json, os, sys, wave
os.environ.setdefault("LEPP_NO_AUDIO_IN", "1")   # tests never open the sound card's input (the RPM pedal's foot switch)
import numpy as np
SR = 48000; B = 256
d = ctypes.CDLL(os.path.join(sys.argv[1], "lepp_amp.dll")); out = sys.argv[3]
d.lepp_amp_create.restype = ctypes.c_void_p; d.lepp_amp_create.argtypes = [ctypes.c_char_p, ctypes.c_int]
d.lepp_amp_apply.argtypes = [ctypes.c_void_p, ctypes.c_char_p]; d.lepp_amp_settings.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_int]
d.lepp_amp_process.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_float), ctypes.c_int]; d.lepp_amp_destroy.argtypes = [ctypes.c_void_p]
def s(kv): return ";".join(f"{k}={v}" for k, v in kv.items()).encode()
def settings(a):
    buf = ctypes.create_string_buffer(1 << 20); d.lepp_amp_settings(a, buf, 1 << 20); return buf.value.decode()
def render(kv, x, auto):   # auto(t) -> dict of settings to apply at block time t, or None
    a = d.lepp_amp_create(s(kv), SR); st = np.repeat(x.astype(np.float32), 2); last = None
    for at in range(0, len(x) - B + 1, B):
        ch = auto(at / SR)
        if ch and ch != last: d.lepp_amp_apply(a, s(ch)); last = ch
        d.lepp_amp_process(a, st[2 * at:].ctypes.data_as(ctypes.POINTER(ctypes.c_float)), B)
    txt = settings(a); d.lepp_amp_destroy(a); return st.reshape(-1, 2), txt
def wav(name, y):
    pk = float(np.max(np.abs(y))); y = y * (0.89 / pk) if pk > 0 else y
    w = wave.open(os.path.join(out, name), "wb"); w.setnchannels(2); w.setsampwidth(2); w.setframerate(SR)
    w.writeframes((np.clip(y, -1, 1) * 32767).astype("<i2").tobytes()); w.close()

# (1) the gas: mult 1 for 7 s; press at 7 s: up to 1.9 in 0.35 s (fast, eased); hold to 10 s; let go: falls back exponentially (0.7 s)
song = {k: v for k, v in json.load(open(sys.argv[2])).items()}
song.update({"cabinet_on": "0", "rpm_bypass": "1", "rpm_mult": "1", "rpm_volume": "1"})
T0, UP, T1, PEAK, TAU = 7.0, 0.35, 10.0, 1.9, 0.7
def gas(t):
    if t < T0: m = 1.0
    elif t < T0 + UP: u = (t - T0) / UP; m = 1 + (PEAK - 1) * (1 - (1 - u) ** 3)
    elif t < T1: m = PEAK
    else: m = 1 + (PEAK - 1) * np.exp(-(t - T1) / TAU)
    return {"rpm_mult": f"{round(m, 3)}"}
y, txt = render(song, np.zeros(int(16 * SR)), gas)
print("song: rpm_mult kept", "rpm_mult=" in txt, "| drums still on", "drums_bypass=1" in txt, "| finite", bool(np.all(np.isfinite(y))))
wav("engine_song_gas_and_release.wav", y)

# (2) guitar -> ENGINE turbo: chugs that build, a held note, then stop (blow-off); twice: SMOOTH, then FLUTTER
rng = np.random.default_rng(7)
def pluck(hz, secs, vel, mute=False):
    n = int(secs * SR); p = max(2, int(SR / hz)); buf = rng.uniform(-1, 1, p) * vel; y = np.zeros(n); k = 0.993 if mute else 0.9985
    for i in range(n): y[i] = buf[i % p]; buf[i % p] = k * 0.5 * (buf[i % p] + buf[(i + 1) % p])
    return y * (np.exp(-np.arange(n) / (0.08 * SR)) if mute else 1.0)
E = 82.41; nt = lambda st: E * 2 ** (st / 12)
def phrase():
    p = [pluck(nt(0), .2, .5, True) for _ in range(4)] + [pluck(nt(0), .2, .8, True) for _ in range(4)]
    p += [pluck(nt(3), .25, .9), pluck(nt(5), .25, 1.0), pluck(nt(7), 1.8, 1.0)]   # up the gears, then hold: full boost
    return p + [np.zeros(int(2.6 * SR))]                                              # let go: blow-off and spool down
x = np.concatenate([np.zeros(int(1.0 * SR))] + phrase() + [pluck(nt(0), .3, .9, True), np.zeros(int(.6 * SR))] + phrase()) * 0.5
half = (1.0 + 1.6 + .5 + 1.8 + 2.6) + 0.9
eng = {"cabinet_on": "0", "engine_bypass": "1", "engine_cyl": "6", "engine_turbo": "1", "engine_throttle": "1", "engine_mix": "0.55", "engine_bov": "0"}
y, txt = render(eng, x, lambda t: {"engine_bov": "1"} if t > half else None)
print("turbo: turbo kept", "engine_turbo=1" in txt, "| bov now flutter", "engine_bov=1" in txt, "| finite", bool(np.all(np.isfinite(y))), "| split at", round(half, 1), "s")
wav("guitar_turbo_smooth_then_flutter.wav", y)
