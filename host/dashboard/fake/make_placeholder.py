"""One-off developer script: writes frame_00.jpg, the neutral card `bridge.py --fake` serves when
no rendered frames are installed.

    python host/dashboard/fake/make_placeholder.py

Needs Pillow (already in host/requirements.txt); the bridge itself only serves the file, so it
stays standard-library only. The card is a plain grid in the page's own colours. It is not a
picture of anything: the page shows its own 'no camera link' state instead of this card.

To show a fake camera stream, put two or more rendered frames here named frame_00.jpg,
frame_01.jpg, ... The fake stream cycles them in name order, once per 40 s loop.
"""
import pathlib

from PIL import Image, ImageDraw

W, H, STEP = 640, 360, 32
BG, LINE = (0x0E, 0x11, 0x16), (0x2A, 0x31, 0x3C)        # ui-design 4.1: bg, line

img = Image.new("RGB", (W, H), BG)
d = ImageDraw.Draw(img)
for x in range(0, W, STEP):
    d.line([(x, 0), (x, H)], fill=LINE)
for y in range(0, H, STEP):
    d.line([(0, y), (W, y)], fill=LINE)
img.save(pathlib.Path(__file__).resolve().parent / "frame_00.jpg", quality=90)
