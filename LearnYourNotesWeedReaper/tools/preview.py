"""preview.py <outdir>: composite assets/*.png over the game's dark green so transparency is visible."""
import sys, os
from PIL import Image
here = os.path.dirname(os.path.abspath(__file__))
out = sys.argv[1]
for n in ('reaper', 'hand'):
    im = Image.open(os.path.join(here, '..', 'assets', n + '.png')).convert('RGBA')
    bg = Image.new('RGBA', im.size, (14, 22, 17, 255)); bg.alpha_composite(im)
    bg.convert('RGB').save(os.path.join(out, n + '_prev.png'))
