"""cutout_reaper.py: strip the background from the reference reaper image (rembg) -> assets/reaper_cut.png (RGBA, 4x upscaled)."""
import sys, os
from PIL import Image, ImageFilter
from rembg import remove, new_session
src = sys.argv[1]; out = sys.argv[2]
im = Image.open(src).convert('RGB')
big = im.resize((im.width * 5, im.height * 5), Image.LANCZOS).filter(ImageFilter.UnsharpMask(2, 80, 2))
sess = new_session('u2net')
cut = remove(big, session=sess, alpha_matting=True, alpha_matting_foreground_threshold=235, alpha_matting_background_threshold=30)
cut.save(out)
print(cut.size)
