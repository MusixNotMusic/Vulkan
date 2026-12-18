"""Export the rigged, skinned whale-girl model from the community archive
`FISH2_rig_r002.blend` (https://github.com/azwosile/DeepSeek-whale-girl-3D,
CC BY-NC-SA 4.0) into the compact binary consumed by projects/whale_girl.

Usage (from the repository root, Blender 5.x):

    blender -b <path>/FISH2_rig_r002.blend --python tools/export_whale_girl_model.py -- assets/whale_girl/fish2.model

File layout (little-endian, packed):
  Header   : magic "FISH2MDL", version=1, boneCount, submeshCount,
             materialCount, frameCount, triangleCount, reserved, fps
  Bones    : parent, rest T/R(quat xyzw)/S, invRestWorld[16] (column-major),
             length, name[40]                     x boneCount
  Materials: name[40]                            x materialCount
  Submesh  : materialIndex, vertexCount, indexCount, name[40],
             vertex[vertexCount], index[indexCount]
             vertex = pos[3], normal[3], uv[2], weights[4], joints[4] (u16)
  Poses    : loc[3], rot[4] (quat xyzw), scale[3]  x frameCount x boneCount
             (pose bone matrix_basis sampled from FISH2_posetest_jog)
"""
import bpy
import os
import struct
import sys
from mathutils import Vector

OUT = sys.argv[sys.argv.index("--") + 1] if "--" in sys.argv else "fish2.model"

MAGIC = b"FISH2MDL"
VERSION = 1
ACTION_NAME = "FISH2_posetest_jog"
FRAME_COUNT = 228
FPS = 24.0

rig = bpy.data.objects["FISH2_rig"]
armature = rig.data
bones = list(armature.bones)
bone_index = {b.name: i for i, b in enumerate(bones)}
print("bones:", len(bones))

# Material order must match kMaterialNames in projects/whale_girl/src/App.cpp.
MATERIAL_NAMES = ["tripo_mat_534d287c", "tripo_mat_4670db99", "tripo_mat_91896ad4"]
material_index = {n: i for i, n in enumerate(MATERIAL_NAMES)}

# ---------------------------------------------------------------------------
# Visible skinned meshes
# ---------------------------------------------------------------------------
mesh_objects = []
for obj in bpy.data.objects:
    if obj.type != "MESH" or obj.hide_render:
        continue
    if not any(m.type == "ARMATURE" for m in obj.modifiers):
        continue
    mesh_objects.append(obj)
mesh_objects.sort(key=lambda o: o.name)
print("meshes:", [(o.name, len(o.data.vertices)) for o in mesh_objects])

submeshes = []
total_tris = 0

for obj in mesh_objects:
    mesh = obj.data
    mesh.calc_loop_triangles()
    mw = obj.matrix_world
    nm = mw.to_3x3().inverted().transposed()
    uv_layer = mesh.uv_layers.active.data
    corner_normals = mesh.corner_normals
    loops = mesh.loops
    vertices = mesh.vertices

    group_to_bone = {}
    for gi, vg in enumerate(obj.vertex_groups):
        if vg.name in bone_index:
            group_to_bone[gi] = bone_index[vg.name]

    skin = []
    for v in vertices:
        entries = []
        for g in v.groups:
            bi = group_to_bone.get(g.group)
            if bi is not None and g.weight > 1e-4:
                entries.append((g.weight, bi))
        entries.sort(reverse=True)
        entries = entries[:4]
        total = sum(w for w, _ in entries)
        if total <= 1e-6:
            entries = [(1.0, 0)]
            total = 1.0
        joints = [0, 0, 0, 0]
        weights = [0.0, 0.0, 0.0, 0.0]
        for k, (w, bi) in enumerate(entries):
            joints[k] = bi
            weights[k] = w / total
        skin.append((weights, joints))

    mat_name_of_slot = [mesh.materials[i].name if mesh.materials[i] else "" for i in range(len(mesh.materials))]
    default_mat = 0
    for name in mat_name_of_slot:
        if name in material_index:
            default_mat = material_index[name]
            break
    assert all(abs(mw[r][c] - (1.0 if r == c else 0.0)) < 1e-5 for r in range(4) for c in range(4)), \
        f"{obj.name}: expected identity object transform"

    def loop_key(li):
        loop = loops[li]
        uv = uv_layer[li].uv
        n = corner_normals[li].vector
        return (loop.vertex_index, round(uv[0] * 4096), round(uv[1] * 4096),
                round(n.x * 1024), round(n.y * 1024), round(n.z * 1024))

    vert_map = {}
    out_verts = []
    per_mat_tris = {}
    for tri in mesh.loop_triangles:
        slot = mesh.polygons[tri.polygon_index].material_index
        name = mat_name_of_slot[slot] if slot < len(mat_name_of_slot) else ""
        mi = material_index.get(name, default_mat)
        idx = []
        for li in tri.loops:
            key = loop_key(li)
            if key not in vert_map:
                vert_map[key] = len(out_verts)
                vi = loops[li].vertex_index
                pos = mw @ vertices[vi].co
                wn = (nm @ Vector(corner_normals[li].vector)).normalized()
                uv = uv_layer[li].uv
                w, j = skin[vi]
                out_verts.append((pos, wn, uv, w, j))
            idx.append(vert_map[key])
        per_mat_tris.setdefault(mi, []).append(idx)

    for mi, tris in per_mat_tris.items():
        used = {}
        new_verts = []
        new_indices = []
        for t in tris:
            for v in t:
                if v not in used:
                    used[v] = len(new_verts)
                    new_verts.append(out_verts[v])
                new_indices.append(used[v])
        submeshes.append({"name": obj.name, "material": mi, "verts": new_verts, "indices": new_indices})
        total_tris += len(tris)
        print("  submesh", obj.name, "mat", MATERIAL_NAMES[mi], "verts", len(new_verts), "tris", len(tris))

