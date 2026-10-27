"""Build HotStuff's PHYSICAL mouth (assets/mouth.hsb).

The mouth is a set of solid bodies, not shape blends:

  * SKULL  -- upper teeth, upper gums, palate: never move.
  * JAW    -- lower teeth, lower gums, floor of the mouth: one rigid bone that
              rotates about the temporomandibular hinge.
  * FACE TISSUE (lips, cheeks, chin) -- a volumetric soft body: the inside of
    Google GNM Head v3's skin + mouth-lining surface (capped at the neck = a
    closed solid, 5.6 litres), voxelised into hexahedra and split into
    tetrahedra. Two cells are joined only if the straight line between their
    centres stays inside the tissue (ray test), so the upper and lower lips are
    separate pieces that join only at the corners -- exactly like a real mouth.
  * TONGUE -- a second soft body: GNM's tongue surface capped into a solid.

Tissue is attached to bone where it really is (deep tissue, attached gingiva,
the edge of the simulated region). Muscles are real muscles: ring / sheet
muscles inside the tissue contract along their fibres (active strain, volume
kept), line muscles run from a bone origin to an insertion in the tissue.
Teeth, gums and the mouth lining are collision fields (signed distance).
The GNM render surfaces are EMBEDDED in the tissue (trilinear in the hex cells)
and Loop-subdivided by a fixed sparse matrix, so they follow the physics.

Units: cm, mouth centre = origin, x right, y up, z toward the viewer.
usage: build_body.py <gnm_head.npz> <out.hsb> [corners=0.55] [teeth=assets/mouth_cgt.hst]
"""
import struct
import sys
import time
import numpy as np
import scipy.sparse as sp
import trimesh
from scipy.spatial import cKDTree

GNM_PATH, OUT = sys.argv[1], sys.argv[2]
# Optional render-only sculpt of the visible lips (the tissue, muscles and
# collision are built from the unsculpted head either way):
#   corners=k   thin the lips toward the line where they meet near the corners
#               (0 = as before; 0.55 = the corner tapers to a fine crease)
OPTS = dict(a.split("=", 1) for a in sys.argv[3:] if "=" in a)
CORNERS = float(OPTS.get("corners", 0.0))
#   teeth=<file.hst>  collide against these teeth + gums (the ones that are DRAWN,
#               fit_cgt_teeth.py output) instead of GNM's coarse ones, so the
#               tongue and lips clash with what is seen and never pass through it
TEETH_HST = OPTS.get("teeth")
#   lipratio=1  render-only: lower lip fuller than the upper (~1:1.6 visible
#               height, the usual female proportion): upper x0.80, lower x1.02
LIPRATIO = OPTS.get("lipratio") == "1"
T0 = time.time()
np.random.seed(7)                                # surface sampling is random: make builds reproducible
def log(*a): print(f"[{time.time() - T0:6.1f}s]", *a, flush=True)

d = np.load(GNM_PATH)
V0 = d["template_vertex_positions"].astype(np.float64)
TRI = d["triangles"]
TRI_UV = d["triangle_uvs"]
groups = {str(k): v for k, v in zip(d["vertex_group_names"], d["vertex_groups"])}
g = lambda k: groups[k] > 0.5

# Same sculpt as before: a slimmer lower lip (the GNM average one is heavy).
lipline_y = 0.5 * (V0[g("upper_lip")][:, 1].min() + V0[g("lower_lip")][:, 1].max())
_ll = groups["lower_lip"]
_zb = V0[g("lower_lip")][:, 2].min()
V0[:, 1] += 0.18 * _ll * (lipline_y - V0[:, 1])
V0[:, 2] -= 0.12 * _ll * (V0[:, 2] - _zb)
mouth_c = np.array([0.0, lipline_y, V0[g("upper_lip")][:, 2].max()])
P0 = (V0 - mouth_c) * 100.0                     # cm, mouth frame
log("mouth centre (m)", np.round(mouth_c, 4))

HINGE = np.array([0.0, 1.2, -9.5])              # TMJ, cm (same as before)
Y_OCC = -0.1                                     # incisal contact height

up_tg, lo_tg = g("upper_teeth_and_gums"), g("lower_teeth_and_gums")
tongue_v = g("tongue")
lip_u, lip_l = groups["upper_lip"], groups["lower_lip"]


# ── helpers ────────────────────────────────────────────────────────────────
def submesh(mask_v):
    keep = mask_v[TRI].all(1)
    F = TRI[keep]
    used, inv = np.unique(F.reshape(-1), return_inverse=True)
    return used, inv.reshape(-1, 3), TRI_UV[keep]


def cap(V, F):
    """Close every boundary loop with a centroid fan -> watertight solid."""
    m = trimesh.Trimesh(V, F, process=False)
    e = m.edges[trimesh.grouping.group_rows(m.edges_sorted, require_count=1)]
    nxt = {a: b for a, b in e}
    loops, seen = [], set()
    for s in nxt:
        if s in seen:
            continue
        L = [s]; seen.add(s); c = nxt[s]
        while c != s and c not in seen:
            L.append(c); seen.add(c); c = nxt.get(c, s)
        loops.append(L)
    Vn, Fn = list(V), list(F)
    for L in loops:
        ci = len(Vn); Vn.append(V[L].mean(0))
        for i in range(len(L)):
            Fn.append([L[(i + 1) % len(L)], L[i], ci])
    out = trimesh.Trimesh(np.array(Vn), np.array(Fn), process=False)
    if out.volume < 0:
        out.invert()
    assert out.is_watertight, "capping failed"
    return out


