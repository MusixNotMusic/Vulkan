#!/usr/bin/env python3
"""Build the Stanford Dragon signed-distance volume used by the dragon_fog demo.

Reads assets/xyzrgb_dragon/xyzrgb_dragon.model (DRG1, converted from the
supplied xyzrgb_dragon.obj) and writes assets/dragon_fog/dragon_sdf.v3d
(V3D1, R8 signed distance, positive inside). The distance is normalised to
[-SDF_RANGE, +SDF_RANGE] metres and stored as [0, 255]; the shader decodes
sdf = sample * 2 * RANGE - RANGE.

Usage: python tools/build_dragon_sdf.py [--src model] [--dst volume] [--preview png]
Requires: numpy + scipy (+ Pillow for --preview).
"""

from __future__ import annotations

import argparse
import struct
from pathlib import Path

import numpy as np
from scipy import ndimage
from scipy.spatial import cKDTree
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "assets" / "xyzrgb_dragon" / "xyzrgb_dragon.model"
DST = ROOT / "assets" / "dragon_fog" / "dragon_sdf.v3d"

DIMS = (128, 68, 96)
DOMAIN_MIN = (-1.22, -0.06, -0.86)
DOMAIN_MAX = (1.22, 1.12, 0.86)
SDF_RANGE = 0.15
SURFACE_SAMPLES = 1_200_000


def load_model(path: Path):
    data = path.read_bytes()
    magic, version, vertex_count, index_count = struct.unpack_from("<4sIII", data, 0)
    if magic != b"DRG1" or version != 1:
        raise ValueError("invalid DRG1 model")
    verts = np.frombuffer(data, dtype="<f4", count=vertex_count * 8, offset=16).reshape(vertex_count, 8)
    idx = np.frombuffer(data, dtype="<u4", count=index_count, offset=16 + vertex_count * 32).reshape(-1, 3)
    return verts[:, :3].astype(np.float64), idx.astype(np.int64)


def sample_surface(pos, tri, count: int):
    a = pos[tri[:, 0]]
    b = pos[tri[:, 1]]
    c = pos[tri[:, 2]]
    area = 0.5 * np.linalg.norm(np.cross(b - a, c - a), axis=1)
    cdf = np.cumsum(area)
    cdf /= cdf[-1]
    rng = np.random.default_rng(20261231)
    pick = np.searchsorted(cdf, rng.random(count))
    r1 = np.sqrt(rng.random(count))
    r2 = rng.random(count)
    w0 = 1.0 - r1
    w1 = r1 * (1.0 - r2)
    w2 = r1 * r2
    p = a[pick] * w0[:, None] + b[pick] * w1[:, None] + c[pick] * w2[:, None]
    return p, area.sum()


def build_sdf(src: Path = SRC, dst: Path = DST):
    pos, tri = load_model(src)
    print(f"model: {len(pos)} verts, {len(tri)} tris, bounds {pos.min(0)} .. {pos.max(0)}")
    points, area = sample_surface(pos, tri, SURFACE_SAMPLES)
    print(f"surface samples: {len(points)} (area {area:.3f} m^2), building KD-tree...")
    tree = cKDTree(points)

    nx, ny, nz = DIMS
    x = DOMAIN_MIN[0] + (np.arange(nx) + 0.5) * (DOMAIN_MAX[0] - DOMAIN_MIN[0]) / nx
    y = DOMAIN_MIN[1] + (np.arange(ny) + 0.5) * (DOMAIN_MAX[1] - DOMAIN_MIN[1]) / ny
    z = DOMAIN_MIN[2] + (np.arange(nz) + 0.5) * (DOMAIN_MAX[2] - DOMAIN_MIN[2]) / nz
    gx, gy, gz = np.meshgrid(x, y, z, indexing="ij")
    grid = np.column_stack([gx.ravel(), gy.ravel(), gz.ravel()])
    dist, _ = tree.query(grid, k=1, workers=-1)
    dist = dist.reshape(nx, ny, nz)

    cell = np.array([(DOMAIN_MAX[i] - DOMAIN_MIN[i]) / DIMS[i] for i in range(3)])
    band = 0.78 * float(cell.min())
    shell = dist < band
    # Flood-fill exterior air; anything not connected to the grid border is solid.
    labels, _ = ndimage.label(~shell)
    exterior_label = labels[0, 0, 0]
    if exterior_label == 0:
        raise RuntimeError("grid corner unexpectedly inside surface band")
    exterior = labels == exterior_label
    solid = ~exterior
    core = ndimage.binary_erosion(solid, iterations=1)
    inside = core
    sdf = np.where(inside, dist, -dist)
    sdf = ndimage.gaussian_filter(sdf, sigma=0.65)

    norm = np.clip((sdf + SDF_RANGE) / (2.0 * SDF_RANGE), 0.0, 1.0)
    r8 = np.round(norm * 255.0).astype(np.uint8)
    # V3D1 payload order: x fastest, then y, then z.
    payload = np.ascontiguousarray(r8.transpose(2, 1, 0)).tobytes()
    dst.parent.mkdir(parents=True, exist_ok=True)
    with dst.open("wb") as f:
        f.write(b"V3D1")
        f.write(struct.pack("<III", nx, ny, nz))
        f.write(payload)
    inside_ratio = float(inside.mean())
    print(f"wrote {dst} ({dst.stat().st_size} bytes), dims {DIMS}, cell {cell.round(4)} m, "
          f"band {band:.4f} m, inside {inside_ratio * 100:.2f}%, sdf range {sdf.min():.3f}..{sdf.max():.3f}")
    return r8


def write_preview(r8, path: Path):
    nx, ny, nz = r8.shape
    # xy slice through z centre (side view), xz slice through y=0.55 m (top view)
    zi = nz // 2
    yi = int((0.55 - DOMAIN_MIN[1]) / (DOMAIN_MAX[1] - DOMAIN_MIN[1]) * ny)
    xy = r8[:, :, zi].T[::-1, :]
    xz = r8[:, yi, :].T[:, :]
    h = 384
    w1 = int(round(xy.shape[1] / xy.shape[0] * h))
    w2 = int(round(xz.shape[1] / xz.shape[0] * h))
    im1 = Image.fromarray(xy).resize((w1, h), Image.Resampling.BICUBIC).convert("RGB")
    im2 = Image.fromarray(xz).resize((w2, h), Image.Resampling.BICUBIC).convert("RGB")
    sheet = Image.new("RGB", (w1 + w2 + 12, h), (12, 16, 22))
    sheet.paste(im1, (0, 0))
    sheet.paste(im2, (w1 + 12, 0))
    path.parent.mkdir(parents=True, exist_ok=True)
    sheet.save(path)
    print(f"preview {path}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--src", type=Path, default=SRC)
    parser.add_argument("--dst", type=Path, default=DST)
    parser.add_argument("--preview", type=Path, default=None)
    args = parser.parse_args()
    r8 = build_sdf(args.src, args.dst)
    if args.preview is not None:
        write_preview(r8, args.preview)


if __name__ == "__main__":
    main()
