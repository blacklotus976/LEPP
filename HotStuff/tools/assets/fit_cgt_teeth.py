"""Fit the CGTrader teeth and gums onto the physical mouth, for DRAWING only.

The physics keeps colliding against GNM's own teeth (mouth.hsb); this file
only replaces what is drawn. Writes an HSM1 file (same format as mouth.hsm)
with four parts: teeth_top, teeth_bottom, gums_top, gums_bottom.

  fit_cgt_teeth.py <gnm_head.npz> <cgt_parts_dir> <out.hst> [subdiv=2] [height=natural|fit] [high_parts_dir] [fang=1.5]

<cgt_parts_dir> is split_obj.py's output of EyesMouth_Low.obj (the low cage is
Loop-subdivided here; the high mesh is ~480k vertices per arch, too heavy to
draw live).

Fit: the upper set is placed by a similarity transform (scale + rotation +
translation) found with ICP onto GNM's upper teeth, starting from matched
widths and the front incisor point. The lower set and both gums get the SAME
transform as their upper/lower partner from the CGTrader file, so the bite
(how the two arches meet) stays exactly as the sculptor made it.
"""
import struct
import sys
import numpy as np
import trimesh

GNM, CGT, OUT = sys.argv[1], sys.argv[2], sys.argv[3]
SUB = int(sys.argv[4]) if len(sys.argv) > 4 else 2
HEIGHT = sys.argv[5] if len(sys.argv) > 5 else "natural"

d = np.load(GNM)
V0 = d["template_vertex_positions"].astype(np.float64)
groups = {str(k): v for k, v in zip(d["vertex_group_names"], d["vertex_groups"])}
g = lambda k: groups[k] > 0.5
lipline_y = 0.5 * (V0[g("upper_lip")][:, 1].min() + V0[g("lower_lip")][:, 1].max())
mouth_c = np.array([0.0, lipline_y, V0[g("upper_lip")][:, 2].max()])   # same frame as build_body.py (before its lip sculpt, which only moves the lower lip)
up_tg, lo_tg = g("upper_teeth_and_gums"), g("lower_teeth_and_gums")
gnm_up_teeth = V0[g("teeth") & up_tg]

HIGH = sys.argv[6] if len(sys.argv) > 6 else None     # split_obj.py output of EyesMouth_High.obj

def load(name):
    q = np.load(f"{CGT}/{name}.npz")
    V, F = q["V"].astype(np.float64), q["F"].astype(np.int64)
    if SUB > 0:
        V, F = trimesh.remesh.subdivide_loop(V, F, iterations=SUB)
    if HIGH:
        # Loop subdivision shrinks each tooth a little (gaps open between them).
        # Snap every vertex onto the sculpted high-detail surface instead: the
        # sculpt's exact shape and tooth contacts, at a size that draws live.
        h = np.load(f"{HIGH}/{name.replace('_Low_', '_High_')}.npz")
        hm = trimesh.Trimesh(h["V"].astype(np.float64), h["F"].astype(np.int64), process=False)
        V, dist, _ = trimesh.proximity.closest_point(hm, V)
        print(f"  {name}: snapped onto the sculpt, mean move {dist.mean()*1000:.3f} mm, max {dist.max()*1000:.3f} mm")
    return V, F

FANG = float(dict(a.split("=", 1) for a in sys.argv[7:] if "=" in a).get("fang", "0"))   # canine cusp lengthening (mm)

