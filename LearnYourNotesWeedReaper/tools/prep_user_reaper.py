"""prep_user_reaper.py -- turn the user's reference picture into game assets.
  * keys the green screen out (flood from the border, so the glowing eyes survive)
  * removes the original strings, then redraws six straight strings from the pickup
    to the far end of the scythe pole (the hypotenuse of the blade/pole triangle)
  * writes assets/reaper.png (figure + strings), assets/hand.png (the reaching hand alone, same canvas)
"""
import numpy as np, cv2, json, os, sys
from scipy import ndimage as ndi
here = os.path.dirname(os.path.abspath(__file__)); A = os.path.join(here, '..', 'assets')
src = sys.argv[1] if len(sys.argv) > 1 else os.path.join(A, 'ref_user.png')
bgr = cv2.imread(src); H, W = bgr.shape[:2]
rgb = bgr[..., ::-1].astype(np.float32)
r, g, b = rgb[..., 0], rgb[..., 1], rgb[..., 2]
green = (g > 110) & (g > r * 1.35) & (g > b * 1.35)
yy, xx = np.mgrid[0:H, 0:W]
for ex, ey in ((510, 345), (575, 322)):                      # the glowing eyes are green too -- keep them
    green &= ((xx - ex) ** 2 + (yy - ey) ** 2) > 34 ** 2
bg = cv2.morphologyEx(green.astype(np.uint8), cv2.MORPH_CLOSE, np.ones((3, 3), np.uint8)) > 0
fg = ~bg
# thin structures (old strings, wire) = fg minus its opening, left part of the picture only
k = cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (7, 7))
opened = cv2.morphologyEx(fg.astype(np.uint8), cv2.MORPH_OPEN, k).astype(bool)
thin = fg & ~opened
thin[:, 420:] = False
thin[:300, 148:] = False
thin = cv2.dilate(thin.astype(np.uint8), np.ones((3, 3), np.uint8)).astype(bool)
# the wire from the pickup tip down to the pole + the string stubs lying on the blade
m = np.zeros((H, W), np.uint8)
loops = [(187, 160), (192, 167), (200, 177), (205, 186), (212, 197)]
pick = [(306, 106), (324, 103), (339, 98), (355, 90), (370, 85), (385, 80)]
for (lx, ly), (px, py) in zip(loops, pick[::-1]):
    cv2.line(m, (lx + 2, ly + 1), (px - 6, py + 6), 255, 5)
cv2.line(m, (350, 124), (212, 276), 255, 6)
gray = cv2.cvtColor(bgr, cv2.COLOR_BGR2GRAY)
th = cv2.morphologyEx(gray, cv2.MORPH_TOPHAT, cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (7, 7)))
tm = (th > 22); tm[:, 420:] = False; tm[335:] = False
tm = cv2.dilate(tm.astype(np.uint8), np.ones((3, 3), np.uint8)) > 0
m = (m > 0) & (~bg) | thin | tm
m &= np.arange(W)[None, :] < 420
cl = cv2.inpaint(bgr, (m * 255).astype(np.uint8), 4, cv2.INPAINT_TELEA)
fg2 = fg & ~(thin & ~opened)
fg2[540:, :90] = False
fg2[:, :0] = False
# strings that crossed the blade were inside the fg -> already inpainted; green-adjacent ones dropped
# ---- the reaching hand alone (light, unsaturated bone pixels + their outline), same canvas
hsv = cv2.cvtColor(cl, cv2.COLOR_BGR2HSV)
box = np.zeros((H, W), bool); box[395:660, 585:830] = True
bone = (hsv[..., 1] < 60) & (hsv[..., 2] > 95) & fg2 & box
bone = cv2.morphologyEx(bone.astype(np.uint8), cv2.MORPH_CLOSE, np.ones((5, 5), np.uint8))
lab2, n2 = ndi.label(bone); sizes = ndi.sum(bone, lab2, range(1, n2 + 1))
cx = ndi.center_of_mass(bone, lab2, range(1, n2 + 1))
keep = np.isin(lab2, [i + 1 for i, s in enumerate(sizes) if s > 150 and cx[i][1] > 622 and cx[i][0] < 560])
keep = cv2.dilate(keep.astype(np.uint8), cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (7, 7))) > 0
keep &= fg2
allh = np.isin(lab2, [i + 1 for i, sz in enumerate(sizes) if sz > 150 and cx[i][1] > 622])
big = cv2.dilate(allh.astype(np.uint8), cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (13, 13)))
cl_body = cv2.inpaint(cl, big * 255, 6, cv2.INPAINT_TELEA)       # the figure WITHOUT the reaching hand (it is its own layer now)
alpha = cv2.GaussianBlur(fg2.astype(np.float32), (0, 0), 0.8)
alpha = np.clip((alpha - 0.15) / 0.7, 0, 1)
col = cl_body[..., ::-1].astype(np.float32)
ge = (col[..., 1] > np.maximum(col[..., 0], col[..., 2]) + 25) & (((xx - 510) ** 2 + (yy - 345) ** 2) > 40 ** 2) & (((xx - 575) ** 2 + (yy - 322) ** 2) > 40 ** 2) & (xx < 420)
col[ge, 1] = np.maximum(col[ge, 0], col[ge, 2])
edge = (cv2.dilate(bg.astype(np.uint8), np.ones((5, 5), np.uint8)) > 0) & fg2          # despill the rim
col[edge, 1] = np.minimum(col[edge, 1], np.maximum(col[edge, 0], col[edge, 2]) + 6)
rgba = np.dstack([col, alpha * 255]).astype(np.uint8)