def w_jaw_of(p):
    """How much a point on/inside the face follows the jaw (0 skull .. 1 jaw):
    the bite plane splits the face; ~1 cm transition (cheek lining stretches)."""
    t = np.clip((Y_OCC - p[..., 1]) / 1.2 + 0.5, 0, 1)
    return t * t * (3 - 2 * t)


# ── 1. Solids ──────────────────────────────────────────────────────────────
head_all = trimesh.Trimesh(P0, TRI, process=False)
head_piece = max(head_all.split(only_watertight=False), key=lambda q: len(q.vertices))
HEAD = cap(np.asarray(head_piece.vertices), np.asarray(head_piece.faces))
tu, tF, _ = submesh(tongue_v)
TONGUE = cap(P0[tu], tF)
log(f"head solid {HEAD.volume:.0f} cm3, tongue solid {TONGUE.volume:.1f} cm3")


# ── 2. Voxel soft body ─────────────────────────────────────────────────────
class Body:
    pass


def voxel_body(solid, lo, hi, h, keep_cell=None, name="", cut=None):
    """Hex cells whose centre is inside `solid`; cells joined only through
    tissue; nodes duplicated where tissue is separated (lips). Returns Body."""
    dims = np.ceil((np.array(hi) - np.array(lo)) / h).astype(int)
    ii, jj, kk = np.meshgrid(*[np.arange(n) for n in dims], indexing="ij")
    ijk = np.c_[ii.ravel(), jj.ravel(), kk.ravel()]
    cen = np.array(lo) + (ijk + 0.5) * h
    inside = solid.contains(cen)
    if keep_cell is not None:
        inside &= keep_cell(cen)
    ijk, cen = ijk[inside], cen[inside]
    nC = len(ijk)
    cid = -np.ones(dims, int)
    cid[ijk[:, 0], ijk[:, 1], ijk[:, 2]] = np.arange(nC)
    log(f"{name}: {nC} tissue cells ({h} cm)")
    # Face-adjacent pairs; joined only if the centre-centre segment stays inside.
    pairs = []
    for ax in range(3):
        nb = ijk.copy(); nb[:, ax] += 1
        ok = nb[:, ax] < dims[ax]
        a = np.where(ok)[0]
        b = cid[nb[ok, 0], nb[ok, 1], nb[ok, 2]]
        sel = b >= 0
        pairs.append(np.c_[a[sel], b[sel]])
    pairs = np.vstack(pairs)
    org = cen[pairs[:, 0]]
    dirs = cen[pairs[:, 1]] - org
    locs, ray_i, _ = solid.ray.intersects_location(org, dirs / h, multiple_hits=True)
    blocked = np.zeros(len(pairs), bool)
    if len(ray_i):
        tt = np.einsum("ij,ij->i", locs - org[ray_i], dirs[ray_i] / h)
        hit = (tt > 1e-6) & (tt < h - 1e-6)
        blocked[ray_i[hit]] = True
    if cut is not None:
        sc = cut(cen[pairs[:, 0]], cen[pairs[:, 1]])
        log(f"{name}: {int((sc & ~blocked).sum())} more cell faces cut along the lip seam")
        blocked |= sc
    joined = pairs[~blocked]
    log(f"{name}: {len(pairs)} cell faces, {blocked.sum()} cut by the surface (separate tissue)")
    adj = {}
    for a, b in joined:
        adj.setdefault(a, set()).add(b); adj.setdefault(b, set()).add(a)
    # Nodes: per grid corner, union-find over the (<=8) cells around it.
    corner_cells = {}
    offs = [(dx, dy, dz) for dx in (0, 1) for dy in (0, 1) for dz in (0, 1)]
    for c in range(nC):
        i, j, k = ijk[c]
        for o, (dx, dy, dz) in enumerate(offs):
            corner_cells.setdefault((i + dx, j + dy, k + dz), []).append((c, o))
    node_pos, cell_nodes = [], -np.ones((nC, 8), int)
    for key, lst in corner_cells.items():
        cs = [c for c, _ in lst]
        par = {c: c for c in cs}
        def f(x):
            while par[x] != x:
                par[x] = par[par[x]]; x = par[x]
            return x
        for a in cs:
            for b in adj.get(a, ()):
                if b in par:
                    par[f(a)] = f(b)
        comp = {}
        for c, o in lst:
            r = f(c)
            if r not in comp:
                comp[r] = len(node_pos)
                node_pos.append(np.array(lo) + np.array(key) * h)
            cell_nodes[c, o] = comp[r]
    X = np.array(node_pos)
    # Kuhn split of each cube into 6 tets (conforming across cells).
    # Cube corner index o = dx*4 + dy*2 + dz.
    paths = [(1, 2, 4), (1, 4, 2), (2, 1, 4), (2, 4, 1), (4, 1, 2), (4, 2, 1)]
    tets = []
    for c in range(nC):
        nd = cell_nodes[c]
        for p in paths:
            a = 0; b = a | p[0]; cc = b | p[1]; e = cc | p[2]
            tets.append([nd[a], nd[b], nd[cc], nd[e]])
    tets = np.array(tets)
    vol = np.einsum("ij,ij->i", np.cross(X[tets[:, 1]] - X[tets[:, 0]], X[tets[:, 2]] - X[tets[:, 0]]), X[tets[:, 3]] - X[tets[:, 0]]) / 6
    flip = vol < 0
    tets[flip, 1], tets[flip, 2] = tets[flip, 2].copy(), tets[flip, 1].copy()
    B = Body()
    B.h, B.lo, B.dims, B.ijk, B.cen, B.cid = h, np.array(lo), dims, ijk, cen, cid
    B.cell_nodes, B.X, B.tets, B.adj, B.solid = cell_nodes, X, tets, adj, solid
    B.n_split = len(X) - len(corner_cells)
    log(f"{name}: {len(X)} nodes ({B.n_split} duplicated where tissue separates), {len(tets)} tetrahedra, "
        f"volume {np.abs(vol).sum():.1f} cm3")
    return B


