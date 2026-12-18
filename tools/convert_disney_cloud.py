#!/usr/bin/env python3
"""Convert a WDAS OpenVDB cloud density grid into a raw R8 volume for cloud.frag.

The cloud is stored as a gamma-encoded 8-bit volume (sqrt(density)) to keep the
thin, wispy boundary values. The file has a 16-byte header ("V3D1", width,
height, depth as little-endian uint32) followed by tightly packed R8 voxels with
x fastest, then y, then z, matching TextureCache::loadFromFile with
fw::TEXTURE_VOLUME.

Requires the OpenVDB Python module (e.g. a conda-forge environment):

    micromamba create -p build/vdb_env -c conda-forge python=3.11 openvdb numpy
    micromamba run -p build/vdb_env python tools/convert_disney_cloud.py \
        build/disney_cloud_src/wdas_cloud_eighth.vdb \
        assets/disney_cloud/wdas_cloud_eighth_density.r8v

Dataset: https://github.com/datalad-datasets/disneyanimation-cloud
Source:  https://assets.disneyanimation.com/wdas_cloud.zip (wdas_cloud/README.txt)
License: CC BY-SA 3.0, Copyright 2017 Disney Enterprises, Inc.
         Based on a cloud photograph by Kevin Udy (Colorado Clouds Blog, CC BY-SA 3.0).
"""
from __future__ import annotations

import argparse
import struct
from pathlib import Path

import numpy as np
import openvdb as vdb


def smooth_axis(data: np.ndarray, axis: int) -> np.ndarray:
    """Separable 3-tap binomial blur along one axis (edge-clamped)."""
    taps = (0.25, 0.5, 0.25)
    count = data.shape[axis]
    padded = np.concatenate([np.take(data, [0], axis=axis), data, np.take(data, [-1], axis=axis)], axis=axis)
    return (taps[0] * np.take(padded, range(0, count), axis=axis) +
            taps[1] * np.take(padded, range(1, count + 1), axis=axis) +
            taps[2] * np.take(padded, range(2, count + 2), axis=axis))


def smooth_density(density: np.ndarray, passes: int) -> np.ndarray:
    data = density
    for _ in range(max(0, passes)):
        for axis in range(3):
            data = smooth_axis(data, axis)
    return data


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("vdb", nargs="?", default="build/disney_cloud_src/wdas_cloud_eighth.vdb")
    parser.add_argument("output", nargs="?", default="assets/disney_cloud/wdas_cloud_eighth_density.r8v")
    parser.add_argument("--grid", default="density")
    parser.add_argument("--smooth", type=int, default=0,
                        help="optional separable 3x3x3 binomial prefilter passes (default: 0 = raw grid; "
                             "cloud.frag already samples mip levels for smooth sun shadows)")
    parser.add_argument("--preview", default="")
    args = parser.parse_args()

    root = Path(__file__).resolve().parent.parent
    vdb_path = Path(args.vdb)
    if not vdb_path.is_absolute():
        vdb_path = root / vdb_path
    output_path = Path(args.output)
    if not output_path.is_absolute():
        output_path = root / output_path

    grid = vdb.read(str(vdb_path), args.grid)
    (min_x, min_y, min_z), (max_x, max_y, max_z) = grid.evalActiveVoxelBoundingBox()
    shape = (max_x - min_x + 1, max_y - min_y + 1, max_z - min_z + 1)
    density = np.zeros(shape, dtype=np.float32)
    grid.copyToArray(density, (min_x, min_y, min_z))

    active = density[density > 0.0]
    print(f"grid {args.grid}: dims={shape} bbox=({min_x},{min_y},{min_z})..({max_x},{max_y},{max_z})")
    print(f"active={active.size} min={active.min():.6g} max={active.max():.6g} mean={active.mean():.6g}")

    # Optional prefilter (off by default): the eighth-resolution grid stores the
    # dense interior as 0.5 with a thin detailed shell above it. Keep that raw
    # detail on mip 0; cloud.frag samples coarser mip levels for smooth shadows.
    if args.smooth > 0:
        density = smooth_density(density, args.smooth)

    encoded = np.sqrt(np.clip(density, 0.0, 1.0))
    # x fastest, then y, then z: numpy C-order for an array indexed [z, y, x].
    raw = (encoded.transpose(2, 1, 0) * 255.0 + 0.5).astype(np.uint8)
    output_path.parent.mkdir(parents=True, exist_ok=True)
    header = struct.pack("<4sIII", b"V3D1", shape[0], shape[1], shape[2])
    output_path.write_bytes(header + raw.tobytes())
    print(f"wrote {output_path} ({(len(header) + raw.nbytes) / (1024 * 1024):.2f} MiB), dims={shape[0]}x{shape[1]}x{shape[2]}")

    if args.preview:
        preview_dir = Path(args.preview)
        preview_dir.mkdir(parents=True, exist_ok=True)
        mid_z = shape[2] // 2
        slice_data = encoded[:, :, mid_z].T[::-1, :]
        image = (np.clip(slice_data, 0.0, 1.0) * 255.0 + 0.5).astype(np.uint8)
        try:
            from PIL import Image

            Image.fromarray(image, mode="L").resize((shape[0] * 3, shape[1] * 3)).save(preview_dir / "mid_slice.png")
            print(f"wrote {preview_dir / 'mid_slice.png'}")
        except ImportError:
            np.save(preview_dir / "mid_slice.npy", image)


if __name__ == "__main__":
    main()
