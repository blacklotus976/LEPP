# pedal_paper_check.py -- do the pedals do what their papers say? Each test measures the OUTPUT against a number the paper (or the
# classic circuit) fixes, not against our own code:
#   REVERB   Jot's FDN, Dattorro's plate, the spring: the decay time T60 (the slope of 50 ms window levels 5-35 dB under the peak, in the
#            250-1000 Hz octaves where the loop filters take least) against DECAY
#   LADDER   Stilson & Smith / Huovilainen: at full RESONANCE (k > 4) it sings at the CUTOFF, fc = 20 Hz x 600^(knob/10)
#   BBD      Raffel & Smith: the delay is N / (2 f_clk), the clock 5-100 kHz: TIME within [N/200k, N/10k] s, by CHIP
#   DELAY / TAPE   the first echo at TIME
#   ROTARY   the Leslie 122: the horn turns at about 6.7 Hz fast (HORN knob), 0.8 Hz slow (chorale): the beat of the level
#   COMP     the static curve (Giannoulis, Massberg & Reiss, JAES 2012): above the threshold, out rises 1/RATIO dB per input dB
#   python pedal_paper_check.py <dll dir>
import ctypes as C, numpy as np, os, sys
os.environ.setdefault("LEPP_NO_AUDIO_IN", "1")
here = os.path.dirname(os.path.abspath(__file__))
src = open(os.path.join(here, "pedal_render.py"), encoding="utf8").read().split('if sys.argv[1] == "compare"')[0]
ns = {}; exec(src, ns); Info, Funcs = ns["Info"], ns["Funcs"]
d = C.CDLL(os.path.join(sys.argv[1], "lepp_pedals.dll"))
d.lepp_pedal_count.restype = C.c_int32; d.lepp_pedal_info.restype = C.POINTER(Info); d.lepp_pedal_info.argtypes = [C.c_int32]
d.lepp_pedal_funcs.restype = C.POINTER(Funcs); d.lepp_pedal_funcs.argtypes = [C.c_int32]
SR = 48000.0; fails = 0
P = {}
for i in range(d.lepp_pedal_count()):
    inf = d.lepp_pedal_info(i).contents; P[inf.key.decode()] = (inf, d.lepp_pedal_funcs(i).contents)

def render(key, sets, x):
    inf, fn = P[key]; keys = [inf.controls[c].key.decode() for c in range(inf.controlCount)]
    p = fn.create(SR, 64)
    for c in range(inf.controlCount): fn.setControl(p, c, fn.getControl(p, c))
    if inf.footswitch >= 0: fn.setControl(p, inf.footswitch, 1.0)
    for k, v in sets.items(): fn.setControl(p, keys.index(k), float(v))
    st = np.repeat(np.asarray(x, np.float32)[:, None], 2, axis=1).copy(); o = np.zeros_like(st)
    for s in range(0, len(x) - 63, 64): fn.process(p, st[s:s + 64].ctypes.data_as(C.POINTER(C.c_float)), o[s:s + 64].ctypes.data_as(C.POINTER(C.c_float)), 64)
    fn.destroy(p); return o.astype(float)

def check(name, got, want, tol, unit=""):
    global fails
    ok = abs(got - want) <= tol * abs(want); fails += not ok
    print("  %-46s %9.3f %s   paper %9.3f   %s" % (name, got, unit, want, "ok" if ok else "OFF (%+.0f %%)" % (100 * (got / want - 1))))

def bandpass(y, lo, hi):
    Y = np.fft.rfft(y); f = np.fft.rfftfreq(len(y), 1 / SR); Y[(f < lo) | (f > hi)] = 0; return np.fft.irfft(Y, len(y))

def t60(y):   # the decay slope of 50 ms window levels from 5 to 35 dB under the peak (a line fitted there), cut before the floor
    w = int(0.05 * SR); L = np.array([10 * np.log10(np.mean(y[i:i + w] ** 2) + 1e-30) for i in range(0, len(y) - w, w)])
    k0 = int(np.argmax(L)); top = L[k0]; idx = [k0 + j for j in range(len(L) - k0) if top - 35 <= L[k0 + j] <= top - 5]
    if len(idx) < 3: return float("nan")
    end = next((k0 + j for j in range(len(L) - k0) if L[k0 + j] < top - 35), len(L))   # up to where it first falls 35 dB under (a modulated tail may wobble)
    run = [i for i in idx if i < end]
    if len(run) < 3: return float("nan")
    slope = np.polyfit(np.array(run) * 0.05, L[run], 1)[0]; return -60.0 / slope