def surf_dist(solid, pts, n=600000):
    s = solid.sample(n)
    return cKDTree(s).query(pts)[0]


# The lip seam (where the lips meet), per x, measured on the lip surfaces.
# GNM's neutral lips slightly INTERPENETRATE (lower lip top 0.09 cm above the
# upper lip's bottom), so a ray test cannot see the seam: cut it explicitly,
# from the centre to the corners (the commissures stay joined).
xs_bins = np.linspace(-2.6, 2.6, 27)
slit = []
for xb in xs_bins:
    u = g("upper_lip") & (np.abs(P0[:, 0] - xb) < 0.2)
    l = g("lower_lip") & (np.abs(P0[:, 0] - xb) < 0.2)
    slit.append(0.5 * (P0[u][:, 1].min() + P0[l][:, 1].max()) if u.any() and l.any() else Y_OCC)
slit = np.array(slit)
slit_y = lambda x: np.interp(x, xs_bins, slit)
X_COMMISSURE = 0.985 * max(np.abs(P0[g("upper_lip")][:, 0]).max(), np.abs(P0[g("lower_lip")][:, 0]).max())
log(f"lip seam: y {slit.min():.2f}..{slit.max():.2f} cm, commissures at x = +-{X_COMMISSURE:.2f} cm")
def seam_cut(ca, cb):
    """True where two cells are on opposite sides of the lip seam (between the corners)."""
    ya, yb = ca[:, 1] - slit_y(ca[:, 0]), cb[:, 1] - slit_y(cb[:, 0])
    xm = 0.5 * (np.abs(ca[:, 0]) + np.abs(cb[:, 0]))
    return (ya * yb < 0) & (xm < X_COMMISSURE)

# Lips / cheeks / chin: the front of the face around the mouth.
LIP_LO, LIP_HI, LIP_H = (-4.2, -3.6, -3.2), (4.2, 2.6, 0.5), 0.24
def lip_keep(c):
    # A layer of tissue up to 1.4 cm under the skin / lining (deeper = bone).
    return surf_dist(HEAD, c, 300000) < 1.4
FACE = voxel_body(HEAD, LIP_LO, LIP_HI, LIP_H, lip_keep, "face", seam_cut)
TB = voxel_body(TONGUE, TONGUE.bounds[0] - 0.01, TONGUE.bounds[1] + 0.01, 0.22, None, "tongue")


# ── 3. Attachments to bone ─────────────────────────────────────────────────
# GNM teeth & gums (coarse) for proximity and collision.
def part_mesh(mask):
    u, F, _ = submesh(mask)
    return trimesh.Trimesh(P0[u], F, process=False)
upper_hard = trimesh.util.concatenate([part_mesh(g("teeth") & up_tg), part_mesh(g("gums") & up_tg)])
lower_hard = trimesh.util.concatenate([part_mesh(g("teeth") & lo_tg), part_mesh(g("gums") & lo_tg)])
gum_up = part_mesh(g("gums") & up_tg); gum_lo = part_mesh(g("gums") & lo_tg)
if TEETH_HST:
    def read_hst(path):
        out = {}
        with open(path, "rb") as f:
            assert f.read(4) == b"HSM1"
            n, na = struct.unpack("<ii", f.read(8)); f.read(16 * na)
            for _ in range(n):
                nm = f.read(32).rstrip(b"\x00").decode(); mat, nv, nf = struct.unpack("<iii", f.read(12))
                P = np.frombuffer(f.read(nv * 12), "<f4").reshape(-1, 3).astype(np.float64); f.read(nv * 12)
                F = np.frombuffer(f.read(nf * 12), "<i4").reshape(-1, 3).astype(np.int64); mask, = struct.unpack("<i", f.read(4))
                f.read(bin(mask).count("1") * nv * 12)
                out[nm] = trimesh.Trimesh(P, F, process=False)
        return out
    H = read_hst(TEETH_HST)
    upper_hard = trimesh.util.concatenate([H["teeth_top"], H["gums_top"]])
    lower_hard = trimesh.util.concatenate([H["teeth_bottom"], H["gums_bottom"]])
    log(f"collision: drawn teeth + gums from {TEETH_HST}")

X = FACE.X
depth = surf_dist(HEAD, X)
du = cKDTree(gum_up.sample(60000)).query(X)[0]
dl = cKDTree(gum_lo.sample(60000)).query(X)[0]
far_from_opening = np.abs(X[:, 1] - slit_y(X[:, 0])) > 0.9
pin = np.zeros(len(X), bool); wj = np.zeros(len(X))
deep = depth > 1.05
pin |= deep; wj[deep] = w_jaw_of(X[deep])
gum_att = (np.minimum(du, dl) < 0.3) & far_from_opening
pin |= gum_att; wj[gum_att] = (dl[gum_att] < du[gum_att]).astype(float)
edge = np.zeros(len(X), bool)
for ax in range(3):
    edge |= X[:, ax] < LIP_LO[ax] + 1.01 * LIP_H
    edge |= X[:, ax] > FACE.lo[ax] + FACE.dims[ax] * LIP_H - 1.01 * LIP_H
