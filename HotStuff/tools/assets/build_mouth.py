"""Build HotStuff's 3-D mouth asset (assets/mouth.hsm).

Sources
  * Google GNM Head v3 (Apache-2.0): lips, the skin around them, the inner
    mouth wall ("mouth_sock") and the measured expression / tongue spaces.
  * CGTrader "Free Eyes and Inner Mouth" (user-downloaded): sculpted teeth,
    gums and tongue, aligned onto GNM's teeth.

Named controls are made by projecting a rough intended displacement onto the
MEASURED deformation space (GNM's lower-face / tongue bases), regularised, so
every control is a real human deformation: lips stretch only as far and in the
ways real lips do, the tongue only moves the way a tongue moves.

usage: build_mouth.py <gnm_head.npz> <cgtrader_split_dir> <out.hsm> [--preview out.obj]
"""
import struct
import sys
import numpy as np
import trimesh
import fast_simplification
from scipy.spatial import cKDTree

GNM_PATH, CGT_DIR, OUT = sys.argv[1], sys.argv[2], sys.argv[3]
PREVIEW = sys.argv[sys.argv.index("--preview") + 1] if "--preview" in sys.argv else None

d = np.load(GNM_PATH)
V0 = d["template_vertex_positions"].astype(np.float64)
TRI = d["triangles"]
TRI_UV = d["triangle_uvs"]
groups = {str(k): v for k, v in zip(d["vertex_group_names"], d["vertex_groups"])}
names = [str(x) for x in d["expression_names"]]
EB = d["expression_basis"].astype(np.float64)          # (383, N, 3)
N = len(V0)

idx_face = [i for i, n in enumerate(names) if n.startswith("lower_face_region")]
idx_tongue = [i for i, n in enumerate(names) if n.startswith("tongue")]

g = lambda k: groups[k] > 0.5
lip_u, lip_l = groups["upper_lip"], groups["lower_lip"]
reg = g("upper_lip_region") | g("lower_lip_region") | g("upper_lip") | g("lower_lip")
sock = g("mouth_sock")
tongue = g("tongue")
up_tg = g("upper_teeth_and_gums")
lo_tg = g("lower_teeth_and_gums")
chin = g("chin_region")

lipline_y = 0.5 * (V0[g("upper_lip")][:, 1].min() + V0[g("lower_lip")][:, 1].max())
# Slimmer, more elegant lower lip: the GNM average lower lip is heavy. Compress
# the lower vermilion toward the lip line (18% in height) and back (12% depth).
_ll = groups["lower_lip"]
_zb = V0[g("lower_lip")][:, 2].min()
V0[:, 1] += 0.18 * _ll * (lipline_y - V0[:, 1])
V0[:, 2] -= 0.12 * _ll * (V0[:, 2] - _zb)
mouth_c = np.array([0.0, lipline_y, V0[g("upper_lip")][:, 2].max()])
print("mouth centre", np.round(mouth_c, 4))

# Jaw hinge (temporomandibular joint): ~1 cm above the lip line, ~10 cm behind the lips.
pivot = np.array([0.0, lipline_y + 0.012, mouth_c[2] - 0.095])
JAW_DEG = 22.0


def rot_x(P, deg, c=pivot):
    a = np.radians(deg)
    R = np.array([[1, 0, 0], [0, np.cos(a), -np.sin(a)], [0, np.sin(a), np.cos(a)]])
    return (P - c) @ R.T + c


def solve(target, weight, basis_idx, lam=0.02, clamp=3.5):
    """Least squares: sum_k c_k B_k ~ target on weighted vertices."""
    B = EB[basis_idx]                                  # (K, N, 3)
    w = np.sqrt(weight)[None, :, None]
    A = (B * w).reshape(len(basis_idx), -1).T          # (3N, K)
    y = (target * w[0]).reshape(-1)
    G = A.T @ A
    # Damping relative to the data scale (lam = fraction of the mean diagonal).
    c = np.linalg.solve(G + lam * np.trace(G) / len(G) * np.eye(len(G)), A.T @ y)
    c = np.clip(c, -clamp, clamp)
    disp = np.tensordot(c, B, axes=1)
    err = np.linalg.norm((disp - target) * w[0]) / (np.linalg.norm(target * w[0]) + 1e-12)
    return disp, err


# ── Intended displacements (the solver turns them into measured human ones) ──
x, y, z = V0[:, 0], V0[:, 1], V0[:, 2]
lipw = np.clip(groups["upper_lip_region"] + groups["lower_lip_region"] + lip_u + lip_l, 0, 1)
upper_side = (y > lipline_y).astype(float)
lower_side = 1 - upper_side
corner = np.clip(np.abs(x) / 0.025, 0, 1)

