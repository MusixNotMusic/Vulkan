#!/usr/bin/env python3
"""Generate the procedural cloud assets for the rdr2_clouds scene.

Inspired by "Creating the Atmospheric World of Red Dead Redemption 2: A
Complete and Integrated Solution" (SIGGRAPH 2019, Fabian Bauer / Rockstar):
the cloud model decouples a 2D weather map (macro coverage / cloud type /
wetness), vertical height gradients inside a curved altitude shell, and
tileable multi-scale 3D noise (Perlin-Worley base shape + Worley erosion).

Outputs (assets/rdr2_clouds/):
  shape_noise.v4d    V4D1 128x128x128 RGBA8 tileable base shape:
                       R = Perlin-Worley (Perlin FBM remapped by Worley FBM)
                       G = inverted Worley FBM (cells 4/8/16)
                       B = inverted Worley FBM (cells 8/16/32)
                       A = inverted Worley FBM (cells 16/32/64)
  detail_noise.v4d   V4D1 64x64x64 RGBA8 tileable erosion detail:
                       R/G/B = inverted Worley FBM (cells 4/8/16, 8/16/32,
                               16/32/64), sampled at 4x frequency in shader
                       A = extra high-frequency inverted Worley FBM
  weather.png        512x512 RGBA8 periodic 2D weather map:
                       R = coverage, G = cloud type (stratus 0..cumulus 0.5..CB 1),
                       B = wetness / density bias, A = wind-shear variation

File format V4D1: 4-byte magic "V4D1", uint32 width, height, depth, then
tightly packed 8-bit RGBA voxels with x fastest, then y, then z.

Requires NumPy and Pillow:  python tools/generate_rdr2_cloud_assets.py
"""
from __future__ import annotations

import struct
import time
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "assets" / "rdr2_clouds"


# ---------------------------------------------------------------------------
# Tileable 3D Perlin noise
# ---------------------------------------------------------------------------
def _fade(t: np.ndarray) -> np.ndarray:
    return t * t * t * (t * (t * 6.0 - 15.0) + 10.0)


def perlin3(cells: int, size: int, seed: int) -> np.ndarray:
    rng = np.random.default_rng(seed)
    grad = rng.uniform(-1.0, 1.0, (cells * cells * cells, 3)).astype(np.float32)
    grad /= np.linalg.norm(grad, axis=1, keepdims=True) + 1.0e-8

    coord = (np.arange(size, dtype=np.float32) + 0.5) / size * cells
    ci = np.floor(coord).astype(np.int32)
    cf = (coord - ci).astype(np.float32)
    u = _fade(cf)

    i0x = (ci % cells)[:, None, None]
    i0y = (ci % cells)[None, :, None]
    i0z = (ci % cells)[None, None, :]
    fx = cf[:, None, None]
    fy = cf[None, :, None]
    fz = cf[None, None, :]
    ux = u[:, None, None]
    uy = u[None, :, None]
    uz = u[None, None, :]

    out = np.zeros((size, size, size), dtype=np.float32)
    c2 = cells * cells
    for ox in (0, 1):
        gx = (i0x + ox) % cells
        wx = ux if ox else 1.0 - ux
        dx = fx - float(ox)
        for oy in (0, 1):
            gy = (i0y + oy) % cells
            wy = uy if oy else 1.0 - uy
            dy = fy - float(oy)
            for oz in (0, 1):
                gz = (i0z + oz) % cells
                wz = uz if oz else 1.0 - uz
                dz = fz - float(oz)
                gidx = (gx * c2 + gy * cells + gz)  # broadcasts to (size, size, size)
                dot = grad[gidx, 0] * dx + grad[gidx, 1] * dy + grad[gidx, 2] * dz
                out += wx * wy * wz * dot
    return out


