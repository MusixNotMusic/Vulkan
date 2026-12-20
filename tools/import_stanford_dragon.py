#!/usr/bin/env python3
"""Import the Stanford Dragon glTF sample and generate the project assets.

Source model: KhronosGroup/glTF-Sample-Assets ``Models/DragonAttenuation``
(Stanford Graphics Library + CC0-0; see assets/stanford_dragon/ATTRIBUTION.md).
The three.js copy at ``examples/models/gltf/DragonAttenuation.glb`` is a
convenient single-file GLB build of the same sample.

Inputs (from the GLB):
  * Dragon mesh: POSITION / NORMAL / TEXCOORD_0 + uint32 indices (76,809 verts,
    91,216 triangles). Geometry is rotated upright (raw glTF node quaternion),
    recentred, placed on y=0 and scaled to TARGET_HEIGHT metres.
  * Thickness image (KHR_materials_volume thicknessTexture): converted to the
    alpha channel of dragon_base.png (RGB = warm porcelain surface tint).
  * Cloth backdrop image is ignored; the scene uses its own studio stage.

Outputs (assets/stanford_dragon/):
  dragon.model              DRG1 header + vertexCount*(pos3,normal3,uv2) + u32 indices
  dragon_base.png           1024^2 RGBA: RGB surface albedo (sRGB), A thickness map
  dragon_aux.png            8^2 RGBA: flat tangent normal (128,128,255), A metallic=0
  stage_checker_base.png    512^2 RGBA: 2x2 checker stage floor, A = roughness
  stage_checker_aux.png     8^2 RGBA: flat normal, A metallic=0
  stage_sky.png             1024x512 equirect studio gradient + softboxes
  shadow_blob.png           256^2 RGBA: soft radial contact-shadow alpha

Requires only Pillow (PIL); geometry and GLB parsing use the standard library.
Usage:
  python tools/import_stanford_dragon.py --glb path/to/DragonAttenuation.glb
Optional:
  --download  download the three.js GLB to --glb if it does not exist.
"""

from __future__ import annotations

import argparse
import io
import json
import math
import struct
import urllib.request
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "assets" / "stanford_dragon"
SOURCE_URL = "https://raw.githubusercontent.com/mrdoob/three.js/dev/examples/models/gltf/DragonAttenuation.glb"
TARGET_HEIGHT = 1.55
BASE_TINT = (241, 236, 225)


def load_glb(path: Path):
    data = path.read_bytes()
    if data[:4] != b"glTF":
        raise ValueError("not a GLB file")
    version, total = struct.unpack_from("<II", data, 4)
    if version != 2 or total != len(data):
        raise ValueError("unexpected GLB header")
    offset = 12
    json_chunk = None
    bin_chunk = None
    while offset + 8 <= len(data):
        chunk_len, chunk_type = struct.unpack_from("<II", data, offset)
        chunk = data[offset + 8 : offset + 8 + chunk_len]
        if chunk_type == 0x4E4F534A:
            json_chunk = json.loads(chunk.decode("utf-8"))
        elif chunk_type == 0x004E4942:
            bin_chunk = chunk
        offset += 8 + chunk_len
        # GLB chunk lengths include 4-byte padding in standard files.
    if json_chunk is None or bin_chunk is None:
        raise ValueError("missing JSON or BIN chunk")
    return json_chunk, bin_chunk


def accessor_layout(gltf, index):
    acc = gltf["accessors"][index]
    view = gltf["bufferViews"][acc["bufferView"]]
    if acc["componentType"] == 5126:
        fmt, size = "f", 4
    elif acc["componentType"] == 5125:
        fmt, size = "I", 4
    elif acc["componentType"] == 5123:
        fmt, size = "H", 2
    else:
        raise ValueError(f"unsupported componentType {acc['componentType']}")
    components = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}[acc["type"]]
    stride = view.get("byteStride", components * size)
    offset = view.get("byteOffset", 0) + acc.get("byteOffset", 0)
    count = acc["count"]
    return fmt, components, stride, offset, count


def read_accessor(gltf, blob, index):
    fmt, components, stride, offset, count = accessor_layout(gltf, index)
    values = []
    if stride == components * struct.calcsize(fmt):
        flat = struct.unpack_from(f"<{count * components}{fmt}", blob, offset)
        if components == 1:
            return list(flat)
        return [flat[i * components : (i + 1) * components] for i in range(count)]
    for i in range(count):
        base = offset + i * stride
        values.append(struct.unpack_from(f"<{components}{fmt}", blob, base))
    if components == 1:
        return [v[0] for v in values]
    return values


def quat_rotate(q, v):
    x, y, z, w = q
    vx, vy, vz = v
    # t = 2 * cross(q.xyz, v)
    tx = 2.0 * (y * vz - z * vy)
    ty = 2.0 * (z * vx - x * vz)
    tz = 2.0 * (x * vy - y * vx)
    return (
        vx + w * tx + (y * tz - z * ty),
        vy + w * ty + (z * tx - x * tz),
        vz + w * tz + (x * ty - y * tx),
    )


