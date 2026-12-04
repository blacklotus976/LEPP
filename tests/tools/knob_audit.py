# knob_audit.py -- every control swept over its whole range: is it smooth (no jumps), alive (it changes the sound), and alive over
# its whole travel (no long flat stretch = a clamp inside the code)?
#   python knob_audit.py <dll dir> [out.json] [steps=25] [workers=8] [only=key,key]
# Each control in amp_controls.json is swept in its NATURAL scale (log for a frequency, a gain or a time: fit_super2's scales) on two
# base amps (clean, high-gain; the cabinet on), and on an ENABLING setting where the knob only acts with another set (mic 2's knobs need
# mic 2 on, PRES POST needs PRESENCE off 5, the voicing knobs need the voiced preamp ...).
# The sound at each position -> features (1/3-octave levels 60 Hz - 12 kHz, floored 60 dB under the loudest band, and the level).
#   JUMP:  a step that changes the sound far more than its neighbours is ZOOMED (16 sub-steps): if most of its change sits in one
#          sub-step, the knob is discontinuous there (a threshold, a switch inside); if it spreads, it is only steep (not flagged);
#   DEAD:  the sweep changes the sound by < 0.3 dB in every setting tried;
#   FLAT:  over 40 % of the travel changes nothing (< 1 % of the total change per step) while the rest does: a clamp or an unused stretch.
# Selectors (whole-number controls with few options) are listed apart: switching is what they do.
import json, math, os, sys
import numpy as np
from multiprocessing import Pool
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fit_amp, gd_core

SR = fit_amp.SR
BASES = {"clean": {"amp_model": "clean", "drive": "3", "cabinet_on": "1"}, "hi_gain": {"amp_model": "hi_gain", "drive": "7", "cabinet_on": "1"}}
VOICED = {"stage_voice": "1", "preamp_stages": "3"}
ENABLE = {**{k: {"mic2_mode": "1"} for k in ("mic2_dist", "mic2_angle", "mic2_level", "mic2_type", "mic2_flip", "mic2_delay", "mic_align")},
          "pres_post": {"presence": "8"}, "res_post": {"resonance": "8"},
          **{k: VOICED for k in ("in_gain", "stage_gain", "gain_split", "clean_headroom", "post_gain", "last_bias", "miller_hz", "last_miller_hz", "gain_pos", "stage_invert", "stack_pos")},
          "pot_bright_hz": {**VOICED, "pot_lp_hz": "0"}, "pot_lp_hz": {**VOICED, "pot_bright_hz": "0"},
          "cath_hz": {**VOICED, "cath_db": "-12"}, "cath_db": {**VOICED, "cath_hz": "300"}, "bleed_hz": {**VOICED, "bleed_db": "8"}, "bleed_db": {**VOICED, "bleed_hz": "1500"},
          "hiss_color": {"hiss": "0.9"}, "gate_release": {"noise_gate": "0.6"}, "gate_hold": {"noise_gate": "0.6"},
          "bplus_time": {"sag": "0.8"}, "ripple": {"sag": "0.6", "master": "9"}, "buzz": {"sag": "0.6"},
          **{k: {"tone_stack": "1"} for k in ("stack_c1", "stack_c2", "stack_c3", "stack_r4")},
          "pickup_h": {"cable_pf": "470"}, "load_k": {"cable_pf": "470"}, "clean_headroom": {"preamp_bypass": "0"}, "gain_split": VOICED,
          "post_gain": {**VOICED, "stack_pos": "2"}, "room_size": {"air": "0.6"},
          "spk_drive": {"master": "9"}, "spk_comp": {"master": "9"}, "xfmr_drive": {"master": "9"}, "bias_x": {"master": "9"}}
SELECTORS = {"preamp_stages", "tube_model", "amp_family", "preamp_bypass", "amp_bypass", "ampstage_bypass", "tone_stack", "stack_model", "eq_bypass",
             "aa_mode", "power_bypass", "power_model", "fx_order", "cab_enclosure", "cab_speaker", "mic_type", "mic2_mode", "mic2_type", "cab_on",
             "stage_voice", "gain_pos", "stage_invert", "stack_pos", "mains", "mic1_flip", "mic2_flip", "mic_align", "cab_mode"}
STEREO_ONLY = {"width", "mic1_pan", "mic2_pan"}            # the audit renders mono (left + right): a pan cannot be heard in it
NEEDS_FILE = {"ir_blend", "ir_mix", "cab_mode"}             # these play a loaded IR file
_W = {}
def _init(dll):
    _W["a"] = fit_amp.Amp(dll); x, _, _ = fit_amp.test_signal(); _W["x"] = x[: int(1.6 * SR)].astype(np.float64)