edge_new = edge & ~pin
pin |= edge; wj[edge_new] = w_jaw_of(X[edge_new])
FACE.pin, FACE.wj = pin, wj
log(f"face: pinned {pin.sum()} / {len(X)} nodes (deep {deep.sum()}, gum {gum_att.sum()}, region edge {edge.sum()})")

# Tongue: the floor of the mouth and the root are attached; the body is free.
XT = TB.X
tz0, tz1 = TONGUE.bounds[0][2], TONGUE.bounds[1][2]
NBz, NBx = 40, 16
tv = np.asarray(TONGUE.vertices)
bz = lambda z: np.clip(((z - tz0) / (tz1 - tz0) * NBz).astype(int), 0, NBz - 1)
bx = lambda x: np.clip(((x + 2.5) / 5.0 * NBx).astype(int), 0, NBx - 1)
topY = np.full((NBz, NBx), -1e9)
np.maximum.at(topY, (bz(tv[:, 2]), bx(tv[:, 0])), tv[:, 1])
for k in range(NBz):                       # fill empty bins from neighbours
    for i in range(NBx):
        if topY[k, i] < -1e8:
            nb = topY[max(0, k - 1):k + 2, max(0, i - 1):i + 2]
            topY[k, i] = nb[nb > -1e8].max() if (nb > -1e8).any() else 0.0
under = topY[bz(XT[:, 2]), bx(XT[:, 0])] - XT[:, 1]
TB.under = under
# Real tongue: the front ~2.3 cm is FREE (tip, blade); the underside behind it
# is the genioglossus / floor of the mouth (attached to the jaw); the midline
# frenulum ties the middle of the underside down; the root sits on the hyoid.
TIP_FREE_Z = tz1 - 2.3
y_bot = tv[:, 1].min()
low = XT[:, 1] < y_bot + 0.38
tpin_floor = (low & (XT[:, 2] < TIP_FREE_Z)) | ((under > 1.15) & (XT[:, 2] < TIP_FREE_Z - 0.8))
tpin_fren = low & (np.abs(XT[:, 0]) < 0.3) & (XT[:, 2] < tz1 - 1.2)
tpin_floor |= tpin_fren
tpin_root = XT[:, 2] < tz0 + 1.6
TB.pin = tpin_floor | tpin_root
TB.wj = np.where(tpin_floor, 1.0, 0.55)
log(f"tongue: pinned {TB.pin.sum()} / {len(XT)} nodes (floor+frenulum {tpin_floor.sum()}, root {tpin_root.sum()}); free tip from z > {TIP_FREE_Z:.2f}")


# ── 4. Muscles ─────────────────────────────────────────────────────────────
def smooth01(t):
    t = np.clip(t, 0, 1); return t * t * (3 - 2 * t)

def tet_centroids(Bd):
    return Bd.X[Bd.tets].mean(1)

ACTIVE = []   # (name, body 0 face/1 tongue, max contraction, weights[nT], fibre[nT,3], bulge[nT,3] or zeros=isotropic)
Cf = tet_centroids(FACE)
ys = slit_y(Cf[:, 0])
# Orbicularis oris: the sphincter ring inside both lips (fibres run around the opening).
a_e, b_e = 2.7, 1.25
e = (Cf[:, 0] / a_e) ** 2 + ((Cf[:, 1] - ys) / b_e) ** 2
# The ring reaches the corners (modiolus), where its fibres turn and interlace.
w_oo = smooth01((1.22 - e) / 0.4) * smooth01((Cf[:, 2] + 2.2) / 0.6)
gx, gy = Cf[:, 0] / a_e ** 2, (Cf[:, 1] - ys) / b_e ** 2
fib = np.c_[-gy, gx, np.zeros_like(gx)]
fib /= np.linalg.norm(fib, axis=1, keepdims=True) + 1e-9
ACTIVE.append(("OO", 0, 0.45, w_oo, fib, np.zeros_like(fib)))
# Pars marginalis / vermilion: squeezes the red lip vertically and rolls it OUT (pout).
w_pm = smooth01((1.0 - ((Cf[:, 0] / 2.4) ** 2 + ((Cf[:, 1] - ys) / 0.85) ** 2)) / 0.3) * smooth01((Cf[:, 2] + 1.0) / 0.5)
ACTIVE.append(("POUT", 0, 0.30, w_pm, np.tile([0, 1.0, 0], (len(Cf), 1)), np.tile([0, 0, 1.0], (len(Cf), 1))))

Ct = tet_centroids(TB)
under_t = topY[bz(Ct[:, 2]), bx(Ct[:, 0])] - Ct[:, 1]
free_t = smooth01((Ct[:, 1] - (y_bot + 0.38)) / 0.3 + (Ct[:, 2] > TIP_FREE_Z)) * smooth01((Ct[:, 2] - (tz0 + 1.6)) / 0.8)
thick = 1.15
top_layer = smooth01((0.45 - under_t) / 0.2) * free_t
bot_layer = smooth01((under_t - 0.55) / 0.2) * free_t
mid = free_t * (1 - 0.5 * top_layer - 0.5 * bot_layer)
zf = np.tile([0, 0, 1.0], (len(Ct), 1)); xf = np.tile([1.0, 0, 0], (len(Ct), 1)); yf = np.tile([0, 1.0, 0], (len(Ct), 1))
zero = np.zeros_like(zf)
ACTIVE += [("SL", 1, 0.40, top_layer, zf, zero), ("IL", 1, 0.40, bot_layer, zf, zero),
           ("TRANS", 1, 0.45, mid, xf, zf), ("VERT", 1, 0.40, mid, yf, zf)]