def perfect_arch(V, F, upper):
    """Dentist-style clean-up of one arch (CGTrader units: metres).

    1. Contacts: every tooth slides along the arch toward the midline until it
       touches its neighbour (the sculpt has 0.3-0.7 mm gaps between the front
       teeth -- the "old animation" look). The two centrals meet at x = 0.
    2. Canines (fang = mm): the cusp is lengthened and its tip tapered to a
       point -- a sharp, slightly dangerous canine that still reads as real.
    Each tooth is a separate shell, so this moves whole teeth, never their shape
    (except the canine tips)."""
    m = trimesh.Trimesh(V, F, process=False)
    labels = trimesh.graph.connected_component_labels(m.face_adjacency, node_count=len(F))
    vlab = np.full(len(V), -1); 
    for c in range(labels.max() + 1):
        vlab[np.unique(F[labels == c])] = c
    teeth = [np.where(vlab == c)[0] for c in range(labels.max() + 1)]
    from scipy.spatial import cKDTree
    out = V.copy()
    # 0. Front-tooth widths to dental norms, as ratios of the central incisor
    #    (mesiodistal, along the arch): upper lateral 0.76, canine 0.87; lower
    #    lateral 1.09, canine 1.26 of the lower central. The sculpt's laterals
    #    were nearly as wide as the centrals.
    zc0 = V[:, 2].min() - 0.005
    def tangent(c):
        r = np.array([c[0], 0.0, c[2] - zc0]); r /= np.linalg.norm(r)
        return np.array([r[2], 0.0, -r[0]])
    info = []
    for t in teeth:
        c = out[t].mean(0); tg = tangent(c)
        info.append((t, c, tg, np.ptp(out[t] @ tg)))
    cent = [w for t, c, tg, w in info if abs(c[0]) < 0.0065]
    wc = float(np.mean(cent))
    ratios = {1: 1.0, 2: 0.76, 3: 0.87} if upper else {1: 1.0, 2: 1.09, 3: 1.26}
    order = sorted(info, key=lambda e: abs(np.arctan2(e[1][0], e[1][2] - zc0)))
    for rank, (t, c, tg, w) in enumerate(order):
        k = rank // 2 + 1                                    # 1 central, 2 lateral, 3 canine (two per rank)
        if k not in ratios: continue
        sc = ratios[k] * wc / w
        along = (out[t] - c) @ tg
        out[t] += np.outer(along * (sc - 1.0), tg)
        print(f"  {'upper' if upper else 'lower'} {('central','lateral','canine')[k-1]:7s} x {c[0]*1000:+5.1f} mm: width {w*1000:.2f} -> {ratios[k]*wc*1000:.2f} mm (sculpt units)")
    for side in (-1, 1):
        # this side's teeth, from the midline outward (by distance along the arch: front first)
        ts = [t for t in teeth if np.sign(V[t, 0].mean()) == side]
        zc = V[:, 2].min() - 0.005                       # a point behind the last molars
        ts.sort(key=lambda t: np.arctan2(abs(V[t, 0].mean()), V[t, 2].mean() - zc))   # angle from the front
        moved_total = 0.0
        for k, t in enumerate(ts):
            if k == 0:
                gap = side * out[t, 0].min() if side > 0 else -out[t, 0].max()   # distance to the midline
                if gap > 0: out[t, 0] -= side * gap
                moved_total += max(gap, 0)
                continue
            prev = ts[k - 1]
            d, j = cKDTree(out[prev]).query(out[t])
            gap = d.min()
            if gap > 2e-5:                               # > 0.02 mm: slide toward the neighbour
                i = np.argmin(d)
                direction = out[prev][j[i]] - out[t][i]; direction[1] = 0.0
                n = np.linalg.norm(direction)
                if n > 0:
                    step = direction / n * (gap - 1e-5)
                    for tt in ts[k:]: out[tt] += step   # the rest of the arch follows
                    moved_total += gap
        print(f"  {'upper' if upper else 'lower'} {'left ' if side < 0 else 'right'}: closed {moved_total*1000:.2f} mm of gaps")
    # Tooth identity by order along the arch from the midline (1 central,
    # 2 lateral, 3 canine...), which survives the sliding above.
    zcr = out[:, 2].min() - 0.005
    rank_of = {}
    for side in (-1, 1):
        ts_ = [t for t in teeth if np.sign(out[t, 0].mean()) == side]
        ts_.sort(key=lambda t: np.arctan2(abs(out[t, 0].mean()), out[t, 2].mean() - zcr))
        for k, t in enumerate(ts_): rank_of[id(t)] = k + 1

    # Veneer-style front teeth (the look of the reference photos): the incisal
    # half of each incisor is widened along the arch so neighbours touch almost
    # down to the edge -- no V notches, squarer corners, one continuous white
    # row -- and the incisors are lengthened a little (laterals less).
    zc = out[:, 2].min() - 0.005
    for t in teeth:
        c = out[t].mean(0)
        if rank_of[id(t)] > 2:                           # incisors only (canines keep their point)
            continue
        y = out[t, 1]
        tipward = (y.max() - y) if upper else (y - y.min())
        f = tipward / tipward.max()
        radial = np.array([c[0], 0.0, c[2] - zc]); radial /= np.linalg.norm(radial)
        tang = np.array([radial[2], 0.0, -radial[0]])    # along the arch, in the occlusal plane
        widen = 1.0 + 0.10 * np.clip((f - 0.35) / 0.65, 0, 1) ** 1.5
        rel = out[t] - c
        along = rel @ tang
        out[t] += np.outer(along * (widen - 1.0), tang)
        central = abs(c[0]) < 0.0065
        grow = (0.0008 if central else 0.0006) * (1.0 if upper else 0.6)
        out[t, 1] += (-1 if upper else 1) * grow * f ** 1.2
    if FANG > 0:
        for t in teeth:
            cx = out[t, 0].mean()
            if rank_of[id(t)] != 3:                     # canines only (3rd from the midline)
                continue
            y = out[t, 1]
            tipward = (y.max() - y) if upper else (y - y.min())   # 0 at the gum, max at the cusp
            f = tipward / tipward.max()
            w = np.clip((f - 0.55) / 0.45, 0, 1)
            cusp = out[t][np.argmax(f)]
            amt = (FANG / 1000.0) * (1.0 if upper else 0.0)   # only the upper canines are fangs
            if amt == 0.0: continue
            out[t, 1] += (-1 if upper else 1) * amt * w ** 1.5
            for a in (0, 2):                             # taper toward the cusp tip
                out[t, a] += (cusp[a] - out[t, a]) * 0.35 * w ** 2
            print(f"  {'upper' if upper else 'lower'} canine at x {cx*1000:+.1f} mm: cusp +{amt*1000:.1f} mm, tapered")
    return out

