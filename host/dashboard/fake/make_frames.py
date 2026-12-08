"""One-off developer script: draws the placeholder camera frames used by `bridge.py --fake`.

    python host/dashboard/fake/make_frames.py

Needs Pillow (already in host/requirements.txt). The bridge itself does not import it: it only
serves the JPEG files written here, so the bridge stays standard-library only. The pictures are
a flat side view of a bench, a shelf, a tote and a two-link arm carrying a gear from the shelf
to the tote, stamped FAKE DATA. They are drawings, not camera images.
"""
import math
import pathlib

from PIL import Image, ImageDraw, ImageFont

W, H = 480, 270
N = 14                                   # frame 0 and N-1 are at rest; 1..N-2 are the move
OUT = pathlib.Path(__file__).resolve().parent
SHOULDER = (240, 214)
L1, L2, GRIP = 84, 84, 22
HOME_TIP = (240, 96)
SHELF_GEAR = (74, 118)
TOTE_SPOT = (398, 188)
TRANSIT = (240, 62)


def two_link(tip):
    """Elbow position so a two-link arm from SHOULDER reaches `tip` (elbow up)."""
    dx, dy = tip[0] - SHOULDER[0], tip[1] - SHOULDER[1]
    d = min(math.hypot(dx, dy), L1 + L2 - 1e-6)
    a = math.atan2(dy, dx)
    k = math.acos((L1 * L1 + d * d - L2 * L2) / (2 * L1 * d))
    ang = a + k if dx < 0 else a - k
    return (SHOULDER[0] + L1 * math.cos(ang), SHOULDER[1] + L1 * math.sin(ang)), (
        SHOULDER[0] + d * math.cos(a), SHOULDER[1] + d * math.sin(a))


def lerp(a, b, t):
    return (a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t)


def tip_at(k):
    """Gripper tip for frame k: home, shelf, lift, transit, tote, home."""
    path = [HOME_TIP, (SHELF_GEAR[0], SHELF_GEAR[1] - 26), SHELF_GEAR, (SHELF_GEAR[0], 70),
            TRANSIT, (TOTE_SPOT[0], 100), (TOTE_SPOT[0], TOTE_SPOT[1] - 20), HOME_TIP]
    pos = k / (N - 1) * (len(path) - 1)
    i = min(int(pos), len(path) - 2)
    return lerp(path[i], path[i + 1], pos - i)


def draw(k, font):
    im = Image.new("RGB", (W, H), (22, 28, 36))
    d = ImageDraw.Draw(im)
    d.rectangle([0, 226, W, H], fill=(52, 60, 72))                  # bench top
    d.rectangle([20, 140, 130, 148], fill=(96, 108, 124))           # shelf board
    d.rectangle([28, 148, 34, 226], fill=(70, 80, 94))
    d.rectangle([116, 148, 122, 226], fill=(70, 80, 94))
    d.polygon([(352, 190), (444, 190), (434, 226), (362, 226)], outline=(150, 162, 178),
              fill=(34, 42, 54))                                    # tote
    d.rectangle([180, 206, 300, 226], fill=(70, 80, 94))            # arm base
    d.rectangle([170, 190, 206, 226], fill=(60, 120, 150))          # motor (on the bench)
    d.rectangle([84 + 28, 124, 84 + 44, 140], fill=(190, 150, 70))  # solvent
    d.rectangle([96 + 30, 130, 96 + 38, 140], fill=(120, 200, 180))  # vial

    tip = tip_at(k)
    elbow, wrist = two_link((tip[0], tip[1] - GRIP))
    held = 3 <= k <= N - 3
    gear_at = (tip[0], tip[1] - 4) if held else (TOTE_SPOT if k >= N - 2 else SHELF_GEAR)
    if k >= N - 2:
        gear_at = (TOTE_SPOT[0], TOTE_SPOT[1] + 14)
    gx, gy = gear_at
    d.ellipse([gx - 11, gy - 11, gx + 11, gy + 11], fill=(196, 202, 212), outline=(240, 244, 250))
    d.ellipse([gx - 4, gy - 4, gx + 4, gy + 4], fill=(22, 28, 36))
    d.line([SHOULDER, elbow, wrist], fill=(230, 236, 244), width=9)
    d.line([wrist, (tip[0], tip[1] - 6)], fill=(76, 194, 255), width=6)
    for p in (SHOULDER, elbow, wrist):
        d.ellipse([p[0] - 8, p[1] - 8, p[0] + 8, p[1] + 8], fill=(14, 17, 22),
                  outline=(230, 236, 244), width=2)
    d.text((10, 8), "FAKE DATA", font=font, fill=(248, 81, 73))
    d.text((10, H - 22), "drawing, not a camera image", font=font, fill=(139, 148, 158))
    return im


def main():
    font = ImageFont.load_default(size=16)
    for k in range(N):
        draw(k, font).save(OUT / ("frame_%02d.jpg" % k), quality=72, optimize=True)
    print("wrote %d frames to %s" % (N, OUT))


if __name__ == "__main__":
    main()