print("REVERB: T60 at 250-1000 Hz against DECAY (the wet only: the dry passes untouched)")
imp = np.zeros(int(10 * SR)); imp[100] = 0.5
for t, name in ((0, "Spring"), (1, "Hall"), (2, "Plate"), (3, "Room")):
    for dec in (1.0, 2.0, 4.0):
        y = render("reverb", {"reverb_type": t, "reverb_decay": dec, "reverb_mix": 1, "reverb_predelay": 0}, imp)[:, 0] - imp
        check("%s DECAY %.0f s" % (name, dec), t60(bandpass(y, 250, 1000)), dec, 0.15, "s")

print("LADDER: self-oscillation at full RESONANCE against the CUTOFF")
kick = np.zeros(int(2 * SR)); kick[10] = 0.2
for knob in (3.0, 5.0, 7.0):
    y = render("ladder", {"ladder_cutoff": knob, "ladder_resonance": 1.0, "ladder_drive": 0, "ladder_mix": 1}, kick)[:, 0][int(1 * SR):]
    F = np.abs(np.fft.rfft(y * np.hanning(len(y)))); f = np.fft.rfftfreq(len(y), 1 / SR)
    check("CUTOFF %.0f (oscillation, Hz)" % knob, f[np.argmax(F)], 20.0 * 600 ** (knob / 10), 0.03, "Hz")

def echo_at(y, x0):   # the first echo after the dry click at sample x0: its time (ms)
    w = np.abs(y); w[: x0 + int(0.002 * SR)] = 0; return (np.argmax(w) - x0) / SR * 1000

print("BBD: the delay N / (2 f_clk), within the clock's 5-100 kHz")
clk = np.zeros(int(1.5 * SR)); clk[100] = 0.5
for chip in (0, 1, 2):
    N = 1024 << chip
    for tm in (5.0, 50.0, 250.0, 410.0):
        want = min(max(tm / 1000, N / 200000.0), N / 10000.0) * 1000
        y = render("bbd", {"bbd_chip": chip, "bbd_time": tm, "bbd_fb": 0, "bbd_mix": 1, "bbd_mod": 0}, clk)[:, 0] - clk
        check("CHIP %d stages, TIME %.0f ms" % (N, tm), echo_at(y, 100), want, 0.03, "ms")

print("DELAY / TAPE: the first echo at TIME")
lng = np.zeros(int(2.5 * SR)); lng[100] = 0.5
for tm in (100.0, 500.0, 1500.0):
    y = render("delay", {"delay_time": tm, "delay_fb": 0, "delay_mix": 1}, lng)[:, 0] - lng
    check("DELAY TIME %.0f ms" % tm, echo_at(y, 100), tm, 0.02, "ms")
for tm in (100.0, 380.0, 1000.0):
    y = render("tape", {"tape_time": tm, "tape_fb": 0, "tape_mix": 1, "tape_wow": 0}, lng)[:, 0] - lng
    check("TAPE TIME %.0f ms" % tm, echo_at(y, 100), tm, 0.02, "ms")

print("ROTARY: the beat of the level (horn) against the Leslie speeds")
tone = 0.3 * np.sin(2 * np.pi * 2000 * np.arange(int(12 * SR)) / SR)
for fast, want in ((1, 6.7), (0, 0.8)):
    y = render("rotary", {"rotary_fast": fast, "rotary_mix": 1, "rotary_drive": 0}, tone)[:, 0][int(6 * SR):]
    env = np.abs(y); env = np.convolve(env, np.ones(480) / 480, "same")[::48]; env -= env.mean()   # 1 kHz envelope
    E = np.abs(np.fft.rfft(env * np.hanning(len(env)), 8 * len(env))); f = np.fft.rfftfreq(8 * len(env), 48 / SR); m = (f > 0.3) & (f < 15)
    check("%s (Hz)" % ("fast" if fast else "slow"), f[m][np.argmax(E[m])], want, 0.15, "Hz")

print("COMP: the static slope above the threshold against 1 / RATIO")
for ratio in (2.0, 4.0, 10.0):
    lv = []
    for db in (-12.0, -3.0):
        s = 10 ** (db / 20) * np.sin(2 * np.pi * 1000 * np.arange(int(1.5 * SR)) / SR)
        y = render("comp", {"comp_ratio": ratio, "comp_thresh": 0.5, "comp_knee": 0, "comp_mix": 1, "comp_makeup": 0, "comp_auto": 0, "comp_attack": 1, "comp_release": 50}, s)[:, 0][int(1 * SR):]
        lv.append(10 * np.log10(np.mean(y ** 2)))
    check("RATIO %.0f (out dB per in dB)" % ratio, (lv[1] - lv[0]) / 9.0, 1.0 / ratio, 0.10)

print("RESULT: %s" % ("ok" if fails == 0 else "%d OFF" % fails))
