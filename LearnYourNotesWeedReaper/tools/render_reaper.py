"""render_reaper.py -- offline ray-marched render of the WeedReaper (GPU, PyTorch).

assets/reaper.png : hooded skull with burning green eyes, a joint in his teeth, a scythe in one hand
                    and the other skeletal hand reaching out of the screen toward the viewer.
assets/hand.png   : a skeletal hand gripping an edge from above (the game slides it in over the top edge).

    python tools/render_reaper.py [reaper|hand|all] [quick]
"""
import sys, math, os, json
import numpy as np
import torch
from PIL import Image, ImageFilter

dev = 'cuda' if torch.cuda.is_available() else 'cpu'
T = lambda *v: torch.tensor(v, dtype=torch.float32, device=dev)

# ── SDF toolkit ──────────────────────────────────────────────────────────
def ell(p, c, r):
    q = (p - c) / r
    k0 = q.norm(dim=-1); k1 = (q / r).norm(dim=-1)
    return k0 * (k0 - 1.0) / k1.clamp_min(1e-6)
def sph(p, c, r): return (p - c).norm(dim=-1) - r
def cap(p, a, b, r):
    pa = p - a; ba = b - a
    h = ((pa * ba).sum(-1) / (ba * ba).sum()).clamp(0, 1)
    return (pa - ba * h[:, None]).norm(dim=-1) - r
def cone(p, a, b, ra, rb):                                       # tapered capsule
    pa = p - a; ba = b - a
    h = ((pa * ba).sum(-1) / (ba * ba).sum()).clamp(0, 1)
    return (pa - ba * h[:, None]).norm(dim=-1) - (ra + (rb - ra) * h)
def box(p, c, b, r=0.0):
    q = (p - c).abs() - b
    return q.clamp_min(0).norm(dim=-1) + q.max(dim=-1).values.clamp_max(0) - r
def smin(a, b, k):
    h = (0.5 + 0.5 * (b - a) / k).clamp(0, 1)
    return b * (1 - h) + a * h - k * h * (1 - h)
def smax(a, b, k): return -smin(-a, -b, k)
def vmin(*ds):
    d = ds[0]
    for e in ds[1:]: d = torch.minimum(d, e)
    return d

MATS = ['bone', 'cloth', 'metal', 'wood', 'eye', 'ember', 'paper', 'teeth', 'void']

# ── a bony hand: knuckle origin, direction of the fingers, spread, curl ──
def bony_hand(p, o, fwd, up, spread=0.115, lens=(0.60, 0.72, 0.68, 0.54), curl=0.55, thick=1.0, thumb_side=-1.0):
    side = torch.linalg.cross(up, fwd)
    side = side / side.norm()
    fwd = fwd / fwd.norm()
    d = torch.full((p.shape[0],), 1e3, device=dev)
    # carpals / back of the hand
    palm = ell(p, o - fwd * 0.30, T(0.30 * thick, 0.30 * thick, 0.30 * thick) * 1.0)
    palm = ell(p, o - fwd * 0.28, T(0.34, 0.34, 0.34) * thick * T(1.0, 0.45, 1.0)) if False else sph(p, o - fwd * 0.30, 0.17 * thick)
    d = palm
    for i, off in enumerate((-1.5, -0.5, 0.5, 1.5)):
        base = o + side * off * spread
        # metacarpal
        d = smin(d, cone(p, o - fwd * 0.36 + side * off * spread * 0.45, base, 0.042 * thick, 0.050 * thick), 0.04)
        L = lens[i]
        pts = [base]
        seglen = [0.46, 0.30, 0.24]
        ang = 0.0
        pos = base.clone()
        dirv = fwd.clone()
        for k in range(3):
            ang += curl * (0.45 + 0.35 * k)
            dirv = fwd * math.cos(ang) + up * math.sin(ang)
            pos = pos + dirv * (L * seglen[k] / 0.46 * 0.46)
            pts.append(pos.clone())
        for k in range(3):
            r0 = (0.050 - 0.008 * k) * thick; r1 = (0.044 - 0.008 * k) * thick
            d = torch.minimum(d, cone(p, pts[k], pts[k + 1], r0, r1))
            d = torch.minimum(d, sph(p, pts[k + 1], (0.056 - 0.009 * k) * thick))          # knuckle bulge
        d = torch.minimum(d, sph(p, pts[0], 0.064 * thick))
        # claw-like fingertip
        d = torch.minimum(d, cone(p, pts[3], pts[3] + dirv * 0.10 + up * 0.03, 0.036 * thick, 0.008))
    # thumb
    tb = o - fwd * 0.10 + side * thumb_side * 0.30 * -1.0
    t0 = o - fwd * 0.20 + side * (-thumb_side) * 0.22
    t1 = t0 + (fwd * 0.42 + side * (-thumb_side) * 0.26 + up * 0.10)
    t2 = t1 + (fwd * 0.30 + side * (-thumb_side) * 0.10 + up * 0.10)
    d = torch.minimum(d, cone(p, t0, t1, 0.056 * thick, 0.046 * thick))
    d = torch.minimum(d, cone(p, t1, t2, 0.046 * thick, 0.036 * thick))
    d = torch.minimum(d, sph(p, t1, 0.054 * thick)); d = torch.minimum(d, sph(p, t2, 0.04 * thick))
    return d