left = smooth01((-Ct[:, 0]) / 0.6 + 0.5); right = 1 - left
ACTIVE += [("LONG_L", 1, 0.45, free_t * left, zf, zero), ("LONG_R", 1, 0.45, free_t * right, zf, zero)]
for nm, b, k, w, f, bl in ACTIVE:
    log(f"muscle {nm:7s}: {int((w > 0.05).sum())} tetrahedra")

# Line muscles: bone origin -> tissue insertion (they only pull).
LINE = []   # (name, body, bone 0 skull / 1 jaw, origin[3], nodes, weights, max shortening)
def insertion(Bd, centre, radius, extra=None):
    dd = np.linalg.norm(Bd.X - centre, axis=1)
    w = np.exp(-(dd / radius) ** 2)
    if extra is not None:
        w *= extra
    w[Bd.pin] = 0
    sel = w > 0.05
    return np.where(sel)[0], w[sel]
mod_x, mod_y = 2.55, slit_y(2.4) + 0.05      # modiolus: where the muscles meet at the corner
for s in (-1, 1):
    sd = "L" if s < 0 else "R"
    modi = np.array([s * mod_x, mod_y, -1.45])
    for nm, bone, o, tgt, rad, k in [
            ("ZYG", 0, (s * 4.6, 3.4, -3.0), modi, 0.55, 0.30),          # zygomaticus major (smile: up + out)
            ("RIS", 0, (s * 6.2, -0.4, -3.6), modi, 0.55, 0.25),         # risorius (straight out)
            ("BUC", 0, (s * 3.8, -0.1, -5.5), modi, 0.5, 0.20),          # buccinator (corner back)
            ("LAO", 0, (s * 2.2, 2.6, -1.4), modi, 0.5, 0.20),           # levator anguli oris
            ("DAO", 1, (s * 2.9, -3.7, -1.3), modi, 0.5, 0.25)]:         # depressor anguli oris
        n_, w_ = insertion(FACE, tgt, rad)
        LINE.append((nm + "_" + sd, 0, bone, np.array(o), n_, w_, k))
    # Levator labii superioris -> upper lip; depressor labii inferioris -> lower lip.
    upper_lip_mask = (FACE.X[:, 1] > slit_y(FACE.X[:, 0]) + 0.1).astype(float)
    lower_lip_mask = (FACE.X[:, 1] < slit_y(FACE.X[:, 0]) - 0.1).astype(float)
    n_, w_ = insertion(FACE, np.array([s * 0.9, 0.6, -0.3]), 0.9, upper_lip_mask)
    LINE.append(("LLS_" + sd, 0, 0, np.array([s * 1.7, 3.3, -0.9]), n_, w_, 0.25))
    n_, w_ = insertion(FACE, np.array([s * 0.9, -0.55, -0.4]), 0.9, lower_lip_mask)
    LINE.append(("DLI_" + sd, 0, 1, np.array([s * 1.5, -3.4, -0.9]), n_, w_, 0.25))
# Mentalis: chin skin pulled up to the bone below the incisors -> pushes the lower lip up.
n_, w_ = insertion(FACE, np.array([0, -2.7, -0.5]), 0.8)
LINE.append(("MENT", 0, 1, np.array([0, -1.7, -1.6]), n_, w_, 0.25))
# Tongue: genioglossus (fan from the chin bone), styloglossus, hyoglossus, palatoglossus.
gen = np.array([0, -2.3, -2.0])
n_, w_ = insertion(TB, np.array([0, -1.0, -5.0]), 1.4); LINE.append(("GGP", 1, 1, gen, n_, w_, 0.30))
n_, w_ = insertion(TB, np.array([0, -0.2, -2.6]), 0.9); LINE.append(("GGA", 1, 1, gen, n_, w_, 0.30))
for s in (-1, 1):
    sd = "L" if s < 0 else "R"
    n_, w_ = insertion(TB, np.array([s * 1.5, 0.0, -4.5]), 1.0); LINE.append(("SG_" + sd, 1, 0, np.array([s * 3.0, 0.5, -8.8]), n_, w_, 0.30))
    n_, w_ = insertion(TB, np.array([s * 1.2, -0.6, -4.5]), 1.0); LINE.append(("HG_" + sd, 1, 1, np.array([s * 1.5, -4.2, -6.5]), n_, w_, 0.30))
    n_, w_ = insertion(TB, np.array([s * 0.9, 0.6, -6.0]), 1.0); LINE.append(("PG_" + sd, 1, 0, np.array([s * 1.0, 1.4, -7.5]), n_, w_, 0.30))
for L in LINE:
    log(f"line muscle {L[0]:6s}: {len(L[4])} insertion nodes, origin on {'jaw' if L[2] else 'skull'}")


# ── 5. Collision fields (signed distance, + = free space) per bone ─────────
def signed_field(mesh, pts, n=800000):
    """Signed distance (+ = outside the mesh / free space) from dense surface
    samples: KD-tree distance, sign from the nearest sample's face normal."""
    smp, fi = trimesh.sample.sample_surface_even(mesh, n) if False else trimesh.sample.sample_surface(mesh, n)
    nr = mesh.face_normals[fi]
    dist, j = cKDTree(smp).query(pts)
    s = np.sign(np.einsum("ij,ij->i", pts - smp[j], nr[j])); s[s == 0] = 1
    return s * dist

