#!/usr/bin/env python3
"""Generate the procedural CC0 assets for the glass_cup DSDF scene.

Outputs (assets/glass_cup/):
  studio_env.png   1024x512 equirect environment map (sRGB) used for glossy /
                   rough environment reflections (table varnish sheen,
                   checkerboard tile gloss, sun glints); the visible room,
                   white walls, single window, garden view and checkerboard
                   floor are rendered analytically in shaders/scene.frag.
  table_wood.png   512x512 seamless RGBA walnut wood grain: RGB sRGB albedo,
                   A linear roughness (~0.21) — used by the three-plank
                   tabletop, table legs and apron (walls are painted white,
                   floor is a procedural black & white checkerboard tile).

Requires NumPy and Pillow:
    python tools/generate_glass_cup_assets.py
"""
from __future__ import annotations

import math
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "assets" / "glass_cup"

ENV_W, ENV_H = 1024, 512
WOOD_SIZE = 512


def srgb(x: np.ndarray) -> np.ndarray:
    x = np.clip(x, 0.0, 1.0)
    return np.where(x <= 0.0031308, x * 12.92, 1.055 * np.power(x, 1.0 / 2.4) - 0.055)


def smoothstep(e0: float, e1: float, x: np.ndarray) -> np.ndarray:
    t = np.clip((x - e0) / (e1 - e0), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def periodic_value_noise(cells_x: int, cells_y: int, seed: int, width: int, height: int) -> np.ndarray:
    rng = np.random.default_rng(seed)
    grid = rng.random((cells_y + 1, cells_x + 1))
    grid[-1, :] = grid[0, :]
    grid[:, -1] = grid[:, 0]
    image = Image.fromarray((grid * 255.0).astype(np.uint8), mode="L")
    image = image.resize((width, height), Image.Resampling.BICUBIC)
    return np.asarray(image, dtype=np.float32) / 255.0


def wrap_deg(a: np.ndarray) -> np.ndarray:
    return (a + 180.0) % 360.0 - 180.0


def window_mask(lon_deg: np.ndarray, el_deg: np.ndarray, center: float, half_w: float,
                el0: float, el1: float, feather: float = 3.0) -> np.ndarray:
    dl = np.abs(wrap_deg(lon_deg - center))
    mx = 1.0 - smoothstep(half_w - feather, half_w + feather, dl)
    my = smoothstep(el0 - feather, el0 + feather, el_deg) * (
        1.0 - smoothstep(el1 - feather, el1 + feather, el_deg))
    return mx * my


def build_env() -> None:
    u = (np.arange(ENV_W, dtype=np.float32) + 0.5) / ENV_W
    v = (np.arange(ENV_H, dtype=np.float32) + 0.5) / ENV_H
    lon, lat = np.meshgrid((u - 0.5) * 2.0 * math.pi, (0.5 - v) * math.pi)
    lon_deg = np.degrees(lon)
    el_deg = np.degrees(lat)
    up = np.maximum(np.sin(lat), 0.0)
    down = np.maximum(-np.sin(lat), 0.0)
    above = lat >= 0.0

    # Warm-neutral studio cyclorama: soft gradient from horizon to ceiling and
    # a darker floor that blends with the analytic studio floor in scene.frag.
    horizon = np.array([0.180, 0.170, 0.162], dtype=np.float32)
    ceiling = np.array([0.130, 0.126, 0.123], dtype=np.float32)
    floor_hi = np.array([0.115, 0.108, 0.101], dtype=np.float32)
    floor_lo = np.array([0.060, 0.056, 0.052], dtype=np.float32)

    upper = horizon + (ceiling - horizon) * smoothstep(0.0, 0.85, up)[..., None]
    lower = floor_hi + (floor_lo - floor_hi) * smoothstep(0.0, 0.92, down)[..., None]
    color = np.where(above[..., None], upper, lower)

    # Soft bounce glow lifted off the cyclorama curve near the horizon.
    bounce = np.exp(-np.square(el_deg / 15.0))
    color += np.array([0.028, 0.025, 0.022], dtype=np.float32) * bounce[..., None]

    # Broad bounced-light pools on the studio walls around the windows.
    pool1 = np.exp(-np.square(wrap_deg(lon_deg + 58.0) / 42.0) - np.square((el_deg - 28.0) / 30.0))
    color += np.array([0.085, 0.090, 0.098], dtype=np.float32) * pool1[..., None]
    pool2 = np.exp(-np.square(wrap_deg(lon_deg - 54.0) / 44.0) - np.square((el_deg - 26.0) / 30.0))
    color += np.array([0.090, 0.072, 0.050], dtype=np.float32) * pool2[..., None]
    pool3 = np.exp(-np.square(wrap_deg(lon_deg - 162.0) / 34.0) - np.square((el_deg - 27.0) / 26.0))
    color += np.array([0.055, 0.060, 0.066], dtype=np.float32) * pool3[..., None]

    # Large cool-daylight studio window right of the default view.
    win1 = window_mask(lon_deg, el_deg, -58.0, 23.0, 3.0, 55.0, 2.4)
    h1 = np.maximum.reduce([
        np.exp(-np.square((el_deg - 29.0) / 0.80)),
        np.exp(-np.square(wrap_deg(lon_deg + 58.0 - 11.5) / 0.85)),
        np.exp(-np.square(wrap_deg(lon_deg + 58.0 + 11.5) / 0.85)),
    ])
    win_c1 = np.array([1.00, 0.985, 0.95], dtype=np.float32)
    color = color * (1.0 - win1[..., None]) + win_c1 * win1[..., None]
    color *= (1.0 - 0.58 * np.clip(win1 * h1, 0.0, 1.0))[..., None]

    # Big warm window behind the camera: reflects on the water surface and the
    # polished table, and refracts through the cup when orbiting.
    win2 = window_mask(lon_deg, el_deg, 54.0, 26.0, 2.0, 52.0, 2.4)
    h2 = np.maximum.reduce([
        np.exp(-np.square((el_deg - 27.0) / 0.80)),
        np.exp(-np.square(wrap_deg(lon_deg - 54.0) / 0.85)),
    ])
    win_c2 = np.array([1.00, 0.94, 0.84], dtype=np.float32)
    color = color * (1.0 - win2[..., None]) + win_c2 * win2[..., None]
    color *= (1.0 - 0.55 * np.clip(win2 * h2, 0.0, 1.0))[..., None]

    # Narrow cool window on the far side for rim reflections when orbiting.
    win3 = window_mask(lon_deg, el_deg, 162.0, 15.0, 4.0, 50.0, 2.2)
    h3 = np.maximum(
        np.exp(-np.square((el_deg - 27.0) / 0.80)),
        np.exp(-np.square(wrap_deg(lon_deg - 162.0) / 0.85)))
    win_c3 = np.array([0.93, 0.97, 1.00], dtype=np.float32)
    color = color * (1.0 - win3[..., None]) + win_c3 * win3[..., None]
    color *= (1.0 - 0.52 * np.clip(win3 * h3, 0.0, 1.0))[..., None]

    # Large studio window on the back wall behind the still life: its lower
    # band is visible above the horizon, is mirrored on the polished table and
    # water surface, and refracts through the glass wall.
    win4 = window_mask(lon_deg, el_deg, -113.0, 15.0, 1.2, 52.0, 1.6)
    h4 = np.maximum.reduce([
        np.exp(-np.square((el_deg - 26.0) / 0.75)),
        np.exp(-np.square(wrap_deg(lon_deg + 113.0) / 0.80)),
        np.exp(-np.square(wrap_deg(lon_deg + 113.0 - 7.5) / 0.80)),
        np.exp(-np.square(wrap_deg(lon_deg + 113.0 + 7.5) / 0.80)),
    ])
    halo4 = window_mask(lon_deg, el_deg, -113.0, 22.0, -2.0, 60.0, 9.0)
    color += np.array([0.070, 0.066, 0.060], dtype=np.float32) * halo4[..., None]
    win_c4 = np.array([1.00, 0.965, 0.90], dtype=np.float32) * 0.94
    color = color * (1.0 - win4[..., None]) + win_c4 * win4[..., None]
    color *= (1.0 - 0.56 * np.clip(win4 * h4, 0.0, 1.0))[..., None]

    # Tall vertical strip light on the back wall left of the cup (adds a
    # crisp vertical reflection on the glass when orbiting).
    strip = window_mask(lon_deg, el_deg, -146.0, 2.8, 7.0, 54.0, 1.4)
    strip_c = np.array([0.94, 0.88, 0.78], dtype=np.float32)
    color = color * (1.0 - strip[..., None]) + strip_c * strip[..., None]

    # Ceiling softbox overhead for soft highlights on the rim and water.
    sb_lon = wrap_deg(lon_deg + 15.0)
    sb_el = el_deg - 77.0
    softbox = (1.0 - smoothstep(11.0, 15.0, np.abs(sb_lon))) * (
        1.0 - smoothstep(3.0, 11.0, np.abs(sb_el)))
    softbox_halo = np.exp(-np.square(sb_lon / 36.0) - np.square(sb_el / 13.0))
    color += np.array([0.070, 0.070, 0.074], dtype=np.float32) * softbox_halo[..., None]
    softbox_col = np.array([1.0, 0.985, 0.95], dtype=np.float32)
    color = color * (1.0 - softbox[..., None]) + softbox_col * softbox[..., None]

    # Very gentle floor gradient variation (no hard patterns that alias).
    planks = 0.5 + 0.5 * np.sin(lon * 3.0 + 0.4)
    floor_mask = (~above).astype(np.float32) * smoothstep(0.02, 0.25, down)
    color *= (1.0 + (planks - 0.5) * 0.10 * floor_mask)[..., None]

    # Match the poles to avoid any seam when sampled with repeat.
    color[0, :, :] = color[0, :, :].mean(axis=0)
    color[-1, :, :] = color[-1, :, :].mean(axis=0)

    image = (srgb(color) * 255.0 + 0.5).astype(np.uint8)
    OUT.mkdir(parents=True, exist_ok=True)
    Image.fromarray(image, mode="RGB").save(OUT / "studio_env.png", optimize=True)
    print(f"studio_env.png: {ENV_W}x{ENV_H} equirect studio environment")


def build_wood() -> None:
    u = (np.arange(WOOD_SIZE, dtype=np.float32) + 0.5) / WOOD_SIZE
    v = (np.arange(WOOD_SIZE, dtype=np.float32) + 0.5) / WOOD_SIZE
    uu, vv = np.meshgrid(u, v)

    low = periodic_value_noise(2, 5, 11, WOOD_SIZE, WOOD_SIZE)
    mid = periodic_value_noise(4, 10, 23, WOOD_SIZE, WOOD_SIZE)
    fine = periodic_value_noise(6, 42, 37, WOOD_SIZE, WOOD_SIZE)
    pores = periodic_value_noise(16, 64, 53, WOOD_SIZE, WOOD_SIZE)

    # Grain runs along U (table length); V is only gently warped so the fibres
    # read as straight-sawn walnut rather than ripples.
    warp = vv + 0.032 * (low - 0.5) + 0.010 * (mid - 0.5)
    bands = 0.5 + 0.5 * np.sin(warp * 2.0 * math.pi * 12.0 + 2.2 * (low - 0.5))
    bands2 = 0.5 + 0.5 * np.sin(warp * 2.0 * math.pi * 29.0 + 3.0 * (mid - 0.5))
    streak = periodic_value_noise(20, 7, 61, WOOD_SIZE, WOOD_SIZE)
    fibers = periodic_value_noise(4, 92, 71, WOOD_SIZE, WOOD_SIZE)
    grain = 0.32 * bands + 0.20 * bands2 + 0.20 * fine + 0.13 * streak + 0.15 * fibers
    grain = np.clip(grain, 0.0, 1.0)
    # Dark cathedral figure streaks along the grain direction.
    figure = smoothstep(0.55, 0.85, bands * 0.7 + low * 0.5)

    dark = np.array([0.030, 0.017, 0.009], dtype=np.float32)
    light = np.array([0.165, 0.092, 0.048], dtype=np.float32)
    t = np.clip(0.10 + 0.72 * grain + 0.16 * (low - 0.5) + 0.12 * figure, 0.0, 1.0)
    color = dark[None, None, :] + (light - dark)[None, None, :] * t[..., None]
    # Fine dark pore flecks and a soft broad tonal drift across the plank.
    flecks = smoothstep(0.78, 0.94, pores) * smoothstep(0.30, 0.68, fine)
    color *= (1.0 - 0.22 * flecks)[..., None]
    color *= (0.88 + 0.24 * low)[..., None]

    rgba = np.zeros((WOOD_SIZE, WOOD_SIZE, 4), dtype=np.float32)
    rgba[..., :3] = srgb(color)
    rgba[..., 3] = np.clip(0.21 + 0.10 * (0.5 - flecks) + 0.05 * (0.5 - fine), 0.14, 0.36)
    image = (rgba * 255.0 + 0.5).astype(np.uint8)
    Image.fromarray(image, mode="RGBA").save(OUT / "table_wood.png", optimize=True)
    print(f"table_wood.png: {WOOD_SIZE}x{WOOD_SIZE} RGBA walnut/oak albedo + roughness")


def main() -> None:
    build_env()
    build_wood()
    (OUT / "ATTRIBUTION.md").write_text(
        "# Glass Cup DSDF assets\n\n"
        "`studio_env.png` and `table_wood.png` are procedurally generated by\n"
        "`tools/generate_glass_cup_assets.py` with NumPy and Pillow.\n"
        "They contain no third-party imagery and are released under CC0 1.0.\n",
        encoding="utf-8")
    print(f"assets written to {OUT}")


if __name__ == "__main__":
    main()