# ---------------------------------------------------------------------------
# Tileable 3D Worley (F1 cellular) noise
# ---------------------------------------------------------------------------
def worley3(cells: int, size: int, seed: int) -> np.ndarray:
    rng = np.random.default_rng(seed)
    jitter = rng.uniform(0.0, 1.0, (cells * cells * cells, 3)).astype(np.float32)
    c2 = cells * cells

    coord = (np.arange(size, dtype=np.float32) + 0.5) / size * cells
    ci = np.floor(coord).astype(np.int32)
    cf = (coord - ci).astype(np.float32)

    ix = ci[:, None, None]
    iy = ci[None, :, None]
    iz = ci[None, None, :]
    fx = cf[:, None, None]
    fy = cf[None, :, None]
    fz = cf[None, None, :]

    min_d2 = np.full((size, size, size), 10.0, dtype=np.float32)
    for ox in (-1, 0, 1):
        cx = ix + ox
        wx = cx % cells
        for oy in (-1, 0, 1):
            cy = iy + oy
            wy = cy % cells
            for oz in (-1, 0, 1):
                cz = iz + oz
                wz = cz % cells
                idx = wx * c2 + wy * cells + wz
                # Offset from voxel to the jittered feature point of neighbour
                # cell (ix + o): (ox + jitter) - cellFraction.
                px = (float(ox) + jitter[idx, 0]) - fx
                py = (float(oy) + jitter[idx, 1]) - fy
                pz = (float(oz) + jitter[idx, 2]) - fz
                d2 = px * px + py * py + pz * pz
                np.minimum(min_d2, d2, out=min_d2)
    return np.sqrt(min_d2)


def normalize01(values: np.ndarray, low_pct: float = 0.5, high_pct: float = 99.5) -> np.ndarray:
    lo, hi = np.percentile(values, [low_pct, high_pct])
    return np.clip((values - lo) / max(float(hi - lo), 1.0e-6), 0.0, 1.0).astype(np.float32)


def worley_fbm(size: int, base_cells: int, seed: int, weights=(0.625, 0.25, 0.125)) -> np.ndarray:
    """Inverted Worley FBM: cell centres are bright (billowy cloud puffs)."""
    result = np.zeros((size, size, size), dtype=np.float32)
    for octave, weight in enumerate(weights):
        w = worley3(base_cells * (1 << octave), size, seed + octave * 101)
        inv = 1.0 - np.clip(w / 0.95, 0.0, 1.0)
        result += weight * inv.astype(np.float32)
    return normalize01(result, 0.2, 99.8)


def perlin_fbm(size: int, base_cells: int, octaves: int, seed: int, gain: float = 0.5) -> np.ndarray:
    result = np.zeros((size, size, size), dtype=np.float32)
    amplitude = 1.0
    total = 0.0
    for octave in range(octaves):
        result += amplitude * perlin3(base_cells * (1 << octave), size, seed + octave * 137)
        total += amplitude
        amplitude *= gain
    result /= total
    return normalize01(result, 0.3, 99.7)


# ---------------------------------------------------------------------------
# Volume outputs
# ---------------------------------------------------------------------------
def write_v4d(path: Path, rgba_xyz: np.ndarray) -> None:
    """rgba_xyz: float32 array [x, y, z, 4] in 0..1."""
    size_x, size_y, size_z, channels = rgba_xyz.shape
    assert channels == 4
    data = np.clip(rgba_xyz * 255.0 + 0.5, 0.0, 255.0).astype(np.uint8)
    # x fastest, then y, then z -> C-order array indexed [z, y, x, c]
    payload = np.ascontiguousarray(np.transpose(data, (2, 1, 0, 3))).tobytes()
    with open(path, "wb") as fp:
        fp.write(b"V4D1")
        fp.write(struct.pack("<III", size_x, size_y, size_z))
        fp.write(payload)
    print(f"{path.name}: {size_x}x{size_y}x{size_z} RGBA8 ({len(payload) / 1048576.0:.2f} MiB)")


def build_shape_volume() -> None:
    size = 128
    print("shape noise: Perlin-Worley ...", flush=True)
    perlin = perlin_fbm(size, 4, 4, seed=11)                      # cells 4/8/16/32
    print("shape noise: Worley FBMs ...", flush=True)
    g = worley_fbm(size, 4, seed=101)                             # 4/8/16
    b = worley_fbm(size, 8, seed=211)                             # 8/16/32
    a = worley_fbm(size, 16, seed=307)                            # 16/32/64
    # Perlin-Worley: remap(perlin, 0..1, worley_low..1)
    worley_low = normalize01(g, 0.2, 99.8)
    r = worley_low + perlin * (1.0 - worley_low)
    r = normalize01(r, 0.2, 99.8)
    volume = np.stack([r, g, b, a], axis=-1).astype(np.float32)
    write_v4d(OUT / "shape_noise.v4d", volume)


