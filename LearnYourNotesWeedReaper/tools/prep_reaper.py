"""prep_reaper.py <cut.png>: from the background-stripped reference reaper make
assets/reaper.png (figure, hand faded out, joint in his teeth) and
assets/hand.png (the reaching hand, rotated to point down, feathered at the wrist)."""
import sys, os, math
import numpy as np
from PIL import Image, ImageDraw, ImageFilter

cut = Image.open(sys.argv[1]).convert('RGBA')
W, H = cut.size
out = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'assets')
os.makedirs(out, exist_ok=True)

fig = cut.copy()          # the reference figure, reaching hand included; the hand gripping the top edge is the 3D render (render_reaper.py hand)

# ── glowing green eyes (baked into the sockets) and a joint in his teeth ──
S = 3
layer = Image.new('RGBA', (W * S, H * S), (0, 0, 0, 0))
d = ImageDraw.Draw(layer)
for (ex_, ey_) in [(296, 270), (330, 268)]:
    for r, al in [(20, 40), (12, 90), (7, 180), (3.5, 255)]:
        d.ellipse([(ex_ - r) * S, (ey_ - r * 0.8) * S, (ex_ + r) * S, (ey_ + r * 0.8) * S], fill=(60, 255, 130, al))
layer = layer.filter(ImageFilter.GaussianBlur(2.2 * S))
fig_big = fig.resize((W * S, H * S), Image.BICUBIC)
# additive green onto the figure (and a little outside it so the glow reads)
fa = np.asarray(fig_big).astype(np.float32); la = np.asarray(layer).astype(np.float32)
add = la[..., :3] * (la[..., 3:4] / 255.0)
fa[..., :3] = np.clip(fa[..., :3] + add * 1.4, 0, 255)
fa[..., 3] = np.maximum(fa[..., 3], la[..., 3] * 0.9)
fig_big = Image.fromarray(fa.astype(np.uint8), 'RGBA')

# joint: a rolled paper cone from the teeth, down-left, with an ember tip
j = Image.new('RGBA', (W * S, H * S), (0, 0, 0, 0)); dj = ImageDraw.Draw(j)
m0 = (306 * S, 312 * S); m1 = (226 * S, 338 * S)
dj.line([m0, m1], fill=(236, 232, 214, 255), width=int(5.5 * S))
dj.line([(m0[0] - 14 * S, m0[1] + 1 * S), (m1[0] + 9 * S, m1[1] - 1 * S)], fill=(150, 175, 100, 255), width=int(1.6 * S))
ember = Image.new('RGBA', (W * S, H * S), (0, 0, 0, 0)); de = ImageDraw.Draw(ember)
for r, al, col in [(22, 50, (255, 120, 20)), (13, 120, (255, 170, 50)), (7, 230, (255, 215, 120))]:
    de.ellipse([m1[0] - r * S, m1[1] - r * S, m1[0] + r * S, m1[1] + r * S], fill=col + (al,))
ember = ember.filter(ImageFilter.GaussianBlur(2.0 * S))
fig_big.alpha_composite(j); fig_big.alpha_composite(ember)
fig = fig_big.resize((W, H), Image.LANCZOS)
fig.save(os.path.join(out, 'reaper.png'))
print('figure', fig.size)