# ── the reaper ───────────────────────────────────────────────────────────
SK = 1.65
C0 = None
HY = 0.30                                                       # the head sits higher than the shoulders so the face reads
def skull_sdf(ax, ps):
    """ax = mirrored (x>=0) skull-space point, ps = unmirrored. Returns bone, teeth (skull units)."""
    cran = ell(ps, T(0, 1.62, -0.06), T(0.44, 0.47, 0.50))
    fore = box(ps, T(0, 1.40, 0.16), T(0.215, 0.30, 0.20), 0.07)
    skull = smin(cran, fore, 0.10)
    skull = smax(skull, -ell(ax, T(0.47, 1.44, 0.06), T(0.08, 0.20, 0.26)), 0.06)          # temple hollows
    # heavy angry brow: outer end HIGH, inner end LOW (so the glare points down at the nose)
    brow = cap(ax, T(0.035, 1.535, 0.425), T(0.31, 1.625, 0.33), 0.050)
    cheek = sph(ax, T(0.30, 1.285, 0.33), 0.085)                                              # cheekbone
    arch = cap(ax, T(0.30, 1.32, 0.30), T(0.45, 1.40, 0.06), 0.034)
    skull = smin(smin(smin(skull, brow, 0.05), cheek, 0.07), arch, 0.04)
    maxl = smin(box(ps, T(0, 1.14, 0.30), T(0.14, 0.10, 0.11), 0.05), ell(ps, T(0, 1.10, 0.38), T(0.17, 0.09, 0.10)), 0.05)
    skull = smin(skull, maxl, 0.07)
    skull = smax(skull, -ell(ax, T(0.25, 1.15, 0.22), T(0.10, 0.12, 0.10)), 0.05)           # sunken cheek under the bone
    # orbits: slanted rounded sockets, deep
    orb = cap(ax, T(0.095, 1.445, 0.62), T(0.265, 1.515, 0.58), 0.072)
    orb = torch.minimum(orb, cap(ax, T(0.105, 1.455, 0.36), T(0.255, 1.51, 0.34), 0.078))   # the socket's back wall
    skull = smax(skull, -orb, 0.025)
    nose = smin(ell(ax, T(0.024, 1.305, 0.52), T(0.034, 0.075, 0.14)), ell(ps, T(0, 1.255, 0.52), T(0.026, 0.045, 0.14)), 0.03)
    skull = smax(skull, -nose, 0.02)
    # mandible: opened a little, jaw clenched around the joint
    dj = T(0, -0.035, 0.02)
    ramus = cone(ax, T(0.405, 1.20, -0.02) + dj, T(0.315, 0.88, 0.02) + dj, 0.036, 0.048)
    body = cone(ax, T(0.315, 0.88, 0.02) + dj, T(0.115, 0.775, 0.40) + dj, 0.048, 0.056)
    chin = ell(ps, T(0, 0.775, 0.43) + dj, T(0.10, 0.070, 0.068))
    mand = smin(smin(ramus, body, 0.05), chin, 0.05)
    mand = smin(mand, box(ps, T(0, 0.845, 0.375) + dj, T(0.115, 0.045, 0.05), 0.02), 0.04)
    # individual teeth following the dental arch (upper larger, canines pointed)
    teeth = torch.full_like(ps[:, 0], 1e3)
    xs = [-0.150, -0.112, -0.076, -0.040, -0.0125, 0.0125, 0.040, 0.076, 0.112, 0.150]
    for tx in xs:
        w = 0.0165 if abs(tx) < 0.05 else 0.0185
        zt = 0.455 - 2.4 * tx * tx
        hu = 0.052 if abs(tx) < 0.05 else 0.044
        teeth = torch.minimum(teeth, box(ps, T(tx, 1.052, zt), T(w, hu, 0.019), 0.007))
        teeth = torch.minimum(teeth, box(ps, T(tx, 0.935, zt - 0.015) + dj, T(w * 0.9, 0.038, 0.018), 0.007))
    return smax(vmin(skull, mand), -box(ps, T(0, 0.99, 0.40), T(0.34, 0.012, 0.30)), 0.006), teeth