parts = {nm: load(src) for nm, src in [("teeth_top", "Teeth_Top_Low_Mesh"), ("teeth_bottom", "Teeth_Bottom_Low_Mesh"),
                                        ("gums_top", "Gums_Top_Low_Mesh"), ("gums_bottom", "Gums_Bottom_Low_Mesh")]}

for nm in ("teeth_top", "teeth_bottom"):
    V_, F_ = parts[nm]
    parts[nm] = (perfect_arch(V_, F_, nm == "teeth_top"), F_)

def straighten_line(parts):
    """A nearly straight occlusal line, like the reference photos. The sculpt's
    upper edges climb steeply toward the back (premolars 2.3 mm and molars up to
    8 mm above the centrals): a curved row, and the fang hung alone below its
    neighbours. Each upper tooth is moved vertically so its edge sits at the
    ideal height above the central incisors' edge; the gums follow, and the lower
    arch gets the same moves so the bite still meets. Targets (mm, real size):
    lateral +0.5, canine 0, premolars +0.6/+0.8, molars +1.1/+1.4/+1.7."""
    V, F = parts["teeth_top"]
    m = trimesh.Trimesh(V, F, process=False)
    lab = trimesh.graph.connected_component_labels(m.face_adjacency, node_count=len(F))
    zc = V[:, 2].min() - 0.005
    ang = lambda P: np.arctan2(np.abs(P[:, 0]), P[:, 2] - zc)
    teeth = [np.unique(F[lab == c]) for c in range(lab.max() + 1)]
    target_mm = [0.0, 0.5, 0.0, 0.6, 0.8, 1.1, 1.4, 1.7]
    per_side = {}
    for side in (-1, 1):
        ts = sorted([t for t in teeth if np.sign(V[t, 0].mean()) == side], key=lambda t: ang(V[t]).mean())
        edge0 = V[ts[0], 1].min()
        for k, t in enumerate(ts):
            want = edge0 + target_mm[min(k, 7)] / 1000.0 / 1.285          # sculpt units (metres before the 1.285 fit)
            per_side.setdefault(side, []).append((ang(V[t]).mean(), want - V[t, 1].min()))
    for side in per_side:
        per_side[side].sort()
        print("  edge line, side %+d: moves (mm) " % side + " ".join(f"{d*1285:+.1f}" for a, d in per_side[side]))
    def delta(P):
        out = np.zeros(len(P))
        for side in (-1, 1):
            a_, d_ = np.array([a for a, d in per_side[side]]), np.array([d for a, d in per_side[side]])
            sel = np.sign(P[:, 0]) == side if side > 0 else P[:, 0] < 0
            out[sel] = np.interp(ang(P[sel]), a_, d_)
        return out
    for nm in parts:
        Vn, Fn = parts[nm]
        if nm == "teeth_top":                                   # whole teeth move rigidly
            Vn = Vn.copy()
            for t in teeth:
                side = np.sign(Vn[t, 0].mean())
                a_, d_ = np.array([a for a, d in per_side[side]]), np.array([d for a, d in per_side[side]])
                Vn[t, 1] += np.interp(ang(Vn[t]).mean(), a_, d_)
        else:                                                   # gums and the lower arch follow smoothly
            Vn = Vn.copy(); Vn[:, 1] += delta(Vn)
        parts[nm] = (Vn, Fn)