def build_dragon(gltf, blob, out_dir: Path):
    mesh = next(m for m in gltf["meshes"] if m.get("name") == "Dragon")
    prim = mesh["primitives"][0]
    positions = read_accessor(gltf, blob, prim["attributes"]["POSITION"])
    normals = read_accessor(gltf, blob, prim["attributes"]["NORMAL"])
    uvs = read_accessor(gltf, blob, prim["attributes"]["TEXCOORD_0"])
    indices = read_accessor(gltf, blob, prim["indices"])
    if len(indices) % 3 != 0:
        raise ValueError("index count is not a multiple of 3")

    node = next(n for n in gltf["nodes"] if n.get("name") == "Dragon")
    rotation = node.get("rotation", [0.0, 0.0, 0.0, 1.0])
    node_scale = node.get("scale", [1.0, 1.0, 1.0])
    if abs(node_scale[0] - node_scale[1]) > 1e-5 or abs(node_scale[0] - node_scale[2]) > 1e-5:
        raise ValueError("non-uniform dragon node scale not supported")
    s0 = node_scale[0]

    rotated = [quat_rotate(rotation, p) for p in positions]
    xmin = min(p[0] for p in rotated) * s0
    xmax = max(p[0] for p in rotated) * s0
    ymin = min(p[1] for p in rotated) * s0
    ymax = max(p[1] for p in rotated) * s0
    zmin = min(p[2] for p in rotated) * s0
    zmax = max(p[2] for p in rotated) * s0
    scale = TARGET_HEIGHT / max(ymax - ymin, 1e-6)
    cx = 0.5 * (xmin + xmax)
    cz = 0.5 * (zmin + zmax)

    out_vertices = bytearray()
    inv_norm_len = []
    for p, n, uv in zip(positions, normals, uvs):
        rp = quat_rotate(rotation, p)
        px = (rp[0] * s0 - cx) * scale
        py = (rp[1] * s0 - ymin) * scale
        pz = (rp[2] * s0 - cz) * scale
        rn = quat_rotate(rotation, n)
        length = math.sqrt(rn[0] * rn[0] + rn[1] * rn[1] + rn[2] * rn[2])
        if length < 1e-8:
            rn = (0.0, 1.0, 0.0)
            length = 1.0
        inv_norm_len.append(length)
        out_vertices += struct.pack("<8f", px, py, pz, rn[0] / length, rn[1] / length, rn[2] / length, uv[0], uv[1])

    out_indices = struct.pack(f"<{len(indices)}I", *indices)
    model_path = out_dir / "dragon.model"
    with model_path.open("wb") as f:
        f.write(struct.pack("<4sIII", b"DRG1", 1, len(positions), len(indices)))
        f.write(out_vertices)
        f.write(out_indices)

    # Extract the thickness texture (image index 1 in DragonAttenuation.glb).
    images = gltf.get("images", [])
    thickness_image = None
    for image in reversed(images):
        if "bufferView" in image:
            view = gltf["bufferViews"][image["bufferView"]]
            raw = blob[view.get("byteOffset", 0) : view.get("byteOffset", 0) + view["byteLength"]]
            candidate = Image.open(io.BytesIO(raw)).convert("L")
            if candidate.size[0] >= 256:
                thickness_image = candidate
                break
    if thickness_image is None:
        thickness_image = Image.new("L", (512, 512), 180)
    thickness = thickness_image.resize((1024, 1024), Image.Resampling.LANCZOS)

    base_rgba = Image.new("RGB", thickness.size, BASE_TINT)
    base_rgba.putalpha(thickness)
    # Mild crevice tint so the BRDF-only mode keeps some sculpted depth while
    # staying close to a neutral porcelain/crystal surface.
    crease = Image.eval(thickness, lambda v: int(214 + (v * 36) / 255))
    r, g, b = base_rgba.split()[:3]
    r = ImageChops.multiply(r, crease)
    g = ImageChops.multiply(g, crease)
    b = ImageChops.multiply(b, crease)
    base_rgba = Image.merge("RGBA", (r, g, b, thickness))
    base_rgba.save(out_dir / "dragon_base.png", optimize=True)

    aux = Image.new("RGBA", (8, 8), (128, 128, 255, 0))
    aux.save(out_dir / "dragon_aux.png", optimize=True)

    print(f"dragon.model: {len(positions)} verts, {len(indices) // 3} tris, "
          f"bounds x[{xmin:.2f},{xmax:.2f}] y[{ymin:.2f},{ymax:.2f}] z[{zmin:.2f},{zmax:.2f}] "
          f"-> height {TARGET_HEIGHT:.2f} m, width {(xmax - xmin) * scale:.2f} m")