def grid_pts(lo, hi, h):
    dims = np.ceil((np.array(hi) - np.array(lo)) / h).astype(int) + 1
    ii, jj, kk = np.meshgrid(*[np.arange(n) for n in dims], indexing="ij")
    return dims, np.array(lo) + np.c_[ii.ravel(), jj.ravel(), kk.ravel()] * h

SDF_LO, SDF_HI, SDF_H = (-4.4, -3.0, -6.0), (4.4, 2.6, 0.4), float(OPTS.get("sdf_h", 0.12))   # 0.06 resolves thin incisal edges
log("collision fields (teeth + gums per bone, mouth lining) ...")
dims_s, gp = grid_pts(SDF_LO, SDF_HI, SDF_H)
hard_s = np.clip(signed_field(upper_hard, gp), -2, 9).astype(np.float32)
hard_j = np.clip(signed_field(lower_hard, gp), -2, 9).astype(np.float32)
# Mouth lining for the tongue (+ = in the mouth cavity): palate/cheeks on the
# skull, floor on the jaw; the lips are soft and handled by contact instead.
lin = signed_field(HEAD, gp, 1500000)
lin[gp[:, 2] > -1.6] = 9.0
lin_s = np.where(gp[:, 1] > Y_OCC, lin, 9.0).astype(np.float32)
lin_j = np.where(gp[:, 1] <= Y_OCC, lin, 9.0).astype(np.float32)
lin_s = np.clip(lin_s, -2, 9); lin_j = np.clip(lin_j, -2, 9)
log(f"fields {dims_s} cells each")


# ── 6. Render surfaces embedded in the tissue ──────────────────────────────
def loop_matrix(F, nv, iters):
    """Sparse Loop-subdivision operator (boundary-aware) and the fine faces."""
    S = sp.identity(nv, format="csr")
    for _ in range(iters):
        m = trimesh.Trimesh(np.zeros((nv, 3)), F, process=False)
        edges = m.edges_unique
        # edge -> faces
        e_key = {tuple(e): i for i, e in enumerate(edges)}
        e_faces = [[] for _ in edges]
        for fi, f in enumerate(F):
            for a, b in ((f[0], f[1]), (f[1], f[2]), (f[2], f[0])):
                e_faces[e_key[(min(a, b), max(a, b))]].append(fi)
        bnd_e = np.array([len(x) == 1 for x in e_faces])
        rows, cols, vals = [], [], []
        # even vertices
        nbrs = [set() for _ in range(nv)]
        bnbrs = [set() for _ in range(nv)]
        for i, (a, b) in enumerate(edges):
            nbrs[a].add(b); nbrs[b].add(a)
            if bnd_e[i]:
                bnbrs[a].add(b); bnbrs[b].add(a)
        for v in range(nv):
            if bnbrs[v]:
                nb = list(bnbrs[v])
                rows += [v] * (1 + len(nb)); cols += [v] + nb; vals += [0.75] + [0.125 * 2 / len(nb)] * len(nb)
            else:
                n = len(nbrs[v])
                beta = 3.0 / 16 if n == 3 else 3.0 / (8 * n)
                rows += [v] * (1 + n); cols += [v] + list(nbrs[v]); vals += [1 - n * beta] + [beta] * n
        # odd vertices
        for i, (a, b) in enumerate(edges):
            r = nv + i
            if bnd_e[i]:
                rows += [r, r]; cols += [a, b]; vals += [0.5, 0.5]
            else:
                opp = []
                for fi in e_faces[i]:
                    f = F[fi]; opp += [x for x in f if x != a and x != b]
                rows += [r] * 4; cols += [a, b] + opp[:2]; vals += [0.375, 0.375, 0.125, 0.125]
        Si = sp.csr_matrix((vals, (rows, cols)), shape=(nv + len(edges), nv))
        Fn = []
        for f in F:
            ea = nv + e_key[(min(f[0], f[1]), max(f[0], f[1]))]
            eb = nv + e_key[(min(f[1], f[2]), max(f[1], f[2]))]
            ec = nv + e_key[(min(f[2], f[0]), max(f[2], f[0]))]
            Fn += [[f[0], ea, ec], [f[1], eb, ea], [f[2], ec, eb], [ea, eb, ec]]
        F = np.array(Fn); S = Si @ S; nv = Si.shape[0]
    return S.tocsr(), F