def square_corners(V, F, upper):
    """Incisal corners of the front four teeth: from rounded to nearly square,
    so the edges read as straight -- pull the corner region of each incisal
    third toward the edge height."""
    m = trimesh.Trimesh(V, F, process=False)
    lab = trimesh.graph.connected_component_labels(m.face_adjacency, node_count=len(F))
    zc = V[:, 2].min() - 0.005
    out = V.copy()
    teeth = [np.unique(F[lab == c]) for c in range(lab.max() + 1)]
    for side in (-1, 1):
        ts = sorted([t for t in teeth if np.sign(V[t, 0].mean()) == side], key=lambda t: np.arctan2(abs(V[t, 0].mean()), V[t, 2].mean() - zc))
        for t in ts[:2]:
            c = V[t].mean(0); r = np.array([c[0], 0, c[2] - zc]); r /= np.linalg.norm(r); tg = np.array([r[2], 0, -r[0]])
            along = (V[t] - c) @ tg; half = np.abs(along).max()
            y = V[t, 1]; edge = y.min() if upper else y.max()
            h = np.ptp(y)
            d = np.abs(y - edge)                                  # distance from the edge
            band = np.clip(1 - d / (0.25 * h), 0, 1)              # incisal quarter
            side_w = np.clip((np.abs(along) / half - 0.45) / 0.55, 0, 1) ** 2
            out[t, 1] = y + (edge - y) * 0.7 * band * side_w
    return out

straighten_line(parts)
for nm in ("teeth_top", "teeth_bottom"):
    V_, F_ = parts[nm]
    parts[nm] = (square_corners(V_, F_, nm == "teeth_top"), F_)

# Which end of the CGTrader arch is the front? The front is the narrow end.
Vt = parts["teeth_top"][0]
z = Vt[:, 2]; zr = z.max() - z.min()
w_hi = np.ptp(Vt[z > z.max() - 0.15 * zr, 0]); w_lo = np.ptp(Vt[z < z.min() + 0.15 * zr, 0])
front_is_max = w_hi < w_lo
print(f"CGTrader arch: front at {'+z' if front_is_max else '-z'} (end widths {w_hi*100:.2f} / {w_lo*100:.2f} cm)")
if not front_is_max:                                # turn it to face +z like GNM
    R = np.diag([-1.0, 1.0, -1.0])
    for k in parts: parts[k] = (parts[k][0] @ R.T, parts[k][1])
    Vt = parts["teeth_top"][0]

gmin, gmax = gnm_up_teeth.min(0), gnm_up_teeth.max(0)
cmin, cmax = Vt.min(0), Vt.max(0)
s0 = (gmax[0] - gmin[0]) / (cmax[0] - cmin[0])
front_g = np.array([0.0, gmin[1], gmax[2]]); front_c = np.array([0.0, cmin[1], cmax[2]])
M0 = np.eye(4); M0[:3, :3] *= s0; M0[:3, 3] = front_g - s0 * front_c
sample = Vt[np.random.default_rng(7).choice(len(Vt), min(20000, len(Vt)), replace=False)]
M, _, cost = trimesh.registration.icp(sample, gnm_up_teeth, initial=M0, threshold=1e-7, max_iterations=80, reflection=False, scale=True)
scale = np.cbrt(np.linalg.det(M[:3, :3]))
print(f"fit: start scale {s0:.3f}, ICP scale {scale:.3f}, mean sq. error {cost:.2e} m^2")

