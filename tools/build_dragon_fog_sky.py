#!/usr/bin/env python3
"""Generate the dark gallery equirect backdrop for the dragon_fog project.

Output: assets/dragon_fog/gallery_sky.png (1024x512 sRGB RGBA).
The linear-light gradient, horizon haze, warm spotlight glow and cool
pilaster light strips are authored below and sRGB-encoded for TextureCache.
"""

from __future__ import annotations

import math
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
DST = ROOT / "assets" / "dragon_fog" / "gallery_sky.png"
W, H = 1024, 512

# Default spotlight direction from the origin (azimuth 0.62, elevation 0.88).
SPOT_AZ = 1.25
SPOT_EL = 0.92


def srgb_encode(linear: np.ndarray) -> np.ndarray:
    c = np.clip(linear, 0.0, 1.0)
    return np.where(c <= 0.0031308, c * 12.92, 1.055 * np.power(c, 1.0 / 2.4) - 0.055)


def main():
    xs = (np.arange(W, dtype=np.float64) + 0.5) / W
    ys = (np.arange(H, dtype=np.float64) + 0.5) / H
    lon = (xs - 0.5) * 2.0 * math.pi
    lat = (0.5 - ys) * math.pi
    LON, LAT = np.meshgrid(lon, lat)
    CL = np.cos(LAT)
    dx = np.sin(LON) * CL
    dy = np.sin(LAT)
    dz = np.cos(LON) * CL

    upper = np.clip(dy * 0.5 + 0.5, 0.0, 1.0)
    k = np.power(upper, 1.6)
    col = np.zeros((H, W, 3), dtype=np.float64)
    col[..., 0] = 0.0025 + (0.013 - 0.0025) * k
    col[..., 1] = 0.004 + (0.020 - 0.004) * k
    col[..., 2] = 0.008 + (0.036 - 0.008) * k

    # Cool haze band hugging the horizon.
    haze = np.exp(-np.abs(dy) / 0.17)
    col += haze[..., None] * np.array([0.010, 0.016, 0.028])

    # Warm atmospheric glow around the stage spotlight direction.
    ce = math.cos(SPOT_EL)
    sdir = np.array([math.sin(SPOT_AZ) * ce, math.sin(SPOT_EL), math.cos(SPOT_AZ) * ce])
    sd = np.clip(dx * sdir[0] + dy * sdir[1] + dz * sdir[2], 0.0, 1.0)
    glow_wide = np.power(sd, 7.0)
    glow_core = np.power(sd, 34.0)
    col += glow_wide[..., None] * np.array([0.095, 0.052, 0.022])
    col += glow_core[..., None] * np.array([0.17, 0.10, 0.045])

    # Two faint cool pilaster light strips far behind the stage.
    for strip_lon in (2.42, -2.62):
        center = np.array([math.sin(strip_lon), 0.0, math.cos(strip_lon)])
        dl = dx * center[0] + dz * center[2]
        strip = np.power(np.maximum(dl, 0.0), 170.0)
        strip *= np.clip((dy + 0.06) * 3.2, 0.0, 1.0) * np.clip((1.0 - dy) * 1.7, 0.0, 1.0)
        col += strip[..., None] * np.array([0.022, 0.036, 0.062])

    # Fade the lower hemisphere toward near-black.
    f = np.clip(-dy * 2.2, 0.0, 1.0)[..., None]
    col = col * (1.0 - f) + np.array([0.0015, 0.002, 0.0035]) * f

    # Subtle dither to hide 8-bit banding.
    rng = np.random.default_rng(20261231)
    col += (rng.random((H, W, 1)) - 0.5) / 255.0
    srgb = srgb_encode(col)
    rgba = np.zeros((H, W, 4), dtype=np.uint8)
    rgba[..., :3] = np.round(srgb * 255.0).astype(np.uint8)
    rgba[..., 3] = 255
    DST.parent.mkdir(parents=True, exist_ok=True)
    Image.fromarray(rgba, "RGBA").save(DST, optimize=True)
    print(f"wrote {DST} ({DST.stat().st_size} bytes)")


if __name__ == "__main__":
    main()