def embed(Bd, pts, nrm, solid, side=None):
    """Each point -> 8 hex nodes + trilinear weights, in a cell whose centre it
    can SEE through tissue (so an upper-lip point never rides the lower lip).
    Returns idx[n,8], w[n,8], ok[n]."""
    tree = cKDTree(Bd.cen)
    q = pts - 0.06 * nrm                      # just inside the tissue
    dd, cand = tree.query(q, k=10)
    idx = -np.ones((len(pts), 8), int); w = np.zeros((len(pts), 8)); ok = np.zeros(len(pts), bool)
    # one batched visibility test for all candidates
    org = np.repeat(q, 10, axis=0); tgt = Bd.cen[cand.ravel()]
    dirs = tgt - org; L = np.linalg.norm(dirs, axis=1) + 1e-12
    locs, ray_i, _ = solid.ray.intersects_location(org, dirs / L[:, None], multiple_hits=True)
    vis = np.ones(len(org), bool)
    if len(ray_i):
        tt = np.einsum("ij,ij->i", locs - org[ray_i], dirs[ray_i] / L[ray_i, None])
        hit = (tt > 1e-6) & (tt < L[ray_i] - 1e-6)
        vis[ray_i[hit]] = False
    vis = vis.reshape(-1, 10) & (dd < 2.5 * Bd.h)
    if side is not None:
        cc = Bd.cen[cand]                                   # (n,10,3)
        cside = (cc[..., 1] > slit_y(cc[..., 0]))
        inseam = np.abs(cc[..., 0]) < X_COMMISSURE
        ok_side = ~inseam | (cside == side[:, None])
        vis &= ok_side
        dd = np.where(ok_side, dd, 9e9)
    for i in range(len(pts)):
        js = np.where(vis[i])[0]
        if not len(js):
            # Thin tissue (tongue tip, lip edge): no cell centre in sight --
            # ride the nearest allowed cell (only if close: never across a gap).
            j0 = int(np.argmin(dd[i]))
            if dd[i, j0] > 1.6 * Bd.h:
                continue
            js = [j0]
        c = cand[i, js[0]]
        t = (pts[i] - (Bd.lo + Bd.ijk[c] * Bd.h)) / Bd.h
        for o in range(8):
            dx, dy, dz = (o >> 2) & 1, (o >> 1) & 1, o & 1
            w[i, o] = (t[0] if dx else 1 - t[0]) * (t[1] if dy else 1 - t[1]) * (t[2] if dz else 1 - t[2])
        idx[i] = Bd.cell_nodes[c]; ok[i] = True
    return idx, w, ok


PARTS = []  # dict per part
def sculpt_corners(Pc, k):
    """Render-only: near each mouth corner, pull the lip surface toward the slit
    (where the lips meet) so the junction tapers to a fine crease instead of a
    thick rounded curve. Full strength within 6 mm of the slit, gone by 12 mm;
    starts 1.4 cm from the centre line and is full at the corner (2.4 cm)."""
    x, dy = np.abs(Pc[:, 0]), Pc[:, 1] - slit_y(Pc[:, 0])
    t = np.clip((x - 1.4) / (2.4 - 1.4), 0, 1); c = t * t * (3 - 2 * t)
    near = np.clip((1.2 - np.abs(dy)) / 0.6, 0, 1)
    out = Pc.copy()
    out[:, 1] = slit_y(Pc[:, 0]) + dy * (1.0 - k * c * near)
    return out

def add_part(name, mat, used, Fc, body, subdiv, uv_rows=None, inset=0.0):
    Pc = P0[used]
    if name == "lips" and CORNERS > 0:
        Pc = sculpt_corners(Pc, CORNERS)
        log(f"lips: corner sculpt {CORNERS} (render surface only)")
    if name == "lips" and LIPRATIO:
        # Vertical scale about the slit, full in the middle of the mouth and
        # fading out toward the corners and away from the vermilion.
        x, dy = np.abs(Pc[:, 0]), Pc[:, 1] - slit_y(Pc[:, 0])
        mid = np.clip(1.0 - (x - 1.2) / 1.2, 0, 1)
        verm = np.clip(1.0 - (np.abs(dy) - 1.0) / 0.6, 0, 1)          # within ~1 cm of the slit
        k = np.where(dy > 0, 0.80, 1.02)
        Pc = Pc.copy(); Pc[:, 1] = slit_y(Pc[:, 0]) + dy * (1.0 + (k - 1.0) * mid * verm)
        log("lips: lower lip fuller than upper (render surface only)")
    m = trimesh.Trimesh(Pc, Fc, process=False)
    nrm = m.vertex_normals
    if inset:
        Pc = Pc - inset * nrm
    if body is None:
        idx = -np.ones((len(Pc), 8), int); w = np.zeros((len(Pc), 8)); ok = np.zeros(len(Pc), bool)
    else:
        Bd, solid = body
        side = None
        if Bd is FACE:
            lu, ll = lip_u[used], lip_l[used]
            side = np.where(np.maximum(lu, ll) > 0.3, lu >= ll, Pc[:, 1] > slit_y(Pc[:, 0]))
        idx, w, ok = embed(Bd, Pc, nrm, solid, side)
    wjv = np.where(lo_tg[used], 1.0, np.where(up_tg[used], 0.0, w_jaw_of(Pc)))
    if name in ("teeth_top", "gums_top"): wjv[:] = 0.0
    if name in ("teeth_bottom", "gums_bottom"): wjv[:] = 1.0
    if name == "tongue": wjv = np.where(ok, 0.0, 0.8)
    S, Ff = loop_matrix(Fc, len(Pc), subdiv) if subdiv else (sp.identity(len(Pc), format="csr"), Fc)
    lipness = np.clip(lip_u[used] + lip_l[used], 0, 1)
    PARTS.append(dict(name=name, mat=mat, Pc=Pc, idx=idx, w=w, wj=wjv, S=S, F=Ff,
                      lip=np.clip(S @ lipness, 0, 1), restF=S @ Pc))
    log(f"part {name:12s}: {len(Pc)} control vertices ({ok.sum()} in the tissue, {len(Pc) - ok.sum()} on bone) -> {S.shape[0]} rendered")

for nm, grp, side, mat in [("teeth_top", "teeth", up_tg, 1), ("teeth_bottom", "teeth", lo_tg, 1),
                           ("gums_top", "gums", up_tg, 5), ("gums_bottom", "gums", lo_tg, 5)]:
    u, F, _ = submesh(g(grp) & side)
    add_part(nm, mat, u, F, None, 2)