EDGES = fit_amp.EDGES; CEN = np.sqrt(EDGES[:-1] * EDGES[1:]); BAND = (CEN >= 60) & (CEN <= 12000)
def feats(y):
    y = y[len(y) // 8:]
    S = np.abs(np.fft.rfft(y * np.hanning(len(y)))) ** 2; f = np.fft.rfftfreq(len(y), 1 / SR)
    b = np.array([S[(f >= a) & (f < c)].sum() + 1e-18 for a, c in zip(EDGES[:-1], EDGES[1:])])[BAND]
    db = 10 * np.log10(b / b.sum()); db = np.maximum(db, db.max() - 60)
    return np.concatenate([db, [10 * np.log10(np.mean(y * y) + 1e-18)]])
def _render(kv):
    y = _W["a"].run(kv, _W["x"]); return feats(y) if np.any(y) and np.all(np.isfinite(y)) else None
dist = lambda a, b: float(np.sqrt(np.mean((a - b) ** 2)))

def sweep(pool, k, lo, hi, lg, base, steps):
    to, of = gd_core.scale(lo if not (lg and lo <= 0) else hi / 1000.0, hi, lg)
    us = np.linspace(0, 1, steps); vals = [lo] + [of(u) for u in us[1:]] if (lg and lo <= 0) else [of(u) for u in us]
    F = pool.map(_render, [{**base, k: f"{v:.6g}"} for v in vals])
    bad = [i for i, f in enumerate(F) if f is None]
    if bad == [0] and k in ("master", "output_volume", "mic2_level", "drive", "volume"): vals, F = vals[1:], F[1:]   # a level at 0 is silence: right
    elif bad: return {"verdict": "SILENT/NaN at " + ", ".join(f"{vals[i]:.4g}" for i in bad)}
    d = np.array([dist(F[i], F[i + 1]) for i in range(len(F) - 1)]); total = max(dist(f, F[0]) for f in F)
    out = {"total_dB": round(total, 2), "max_step_dB": round(float(d.max()), 3), "median_step_dB": round(float(np.median(d)), 4), "verdict": []}
    if total < 0.3: out["verdict"].append("DEAD"); return out
    med = float(np.median(d))
    for j in np.argsort(-d)[:3]:   # zoom into the biggest steps
        if d[j] < 0.5 or d[j] < 4 * max(med, 0.02): break
        a, b = (0.0 if (lg and lo <= 0 and j == 0) else to(vals[j])), to(vals[j + 1])
        sub = [vals[j]] + [of(a + (b - a) * t) for t in np.linspace(0, 1, 17)[1:-1]] + [vals[j + 1]]
        G = pool.map(_render, [{**base, k: f"{v:.6g}"} for v in sub])
        if any(g is None for g in G): continue
        sd = np.array([dist(G[i], G[i + 1]) for i in range(len(G) - 1)])
        if sd.max() > 0.6 * max(sd.sum(), 1e-9) and sd.max() > 0.4:
            i = int(np.argmax(sd)); out["verdict"].append(f"JUMP {sd.max():.2f} dB between {sub[i]:.5g} and {sub[i + 1]:.5g}")
    flat = float(np.mean(d < 0.01 * total))
    if flat > 0.4: out["verdict"].append(f"FLAT over {flat:.0%} of its travel")
    return out

def main():
    dll = sys.argv[1]; outf = sys.argv[2] if len(sys.argv) > 2 else "knob_audit.json"; steps = int(sys.argv[3]) if len(sys.argv) > 3 else 25
    nw = int(sys.argv[4]) if len(sys.argv) > 4 else 8; only = set(sys.argv[5].split(",")) if len(sys.argv) > 5 else None
    import fit_super2 as F2
    C = json.load(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "amp_controls.json")))
    ren = {"neg_feedback": "negative_feedback", "output_vol": "output_volume"}
    res = {"knobs": {}, "selectors": {}, "not_tested": {}}
    with Pool(nw, initializer=_init, initargs=(dll,)) as pool:
        for c in C:
            k = ren.get(c["key"], c["key"]); lo, hi = float(c["lo"]), float(c["hi"])
            if hi <= lo or (only and k not in only): continue
            if k in STEREO_ONLY: res["not_tested"][k] = "stereo only (the audit is mono)"; continue
            if k in NEEDS_FILE: res["not_tested"][k] = "needs an IR file loaded"; continue
            integer = k in SELECTORS   # the real switches (whole-number options); everything else is a knob
            ctxs = {**BASES, **({"enable": {**BASES["hi_gain"], **ENABLE[k]}} if k in ENABLE else {})}
            if integer:
                r = {}
                for bn, base in ctxs.items():
                    F = pool.map(_render, [{**base, k: str(v)} for v in range(int(lo), int(hi) + 1)])
                    r[bn] = "SILENT at some option" if any(f is None for f in F) else round(max(dist(F[i], F[0]) for i in range(len(F))), 2)
                res["selectors"][k] = r; print(f"selector {k:18s} {r}", flush=True); continue
            lg = k in F2.CAT and F2.CAT[k][2] or gd_core.auto_log(k, lo, hi)
            r = {bn: sweep(pool, k, lo, hi, lg, base, steps) for bn, base in ctxs.items()}
            dead_all = all("DEAD" in x.get("verdict", []) for x in r.values())
            issues = sorted({v for x in r.values() for v in (x["verdict"] if isinstance(x["verdict"], list) else [x["verdict"]]) if v != "DEAD"})
            verdict = "DEAD everywhere tried" if dead_all else ("; ".join(issues) or "ok")
            res["knobs"][k] = {"label": c["label"], "group": c["group"], "log": bool(lg), "verdict": verdict,
                               "per_setting": {bn: {kk: (vv if not isinstance(vv, list) else "; ".join(vv)) for kk, vv in x.items()} for bn, x in r.items()}}
            print(f"{k:18s} {'log' if lg else 'lin'}  {verdict}   " + "  ".join(f"{bn}:{x.get('total_dB', '-')}dB" for bn, x in r.items()), flush=True)
            json.dump(res, open(outf, "w"), indent=1)
    json.dump(res, open(outf, "w"), indent=1)
    bad = {k: v["verdict"] for k, v in res["knobs"].items() if v["verdict"] != "ok"}
    print(f"\n{len(res['knobs'])} knobs, {len(bad)} not ok:"); [print(f"  {k}: {v}") for k, v in bad.items()]
    print(f"not tested: {res['not_tested']}")

if __name__ == "__main__": main()
