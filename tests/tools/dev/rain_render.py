# rain_render.py -- TRÄNEN REGEN and the RPM-linked ENGINE rendered offline through lepp_pedals.dll (no UI, no audio device).
#   python rain_render.py <dll dir> <out dir>
# Writes WAVs of different rains, thunder near and far, and the engine driven by an RPM pedal push (fast up, held, released);
# prints level, peak, brightness (spectral centroid) and any NaN for each.
import ctypes as C, os, sys, wave
import numpy as np

SR = 48000
class Ctl(C.Structure): _fields_ = [("key", C.c_char_p), ("label", C.c_char_p), ("lo", C.c_float), ("hi", C.c_float), ("deff", C.c_float), ("kind", C.c_int32), ("nopt", C.c_int32), ("opts", C.c_void_p)]
class Info(C.Structure): _fields_ = [("api", C.c_uint32), ("key", C.c_char_p), ("name", C.c_char_p), ("cat", C.c_char_p), ("color", C.c_uint32), ("fs", C.c_int32), ("n", C.c_int32), ("ctl", C.POINTER(Ctl))]
P = C.c_void_p
class Fns(C.Structure): _fields_ = [("create", C.CFUNCTYPE(P, C.c_double, C.c_int32)), ("destroy", C.CFUNCTYPE(None, P)), ("reset", C.CFUNCTYPE(None, P)),
                                   ("setControl", C.CFUNCTYPE(None, P, C.c_int32, C.c_float)), ("getControl", C.CFUNCTYPE(C.c_float, P, C.c_int32)),
                                   ("setRunning", C.CFUNCTYPE(None, P, C.c_int32)), ("busy", C.CFUNCTYPE(C.c_int32, P)),
                                   ("process", C.CFUNCTYPE(None, P, C.POINTER(C.c_float), C.POINTER(C.c_float), C.c_int32))]

def load(dlldir):
    d = C.CDLL(os.path.join(dlldir, "lepp_pedals.dll"))
    d.lepp_pedal_info.restype = C.POINTER(Info); d.lepp_pedal_funcs.restype = C.POINTER(Fns)
    out = {}
    for i in range(d.lepp_pedal_count()):
        inf = d.lepp_pedal_info(i).contents; out[inf.key.decode()] = (inf, d.lepp_pedal_funcs(i).contents)
    return d, out

def run(ped, key, settings, seconds, automation=None, block=256):
    inf, f = ped[key]; names = {inf.ctl[j].key.decode(): j for j in range(inf.n)}
    p = f.create(SR, block)
    for j in range(inf.n): f.setControl(p, j, inf.ctl[j].deff)
    for k, v in settings.items(): f.setControl(p, names[k], v)
    n = int(seconds * SR); y = np.zeros((n, 2), np.float32); buf = np.zeros(2 * block, np.float32)
    for at in range(0, n - block + 1, block):
        if automation: [f.setControl(p, names[k], v) for k, v in automation(at / SR).items()]
        buf[:] = 0; ptr = buf.ctypes.data_as(C.POINTER(C.c_float)); f.process(p, ptr, ptr, block); y[at:at + block] = buf.reshape(-1, 2)
    f.destroy(p); return y

def save(path, y):
    with wave.open(path, "wb") as w:
        w.setnchannels(2); w.setsampwidth(2); w.setframerate(SR); w.writeframes((np.clip(y, -1, 1) * 32767).astype("<i2").tobytes())

def stats(name, y):
    m = y.mean(axis=1); S = np.abs(np.fft.rfft(m)) ** 2; f = np.fft.rfftfreq(len(m), 1 / SR)
    cen = float((S * f).sum() / max(S.sum(), 1e-20))
    print(f"{name:34s} rms {20*np.log10(np.sqrt(np.mean(y**2))+1e-12):6.1f} dBFS  peak {20*np.log10(np.abs(y).max()+1e-12):6.1f} dBFS  "
          f"centroid {cen:7.0f} Hz  NaN {int(np.isnan(y).sum())}", flush=True)

