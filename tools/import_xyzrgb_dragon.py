#!/usr/bin/env python3
"""Import the Stanford xyzrgb_dragon.obj mesh into the engine DRG1 format.

Source mesh: D:/google download/xyzrgb_dragon.obj (not committed; user supplied)
- 125,066 vertices / 249,882 triangles (123 unused vertices compacted away)
- raw scan is Y-up (dragon standing on all fours, head +X, width along Z)
- scaled uniformly so the dragon is TARGET_LENGTH (2.20 m) long, centred on XZ
  with its base at y = 0
- smooth area-weighted vertex normals are computed from the oriented triangles
  (the source OBJ has no normals, UVs or colours)

Output: assets/xyzrgb_dragon/xyzrgb_dragon.model
        DRG1 header (magic, version=1, vertexCount, indexCount)
        + vertexCount * (pos3, normal3, uv2 float32)
        + indexCount * uint32

Usage:
  python tools/import_xyzrgb_dragon.py --obj "D:/google download/xyzrgb_dragon.obj"
"""

from __future__ import annotations

import argparse
import struct
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_OBJ = Path("D:/google download/xyzrgb_dragon.obj")
OUT = ROOT / "assets" / "xyzrgb_dragon" / "xyzrgb_dragon.model"
TARGET_LENGTH = 2.20


def load_obj(path: Path):
    verts = []
    faces = []
    with path.open("r", encoding="utf-8", errors="replace") as f:
        for line in f:
            if line.startswith("v "):
                parts = line.split()
                verts.append((float(parts[1]), float(parts[2]), float(parts[3])))
            elif line.startswith("f "):
                parts = line.split()[1:]
                if len(parts) != 3:
                    raise ValueError(f"non-triangular face with {len(parts)} vertices")
                faces.append(tuple(int(tok.split("/")[0]) - 1 for tok in parts))
    return np.asarray(verts, dtype=np.float64), np.asarray(faces, dtype=np.int64)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--obj", type=Path, default=DEFAULT_OBJ)
    parser.add_argument("--out", type=Path, default=OUT)
    parser.add_argument("--length", type=float, default=TARGET_LENGTH)
    args = parser.parse_args()

    verts, faces = load_obj(args.obj)
    if faces.min() < 0 or faces.max() >= len(verts):
        raise ValueError("face index out of range")

    # Compact only referenced vertices.
    used, inverse = np.unique(faces.reshape(-1), return_inverse=True)
    verts = verts[used]
    faces = inverse.reshape(-1, 3)

    # Outward orientation check (positive signed volume for CCW triangles).
    a = verts[faces[:, 0]]
    b = verts[faces[:, 1]]
    c = verts[faces[:, 2]]
    volume = float(np.einsum("ij,ij->i", a, np.cross(b, c)).sum() / 6.0)
    flipped = volume < 0.0
    if flipped:
        faces = faces[:, [0, 2, 1]]
        a = verts[faces[:, 0]]
        b = verts[faces[:, 1]]
        c = verts[faces[:, 2]]

    # Raw scan is already Y-up (standing on all fours, head toward +X).
    a = verts[faces[:, 0]]
    b = verts[faces[:, 1]]
    c = verts[faces[:, 2]]

    # Uniform scale to target length along X, centre XZ, base at y = 0.
    bmin = verts.min(axis=0)
    bmax = verts.max(axis=0)
    scale = args.length / float(bmax[0] - bmin[0])
    center = np.array([(bmin[0] + bmax[0]) * 0.5, 0.0, (bmin[2] + bmax[2]) * 0.5])
    verts = (verts - center) * scale
    verts[:, 1] -= verts[:, 1].min()
    a = verts[faces[:, 0]]
    b = verts[faces[:, 1]]
    c = verts[faces[:, 2]]

    # Area-weighted smooth vertex normals.
    face_n = np.cross(b - a, c - a)
    normals = np.zeros_like(verts)
    for k in range(3):
        np.add.at(normals, faces[:, k], face_n)
    lengths = np.linalg.norm(normals, axis=1, keepdims=True)
    normals = normals / np.maximum(lengths, 1.0e-12)
    degenerate = lengths[:, 0] < 1.0e-12
    normals[degenerate] = (0.0, 1.0, 0.0)

    uv = np.full((len(verts), 2), 0.5, dtype=np.float64)
    out = np.empty((len(verts), 8), dtype="<f4")
    out[:, 0:3] = verts.astype(np.float32)
    out[:, 3:6] = normals.astype(np.float32)
    out[:, 6:8] = uv.astype(np.float32)
    indices = faces.astype("<u4").reshape(-1)

    args.out.parent.mkdir(parents=True, exist_ok=True)
    with args.out.open("wb") as f:
        f.write(struct.pack("<4sIII", b"DRG1", 1, len(verts), len(indices)))
        f.write(out.tobytes())
        f.write(indices.tobytes())

    bmin = verts.min(axis=0)
    bmax = verts.max(axis=0)
    radius = float(np.sqrt(verts[:, 0] ** 2 + verts[:, 2] ** 2).max())
    print(f"vertices: {len(verts)} (compacted), triangles: {len(faces)}")
    print(f"source signed volume: {volume:.3f} ({'flipped' if flipped else 'CCW outward'}), scale: {scale:.6f} m/unit")
    print(f"outward face normals check: {face_n.mean(axis=0)}")
    print(f"bounds min {bmin} max {bmax} size {bmax - bmin} max XZ radius {radius:.4f} m")
    print(f"wrote {args.out} ({args.out.stat().st_size} bytes)")


if __name__ == "__main__":
    main()