T = {}
W_mouth = np.where(reg | sock | chin, 1.0, 0.0) + np.where(up_tg, 2.0, 0.0) + 0.05
# Lip controls: only the lips are specified; cheeks, chin and the inner wall
# follow however real faces do (weight ~0), the skull-fixed upper teeth stay put.
W_lips = np.where(reg, 1.0, 0.0) + np.where(up_tg, 2.0, 0.0) + 0.002
zero = np.zeros_like(V0)

# jaw: lower lip, chin, lower teeth & gums, (tongue rides 70%) rotate down
jt = zero.copy()
low_parts = lo_tg | chin | (reg & (y < lipline_y))
jt[low_parts] = rot_x(V0[low_parts], JAW_DEG) - V0[low_parts]
jt[tongue] = rot_x(V0[tongue], 0.7 * JAW_DEG) - V0[tongue]
T["jaw"] = (jt, W_mouth + 3.0 * low_parts)

def lipfield(fn):
    t = zero.copy()
    t[reg] = fn(V0[reg], lipw[reg][:, None])
    return t

# Real lips stretch in zones: the corners (commissures) travel, the centre and
# cupid's bow mostly stay; a pucker pulls the corners in and pouts the centre.
hw = 0.025
def cz(P): return np.clip(np.abs(P[:, 0]) / hw, 0, 1)
T["round"] = (lipfield(lambda P, w: w * np.c_[-0.0075 * np.sign(P[:, 0]) * cz(P) ** 1.5,
                                              0.0 * P[:, 0],
                                              np.where(P[:, 1] > lipline_y, 0.0065, 0.0035) * (1 - cz(P) ** 2) - 0.0015 * cz(P) ** 2]), W_lips)
T["spread"] = (lipfield(lambda P, w: w * np.c_[0.007 * np.sign(P[:, 0]) * cz(P) ** 2,
                                               0.0025 * cz(P) ** 2,
                                               -0.004 * cz(P) ** 2]), W_lips)
T["protrude"] = (lipfield(lambda P, w: w * np.c_[0 * P[:, 0], 0 * P[:, 0], 0.007 * (1 - 0.6 * cz(P) ** 2)]), W_lips)
T["upper_raise"] = (lipfield(lambda P, w: w * (P[:, 1:2] > lipline_y) * np.c_[0 * P[:, 0], 0.004 + 0 * P[:, 0], 0.001 + 0 * P[:, 0]]), W_lips)
T["lower_drop"] = (lipfield(lambda P, w: w * (P[:, 1:2] < lipline_y) * np.c_[0 * P[:, 0], -0.005 + 0 * P[:, 0], 0.002 + 0 * P[:, 0]]), W_lips)
T["lower_raise"] = (lipfield(lambda P, w: w * (P[:, 1:2] < lipline_y) * np.c_[0 * P[:, 0], 0.003 + 0 * P[:, 0], 0 * P[:, 0]]), W_lips)

# Tongue: parametrise along its length (root -> tip = +z).
tv = V0[tongue]
tz0, tz1 = tv[:, 2].min(), tv[:, 2].max()
s_all = np.clip((z - tz0) / (tz1 - tz0), 0, 1)
W_t = np.where(tongue, 1.0, 0.0) + 0.02
def tfield(fn):
    t = zero.copy()
    t[tongue] = fn(V0[tongue], s_all[tongue][:, None])
    return t
T["tip_out"] = (tfield(lambda P, s: np.c_[0 * s[:, 0], -0.003 * s[:, 0] ** 2, 0.05 * s[:, 0] ** 1.5]), W_t)
T["tip_up"] = (tfield(lambda P, s: np.c_[0 * s[:, 0], 0.012 * s[:, 0] ** 2, -0.002 * s[:, 0] ** 2]), W_t)
T["tip_lat"] = (tfield(lambda P, s: np.c_[0.012 * s[:, 0] ** 2, 0 * s[:, 0], 0 * s[:, 0]]), W_t)
T["body_up"] = (tfield(lambda P, s: np.c_[0 * s[:, 0], 0.009 * np.exp(-((s[:, 0] - 0.45) / 0.25) ** 2), 0 * s[:, 0]]), W_t)
T["body_fwd"] = (tfield(lambda P, s: np.c_[0 * s[:, 0], 0 * s[:, 0], 0.007 * (1 - 0.5 * s[:, 0])]), W_t)