def main():
    d, ped = load(sys.argv[1]); out = sys.argv[2]; os.makedirs(out, exist_ok=True)
    print("rain pedal:", ped["rain"][0].name.decode("utf-8"), "|", ", ".join(ped["rain"][0].ctl[j].label.decode("utf-8") for j in range(ped["rain"][0].n)))
    base = {"rain_bypass": 1, }
    cases = {
        "1_drizzle_on_a_pond":      {"rain_density": 0.386, "rain_rate": 0.4, "rain_strength": 0.15, "rain_surface": 0.0, "rain_wind": 0.1, "rain_dist": 0.2},
        "2_steady_rain_on_leaves":  {"rain_density": 0.600, "rain_rate": 0.5, "rain_strength": 0.45, "rain_surface": 0.33, "rain_wind": 0.3, "rain_dist": 0.35},
        "3_rain_on_a_window":       {"rain_density": 0.471, "rain_rate": 0.5, "rain_strength": 0.4, "rain_surface": 0.66, "rain_wind": 0.2, "rain_dist": 0.1},
        "4_downpour_on_a_tin_roof": {"rain_density": 0.729, "rain_rate": 0.8, "rain_strength": 0.9, "rain_surface": 1.0, "rain_wind": 0.5, "rain_dist": 0.15},
        "5_storm_thunder_near":     {"rain_density": 0.771, "rain_rate": 0.8, "rain_strength": 0.85, "rain_surface": 0.2, "rain_wind": 0.7, "rain_dist": 0.4, "rain_thunder": 1.0, "rain_heavy": 1.0, "rain_tdist": 0.1},
        "6_distant_thunder_rumble": {"rain_density": 0.557, "rain_rate": 0.5, "rain_strength": 0.4, "rain_surface": 0.33, "rain_wind": 0.3, "rain_dist": 0.6, "rain_thunder": 1.0, "rain_heavy": 0.6, "rain_tdist": 0.95},
        "7_few_drops_water":        {"rain_density": 0.214, "rain_strength": 0.4, "rain_surface": 0.0, "rain_dist": 0.1, "rain_wind": 0.0},
        "8_few_drops_window":       {"rain_density": 0.214, "rain_strength": 0.4, "rain_surface": 0.66, "rain_dist": 0.1, "rain_wind": 0.0},
        "9_few_drops_tin":          {"rain_density": 0.214, "rain_strength": 0.4, "rain_surface": 1.0, "rain_dist": 0.1, "rain_wind": 0.0},
        "10_density_0.20":         {"rain_density": 0.2, "rain_strength": 0.4, "rain_surface": 0.66, "rain_dist": 0.25},
        "10_density_0.35":         {"rain_density": 0.35, "rain_strength": 0.4, "rain_surface": 0.66, "rain_dist": 0.25},
        "10_density_0.45":         {"rain_density": 0.45, "rain_strength": 0.4, "rain_surface": 0.66, "rain_dist": 0.25},
        "10_density_0.55":         {"rain_density": 0.55, "rain_strength": 0.4, "rain_surface": 0.66, "rain_dist": 0.25},
        "10_density_0.65":         {"rain_density": 0.65, "rain_strength": 0.4, "rain_surface": 0.66, "rain_dist": 0.25},
        "10_density_0.80":         {"rain_density": 0.8, "rain_strength": 0.4, "rain_surface": 0.66, "rain_dist": 0.25},
        "11_window_at_night":      {"rain_density": 0.5, "rain_strength": 0.35, "rain_rate": 0.5, "rain_surface": 0.66, "rain_dist": 0.3, "rain_wind": 0.15, "rain_width": 0.8},
        "15_window_night_closest_0.30": {"rain_density": 0.5, "rain_strength": 0.35, "rain_surface": 0.66, "rain_dist": 0.3, "rain_wind": 0.15, "rain_width": 0.8, "rain_near": 0.3},
        "15_window_night_closest_0.60": {"rain_density": 0.5, "rain_strength": 0.35, "rain_surface": 0.66, "rain_dist": 0.3, "rain_wind": 0.15, "rain_width": 0.8, "rain_near": 0.6},
        "15_window_night_closest_0.80": {"rain_density": 0.5, "rain_strength": 0.35, "rain_surface": 0.66, "rain_dist": 0.3, "rain_wind": 0.15, "rain_width": 0.8, "rain_near": 0.8},
        "14_thunderstorm_dense":   {"rain_density": 0.85, "rain_strength": 0.8, "rain_surface": 0.2, "rain_dist": 0.4, "rain_thunder": 0.9, "rain_heavy": 0.8, "rain_tdist": 0.5},
        "20_thunder_only_near_crack": {"rain_rvol": 0.0, "rain_thunder": 0.82, "rain_heavy": 0.8, "rain_tdist": 0.1},
        "21_thunder_only_middle":     {"rain_rvol": 0.0, "rain_thunder": 0.82, "rain_heavy": 0.6, "rain_tdist": 0.5},
        "22_thunder_only_far_rumble": {"rain_rvol": 0.0, "rain_thunder": 0.82, "rain_heavy": 0.7, "rain_tdist": 0.95},
        "23_thunder_only_light":      {"rain_rvol": 0.0, "rain_thunder": 0.82, "rain_heavy": 0.15, "rain_tdist": 0.5},
    }
    for name, s in cases.items():
        y = run(ped, "rain", {**base, **s}, 30.0 if name.startswith("2") and "_thunder_" in name else 14.0); save(os.path.join(out, f"rain_{name}.wav"), y); stats(name, y)
    # ENGINE driven by the RPM pedal: idle 1 s, a fast push to full (0.25 s), held 2.5 s, released (it falls back by itself), idle again
    def push(t):
        m = 1.0 if t < 1.0 else min(4.0, 1.0 + 3.0 * (t - 1.0) / 0.25) if t < 3.75 else 1.0
        return {"engine_ext_mult": m}
    for turbo, tag in ((0.0, "plain"), (0.9, "turbo_flutter")):
        e = {"engine_bypass": 1, "engine_mix": 1.0, "engine_ext": 1.0, "engine_turbo": turbo, "engine_bov": 1.0 if turbo else 0.0, "engine_backfire": 0.7}
        y = run(ped, "engine", e, 8.0, push); save(os.path.join(out, f"engine_rpm_link_{tag}.wav"), y); stats(f"engine rpm link {tag}", y)
    y = run(ped, "engine", {"engine_bypass": 1, "engine_mix": 1.0, "engine_ext": 0.0}, 3.0); stats("engine NOT linked, no guitar", y)

if __name__ == "__main__": main()
