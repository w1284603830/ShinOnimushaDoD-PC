"""Draw the port's icon (dod.ico, dod-logo.png): an original abstract mark, no game artwork or lettering.

usage: python -I make_icon.py   (writes both files beside this script; needs Pillow)
A dark disc with a red crescent cut by a pale diagonal slash, drawn at 1024 px and scaled down.
"""
from pathlib import Path
from PIL import Image, ImageDraw, ImageFilter

S = 1024
here = Path(__file__).resolve().parent
img = Image.new('RGBA', (S, S), (0, 0, 0, 0))
d = ImageDraw.Draw(img)
d.ellipse((40, 40, S - 40, S - 40), fill=(22, 20, 24, 255))
d.ellipse((40, 40, S - 40, S - 40), outline=(120, 96, 60, 255), width=18)

# crescent: a red disc with an offset dark disc taken out of it
moon = Image.new('L', (S, S), 0)
m = ImageDraw.Draw(moon)
m.ellipse((190, 190, 834, 834), fill=255)
m.ellipse((330, 120, 940, 730), fill=0)
red = Image.new('RGBA', (S, S), (178, 28, 36, 255))
img.paste(red, (0, 0), moon.filter(ImageFilter.GaussianBlur(1.5)))

# slash: a long thin quadrilateral from lower left to upper right with a soft glow
slash = Image.new('L', (S, S), 0)
ImageDraw.Draw(slash).polygon([(205, 860), (235, 880), (850, 190), (800, 160)], fill=255)
glow = slash.filter(ImageFilter.GaussianBlur(14))
img.paste(Image.new('RGBA', (S, S), (255, 214, 150, 140)), (0, 0), glow)
img.paste(Image.new('RGBA', (S, S), (245, 236, 220, 255)), (0, 0), slash.filter(ImageFilter.GaussianBlur(1)))

# keep everything inside the disc
mask = Image.new('L', (S, S), 0)
ImageDraw.Draw(mask).ellipse((40, 40, S - 40, S - 40), fill=255)
out = Image.new('RGBA', (S, S), (0, 0, 0, 0))
out.paste(img, (0, 0), mask)

out.resize((512, 512), Image.LANCZOS).save(here / 'dod-logo.png', optimize=True)
out.save(here / 'dod.ico', sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])
print('wrote', here / 'dod-logo.png', here / 'dod.ico')