def build_detail_volume() -> None:
    size = 64
    print("detail noise: Worley FBMs ...", flush=True)
    r = worley_fbm(size, 4, seed=503)                             # 4/8/16
    g = worley_fbm(size, 8, seed=601)                             # 8/16/32
    b = worley_fbm(size, 16, seed=709)                            # 16/32/64
    a = worley_fbm(size, 32, seed=809)                            # 32/64/128
    # Sharpen the high-frequency channels a little for crisp eroding edges.
    r = normalize01(r ** 1.15, 0.2, 99.8)
    g = normalize01(g ** 1.15, 0.2, 99.8)
    b = normalize01(b ** 1.15, 0.2, 99.8)
    volume = np.stack([r, g, b, a], axis=-1).astype(np.float32)
    write_v4d(OUT / "detail_noise.v4d", volume)


# ---------------------------------------------------------------------------
# 2D weather map
# ---------------------------------------------------------------------------
def value_noise2(cells: int, size: int, seed: int) -> np.ndarray:
    rng = np.random.default_rng(seed)
    grid = rng.random((cells, cells)).astype(np.float32)
    coord = (np.arange(size, dtype=np.float32) + 0.5) / size * cells
    i = np.floor(coord).astype(np.int32)
    f = (coord - i).astype(np.float32)
    u = f * f * (3.0 - 2.0 * f)
    i0 = i % cells
    i1 = (i + 1) % cells
    g00 = grid[i0[:, None], i0[None, :]]
    g10 = grid[i1[:, None], i0[None, :]]
    g01 = grid[i0[:, None], i1[None, :]]
    g11 = grid[i1[:, None], i1[None, :]]
    ux = u[:, None]
    uy = u[None, :]
    return (g00 * (1 - ux) + g10 * ux) * (1 - uy) + (g01 * (1 - ux) + g11 * ux) * uy


def noise2_fbm(size: int, base_cells: int, octaves: int, seed: int) -> np.ndarray:
    result = np.zeros((size, size), dtype=np.float32)
    amplitude = 1.0
    total = 0.0
    for octave in range(octaves):
        result += amplitude * value_noise2(base_cells * (1 << octave), size, seed + octave * 53)
        total += amplitude
        amplitude *= 0.5
    result /= total
    return normalize01(result, 0.5, 99.5)


def smoothstep(edge0: float, edge1: float, x: np.ndarray) -> np.ndarray:
    t = np.clip((x - edge0) / (edge1 - edge0), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def build_weather() -> None:
    size = 512
    big = noise2_fbm(size, 2, 4, seed=1009)      # km-scale clear / cloudy regions
    mid = noise2_fbm(size, 4, 3, seed=1103)
    det = noise2_fbm(size, 8, 3, seed=1201)
    cross = noise2_fbm(size, 2, 3, seed=1307)

    raw = 0.55 * big + 0.30 * mid + 0.15 * det
    raw = normalize01(raw, 0.5, 99.5)
    # Cloudy regions reach high (but not saturated) coverage so the 3D shape
    # noise breaks the field into distinct billowy clouds; large patches stay
    # clear and fringes produce scattered cumulus.
    coverage = smoothstep(0.26, 0.74, raw) * 0.94
    # Storm cores (the highest-coverage, high-crosswind areas) become
    # cumulonimbus towers; ordinary cloudy areas stay cumulus.
    storm = smoothstep(0.80, 0.95, coverage) * smoothstep(0.35, 0.72, cross + 0.15 * (det - 0.5))
    storm = np.clip(storm, 0.0, 1.0)

    # Cloud type rises with coverage: scattered fringes are flat-based
    # cumulus / stratus, broad cloud masses become cumulus, storm cores grow
    # into towering cumulonimbus with towers spanning the whole shell.
    cloud_type = np.clip(0.14 + 0.54 * coverage + 0.46 * storm + 0.16 * (det - 0.5) + 0.08 * (mid - 0.5),
                         0.03, 1.0)
    wetness = np.clip(0.15 + 0.95 * storm + 0.30 * (mid - 0.5) + 0.12 * (det - 0.5), 0.0, 1.0)
    shear = np.clip(0.30 + 0.70 * cross, 0.0, 1.0)

    weather = np.stack([coverage, cloud_type, wetness, shear], axis=-1)
    image = np.clip(weather * 255.0 + 0.5, 0.0, 255.0).astype(np.uint8)
    Image.fromarray(image, mode="RGBA").save(OUT / "weather.png", optimize=True)
    print(f"weather.png: {size}x{size} RGBA8 coverage mean {float(coverage.mean()):.2f} "
          f"max {float(coverage.max()):.2f}")


def main() -> None:
    start = time.time()
    OUT.mkdir(parents=True, exist_ok=True)
    build_weather()
    build_shape_volume()
    build_detail_volume()
    print(f"done in {time.time() - start:.1f}s")


if __name__ == "__main__":
    main()