Y_OCC = -0.1      # incisal contact height (cm), as in build_body.py
# GNM's arch is ~29% wider than these teeth. Scaling them uniformly to fit
# also made them 29% too TALL: the lower incisors came out below the lower
# lip. "natural": the arch (x, z) is fitted, the crown heights (y) keep the
# sculptor's real size, pivoting on the biting plane so the bite stays put.
# "uniform:s" (recommended): ONE scale in every direction and no rotation --
# each tooth keeps the sculptor's exact shape, thickness and inclination; the
# arch is placed by its front incisors (incisal edge + labial face on GNM's).
# The other modes stretch the teeth (x/z by the fit, y not), which made them
# too thick front-to-back and tilted outward.
KY = 1.0 / scale if HEIGHT == "natural" else 1.0
if HEIGHT.startswith("uniform"):
    SU = float(HEIGHT.split(":")[1]) if ":" in HEIGHT else 1.15
    front_c2 = np.array([0.0, Vt[:, 1].min(), Vt[:, 2].max()])        # CGT: incisal edge, labial face
    T = front_g - SU * front_c2
    def xf(P):
        return ((P * SU + T) - mouth_c) * 100.0
    print(f"uniform scale {SU:.3f}, no rotation (teeth keep their true shape)")
else:
    def xf(P):
        Q = ((P @ M[:3, :3].T + M[:3, 3]) - mouth_c) * 100.0     # -> cm, mouth frame
        Q[:, 1] = Y_OCC + (Q[:, 1] - Y_OCC) * KY
        return Q
    print(f"crown height scale {KY * scale:.3f} of the sculpt ({HEIGHT})")

def report(P, F, upper):
    """Upper central incisor vs dental norms: crown inclination (labial face
    from vertical, normal ~15-25 deg forward), labio-lingual thickness (~7 mm),
    width (~8.5 mm), height (~10.5 mm)."""
    m = trimesh.Trimesh(P, F, process=False)
    lab = trimesh.graph.connected_component_labels(m.face_adjacency, node_count=len(F))
    best = None
    for c in range(lab.max() + 1):
        v = np.unique(F[lab == c]); ctr = P[v].mean(0)
        if 0 < ctr[0] < 0.6 and (best is None or ctr[2] > best[1][2]): best = (v, ctr)
    v, ctr = best; Q = P[v]
    y = Q[:, 1]; edge = y.min() if upper else y.max()
    crown = Q[np.abs(Q[:, 1] - edge) < 0.9]                     # the visible ~9 mm
    lo = crown[np.abs(crown[:, 1] - edge) < 0.15]; hi = crown[np.abs(crown[:, 1] - edge) > 0.75]
    front_lo, front_hi = lo[:, 2].max(), hi[:, 2].max()
    incl = np.degrees(np.arctan2(front_lo - front_hi, abs(lo[:, 1].mean() - hi[:, 1].mean())))
    mid = Q[np.abs(Q[:, 1] - (edge + (0.45 if upper else -0.45))) < 0.08]
    print(f"  upper central incisor: inclination {incl:+.1f} deg forward (norm +15..+25), "
          f"thickness {np.ptp(mid[:, 2])*10:.1f} mm (norm ~7), width {np.ptp(Q[:, 0])*10:.1f} mm (norm ~8.5), "
          f"height {np.ptp(Q[:, 1])*10:.1f} mm incl. root stub")

from scipy.spatial import cKDTree

