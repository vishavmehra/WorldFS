"""Small seamless textures for the warehouse scene: floor, wood, apple skin. Pure numpy and Pillow.

    python host/plant/assets/make_textures.py

Each PNG is 256 x 256 and well under 256 KB. The noise is periodic (filtered in the Fourier
domain), so a texture tiles with no seam. A fixed seed makes the output reproducible.
"""
import sys
from pathlib import Path

import numpy as np
from PIL import Image

HERE = Path(__file__).resolve().parent
N = 256


def noise(rng, sx, sy):
    """Periodic noise in [0, 1]; sx, sy are the feature sizes in pixels along x and y."""
    f = np.fft.fft2(rng.standard_normal((N, N)))
    ky, kx = np.meshgrid(np.fft.fftfreq(N), np.fft.fftfreq(N), indexing="ij")
    f *= np.exp(-((kx * sx) ** 2 + (ky * sy) ** 2) * (np.pi ** 2) * 2)
    n = np.fft.ifft2(f).real
    return (n - n.min()) / (n.max() - n.min())


def mix(a, b, t):
    return np.asarray(a) * (1 - t[..., None]) + np.asarray(b) * t[..., None]


def save(name, rgb):
    img = Image.fromarray(np.clip(rgb * 255 + 0.5, 0, 255).astype(np.uint8), "RGB")
    img.save(HERE / name, optimize=True)
    print(name, (HERE / name).stat().st_size, "bytes")


def floor(rng):
    """Concrete slab: soft mottling, fine grain, a hairline joint on two edges."""
    t = 0.65 * noise(rng, 40, 40) + 0.35 * noise(rng, 6, 6)
    rgb = mix((0.27, 0.28, 0.30), (0.40, 0.41, 0.42), t)
    rgb *= 1 + 0.03 * (rng.random((N, N, 1)) - 0.5)
    rgb[:2, :] *= 0.72
    rgb[:, :2] *= 0.72
    return rgb


def wood(rng):
    """Pale birch plywood: grain along u, four planks across v, a darker seam between planks."""
    plank = (np.arange(N) // (N // 4))[:, None] * np.ones((1, N))
    tone = 0.10 * rng.random(4)[plank.astype(int)]
    grain = 0.7 * noise(rng, 70, 2.5) + 0.3 * noise(rng, 14, 1.5)
    rgb = mix((0.62, 0.50, 0.36), (0.82, 0.71, 0.54), grain)
    rgb += tone[..., None] - 0.05
    seam = (np.arange(N) % (N // 4)) < 2
    rgb[seam, :] *= 0.62
    return rgb


def apple(rng):
    """u wraps round the apple, v runs from the base (0) to the stem (1): red with yellow-green
    streaks that fade in towards the stem and the base."""
    v = np.linspace(0, 1, N)[:, None] * np.ones((1, N))
    streak = noise(rng, 3, 60)
    red = mix((0.50, 0.04, 0.05), (0.78, 0.10, 0.08), streak)
    green = mix((0.55, 0.62, 0.16), (0.78, 0.70, 0.22), noise(rng, 12, 12))
    edge = np.clip(1.5 * np.abs(v - 0.5) - 0.18, 0, 1) ** 1.5
    blush = np.clip(0.5 + 1.4 * (noise(rng, 20, 30) - 0.5) + 0.8 * (edge - 0.3), 0, 1)
    rgb = mix(red, green, blush * 0.9)
    dots = (rng.random((N, N)) > 0.995).astype(float)
    return rgb * (1 - 0.35 * dots[..., None]) + 0.12 * dots[..., None]


def main():
    rng = np.random.default_rng(20261209)
    save("floor.png", floor(rng))
    save("wood.png", wood(rng))
    save("apple.png", apple(rng))
    return 0


if __name__ == "__main__":
    sys.exit(main())