def grip_hand(p, c, thick=1.0):
    """fist wrapped around the vertical-ish pole at c: four fingers cross the FRONT of the pole, thumb over them."""
    d = ell(p, c + T(-0.20, -0.19, 0.04), T(0.075, 0.17, 0.095))                                   # back of the hand
    for i in range(4):
        y = c[1] - 0.02 - 0.088 * i
        R = 0.092
        pts = [c + T(-math.cos(a) * R, y - c[1], math.sin(a) * R) for a in (math.pi * 0.95, 0.72 * math.pi, 0.40 * math.pi, 0.08 * math.pi)]
        pts[0] = c + T(-0.19, y - c[1], 0.07)
        for k in range(3):
            d = torch.minimum(d, cone(p, pts[k], pts[k + 1], 0.036 * thick, 0.032 * thick))
            d = torch.minimum(d, sph(p, pts[k + 1], 0.040 * thick))
        d = torch.minimum(d, sph(p, pts[0], 0.045))                                                    # knuckle
    t0 = c + T(-0.12, -0.31, 0.08); t1 = c + T(0.02, -0.15, 0.115); t2 = c + T(0.085, -0.02, 0.07)
    d = torch.minimum(d, cone(p, t0, t1, 0.044, 0.036)); d = torch.minimum(d, cone(p, t1, t2, 0.036, 0.028))
    d = torch.minimum(d, sph(p, t1, 0.042))
    return d