def bake_teeth(P, F, gums_P, upper):
    """Per-vertex shading data (cm frame): what makes 16 teeth read as 16 teeth.
    shadow 0..1: 0 where a neighbouring tooth or the gum is within 0.3 mm (the
                 dark line between teeth / at the gum line), 1 when open.
    tip    0..1: 0 at the gum, 1 at the biting edge (translucent enamel)."""
    m = trimesh.Trimesh(P, F, process=False)
    lab = trimesh.graph.connected_component_labels(m.face_adjacency, node_count=len(F))
    vlab = np.zeros(len(P), int)
    for c in range(lab.max() + 1): vlab[np.unique(F[lab == c])] = c
    tree = cKDTree(P)
    dd, ii = tree.query(P, k=24)
    other = vlab[ii] != vlab[:, None]
    dn = np.where(other, dd, np.inf).min(1)                       # to the nearest OTHER tooth
    dg = cKDTree(gums_P).query(P)[0]                              # to the gum
    sm = lambda a, b, x: np.clip((x - a) / (b - a), 0, 1) ** 2 * (3 - 2 * np.clip((x - a) / (b - a), 0, 1))
    shadow = np.minimum(sm(0.03, 0.14, dn), 0.35 + 0.65 * sm(0.02, 0.10, dg))
    tip = np.zeros(len(P))
    for c in range(vlab.max() + 1):
        v = vlab == c; y = P[v, 1]
        t = (y.max() - y) if upper else (y - y.min())
        tip[v] = t / max(t.max(), 1e-6)
    return shadow, tip

# Ideal bite (the look of the reference photos): the upper incisors overlap
# the lower ones by ~2 mm vertically (overbite) and sit ~1-2 mm in front
# (overjet), so the lower row hides behind the uppers and the lower lip.
OVERBITE, OVERJET = 0.15, 0.10                       # cm
def to_lower(P): P = P.copy(); P[:, 1] -= OVERBITE; P[:, 2] -= OVERJET; return P
_xf_plain = xf
def xf_part(nm, P):
    Q = _xf_plain(P)
    return to_lower(Q) if nm.endswith("bottom") else Q

with open(OUT, "wb") as f:
    f.write(b"HSM1"); f.write(struct.pack("<ii", 4, 0))
    for nm, mat in [("teeth_top", 1), ("teeth_bottom", 1), ("gums_top", 5), ("gums_bottom", 5)]:
        V, F = parts[nm]
        P = xf_part(nm, V).astype("<f4")
        f.write(nm.encode().ljust(32, b"\0"))
        f.write(struct.pack("<iii", mat, len(P), len(F)))
        f.write(P.tobytes())
        uv = np.zeros((len(P), 2)); lip = np.zeros(len(P))
        if nm.startswith("gums"):
            # Gum shading data: distance (cm) to its own teeth. Close: the free
            # margin (darker, redder band hugging each tooth); <~4 mm: attached
            # gingiva (coral, firm, stippled); beyond: alveolar mucosa (redder,
            # smooth, wet). u = 1 + margin weight, v = distance.
            tn = "teeth_top" if nm == "gums_top" else "teeth_bottom"
            dt = cKDTree(xf_part(tn, parts[tn][0])).query(P.astype(np.float64))[0]
            lip = 1.0 + np.clip(1.0 - dt / 0.08, 0, 1); uv[:, 1] = dt
            print(f"  {nm}: baked gum margin / attached gingiva / mucosa zones")
        if nm.startswith("teeth"):
            gn = "gums_top" if nm == "teeth_top" else "gums_bottom"
            gums = xf_part(gn, parts[gn][0])
            shadow, tip = bake_teeth(P.astype(np.float64), F, gums, nm == "teeth_top")
            lip = 1.0 + shadow; uv[:, 1] = tip                  # 1+shadow: >0 marks baked teeth for the shader
            print(f"  {nm}: baked contact shadow (mean {shadow.mean():.2f}) and edge translucency")
        f.write(uv.astype("<f4").tobytes())
        f.write(lip.astype("<f4").tobytes())
        f.write(F.astype("<i4").tobytes())
        f.write(struct.pack("<i", 0))                       # no actions
        if nm == "teeth_top": report(P.astype(np.float64), F, True)
        b0, b1 = P.min(0), P.max(0)
        print(f"{nm:13s} v={len(P):6d} f={len(F):6d}  cm min {np.round(b0, 2)} max {np.round(b1, 2)}")
print("wrote", OUT)