def keep_thickness(disp):
    """A lip keeps its thickness: every vertical slice of each lip (vermilion)
    moves as one piece in y and z (it may travel, pout, rise or drop, but the
    inner edge and the border move together). x is left as measured, so the
    corners still slide in and out. Blended in by lip-ness for a seamless skin."""
    out = disp.copy()
    for grp in ("upper_lip", "lower_lip"):
        wgt = groups[grp]
        idx = np.where(wgt > 0.05)[0]
        xs = V0[idx, 0]
        # Smooth (Gaussian, sigma 2.5 mm) average of the y/z motion across the
        # lip's neighbouring slices: no hard slice edges, no dents.
        K = np.exp(-((xs[:, None] - xs[None, :]) / 0.0025) ** 2) * wgt[idx][None, :]
        K /= K.sum(1, keepdims=True)
        mean_yz = K @ disp[idx, 1:]
        w = wgt[idx][:, None]
        out[idx, 1:] = disp[idx, 1:] * (1 - w) + mean_yz * w
    return out


ACT = {}
for k, (tgt, w) in T.items():
    if k in ("tip_out", "tip_up", "tip_lat", "body_up", "body_fwd"):
        disp, err = solve(tgt, w, idx_tongue, lam=0.01, clamp=4.0)
        disp[~tongue] = 0
    else:
        disp, err = solve(tgt, w, idx_face, lam=0.02)
        if k == "jaw":
            # The measured lower-face space knows lips/chin; teeth & tongue follow the hinge exactly.
            disp[lo_tg] = jt[lo_tg]
            disp[tongue] = jt[tongue]
        disp[up_tg] = 0
    if k == "jaw":
        # Opening the jaw barely moves the UPPER lip (it hangs from the maxilla);
        # the fit dragged it ~5 mm down, hiding the upper teeth in "AA".
        up = np.clip((y - lipline_y) / 0.004, 0, 1)[:, None] * (reg | sock)[:, None]
        disp = disp * (1 - 0.85 * up)
    if k in ("jaw", "round", "spread", "protrude", "upper_raise", "lower_drop", "lower_raise"):
        disp = keep_thickness(disp)
    ACT[k] = disp
    print(f"action {k:12s} fit err {err:.2f}  max move {np.abs(disp).max()*1000:.1f} mm")
    lo_c = np.argmin(np.where(g("lower_lip"), np.abs(x) + np.abs(y - lipline_y - 0.004), 9))
    up_c = np.argmin(np.where(g("upper_lip"), np.abs(x) + np.abs(y - lipline_y + 0.004), 9))
    if k in ("jaw", "round", "spread", "upper_raise", "lower_drop"):
        print(f"         lower-lip centre moves {np.round(disp[lo_c]*1000,1)} mm, upper-lip centre {np.round(disp[up_c]*1000,1)} mm")

# ── The inner mouth wall is attached to the lips ───────────────────────────
# Lip controls were fitted with the wall left free, so at a pucker the lips
# moved in while the wall's corners stayed out and poked past the lips. Near
# the opening the wall now carries the motion of the lip tissue it is attached
# to, blending into its own measured motion deeper in (falloff ~1 cm).
_sock_i = np.where(sock)[0]
_lip_i = np.where(reg & ~sock)[0]
_d, _nn = cKDTree(V0[_lip_i]).query(V0[_sock_i], k=4)
_w = 1.0 / np.maximum(_d, 1e-5); _w /= _w.sum(1, keepdims=True)
_b = np.exp(-(_d[:, 0] / 0.010) ** 2)[:, None]
for k in ("jaw", "round", "spread", "protrude", "upper_raise", "lower_drop", "lower_raise"):
    follow = np.einsum("nk,nkd->nd", _w, ACT[k][_lip_i][_nn])
    ACT[k][_sock_i] = _b * follow + (1 - _b) * ACT[k][_sock_i]
print("inner wall: %d vertices, %d follow the lips closely (within 5 mm)" % (len(_sock_i), int((_d[:, 0] < 0.005).sum())))

# ── CGTrader parts aligned onto GNM's teeth ────────────────────────────────
def load_part(name):
    q = np.load(f"{CGT_DIR}/{name}.npz")
    return q["V"].astype(np.float64), q["F"].astype(np.int64)

def decimate(Vp, Fp, target_faces):
    if len(Fp) <= target_faces:
        return Vp, Fp
    r = 1.0 - target_faces / len(Fp)
    v2, f2 = fast_simplification.simplify(Vp.astype(np.float32), Fp.astype(np.int32), target_reduction=r)
    return v2.astype(np.float64), f2.astype(np.int64)

