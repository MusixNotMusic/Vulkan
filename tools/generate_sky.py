#!/usr/bin/env python3
"""Generate the equirectangular daytime sky used by the terrain project.

Requires Pillow and NumPy:
    python tools/generate_sky.py
"""
from __future__ import annotations

import math
from pathlib import Path

import numpy as np
from PIL import Image

WIDTH, HEIGHT = 2048, 1024


def periodic_value_noise(cells_x: int, cells_y: int, seed: int) -> np.ndarray:
    rng = np.random.default_rng(seed)
    grid = rng.random((cells_y + 1, cells_x + 1))
    grid[-1, :] = grid[0, :]
    grid[:, -1] = grid[:, 0]
    image = Image.fromarray((grid * 255.0).astype(np.uint8), mode="L")
    image = image.resize((WIDTH, HEIGHT), Image.Resampling.BICUBIC)
    return np.asarray(image, dtype=np.float32) / 255.0


def smoothstep(edge0: float, edge1: float, x: np.ndarray) -> np.ndarray:
    t = np.clip((x - edge0) / (edge1 - edge0), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def main() -> None:
    root = Path(__file__).resolve().parent.parent
    output = root / "assets" / "textures" / "day_sky.png"
    output.parent.mkdir(parents=True, exist_ok=True)

    v = np.linspace(0.0, 1.0, HEIGHT, dtype=np.float32)[:, None]
    u = np.linspace(0.0, 1.0, WIDTH, dtype=np.float32)[None, :]

    top = np.array([0.06, 0.22, 0.54], dtype=np.float32)
    horizon = np.array([0.42, 0.62, 0.84], dtype=np.float32)
    ground = np.array([0.30, 0.40, 0.46], dtype=np.float32)

    above = v <= 0.5
    t_sky = np.clip(v / 0.5, 0.0, 1.0)
    t_sky = np.where(above, t_sky ** 1.7, 1.0)
    color = top[None, None, :] * (1.0 - t_sky[..., None]) + horizon[None, None, :] * t_sky[..., None]

    below = np.clip((v - 0.5) / 0.5, 0.0, 1.0)
    color = np.where(above[..., None], color,
                     horizon[None, None, :] * (1.0 - below[..., None]) +
                     ground[None, None, :] * below[..., None])

    # Fractal cloud field, periodic in longitude.
    cloud = (
        periodic_value_noise(16, 8, 4) * 0.50 +
        periodic_value_noise(32, 16, 5) * 0.28 +
        periodic_value_noise(64, 32, 6) * 0.15 +
        periodic_value_noise(128, 64, 7) * 0.07
    )
    cloud_band = smoothstep(0.0, 0.02, 0.5 - v) * (1.0 - smoothstep(0.40, 0.5, 0.5 - v))
    cloud_mask = smoothstep(0.42, 0.62, cloud) * cloud_band
    cloud_mask = np.clip(cloud_mask * 0.95, 0.0, 0.95)[..., None]

    cloud_color = np.array([0.96, 0.97, 1.0], dtype=np.float32)[None, None, :]
    color = color * (1.0 - cloud_mask) + cloud_color * cloud_mask

    # Warm haze near the horizon.
    horizon_haze = np.exp(-((v - 0.5) / 0.035) ** 2)
    color = color * (1.0 - 0.06 * horizon_haze[..., None]) + np.array([1.0, 0.86, 0.64], dtype=np.float32)[
        None, None, :] * (0.06 * horizon_haze[..., None])

    # A soft baked sun highlight; the shader adds the crisp sun glow on top.
    sun_u, sun_v = 0.68, 0.37
    du = np.minimum(np.abs(u - sun_u), 1.0 - np.abs(u - sun_u))
    dv = v - sun_v
    angle = np.sqrt((du * 2.0) ** 2 + dv ** 2)
    glow = np.exp(-(angle / 0.035) ** 2)
    color = color + np.array([1.0, 0.90, 0.72], dtype=np.float32)[None, None, :] * (glow * 0.35)[..., None]

    color = np.clip(color, 0.0, 1.0)
    image = Image.fromarray((color * 255.0).astype(np.uint8), mode="RGB")
    image.save(output)
    print(f"wrote {output} ({WIDTH}x{HEIGHT})")


if __name__ == "__main__":
    main()