def build_stage(out_dir: Path):
    # Repeating 2x2 checker floor texture (world cell size 0.6 m).
    size = 512
    cell = size // 2
    floor = Image.new("RGBA", (size, size))
    draw = ImageDraw.Draw(floor)
    light = (110, 116, 126, int(0.62 * 255))
    dark = (26, 29, 35, int(0.52 * 255))
    draw.rectangle([0, 0, cell - 1, cell - 1], fill=light)
    draw.rectangle([cell, cell, size - 1, size - 1], fill=light)
    draw.rectangle([cell, 0, size - 1, cell - 1], fill=dark)
    draw.rectangle([0, cell, cell - 1, size - 1], fill=dark)
    # Thin grout lines for subtle scale cues.
    grout = (78, 82, 90, int(0.58 * 255))
    for p in (0, cell):
        draw.line([(p, 0), (p, size - 1)], fill=grout, width=2)
        draw.line([(0, p), (size - 1, p)], fill=grout, width=2)
    floor.save(out_dir / "stage_checker_base.png", optimize=True)
    Image.new("RGBA", (8, 8), (128, 128, 255, 0)).save(out_dir / "stage_checker_aux.png", optimize=True)

    # Studio equirect sky: cool slate zenith, neutral horizon, softboxes.
    w, h = 512, 256
    sky = Image.new("RGB", (w, h))
    px = sky.load()
    key_dir = (0.62, 0.46, 0.63)
    fill_dir = (-0.58, 0.30, -0.76)
    for y in range(h):
        lat = (0.5 - (y + 0.5) / h) * math.pi
        cl = math.cos(lat)
        sl = math.sin(lat)
        for x in range(w):
            lon = ((x + 0.5) / w - 0.5) * 2.0 * math.pi
            dx = math.sin(lon) * cl
            dy = sl
            dz = math.cos(lon) * cl
            up = max(dy, 0.0)
            horizon = max(0.0, 1.0 - abs(dy))
            # base vertical gradient: dark slate studio so the amber/crystal
            # dragon reads clearly against both sky and checker floor
            if dy >= 0.0:
                t = up ** 0.60
                rr = 72.0 + (24.0 - 72.0) * t
                gg = 82.0 + (34.0 - 82.0) * t
                bb = 96.0 + (50.0 - 96.0) * t
            else:
                t = min(1.0, -dy / 0.55)
                rr = 68.0 + (20.0 - 68.0) * t
                gg = 74.0 + (22.0 - 74.0) * t
                bb = 84.0 + (27.0 - 84.0) * t
            # warm key softbox + cool rim softbox
            kd = max(0.0, dx * key_dir[0] + dy * key_dir[1] + dz * key_dir[2])
            fd = max(0.0, dx * fill_dir[0] + dy * fill_dir[1] + dz * fill_dir[2])
            key = kd ** 22.0
            key_halo = kd ** 4.0 * 0.22
            fill = fd ** 16.0
            rr += 190.0 * key + 36.0 * key_halo + 55.0 * fill
            gg += 172.0 * key + 32.0 * key_halo + 72.0 * fill
            bb += 142.0 * key + 28.0 * key_halo + 95.0 * fill
            # subtle horizon separation
            rr += 7.0 * horizon
            gg += 8.0 * horizon
            bb += 9.0 * horizon
            px[x, y] = (max(0, min(255, int(rr))), max(0, min(255, int(gg))), max(0, min(255, int(bb))))
    sky.resize((1024, 512), Image.Resampling.BICUBIC).save(out_dir / "stage_sky.png", optimize=True)

    # Soft radial contact-shadow alpha (white RGB, black drawn via baseColor).
    sh = 256
    shadow = Image.new("RGBA", (sh, sh))
    sp = shadow.load()
    for y in range(sh):
        ny = (y + 0.5) / sh * 2.0 - 1.0
        for x in range(sh):
            nx = (x + 0.5) / sh * 2.0 - 1.0
            r = math.sqrt(nx * nx + ny * ny)
            a = max(0.0, 1.0 - r)
            a = a * a * (3.0 - 2.0 * a)
            sp[x, y] = (255, 255, 255, int(255 * a))
    shadow.save(out_dir / "shadow_blob.png", optimize=True)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--glb", type=Path, default=ROOT / "build" / "DragonAttenuation.glb")
    parser.add_argument("--download", action="store_true")
    parser.add_argument("--out", type=Path, default=OUT)
    args = parser.parse_args()

    glb_path = args.glb
    if not glb_path.exists():
        if not args.download:
            raise SystemExit(f"GLB not found: {glb_path}\nPass --download or --glb <path>. Source: {SOURCE_URL}")
        glb_path.parent.mkdir(parents=True, exist_ok=True)
        print(f"Downloading {SOURCE_URL} ...")
        urllib.request.urlretrieve(SOURCE_URL, glb_path)
    args.out.mkdir(parents=True, exist_ok=True)
    gltf, blob = load_glb(glb_path)
    build_dragon(gltf, blob, args.out)
    build_stage(args.out)
    print(f"Assets written to {args.out}")


if __name__ == "__main__":
    main()