up_teeth_g = V0[g("teeth") & up_tg]
Vtt, Ftt = load_part("Teeth_Top_High_Mesh")
Vtt, Ftt = decimate(Vtt, Ftt, 40000)
# Initial similarity: match widths + front incisor point, then ICP with scale.
def bbox(P): return P.min(0), P.max(0)
gmin, gmax = bbox(up_teeth_g); cmin, cmax = bbox(Vtt)
s0 = (gmax[0] - gmin[0]) / (cmax[0] - cmin[0])
front_g = np.array([0, gmin[1], gmax[2]]); front_c = np.array([0, cmin[1], cmax[2]])
M0 = np.eye(4); M0[:3, :3] *= s0; M0[:3, 3] = front_g - s0 * front_c
mat, _, cost = trimesh.registration.icp(Vtt, up_teeth_g, initial=M0, threshold=1e-7, max_iterations=60, reflection=False, scale=True)
print("teeth alignment scale %.3f, icp cost %.2e m^2" % (np.cbrt(np.linalg.det(mat[:3, :3])), cost))
xf = lambda P: P @ mat[:3, :3].T + mat[:3, 3]

parts = []   # (name, material, V, F, UV, lipness, {action: deltas})
def add_part(name, mat_id, Vp, Fp, uv=None, lipness=None, actions=None):
    parts.append((name, mat_id, Vp, Fp,
                  uv if uv is not None else np.zeros((len(Vp), 2)),
                  lipness if lipness is not None else np.zeros(len(Vp)),
                  actions or {}))

# Teeth / gums: upper fixed, lower follow the jaw hinge exactly.
# (Teeth and gums now come from GNM itself -- see below. The CGTrader ones had
# to be scaled 1.29x to fit, pushed through GNM's lip lining and showed as
# extra "rows" and gums below the tooth edges.)

# (Tongue: GNM's own -- added with the teeth below, so all parts share one anatomy.)

# GNM surfaces: lips + surrounding skin (fading out), and the inner mouth wall.
def gnm_sub(mask_v, mat_id, subdiv):
    keep = mask_v[TRI].all(1)
    F = TRI[keep]
    UVt = TRI_UV[keep]
    used, inv = np.unique(F.reshape(-1), return_inverse=True)
    Fl = inv.reshape(-1, 3)
    Vp = V0[used]
    uv = np.zeros((len(used), 2)); uv[Fl.reshape(-1)] = UVt.reshape(-1, 2)
    lipness = np.clip(lip_u[used] + lip_l[used], 0, 1)
    acts = {k: v[used] for k, v in ACT.items() if np.abs(v[used]).max() > 1e-6}
    # Loop subdivision (smooth limit surface). It is LINEAR in the vertex data
    # for a fixed topology, so subdividing rest and rest+delta separately and
    # differencing keeps every measured blendshape exact.
    if subdiv > 0:
        def loop(P):
            v, f = trimesh.remesh.subdivide_loop(P, Fl, iterations=subdiv)
            return v, f
        Vn, Fn = loop(Vp)
        for k in list(acts):
            acts[k] = loop(Vp + acts[k])[0] - Vn
        aux = np.c_[uv, lipness]
        aux = loop(np.c_[aux[:, 0], aux[:, 1], aux[:, 2]])[0]
        uv, lipness = aux[:, :2], np.clip(aux[:, 2], 0, 1)
        Vp, Fl = Vn, Fn
    return Vp, Fl, uv, lipness, acts

# Teeth and gums: GNM's own, measured together with its lips and mouth lining,
# so they fit exactly (no interpenetration, standard shapes). Smoothed with
# Loop subdivision; the lower set follows the jaw hinge (its "jaw" action).
for nm, grp, side, mat_id in [("teeth_top", "teeth", up_tg, 1), ("teeth_bottom", "teeth", lo_tg, 1),
                              ("gums_top", "gums", up_tg, 5), ("gums_bottom", "gums", lo_tg, 5)]:
    Vg, Fg, uvg, lg_, ag = gnm_sub(g(grp) & side, mat_id, 2)
    ag = {k: v for k, v in ag.items() if k == "jaw"}
    add_part(nm, mat_id, Vg, Fg, uvg, np.zeros(len(Vg)), ag)
    print(f"GNM {nm}: {len(Vg)} vertices")

# Tongue: GNM's measured tongue (with its measured motions), smoothed.
Vtg, Ftg, uvtg, ltg, atg = gnm_sub(tongue, 2, 2)
atg = {k: v for k, v in atg.items() if k in ("jaw", "tip_out", "tip_up", "tip_lat", "body_up", "body_fwd")}
add_part("tongue", 2, Vtg, Ftg, uvtg, np.zeros(len(Vtg)), atg)
print(f"GNM tongue: {len(Vtg)} vertices, {np.ptp(Vtg[:,0])*100:.1f} cm wide, {np.ptp(Vtg[:,2])*100:.1f} cm long")