def reaper_parts(p):
    x, y, z = p[:, 0], p[:, 1], p[:, 2]
    c0 = T(0.0, 1.30 + HY, 0.10)
    q0 = p - T(0, HY, 0)
    ps = T(0.0, 1.30, 0.10) + (q0 - T(0.0, 1.30, 0.10)) / SK
    ax = ps.clone(); ax[:, 0] = ps[:, 0].abs()
    bone, teeth = skull_sdf(ax, ps)
    bone = bone * SK; teeth = teeth * SK
    # grit the stone a little
    bone = bone + 0.0012 * torch.sin(70 * p[:, 0] + 20 * p[:, 1]) * torch.sin(45 * p[:, 2] + 11 * p[:, 0])
    # the hand on the scythe
    pole_x = lambda yy: -1.66 + (yy + 2.9) / 5.52 * 0.54
    gy = -0.15
    gc = T(pole_x(gy), gy, 0.42 - (gy + 2.9) / 5.52 * 0.12)
    bone = torch.minimum(bone, grip_hand(p, gc))
    bone = torch.minimum(bone, cone(p, gc + T(-0.22, -0.02, 0.08), gc + T(-0.34, 0.20, 0.06), 0.040, 0.050))   # wrist

    # --- cloth
    fold = (0.040 * torch.sin(8 * x + 1.7 * torch.sin(2 * y + 1.5 * z)) * torch.sin(4.5 * y - 1.7 * x)
            + 0.022 * torch.sin(17 * x + 5 * z + 2 * torch.sin(3 * y)) + 0.010 * torch.sin(37 * x + 4 * y))
    hood = ell(p, T(0, 1.54 + HY, -0.14), T(1.00, 1.16, 0.98))
    inner = ell(p, T(0, 1.46 + HY, 0.12), T(0.76, 0.92, 0.88))
    hoodS = smax(hood, -inner, 0.06)
    hoodS = smax(hoodS, -ell(p, T(0, 1.34 + HY, 0.90), T(0.74, 0.98, 0.74)), 0.10)
    peak = cone(p, T(0.05, 2.30 + HY, -0.20), T(0.55, 3.05 + HY, -0.85), 0.20, 0.07)
    shoulders = ell(p, T(0, 0.52, -0.06), T(1.10, 0.52, 0.68))
    robe = smin(ell(p, T(0, -0.95, -0.04), T(1.15, 2.05, 0.80)), ell(p, T(0, -2.2, 0.0), T(1.62, 0.8, 1.0)), 0.40)
    lsleeve = cone(p, T(-0.95, 0.58, 0.0), T(-1.36, -0.05, 0.46), 0.30, 0.17)
    cloth = smin(smin(hoodS, shoulders, 0.22), robe, 0.32)
    cloth = smin(cloth, peak, 0.28)
    cloth = smin(cloth, lsleeve, 0.14)
    cloth = cloth + fold
    hem = 0.5 + 0.5 * torch.sin(8.3 * x + 1.3 * z) * torch.sin(3.1 * x - 2.0)
    cloth = torch.maximum(cloth, (-2.95 + 0.42 * hem + 0.15 * torch.sin(27 * x)) - y)

    # --- scythe (as before)
    wood = cap(p, T(-1.66, -2.9, 0.42), T(-1.12, 2.62, 0.30), 0.052)
    q = p[:, :2]
    c1, r1 = (0.30, 1.80), 1.72
    c2, r2 = (0.52, 1.30), 1.62
    d1 = (q - T(*c1)).norm(dim=-1) - r1; d2 = (q - T(*c2)).norm(dim=-1) - r2
    blade = torch.maximum(d1, -d2)
    blade = torch.maximum(blade, torch.maximum(-(x + 1.22), (1.40 - y)))
    metal = torch.maximum(blade, (z - 0.30 - 0.05 * (x + 1.2)).abs() - 0.017) - 0.006
    metal = torch.minimum(metal, box(p, T(-1.14, 2.58, 0.30), T(0.07, 0.10, 0.045), 0.012))
    # --- eyes: small hot lights set DEEP in the sockets; joint clamped in the teeth
    eyec = lambda sx: c0 + (T(sx * 0.185, 1.485, 0.33) - T(0.0, 1.30, 0.10)) * SK
    eye = torch.minimum(sph(p, eyec(1), 0.026), sph(p, eyec(-1), 0.026))
    j0 = c0 + (T(0.045, 0.985, 0.47) - T(0.0, 1.30, 0.10)) * SK
    j1 = j0 + T(0.78, 0.07, 0.40)
    paper = cone(p, j0, j1, 0.032, 0.042)
    ember = sph(p, j1 + T(0.03, 0.006, 0.02), 0.046)
    void = torch.full_like(x, 1e3)
    return [bone, cloth, metal, wood, eye, ember, paper, teeth, void]

