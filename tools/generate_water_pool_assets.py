#!/usr/bin/env python3
"""Generate procedural assets for the water_pool scene (CC0).

Outputs (assets/water_pool/):
  deck_base.png    512^2 RGBA stone deck tiles (sRGB albedo, A = roughness)
  deck_aux.png     8^2 RGBA flat normal + metallic 0
  pool_sky.png     1024x512 equirect sunny sky gradient + warm sun glow

Requires only Pillow.
"""
from __future__ import annotations

import math
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "assets" / "water_pool"


def srgb(v: float) -> int:
    v = max(0.0, min(1.0, v))
    if v <= 0.0031308:
        return int(round(255.0 * 12.92 * v))
    return int(round(255.0 * (1.055 * pow(v, 1.0 / 2.4) - 0.055)))


def build_deck():
    size = 512
    cell = size // 2
    img = Image.new("RGBA", (size, size))
    px = img.load()
    # deterministic hash for subtle stone mottling
    def hash2(x, y, seed):
        n = (x * 374761393 + y * 668265263 + seed * 144665) & 0xFFFFFFFF
        n = (n ^ (n >> 13)) * 1274126177 & 0xFFFFFFFF
        return ((n ^ (n >> 16)) & 0xFFFF) / 65535.0

    for y in range(size):
        for x in range(size):
            gx = x % cell
            gy = y % cell
            tile_x = x // cell
            tile_y = y // cell
            edge = min(gx, cell - 1 - gx, gy, cell - 1 - gy)
            grout = edge < 3
            edge_soft = max(0.0, 1.0 - edge / 7.0)
            seed = tile_x * 2 + tile_y * 3 + 11
            mott = hash2(x // 3, y // 3, seed) * 0.55 + hash2(x // 9, y // 9, seed + 7) * 0.45
            sweep = 0.5 + 0.5 * math.sin((x + y) * 0.013 + seed)
            base_light = (0.27, 0.245, 0.205) if ((tile_x + tile_y) % 2 == 0) else (0.21, 0.195, 0.17)
            albedo = [c * (0.82 + 0.22 * mott + 0.10 * sweep) for c in base_light]
            # subtle bevel edge darkening
            albedo = [c * (0.90 + 0.10 * (1.0 - edge_soft)) for c in albedo]
            if grout:
                albedo = [0.065, 0.06, 0.055]
                rough = 0.9
            else:
                rough = 0.80 + 0.08 * hash2(x // 5, y // 5, seed + 3)
            # write sRGB-encoded albedo bytes (shader samples with sRGB decode)
            px[x, y] = (srgb(albedo[0]), srgb(albedo[1]), srgb(albedo[2]),
                        int(max(0.0, min(1.0, rough)) * 255.0))
    img.save(OUT / "deck_base.png", optimize=True)
    Image.new("RGBA", (8, 8), (128, 128, 255, 0)).save(OUT / "deck_aux.png", optimize=True)


def build_sky():
    w, h = 512, 256
    img = Image.new("RGB", (w, h))
    px = img.load()
    sun_dir = (0.42, 0.80, 0.43)
    sl = math.sqrt(sum(c * c for c in sun_dir))
    sun_dir = tuple(c / sl for c in sun_dir)
    for y in range(h):
        lat = (0.5 - (y + 0.5) / h) * math.pi
        cl = math.cos(lat)
        slat = math.sin(lat)
        for x in range(w):
            lon = ((x + 0.5) / w - 0.5) * 2.0 * math.pi
            dx = math.sin(lon) * cl
            dy = slat
            dz = math.cos(lon) * cl
            up = max(dy, 0.0)
            # linear studio-free outdoor sky radiance, divided by sky.frag 1.35
            zenith = (0.025, 0.09, 0.26)
            horizon = (0.20, 0.32, 0.46)
            t = up ** 0.52
            lin = [horizon[i] + (zenith[i] - horizon[i]) * t for i in range(3)]
            if dy < 0.0:
                depth = min(1.0, -dy / 0.55)
                floor_c = (0.04, 0.045, 0.055)
                lin = [lin[i] + (floor_c[i] - lin[i]) * depth for i in range(3)]
            sun_dot = max(0.0, dx * sun_dir[0] + dy * sun_dir[1] + dz * sun_dir[2])
            warm = pow(sun_dot, 4.0) * 0.30 * max(0.0, 1.0 - up * 0.55)
            lin[0] += (0.55 - lin[0]) * warm
            lin[1] += (0.42 - lin[1]) * warm
            lin[2] += (0.28 - lin[2]) * warm
            glow = pow(sun_dot, 384.0) * 3.5 + pow(sun_dot, 24.0) * 0.35 + pow(sun_dot, 4.0) * 0.10
            lin[0] += glow
            lin[1] += glow * 0.95
            lin[2] += glow * 0.85
            # background sky texture is multiplied by 1.35 in sky.frag
            px[x, y] = tuple(srgb(c / 1.35) for c in lin)
    img.resize((1024, 512), Image.Resampling.BICUBIC).save(OUT / "pool_sky.png", optimize=True)


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    build_deck()
    build_sky()
    print(f"Water pool assets written to {OUT}")


if __name__ == "__main__":
    main()