# ---- new strings: six lines from the pickup's pole pieces to the far end of the pole, drawn 4x supersampled
SS = 4
lay = np.zeros((H * SS, W * SS, 4), np.float32)
P = (282, 900)                                                  # pole axis: x = 205 + 0.096*(y - 95)
for (px, py) in pick:
    a = (int(px * SS), int(py * SS)); z = (int(P[0] * SS), int(P[1] * SS))
    cv2.line(lay, a, z, (40, 40, 40, 255), int(3.4 * SS), cv2.LINE_AA)
    cv2.line(lay, a, z, (226, 228, 222, 255), int(1.7 * SS), cv2.LINE_AA)
for (px, py) in pick:                                           # little bridge pins where the strings leave the pickup
    cv2.circle(lay, (int(px * SS), int(py * SS)), int(2.6 * SS), (60, 60, 60, 255), -1, cv2.LINE_AA)
lay = cv2.resize(lay, (W, H), interpolation=cv2.INTER_AREA)
la = lay[..., 3:4] / 255.0
out = rgba.astype(np.float32)
oa = out[..., 3:4] / 255.0
na = la + oa * (1 - la)
out[..., :3] = (lay[..., :3] * la + out[..., :3] * oa * (1 - la)) / np.maximum(na, 1e-6)
out[..., 3:4] = na * 255
out = out.astype(np.uint8)
ys, xs = np.where(out[..., 3] > 8); x0, x1, y0, y1 = xs.min(), xs.max() + 1, ys.min(), ys.max() + 1
cv2.imwrite(os.path.join(A, 'reaper.png'), cv2.cvtColor(out[y0:y1, x0:x1], cv2.COLOR_RGBA2BGRA))

ha = cv2.GaussianBlur(keep.astype(np.float32), (0, 0), 1.0)
hand = np.dstack([cl[..., ::-1], ha * 255]).astype(np.uint8)
cv2.imwrite(os.path.join(A, 'hand.png'), cv2.cvtColor(hand[y0:y1, x0:x1], cv2.COLOR_RGBA2BGRA))
f = lambda x, y: (round((x - x0) / (x1 - x0), 4), round((y - y0) / (y1 - y0), 4))
info = {'eyeL': f(510, 345), 'eyeR': f(575, 322), 'ember': f(497, 467), 'aspect': (x1 - x0) / (y1 - y0),
        'hand': f(700, 520), 'size': [int(x1 - x0), int(y1 - y0)]}
json.dump(info, open(os.path.join(A, 'reaper.json'), 'w')); print(info)