u, F, _ = submesh(tongue_v); add_part("tongue", 2, u, F, (TB, TONGUE), 2)
reg = g("upper_lip_region") | g("lower_lip_region") | g("upper_lip") | g("lower_lip")
sock = g("mouth_sock")
skin_ring = reg & ~sock
u, F, _ = submesh(skin_ring); add_part("lips", 0, u, F, (FACE, HEAD), 3)
u, F, _ = submesh(sock); add_part("mouth_wall", 4, u, F, (FACE, HEAD), 2)
# Rest of the face near the mouth (drawn depth-only: hides the inside beside the lips).
near = np.linalg.norm(P0 * [1.0, 1.0, 0.6], axis=1) < 11.0      # wide: nothing inside ever shows beside the lips
mask_v = g("skin_exterior") & near & ~sock
# It also covers the lip skin (just behind it): the lips are Loop-subdivided,
# which pulls their outer edge inward -- without this overlap a hairline crack
# opens between them and the mask.
mask_v2 = (g("skin_exterior") & near & ~sock) | skin_ring
keepF = mask_v2[TRI].all(1) & ~(g("upper_lip") | g("lower_lip"))[TRI].any(1)
Fsel = TRI[keepF]; usedm, invm = np.unique(Fsel.reshape(-1), return_inverse=True)
add_part("face_mask", 3, usedm, invm.reshape(-1, 3), (FACE, HEAD), 0, inset=0.06)   # 0.6 mm behind the visible skin
# Distance (cm) of each lips vertex to the lipstick at rest (soft fade of the skin).
lp = PARTS[-3]
ver = lp["lip"] > 0.5
lp["edge"] = cKDTree(lp["restF"][ver]).query(lp["restF"])[0]


# ── 7. Surface (contact) nodes ─────────────────────────────────────────────
def surface_nodes(Bd):
    """Nodes of cells that have a missing / cut face neighbour."""
    nb_count = np.zeros(len(Bd.cen), int)
    for c, s in Bd.adj.items():
        nb_count[c] = len(s)
    cells = np.where(nb_count < 6)[0]
    return np.unique(Bd.cell_nodes[cells].ravel())
sf = surface_nodes(FACE); st = surface_nodes(TB)
grp_f = np.where(FACE.X[sf, 1] > slit_y(FACE.X[sf, 0]), 0, 1)       # 0 upper side, 1 lower side
log(f"contact nodes: face {len(sf)}, tongue {len(st)}")


# ── 8. Write ───────────────────────────────────────────────────────────────
def wf(f, a, dt):
    f.write(np.ascontiguousarray(a, dt).tobytes())

with open(OUT, "wb") as f:
    f.write(b"HSB1")
    f.write(struct.pack("<3f", *HINGE))
    bodies = [FACE, TB]
    f.write(struct.pack("<i", len(bodies)))
    for Bd in bodies:
        f.write(struct.pack("<ii", len(Bd.X), len(Bd.tets)))
        wf(f, Bd.X, "<f4"); wf(f, Bd.pin.astype(np.int32), "<i4"); wf(f, Bd.wj, "<f4"); wf(f, Bd.tets, "<i4")
        f.write(struct.pack("<3f", *Bd.lo)); f.write(struct.pack("<f", Bd.h))
    f.write(struct.pack("<i", len(ACTIVE)))
    for nm, b, k, w, fib, bl in ACTIVE:
        sel = np.where(w > 0.02)[0]
        f.write(nm.encode().ljust(16, b"\0")); f.write(struct.pack("<ifi", b, k, len(sel)))
        wf(f, sel, "<i4"); wf(f, w[sel], "<f4"); wf(f, fib[sel], "<f4"); wf(f, bl[sel], "<f4")
    f.write(struct.pack("<i", len(LINE)))
    for nm, b, bone, o, n_, w_, k in LINE:
        f.write(nm.encode().ljust(16, b"\0")); f.write(struct.pack("<iif", b, bone, k)); f.write(struct.pack("<3f", *o))
        f.write(struct.pack("<i", len(n_))); wf(f, n_, "<i4"); wf(f, w_, "<f4")
    f.write(struct.pack("<ii", len(sf), len(st))); wf(f, sf, "<i4"); wf(f, grp_f, "<i4"); wf(f, st, "<i4")
    f.write(struct.pack("<3f", *SDF_LO)); f.write(struct.pack("<f", SDF_H)); f.write(struct.pack("<3i", *dims_s))
    for a in (hard_s, lin_s, hard_j, lin_j):
        wf(f, a, "<f4")
    f.write(struct.pack("<i", len(PARTS)))
    for p in PARTS:
        nc, nf_ = len(p["Pc"]), p["S"].shape[0]
        f.write(p["name"].encode().ljust(32, b"\0"))
        f.write(struct.pack("<iiii", p["mat"], nc, nf_, len(p["F"])))
        wf(f, p["Pc"], "<f4"); wf(f, p["idx"], "<i4"); wf(f, p["w"], "<f4"); wf(f, p["wj"], "<f4")
        S = p["S"]
        f.write(struct.pack("<i", S.nnz)); wf(f, S.indptr, "<i4"); wf(f, S.indices, "<i4"); wf(f, S.data, "<f4")
        wf(f, p["F"], "<i4"); wf(f, p["lip"], "<f4"); wf(f, p.get("edge", np.zeros(nf_)), "<f4")
log("wrote", OUT)
