#!/usr/bin/env python3
"""Generate the procedural backdrop assets for the whale_girl scene (CC0):

  assets/whale_girl/checker_base.png  RGBA checkerboard, RGB = albedo (sRGB),
                                      A = roughness
  assets/whale_girl/checker_aux.png   RGBA flat tangent normal (128,128,255),
                                      A = metallic (0)
  assets/whale_girl/shadow_blob.png   RGBA soft radial contact-shadow mask
                                      (black RGB, alpha falloff, linear)
  assets/whale_girl/studio_sky.png    equirect daylight gradient sky (sRGB)

Requires Pillow and NumPy:  python tools/generate_whale_girl_backdrop.py
"""
from __future__ import annotations

from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "assets" / "whale_girl"


def smoothstep(edge0: float, edge1: float, x: np.ndarray) -> np.ndarray:
    t = np.clip((x - edge0) / (edge1 - edge0), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def make_checker() -> None:
    size = 512
    y, x = np.mgrid[0:size, 0:size]
    cell = 256
    parity = ((x // cell) + (y // cell)) % 2
    light = parity == 0

    # Albedo is chosen for an ACES + 12.5 sun-radiance pipeline: the light tile
    # (sRGB ~0.55) displays as a clean light gray instead of clipping to white.
    base = np.zeros((size, size, 4), dtype=np.uint8)
    base[light, 0:3] = (140, 142, 138)
    base[~light, 0:3] = (52, 56, 68)
    base[light, 3] = 158   # roughness ~0.62 on light tiles
    base[~light, 3] = 132  # roughness ~0.52 on dark tiles
    Image.fromarray(base, mode="RGBA").save(OUT / "checker_base.png", optimize=True)

    aux = np.zeros((size, size, 4), dtype=np.uint8)
    aux[..., 0] = 128
    aux[..., 1] = 128
    aux[..., 2] = 255
    aux[..., 3] = 0  # metallic
    Image.fromarray(aux, mode="RGBA").save(OUT / "checker_aux.png", optimize=True)
    print("checker: 2x2 cells, 512x512")


def make_shadow_blob() -> None:
    size = 256
    y, x = np.mgrid[0:size, 0:size]
    nx = (x + 0.5) / size * 2.0 - 1.0
    ny = (y + 0.5) / size * 2.0 - 1.0
    r = np.sqrt(nx * nx + ny * ny)
    alpha = np.clip(1.0 - smoothstep(0.05, 1.0, r), 0.0, 1.0) ** 1.6
    # Slightly denser core under the feet.
    alpha = np.clip(alpha * (0.86 + 0.14 * (1.0 - smoothstep(0.0, 0.45, r))), 0.0, 1.0)
    image = np.zeros((size, size, 4), dtype=np.uint8)
    image[..., 3] = (alpha * 255.0 + 0.5).astype(np.uint8)
    Image.fromarray(image, mode="RGBA").save(OUT / "shadow_blob.png", optimize=True)
    print("shadow blob: 256x256 radial mask")


def make_sky() -> None:
    width, height = 1024, 512
    v = np.linspace(0.0, 1.0, height, dtype=np.float32)[:, None]
    dir_y = np.cos(v * np.pi)  # +1 zenith (v=0) .. -1 nadir (v=1)

    horizon = np.array([176.0, 208.0, 238.0], dtype=np.float32) / 255.0
    mid = np.array([96.0, 152.0, 214.0], dtype=np.float32) / 255.0
    zenith = np.array([44.0, 96.0, 178.0], dtype=np.float32) / 255.0
    ground = np.array([120.0, 130.0, 142.0], dtype=np.float32) / 255.0

    upper = np.clip(dir_y, 0.0, 1.0) ** 0.55
    t1 = np.clip(upper / 0.45, 0.0, 1.0)[..., None]
    t2 = np.clip((upper - 0.45) / 0.55, 0.0, 1.0)[..., None]
    sky = horizon * (1.0 - t1) + mid * t1
    sky = sky * (1.0 - t2) + zenith * t2
    haze = (np.clip(1.0 - upper * 3.0, 0.0, 1.0) ** 2)[..., None] * 0.16
    sky = sky * (1.0 - haze) + np.array([1.0, 0.93, 0.82], dtype=np.float32) * haze

    lower = np.clip(-dir_y, 0.0, 1.0)[..., None] ** 0.6
    sky = np.where(dir_y[..., None] >= 0.0, sky, horizon * (1.0 - lower) + ground * lower)

    image = (np.clip(sky, 0.0, 1.0) * 255.0 + 0.5).astype(np.uint8)
    image = np.repeat(image, width, axis=1)
    Image.fromarray(image, mode="RGB").save(OUT / "studio_sky.png", optimize=True)
    print("sky: 1024x512 equirect gradient")


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    make_checker()
    make_shadow_blob()
    make_sky()


if __name__ == "__main__":
    main()
