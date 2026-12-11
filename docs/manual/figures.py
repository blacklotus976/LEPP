"""Pictures for the manual: the plug-in's own screenshots, cropped to one pedal (or panel), with every control's place.

make:  python figures.py <shots dir>   -> img/<name>.jpg + img/<name>.json  (from the UI's LEPP_FXUI_SHOT + LEPP_FXUI_RECTS hooks)
The builder embeds them; the json lists the controls in the order the plug-in draws them (row by row), which is the numbering.
"""
import base64, json, os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
IMG = os.path.join(HERE, 'img')


def read_marks(path):
    rows = []
    for ln in open(path, encoding='utf8', errors='replace'):
        p = ln.rstrip('\n').split('|')
        if len(p) != 6: continue
        rows.append(dict(key=p[0], label=p[1], kind=p[2], x=float(p[3]), y=float(p[4]), r=float(p[5])))
    return rows


def make(shots, name, out=None, pad=10):
    from PIL import Image
    png, txt = os.path.join(shots, name + '.png'), os.path.join(shots, name + '.txt')
    if not (os.path.exists(png) and os.path.exists(txt)): return False
    m = read_marks(txt)
    P = [r for r in m if r['kind'] == 'P']; Q = [r for r in m if r['kind'] == 'Q']
    if not P or not Q: return False
    im = Image.open(png).convert('RGB')
    x0, y0 = max(0, int(P[-1]['x']) - pad), max(0, int(P[-1]['y']) - pad)
    x1, y1 = min(im.width, int(Q[-1]['x']) + pad + 6), min(im.height, int(Q[-1]['y']) + pad + 8)
    crop = im.crop((x0, y0, x1, y1))
    ctl, seen = [], set()
    for r in m:
        if r['kind'] in 'PQ' or r['key'] == '-': continue
        if (r['key'], r['kind']) in seen: continue      # one mark per control
        seen.add((r['key'], r['kind']))
        if not (x0 <= r['x'] <= x1 and y0 <= r['y'] <= y1): continue
        ctl.append(dict(key=r['key'], label=r['label'], kind=r['kind'], x=round(r['x'] - x0, 1), y=round(r['y'] - y0, 1), r=round(r['r'], 1)))
    os.makedirs(IMG, exist_ok=True)
    out = out or name
    crop.save(os.path.join(IMG, out + '.jpg'), quality=84, optimize=True, progressive=True)
    json.dump(dict(w=crop.width, h=crop.height, controls=ctl), open(os.path.join(IMG, out + '.json'), 'w', encoding='utf8'), ensure_ascii=False, indent=0)
    return True


def load(name):
    j, g = os.path.join(IMG, name + '.json'), os.path.join(IMG, name + '.jpg')
    if not (os.path.exists(j) and os.path.exists(g)): return None
    d = json.load(open(j, encoding='utf8'))
    d['src'] = 'data:image/jpeg;base64,' + base64.b64encode(open(g, 'rb').read()).decode()
    return d


def figure_html(d, numbers, caption='', esc=lambda s: s):
    """numbers: key -> number to show. Each control gets a ring round it and a numbered badge."""
    w, h = d['w'], d['h']
    svg = []
    for c in d['controls']:
        n = numbers.get((c['key'], c['kind'])) or numbers.get(c['key'])
        if n is None: continue
        rr = max(c['r'] * 1.22, 14)
        bx, by = c['x'] - rr * 0.74, c['y'] - rr * 0.74
        bx, by = max(13, min(w - 13, bx)), max(13, min(h - 13, by))
        svg.append('<circle class="ring" cx="%.1f" cy="%.1f" r="%.1f"/>' % (c['x'], c['y'], rr))
        svg.append('<g class="badge" data-n="%d"><circle cx="%.1f" cy="%.1f" r="12"/><text x="%.1f" y="%.1f">%d</text></g>' % (n, bx, by, bx, by + 4.6, n))
    return ('<figure class="fig" style="max-width:%dpx"><div class="figw"><img src="%s" width="%d" height="%d" alt="%s" loading="lazy">'
            '<svg viewBox="0 0 %d %d" preserveAspectRatio="none" aria-hidden="true">%s</svg></div>%s</figure>'
            % (min(w, 1100), d['src'], w, h, esc(caption), w, h, ''.join(svg), ('<figcaption>%s</figcaption>' % esc(caption)) if caption else ''))


if __name__ == '__main__':
    shots = sys.argv[1]
    done = []
    for f in sorted(os.listdir(shots)):
        if f.endswith('.png'):
            n = f[:-4]
            if make(shots, n, n[2:] if n.startswith('p_') else n): done.append(n)
    print('made', len(done), ':', ' '.join(done))