# ---------------------------------------------------------------------------
# Rest skeleton
# ---------------------------------------------------------------------------
bone_rows = []
for b in bones:
    parent = bone_index[b.parent.name] if b.parent else -1
    local = (b.parent.matrix_local.inverted() @ b.matrix_local) if b.parent else b.matrix_local.copy()
    t, r, s = local.decompose()
    inv_rest = b.matrix_local.inverted()
    bone_rows.append((parent, t, r, s, inv_rest, b.length, b.name))

# ---------------------------------------------------------------------------
# Sample the jog action (matrix_basis per bone per frame)
# ---------------------------------------------------------------------------
scene = bpy.context.scene
rig.animation_data.action = bpy.data.actions[ACTION_NAME]
scene.frame_start = 1
scene.frame_end = FRAME_COUNT
samples = []
for f in range(1, FRAME_COUNT + 1):
    scene.frame_set(f)
    depsgraph = bpy.context.evaluated_depsgraph_get()
    rig_eval = rig.evaluated_get(depsgraph)
    rows = []
    for b in bones:
        loc, rot, scale = rig_eval.pose.bones[b.name].matrix_basis.decompose()
        rows.append((loc, rot, scale))
    samples.append(rows)
scene.frame_set(1)

os.makedirs(os.path.dirname(os.path.abspath(OUT)), exist_ok=True)
with open(OUT, "wb") as fp:
    fp.write(struct.pack("<8sIIIIIIIf", MAGIC, VERSION, len(bones), len(submeshes), len(MATERIAL_NAMES),
                         FRAME_COUNT, total_tris, 0, FPS))
    for (parent, t, r, s, inv_rest, length, name) in bone_rows:
        fp.write(struct.pack("<i3f4f3f16ff", parent, t.x, t.y, t.z, r.x, r.y, r.z, r.w,
                             s.x, s.y, s.z,
                             *[inv_rest[row][c] for c in range(4) for row in range(4)],
                             length))
        fp.write(name.encode("utf-8")[:39].ljust(40, b"\0"))
    for mname in MATERIAL_NAMES:
        fp.write(mname.encode("utf-8")[:39].ljust(40, b"\0"))
    for sm in submeshes:
        fp.write(struct.pack("<III", sm["material"], len(sm["verts"]), len(sm["indices"])))
        fp.write(sm["name"].encode("utf-8")[:39].ljust(40, b"\0"))
        for (pos, wn, uv, w, j) in sm["verts"]:
            fp.write(struct.pack("<3f3f2f4f4H", pos.x, pos.y, pos.z, wn.x, wn.y, wn.z, uv[0], uv[1],
                                 w[0], w[1], w[2], w[3], j[0], j[1], j[2], j[3]))
        fp.write(struct.pack("<%dI" % len(sm["indices"]), *sm["indices"]))
    for rows in samples:
        for (loc, rot, scale) in rows:
            fp.write(struct.pack("<3f4f3f", loc.x, loc.y, loc.z, rot.x, rot.y, rot.z, rot.w,
                                 scale.x, scale.y, scale.z))

print("WROTE", OUT, os.path.getsize(OUT), "bytes; tris", total_tris, "submeshes", len(submeshes))