# ── skeletal hand gripping an edge from above (viewed from the front) ────
def hand_parts(p):
    """back of a skeletal hand gripping the top border: knuckles on the edge, fingers hooked toward the viewer."""
    x, y, z = p[:, 0], p[:, 1], p[:, 2]
    xs = [-0.36, -0.12, 0.12, 0.36]
    bone = ell(p, T(0, 1.10, -0.02), T(0.43, 0.24, 0.10))                                   # carpal block
    for i, fx in enumerate(xs):                                                              # metacarpals
        bone = smin(bone, cone(p, T(fx * 0.45, 1.12, -0.02), T(fx, 0.30, 0.05), 0.050, 0.060), 0.03)
    lens = [0.95, 1.10, 1.02, 0.84]
    for i, fx in enumerate(xs):
        L = lens[i]
        pts = [T(fx, 0.30, 0.05), T(fx, 0.30 - 0.26 * L, 0.21), T(fx + 0.01, 0.30 - 0.38 * L, 0.42), T(fx + 0.015, 0.30 - 0.30 * L, 0.58), T(fx + 0.015, 0.30 - 0.20 * L, 0.60)]
        for k in range(4):
            r0 = 0.058 - 0.008 * k; r1 = 0.052 - 0.008 * k
            bone = torch.minimum(bone, cone(p, pts[k], pts[k + 1], r0, r1))
            bone = torch.minimum(bone, sph(p, pts[k + 1], r0 + 0.008))
        bone = torch.minimum(bone, sph(p, pts[0], 0.074))
        bone = torch.minimum(bone, cone(p, pts[3], pts[4] + T(0.0, 0.07, 0.01), 0.030, 0.006))   # fingernail-claw
    thumb = [T(-0.42, 0.98, 0.0), T(-0.66, 0.70, 0.10), T(-0.76, 0.42, 0.26), T(-0.70, 0.30, 0.44)]
    for k in range(3):
        bone = torch.minimum(bone, cone(p, thumb[k], thumb[k + 1], 0.066 - 0.008 * k, 0.058 - 0.008 * k))
        bone = torch.minimum(bone, sph(p, thumb[k + 1], 0.070 - 0.009 * k))
    bone = torch.minimum(bone, cone(p, T(-0.12, 1.18, -0.06), T(-0.16, 2.8, -0.14), 0.075, 0.066))   # radius
    bone = torch.minimum(bone, cone(p, T(0.14, 1.18, -0.04), T(0.22, 2.8, -0.12), 0.060, 0.054))     # ulna
    fold = 0.028 * torch.sin(9 * x + 3 * y) * torch.sin(5 * y)
    cloth = ell(p, T(0.0, 2.75, -0.16), T(0.74, 1.15, 0.52)) + fold
    cloth = torch.maximum(cloth, 1.88 + 0.09 * torch.sin(10 * x + 2) + 0.05 * torch.sin(23 * x) - y)
    zero = torch.full_like(x, 1e3)
    return [bone, cloth, zero, zero, zero, zero, zero, zero, zero]

# ── renderer ─────────────────────────────────────────────────────────────
def scene(parts_fn, p):
    ds = parts_fn(p)
    return vmin(*ds), ds

def march(parts_fn, ro, rd, tmax=16.0, steps=170):
    N = ro.shape[0]
    t = torch.zeros(N, device=dev)
    hit = torch.zeros(N, dtype=torch.bool, device=dev)
    alive = torch.ones(N, dtype=torch.bool, device=dev)
    for _ in range(steps):
        idx = alive.nonzero().squeeze(-1)
        if idx.numel() == 0: break
        pos = ro[idx] + rd[idx] * t[idx, None]
        d, _ = scene(parts_fn, pos)
        t[idx] += d * 0.8
        h = d < 0.0012
        hit[idx[h]] = True
        alive[idx[h]] = False
        alive[idx[t[idx] > tmax]] = False
    return t, hit

def normal(parts_fn, p):
    e = 0.0022
    ex = T(e, 0, 0); ey = T(0, e, 0); ez = T(0, 0, e)
    g = torch.stack([scene(parts_fn, p + ex)[0] - scene(parts_fn, p - ex)[0],
                     scene(parts_fn, p + ey)[0] - scene(parts_fn, p - ey)[0],
                     scene(parts_fn, p + ez)[0] - scene(parts_fn, p - ez)[0]], -1)
    return g / g.norm(dim=-1, keepdim=True).clamp_min(1e-9)

def soft_shadow(parts_fn, p, l, k=12.0, steps=40):
    res = torch.ones(p.shape[0], device=dev); t = torch.full((p.shape[0],), 0.03, device=dev)
    for _ in range(steps):
        d, _ = scene(parts_fn, p + l * t[:, None])
        res = torch.minimum(res, (k * d / t).clamp(0, 1))
        t = t + d.clamp(0.02, 0.35)
    return res.clamp(0, 1)