skin_ring = (reg | g("upper_lip") | g("lower_lip")) & ~sock
Vl, Fl, uvl, lp, al = gnm_sub(skin_ring, 0, 3)
# Distance (cm) from each vertex to the nearest lipstick point at rest: the
# renderer keeps a thin tissue band (corners/commissures) and fades beyond it.
_ver = lp > 0.5
_dist, _ = cKDTree(Vl[_ver]).query(Vl)
uvl[:, 1] = _dist * 100.0
add_part("lips", 0, Vl, Fl, uvl, lp, al)
Vs, Fs, uvs, ls, as_ = gnm_sub(sock, 4, 1)
add_part("mouth_wall", 4, Vs, Fs, uvs, ls, as_)
# Invisible face mask (drawn depth-only): the rest of the face near the mouth,
# so nothing inside (molars, gums) can ever show beside the lips.
near = np.linalg.norm((V0 - mouth_c) * [1.0, 1.0, 0.6], axis=1) < 0.075
mask_v = g("skin_exterior") & near & ~skin_ring & ~sock
keepF = mask_v[TRI].any(1) & ~skin_ring[TRI].all(1) & near[TRI].all(1) & ~sock[TRI].any(1)
Fsel = TRI[keepF]
usedm, invm = np.unique(Fsel.reshape(-1), return_inverse=True)
Fm = invm.reshape(-1, 3)
Vm = V0[usedm].copy()
# 0.4 mm behind the visible surface: it never fights it for the same pixels.
Vm -= trimesh.Trimesh(Vm, Fm, process=False).vertex_normals * 0.0004
am = {k: v[usedm] for k, v in ACT.items() if k in ("jaw", "round", "spread", "protrude", "upper_raise", "lower_drop", "lower_raise")}
uvm, lm = np.zeros((len(usedm), 2)), np.zeros(len(usedm))
add_part("face_mask", 3, Vm, Fm, uvm, lm, am)

# ── Re-centre to the mouth, centimetres, write ────────────────────────────
ACTION_NAMES = list(ACT.keys())
with open(OUT, "wb") as f:
    f.write(b"HSM1")
    f.write(struct.pack("<ii", len(parts), len(ACTION_NAMES)))
    for a in ACTION_NAMES:
        f.write(a.encode().ljust(16, b"\0"))
    for name, mat_id, Vp, Fp, uv, lipness, acts in parts:
        Vc = ((Vp - mouth_c) * 100.0).astype(np.float32)
        f.write(name.encode().ljust(32, b"\0"))
        f.write(struct.pack("<iii", mat_id, len(Vc), len(Fp)))
        f.write(Vc.tobytes())
        f.write(uv.astype(np.float32).tobytes())
        f.write(np.asarray(lipness, np.float32).tobytes())
        f.write(np.asarray(Fp, np.int32).tobytes())
        mask = 0
        for i, a in enumerate(ACTION_NAMES):
            if a in acts: mask |= 1 << i
        f.write(struct.pack("<i", mask))
        for i, a in enumerate(ACTION_NAMES):
            if a in acts:
                f.write((acts[a] * 100.0).astype(np.float32).tobytes())
        print(f"part {name:16s} mat {mat_id} v={len(Vc):6d} f={len(Fp):6d} actions={[a for a in ACTION_NAMES if a in acts]}")
print("wrote", OUT, "actions:", ACTION_NAMES)
# Thickness check: vertical extent of each lip's centre slice, rest vs each action.
for grp in ("upper_lip", "lower_lip"):
    sel = np.where((groups[grp] > 0.5) & (np.abs(V0[:, 0]) < 0.004))[0]
    t0 = np.ptp(V0[sel, 1]) * 1000
    ch = {k: round(np.ptp((V0 + ACT[k])[sel, 1]) * 1000 - t0, 2) for k in ("round", "protrude", "spread", "upper_raise", "lower_drop", "jaw")}
    print(f"thickness {grp}: {t0:.1f} mm at rest, change per action (mm): {ch}")
for name, mat_id, Vp, Fp, uv, lipness, acts in parts:
    if mat_id in (1, 5):
        moving = {a: float(np.abs(d).max() * 1000) for a, d in acts.items()}
        print(f"check {name:14s} moves only with: {moving if moving else 'nothing (fixed to the skull)'} mm")

if PREVIEW:
    meshes = [trimesh.Trimesh((p[2] - mouth_c) * 100, p[3], process=False) for p in parts]
    trimesh.util.concatenate(meshes).export(PREVIEW)
