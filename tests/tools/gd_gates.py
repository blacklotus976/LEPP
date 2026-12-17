# gd_gates.py -- the GATE TREE every fitter shares: the amp's (and cabinet's) on/off switches and section levers, searched properly.
#
# A gate is a switch that closes a part of the amp: when it is closed, that part plays its plain / bypassed sound and its knobs do nothing.
# Gates nest (the SUPPLY lever lives inside the POWER AMP: it only matters when the power amp is on). The search:
#   * the knob descent moves only the ACTIVE knobs: those whose every gate is open (a closed part's knobs are dead weight: no gradient);
#   * then each gate, parents before children, is tried the other way:
#       - closing it: scored as it is (its knobs go dead);
#       - opening it: its knobs (and the knobs of its open children) get a short descent of their own FIRST, then it is scored -- so a part
#         is judged at its best, never at untuned values (the old blind sweep judged an opened part at knobs nobody had tuned);
#   * the result is kept when it is better; closing is kept when it is as good (within CLOSE_TOL): the simpler amp wins a tie;
#   * selectors (amp model, tube type ...) are swept only where their part is open.
# Everything is generic: a gate is (key, values, off value, parent, keys it governs). fit_gd_amp, fit_gd_cab and fit_gd_joint build trees.
import json, os
import numpy as np
import gd_core

HERE = os.path.dirname(os.path.abspath(__file__))
CLOSE_TOL = 0.002   # closing a part is kept if the loss rises by at most 0.2 %: if it can't be heard, the plain part is the better preset
OPEN_STEPS = int(os.environ.get("GATE_OPEN_STEPS", "10"))     # the short descent an opened part gets before it is judged

def _groups():
    g = {}
    for c in json.load(open(os.path.join(HERE, "amp_controls.json"))): g.setdefault(c["group"], []).append(c["key"].replace("neg_feedback", "negative_feedback").replace("output_vol", "output_volume"))
    return g

def amp_tree():
    """The amp head: (gate, values, off, parent, governed keys). AMP ON / AMP STAGE are never fitted (a captured amp is on)."""
    G = _groups(); noise = {"hum", "mains", "hiss", "hiss_color", "buzz", "noise_floor", "bloom"}
    own = lambda grp, drop=(): [k for k in G[grp] if k not in noise and k not in drop]
    gates = ("amp_bypass", "ampstage_bypass", "preamp_bypass", "eq_bypass", "power_bypass")
    return [
        ("preamp_bypass", [1, 0], 0, None, own("PREAMP", gates)),
        ("sec_voicing", [1, 0], 0, "preamp_bypass", own("VOICING")),
        ("sec_stages", [1, 0], 0, "preamp_bypass", own("STAGES")),
        ("sec_feel", [1, 0], 0, None, own("PREAMP+")),
        ("sec_guitar", [1, 0], 0, None, own("GUITAR")),
        ("eq_bypass", [1, 0], 0, None, own("TONE STACK", gates)),
        ("sec_stack", [1, 0], 0, "eq_bypass", own("STACK PARTS")),
        ("power_bypass", [1, 0], 0, None, own("POWER AMP", gates)),
        ("sec_supply", [1, 0], 0, "power_bypass", own("SUPPLY")),
        ("sec_output", [1, 0], 0, "power_bypass", own("OUTPUT")),
    ]

def cab_tree():
    """The cabinet: CAB+ (the extras) and the SECOND MIC (mic2_mode 0 = off; its own knobs, and the flips / align / pan between mics)."""
    G = _groups(); m2 = [k for k in G["CABINET"] + G["CAB+"] if k.startswith("mic2_") and k != "mic2_mode"] + ["mic_align", "mic1_pan"]
    return [("sec_cabplus", [1, 0], 0, None, [k for k in G["CAB+"] if k not in ("cab_mode", "ir_blend", "ir_mix")]),
            ("mic2_mode", [1, 2, 0], 0, None, m2)]

def gate_of(tree): return {g[0]: g for g in tree}

def is_open(tree, choice, gate):   # this gate and every parent open
    T = gate_of(tree)
    while gate is not None:
        key, _, off, parent, _ = T[gate]
        if str(choice.get(key, off if key not in choice else choice[key])) == str(off): return False
        gate = parent
    return True

def dead_keys(tree, choice):   # the keys a closed gate (or a closed parent) silences
    out = set()
    for key, _, _, _, keys in tree:
        if not is_open(tree, choice, key): out |= set(keys)
    return out

def masked_descend(loss_many, u, idx, steps, log):
    """Descent over the vector's places idx only (the rest held)."""
    idx = np.asarray(idx, int); u = np.array(u, float)
    if len(idx) == 0 or steps <= 0: return loss_many([u])[0], u
    def sub(V):
        full = []
        for x in V: w = u.copy(); w[idx] = x; full.append(w)
        return loss_many(full)
    f, x = gd_core.descend(sub, u[idx], steps=steps, log=log); w = u.copy(); w[idx] = x; return f, w

def active_idx(tree, choice, index_of, all_keys):
    dead = dead_keys(tree, choice); return index_of([k for k in all_keys if k not in dead])

def gate_pass(tree, choice, u, loss_of, index_of, all_keys, log=print, open_steps=OPEN_STEPS):
    """One pass over the gates, parents first. loss_of(choice, V) -> losses. Returns (choice, u, loss, changed)."""
    cur = dict(choice); base = loss_of(cur, [u])[0]; changed = False
    for key, values, off, parent, keys in tree:
        if parent is not None and not is_open(tree, cur, parent): continue
        best = (base, cur.get(key, values[0]), u)
        for val in values:
            if str(val) == str(cur.get(key)): continue
            ch = dict(cur, **{key: val})
            if str(val) == str(off): L, w = loss_of(ch, [u])[0], u
            else:   # opening: its live knobs (its own and its open children's) are tuned first
                dead = dead_keys(tree, ch); mine = [k for k in all_keys if k not in dead and _under(tree, k, key)]
                L, w = masked_descend(lambda V: loss_of(ch, V), u, index_of(mine), open_steps, log=lambda s: None)
            tol = base * CLOSE_TOL if str(val) == str(off) else -1e-3
            if L < best[0] + tol: best = (L, val, w)
        if str(best[1]) != str(cur.get(key)):
            log(f"    gate {key}: {cur.get(key)} -> {best[1]}  ({base:.3f} -> {best[0]:.3f})")
            cur[key] = best[1]; u = best[2]; base = best[0]; changed = True
    return cur, u, base, changed

def _under(tree, k, gate):   # is key k governed by this gate or one of its descendants?
    for key, _, _, parent, keys in tree:
        g = key
        while g is not None:
            if g == gate and k in keys: return True
            g = gate_of(tree)[g][3]
    return False

def selector_keys(tree, choice, discrete, group_of):
    """The selectors worth sweeping: not a gate, and their part open (a selector in a closed section changes nothing)."""
    dead = dead_keys(tree, choice); gates = {g[0] for g in tree}
    return {k: v for k, v in discrete.items() if k not in gates and k not in dead}

def describe(tree, choice):
    return "  ".join(f"{k}={'ON' if is_open(tree, choice, k) else 'off'}" for k, *_ in tree)
