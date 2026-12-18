"""Pack the whale-girl PBR maps from the DeepSeek-whale-girl-3D archive into two
engine textures per material (see assets/whale_girl/ATTRIBUTION.md):

    whale_<mat>_base.png : RGB = albedo (sRGB), A = roughness
    whale_<mat>_aux.png  : RGB = tangent-space normal (linear), A = metallic

Usage:
    python tools/pack_whale_girl_textures.py <src_dir> <dst_dir>

<src_dir> must contain the Tripo textures and FISH2_body_tex_f004.png renamed to:
    body_albedo_f004.png, body_normal.jpg, body_roughness.JPEG, body_metallic.JPEG
    outfit_albedo.jpg, outfit_normal.jpg, outfit_roughness.JPEG, outfit_metallic.JPEG
    parts_albedo.jpg, parts_normal.jpg, parts_roughness.JPEG, parts_metallic.JPEG
(see the "大肥鱼第二版/生成模型/*/*.fbm" and "大肥鱼第二版/装配/tex" folders of the
source repository). Requires Pillow.
"""
import os
import sys
from PIL import Image

if len(sys.argv) < 3:
    print(__doc__)
    sys.exit(1)

SRC = sys.argv[1]
DST = sys.argv[2]
SIZE = 2048

MATERIALS = {
    "body": {"albedo": "body_albedo_f004.png", "normal": "body_normal.jpg",
             "roughness": "body_roughness.JPEG", "metallic": "body_metallic.JPEG"},
    "outfit": {"albedo": "outfit_albedo.jpg", "normal": "outfit_normal.jpg",
               "roughness": "outfit_roughness.JPEG", "metallic": "outfit_metallic.JPEG"},
    "parts": {"albedo": "parts_albedo.jpg", "normal": "parts_normal.jpg",
              "roughness": "parts_roughness.JPEG", "metallic": "parts_metallic.JPEG"},
}


def load_sized(name, mode, size=SIZE):
    image = Image.open(os.path.join(SRC, name))
    if image.format == "JPEG":
        image.draft(image.mode, (size, size))  # fast DCT downscale for 8K sources
    image = image.convert(mode)
    if image.size != (size, size):
        image = image.resize((size, size), Image.LANCZOS)
    return image


os.makedirs(DST, exist_ok=True)
for mat, files in MATERIALS.items():
    albedo = load_sized(files["albedo"], "RGB")
    roughness = load_sized(files["roughness"], "L")
    normal = load_sized(files["normal"], "RGB")
    metallic = load_sized(files["metallic"], "L")
    base = Image.merge("RGBA", (*albedo.split(), roughness))
    aux = Image.merge("RGBA", (*normal.split(), metallic))
    base_path = os.path.join(DST, f"whale_{mat}_base.png")
    aux_path = os.path.join(DST, f"whale_{mat}_aux.png")
    base.save(base_path, optimize=True)
    aux.save(aux_path, optimize=True)
    print(mat, os.path.getsize(base_path), os.path.getsize(aux_path))