def ao(parts_fn, p, n):
    o = torch.zeros(p.shape[0], device=dev); s = 1.0
    for i in range(1, 7):
        h = 0.02 + 0.10 * i
        d, _ = scene(parts_fn, p + n * h)
        o += (h - d).clamp_min(0) * s; s *= 0.70
    return (1 - 3.2 * o).clamp(0, 1)

def norm3(*v): a = np.array(v, dtype=np.float32); return a / np.linalg.norm(a)

def mist(W, H, seed=3):
    """layered blurred-noise fog, returned as a (H,W) float array 0..1"""
    rng = np.random.default_rng(seed)
    out = np.zeros((H, W), np.float32)
    for sc, amp in [(10, 0.5), (22, 0.35), (60, 0.25), (140, 0.15)]:
        n = rng.random((max(2, H // sc), max(2, W // sc))).astype(np.float32)
        im = Image.fromarray((n * 255).astype(np.uint8)).resize((W, H), Image.BICUBIC).filter(ImageFilter.GaussianBlur(sc * 0.4))
        out += np.asarray(im).astype(np.float32) / 255.0 * amp
    out = (out - out.min()) / (out.max() - out.min() + 1e-6)
    return out

def render(parts_fn, W, H, cam, look, fov, which, out, SS=1.5):
    Wr, Hr = int(W * SS), int(H * SS)
    ys, xs = torch.meshgrid(torch.arange(Hr, device=dev), torch.arange(Wr, device=dev), indexing='ij')
    u = (xs.float() + 0.5) / Wr * 2 - 1; v = 1 - (ys.float() + 0.5) / Hr * 2
    ro = T(*cam).expand(Wr * Hr, 3).contiguous()
    f = torch.nn.functional.normalize(T(*look) - T(*cam), dim=0)
    r = torch.nn.functional.normalize(torch.linalg.cross(f, T(0, 1, 0)), dim=0); up = torch.linalg.cross(r, f)
    sc = math.tan(math.radians(fov) / 2)
    rd = f[None] + (u.flatten()[:, None] * r[None] * sc * Wr / Hr) + (v.flatten()[:, None] * up[None] * sc)
    rd = torch.nn.functional.normalize(rd, dim=-1)
    t, hit = march(parts_fn, ro, rd)
    img = torch.zeros(Wr * Hr, 3, device=dev); emis = torch.zeros(Wr * Hr, 3, device=dev)
    idx = hit.nonzero().squeeze(-1)
    CH = 220000
    reap = which == 'reaper'
    for s in range(0, idx.numel(), CH):
        ii = idx[s:s + CH]
        p = ro[ii] + rd[ii] * t[ii, None]
        n = normal(parts_fn, p)
        _, ds = scene(parts_fn, p)
        D = torch.stack(ds, -1); m = D.argmin(-1)
        base = torch.zeros_like(p); spec = torch.zeros(p.shape[0], device=dev); rough = torch.ones(p.shape[0], device=dev)
        pal = {0: (0.84, 0.78, 0.60), 1: (0.020, 0.024, 0.024), 2: (0.66, 0.72, 0.70), 3: (0.20, 0.12, 0.06),
               4: (0.2, 1.0, 0.45), 5: (1.0, 0.45, 0.12), 6: (0.86, 0.84, 0.74), 7: (0.90, 0.86, 0.70), 8: (0.0, 0.0, 0.0)}
        for k, c in pal.items(): base[m == k] = T(*c)
        spec[m == 2] = 1.0; spec[m == 0] = 0.30; spec[m == 7] = 0.45; spec[m == 3] = 0.1; spec[m == 1] = 0.10; spec[m == 6] = 0.1
        rough[m == 2] = 0.10; rough[m == 0] = 0.38; rough[m == 7] = 0.25; rough[m == 1] = 0.65
        # bone / teeth grime: low-frequency stains + fine pitting
        g1 = torch.sin(p[:, 0] * 9.1 + p[:, 1] * 6.3) * torch.sin(p[:, 1] * 7.7 - p[:, 2] * 5.1)
        g2 = torch.sin(p[:, 0] * 41 + p[:, 2] * 29) * torch.sin(p[:, 1] * 37 - p[:, 0] * 23)
        grime = (0.86 + 0.07 * g1 + 0.04 * g2).clamp(0.6, 1.0)
        bm = (m == 0) | (m == 7)
        base[bm] *= grime[bm, None]
        vdir = -rd[ii]
        lights = [(norm3(-0.55, 0.85, 0.50), T(0.92, 0.95, 0.90) * 1.9, True),                 # key, cold moon from above-left
                  (norm3(0.70, 0.25, -0.70), T(0.10, 0.85, 0.42) * 2.4, True),               # green rim from behind-right
                  (norm3(-0.8, 0.0, -0.6), T(0.10, 0.35, 0.50) * 1.1, False)]               # cold rim, other side
        col = base * 0.045
        for ld, lc, sh in lights:
            L = torch.tensor(ld, device=dev).expand_as(n)
            ndl = (n * L).sum(-1)
            wrap = ((ndl + 0.25) / 1.25).clamp_min(0) * ((m == 0) | (m == 7)).float() + ndl.clamp_min(0) * (~((m == 0) | (m == 7))).float()
            s_ = soft_shadow(parts_fn, p + n * 0.01, L) if sh else torch.ones_like(ndl)
            hdir = torch.nn.functional.normalize(L + vdir, dim=-1)
            sp = spec * (n * hdir).sum(-1).clamp_min(0) ** (2.0 / (rough ** 2 + 0.02) * 6)
            col = col + (base * wrap[:, None] * s_[:, None] + sp[:, None] * s_[:, None]) * lc
        if reap:
            # green light from the burning eyes onto the face / hood, warm ember onto cheek and fingers
            c0 = T(0.0, 1.30 + HY, 0.10)
            for sx in (-1.0, 1.0):
                ep = c0 + (T(sx * 0.185, 1.485, 0.33) - T(0.0, 1.30, 0.10)) * SK + T(0, 0, 0.10)
                dv = ep - p; dist = dv.norm(dim=-1, keepdim=True)
                L = dv / dist; ndl = (n * L).sum(-1).clamp_min(0)
                col = col + base * ndl[:, None] * T(0.10, 1.0, 0.40) * (0.55 / (dist ** 2 + 0.06))
            ep = T(0.88, 1.16, 1.13)
            dv = ep - p; dist = dv.norm(dim=-1, keepdim=True)
            L = dv / dist; ndl = (n * L).sum(-1).clamp_min(0)
            col = col + base * ndl[:, None] * T(1.0, 0.50, 0.16) * (0.90 / (dist ** 2 + 0.12))
        occ = ao(parts_fn, p, n)
        col = col * (0.22 + 0.78 * occ[:, None])
        fres = (1 - (n * vdir).sum(-1).clamp(0, 1)) ** 3
        col = col + fres[:, None] * T(0.10, 0.60, 0.30) * (0.14 + 0.10 * (m == 1).float()[:, None])
        e = (m == 4) | (m == 5)
        col[e] = base[e] * torch.where((m[e] == 4), 2.6, 8.0)[:, None]
        emis[ii[e]] = col[e]
        img[ii] = col
    im = img.reshape(Hr, Wr, 3)
    em = emis.reshape(Hr, Wr, 3).cpu().numpy()
    bl = np.zeros_like(em)
    for rad, w in [(5, 0.8), (16, 0.7), (44, 0.6), (100, 0.4)]:
        b = Image.fromarray(np.clip(em / 8.0 * 255, 0, 255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(rad * SS))
        bl += np.asarray(b).astype(np.float32) / 255.0 * 8.0 * w * 0.45
    arr = im.cpu().numpy() + bl * 0.9
    arr = 1 - np.exp(-arr * 1.0)
    arr = np.clip(arr, 0, 1) ** (1 / 2.2)
    mask = hit.reshape(Hr, Wr).cpu().numpy().astype(np.float32)
    alpha = np.maximum(mask, np.clip(bl.max(-1) * 0.8, 0, 1))
    rgba = np.dstack([arr, alpha])
    big = Image.fromarray((rgba * 255).astype(np.uint8), 'RGBA')
    res = big.resize((W, H), Image.LANCZOS)
    if reap:                                                    # mist rolling around the robe and behind him
        a = np.asarray(res).astype(np.float32) / 255.0
        mz = mist(W, H)
        yy = np.linspace(0, 1, H)[:, None]
        density = np.clip((mz - 0.45) * 2.0, 0, 1) * (0.25 + 0.75 * yy) * 0.55
        fogc = np.array([0.55, 0.85, 0.70], np.float32)
        beh = density * (1 - a[..., 3])
        a[..., :3] = a[..., :3] * a[..., 3:4] + fogc * beh[..., None] * 0.0      # keep the figure untouched ...
        over = density * 0.55 * a[..., 3]                                         # ... but veil its lower part
        a[..., :3] = a[..., :3] * (1 - over[..., None]) + fogc * over[..., None] * 0.35
        a[..., 3] = np.maximum(a[..., 3], beh * 0.22)
        a[..., :3] = np.where((beh > 0)[..., None] & (a[..., 3:4] < 0.99), np.maximum(a[..., :3], fogc * 0.12), a[..., :3])
        res = Image.fromarray((np.clip(a, 0, 1) * 255).astype(np.uint8), 'RGBA')
    res.save(out)
    print('saved', out, res.size)

def project(cam, look, fov, W, H, pt):
    f = np.array(look, np.float32) - np.array(cam, np.float32); f /= np.linalg.norm(f)
    r = np.cross(f, [0, 1, 0]); r /= np.linalg.norm(r); up = np.cross(r, f)
    d = np.array(pt, np.float32) - np.array(cam, np.float32)
    z = d @ f; sc = math.tan(math.radians(fov) / 2)
    u = (d @ r) / (z * sc * W / H); v = (d @ up) / (z * sc)
    return round((u + 1) / 2, 4), round((1 - v) / 2, 4)

if __name__ == '__main__':
    what = sys.argv[1] if len(sys.argv) > 1 else 'all'
    here = os.path.dirname(os.path.abspath(__file__)); outdir = os.path.join(here, '..', 'assets'); os.makedirs(outdir, exist_ok=True)
    quick = len(sys.argv) > 2 and sys.argv[2] == 'quick'
    S = 0.5 if quick else 1.0
    if what == 'face':
        render(reaper_parts, 700, 700, (0.35, 1.75, 4.6), (0.15, 1.72, 0.0), 34, 'reaper', os.path.join(os.environ.get('TEMP', '.'), 'face.png'), SS=1.5)
    if what in ('reaper', 'all'):
        cam, look, fov, W, H = (0.55, 0.95, 9.2), (0.15, 1.00, 0.0), 40, int(1100 * S), int(1400 * S)
        render(reaper_parts, W, H, cam, look, fov, 'reaper', os.path.join(outdir, 'reaper.png'), SS=1.0 if quick else 1.5)
        c0 = np.array([0.0, 1.30, 0.10], np.float32); off = np.array([0, HY, 0], np.float32)
        pts = {'eyeL': c0 + (np.array([-0.185, 1.49, 0.27]) - c0) * SK + off, 'eyeR': c0 + (np.array([0.185, 1.49, 0.27]) - c0) * SK + off, 'ember': np.array([0.88, 1.16, 1.13])}
        info = {k: project(cam, look, fov, W, H, v) for k, v in pts.items()}
        info['aspect'] = W / H
        json.dump(info, open(os.path.join(outdir, 'reaper.json'), 'w')); print(info)
    if what in ('hand', 'all'):
        render(hand_parts, int(760 * S), int(900 * S), (0.0, 1.0, 4.6), (0.0, 1.0, 0.0), 46, 'hand', os.path.join(outdir, 'hand.png'), SS=1.0 if quick else 1.5)
