// Whale Girl PBR showcase scene project (checkerboard studio floor).
//
// Loads the skinned "大肥鱼" whale-girl model exported from
// FISH2_rig_r002.blend (assets/whale_girl/fish2.model), evaluates the rig on
// the CPU (linear-blend skinning) and renders the character with
// Cook-Torrance GGX PBR (albedo + normal + roughness + metallic maps) under
// ordinary direct sun + hemispheric ambient lighting.
//
// The stage is a procedural checkerboard plane (repeating PBR texture), a
// soft blob contact shadow, a gradient equirect daylight sky and an optional
// x-ray skeleton overlay. No volumetric cloud rendering is used.

#include "framework/AppApi.h"
#include "framework/Math.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace {

constexpr float kPi = 3.14159265358979323846f;

constexpr float kCharScale = 1.0f;
constexpr float kCharHeight = 1.70f;

// Checkerboard stage: 240 m square, 0.35 m cells (the 512 px checker texture
// holds a 2x2 cell block, so one texture repeat spans 0.7 m).
constexpr float kFloorHalfSize = 120.0f;
constexpr float kFloorTexturePeriod = 0.7f;
constexpr float kFloorUvMax = (2.0f * kFloorHalfSize) / kFloorTexturePeriod;
constexpr float kMinEyeHeight = 0.10f;

constexpr float kSunElevationMin = 0.02f;
constexpr float kSunElevationMax = 1.30f;

struct Preset {
    const char* name;
    float exposure;
    float sunElevation;
    float sunAzimuth;
};

constexpr Preset kPresets[] = {
    {"晴日", 1.00f, 0.720f, -0.85f},
    {"柔光", 1.04f, 1.000f, 0.75f},
    {"逆光", 0.98f, 0.420f, 3.75f},
    {"夕照", 1.00f, 0.180f, -0.65f},
};
constexpr int kPresetCount = static_cast<int>(sizeof(kPresets) / sizeof(kPresets[0]));

// ---------------------------------------------------------------------------
// Model file format (written by tools/export_whale_girl_model.py)
// ---------------------------------------------------------------------------
#pragma pack(push, 1)
struct FileHeader {
    char magic[8];
    uint32_t version;
    uint32_t boneCount;
    uint32_t submeshCount;
    uint32_t materialCount;
    uint32_t frameCount;
    uint32_t triangleCount;
    uint32_t reserved;
    float fps;
};
struct FileBone {
    int32_t parent;
    float restT[3];
    float restR[4];  // x, y, z, w
    float restS[3];
    float invRestWorld[16];  // column-major
    float length;
    char name[40];
};
struct FileMaterial {
    char name[40];
};
struct FileSubmesh {
    uint32_t materialIndex;
    uint32_t vertexCount;
    uint32_t indexCount;
    char name[40];
};
struct FileVertex {
    float pos[3];
    float normal[3];
    float uv[2];
    float weights[4];
    uint16_t joints[4];
};
struct FilePose {
    float t[3];
    float r[4];  // x, y, z, w
    float s[3];
};
#pragma pack(pop)
static_assert(sizeof(FileHeader) == 40, "file header layout");
static_assert(sizeof(FileBone) == 152, "file bone layout");
static_assert(sizeof(FileVertex) == 56, "file vertex layout");
static_assert(sizeof(FilePose) == 40, "file pose layout");

constexpr int kMaterialCount = 3;
constexpr uint32_t kMaxBones = 128;

// ---------------------------------------------------------------------------
// Small math helpers (Blender space: +X forward, +Y left, +Z up)
// ---------------------------------------------------------------------------
struct Quat {
    float x = 0.0f, y = 0.0f, z = 0.0f, w = 1.0f;
};

Quat quatIdentity() { return {0.0f, 0.0f, 0.0f, 1.0f}; }

Quat quatMul(const Quat& a, const Quat& b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
            a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
            a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

Quat quatNormalize(Quat q) {
    const float len = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (len < 1.0e-8f) {
        return quatIdentity();
    }
    const float inv = 1.0f / len;
    q.x *= inv;
    q.y *= inv;
    q.z *= inv;
    q.w *= inv;
    return q;
}

Quat quatAxisAngle(float ax, float ay, float az, float angle) {
    const float half = angle * 0.5f;
    const float s = std::sin(half);
    return {ax * s, ay * s, az * s, std::cos(half)};
}

Quat quatSlerp(Quat a, Quat b, float t) {
    float dotValue = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    if (dotValue < 0.0f) {
        b = {-b.x, -b.y, -b.z, -b.w};
        dotValue = -dotValue;
    }
    if (dotValue > 0.9995f) {
        return quatNormalize({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t,
                              a.w + (b.w - a.w) * t});
    }
    const float theta = std::acos(std::clamp(dotValue, -1.0f, 1.0f));
    const float sinTheta = std::sin(theta);
    const float wa = std::sin((1.0f - t) * theta) / sinTheta;
    const float wb = std::sin(t * theta) / sinTheta;
    return {a.x * wa + b.x * wb, a.y * wa + b.y * wb, a.z * wa + b.z * wb, a.w * wa + b.w * wb};
}

fw::Mat4 mat4FromTRS(const float t[3], const Quat& q, const float s[3]) {
    fw::Mat4 m = fw::Mat4::identity();
    const float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
    const float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
    const float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
    m.m[0] = (1.0f - 2.0f * (yy + zz)) * s[0];
    m.m[1] = (2.0f * (xy + wz)) * s[0];
    m.m[2] = (2.0f * (xz - wy)) * s[0];
    m.m[3] = 0.0f;
    m.m[4] = (2.0f * (xy - wz)) * s[1];
    m.m[5] = (1.0f - 2.0f * (xx + zz)) * s[1];
    m.m[6] = (2.0f * (yz + wx)) * s[1];
    m.m[7] = 0.0f;
    m.m[8] = (2.0f * (xz + wy)) * s[2];
    m.m[9] = (2.0f * (yz - wx)) * s[2];
    m.m[10] = (1.0f - 2.0f * (xx + yy)) * s[2];
    m.m[11] = 0.0f;
    m.m[12] = t[0];
    m.m[13] = t[1];
    m.m[14] = t[2];
    m.m[15] = 1.0f;
    return m;
}

// Rotation that maps Blender (+X forward, +Y left, +Z up) to the engine's
// world convention (+Z front, +X left, +Y up): (xb, yb, zb) -> (yb, zb, xb).
fw::Mat4 blenderToWorldRotation() {
    fw::Mat4 r = {};
    r.m[0] = 0.0f; r.m[1] = 0.0f; r.m[2] = 1.0f;  r.m[3] = 0.0f;
    r.m[4] = 1.0f; r.m[5] = 0.0f; r.m[6] = 0.0f;  r.m[7] = 0.0f;
    r.m[8] = 0.0f; r.m[9] = 1.0f; r.m[10] = 0.0f; r.m[11] = 0.0f;
    r.m[12] = 0.0f; r.m[13] = 0.0f; r.m[14] = 0.0f; r.m[15] = 1.0f;
    return r;
}

inline void transformPoint(const float m[16], const float p[3], float out[3]) {
    out[0] = m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12];
    out[1] = m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13];
    out[2] = m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14];
}

inline void transformDir(const float m[16], const float p[3], float out[3]) {
    out[0] = m[0] * p[0] + m[4] * p[1] + m[8] * p[2];
    out[1] = m[1] * p[0] + m[5] * p[1] + m[9] * p[2];
    out[2] = m[2] * p[0] + m[6] * p[1] + m[10] * p[2];
}

// ---------------------------------------------------------------------------
// Runtime model data
// ---------------------------------------------------------------------------
struct Bone {
    int32_t parent = -1;
    float restT[3] = {};
    Quat restR = quatIdentity();
    float restS[3] = {1.0f, 1.0f, 1.0f};
    fw::Mat4 invRestWorld = fw::Mat4::identity();
    float length = 0.1f;
    std::string name;
    fw::Mat4 poseWorld = fw::Mat4::identity();
    fw::Mat4 skin = fw::Mat4::identity();
};

struct MaterialGroup {
    uint32_t textureId = 0;
    std::vector<FileVertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<fw::Vertex> skinned;
};

struct Basis {
    float t[3] = {0.0f, 0.0f, 0.0f};
    Quat r = quatIdentity();
    float s[3] = {1.0f, 1.0f, 1.0f};
};

enum AnimMode : int {
    kAnimJog = 0,
    kAnimIdle = 1,
    kAnimRest = 2,
};

struct AppState {
    const fw::EngineApi* api = nullptr;

    std::vector<Bone> bones;
    MaterialGroup groups[kMaterialCount];
    std::vector<FilePose> animSamples;  // [frame][bone]
    uint32_t frameCount = 0;
    uint32_t boneCount = 0;
    uint32_t triangleCount = 0;
    float animFps = 24.0f;

    // Backdrop resources.
    uint32_t skyTexture = 0;
    uint32_t checkerTexture = 0;
    uint32_t shadowTexture = 0;
    std::vector<fw::Vertex> floorVertices;
    std::vector<uint32_t> floorIndices;
    std::vector<fw::Vertex> blobVertices;
    std::vector<uint32_t> blobIndices;

    // Camera (orbits the character standing at the origin).
    float yaw = 0.34f;
    float pitch = 0.09f;
    float distance = 2.95f;
    bool dragging = false;
    float lastMouseX = 0.0f;
    float lastMouseY = 0.0f;
    bool autoOrbit = false;

    // Animation.
    int animMode = kAnimIdle;
    bool playing = true;
    float animTime = 0.0f;
    float sceneTime = 0.0f;

    // Skeleton overlay.
    bool skeletonVisible = false;
    std::vector<fw::Vertex> skeletonVertices;
    std::vector<uint32_t> skeletonIndices;
    fw::Mat4 rootMatrix = fw::Mat4::identity();

    // Lighting.
    float exposure = kPresets[0].exposure;
    float sunElevation = kPresets[0].sunElevation;
    float sunAzimuth = kPresets[0].sunAzimuth;
    int presetIndex = 0;

    char infoLine[256] = {};
    char statusLine[256] = {};
};

void applyPreset(AppState& state, int index) {
    if (index < 0 || index >= kPresetCount) {
        return;
    }
    const Preset& preset = kPresets[index];
    state.exposure = preset.exposure;
    state.sunElevation = preset.sunElevation;
    state.sunAzimuth = preset.sunAzimuth;
    state.presetIndex = index;
}

void resetScene(AppState& state) {
    state.yaw = 0.34f;
    state.pitch = 0.09f;
    state.distance = 2.95f;
    state.autoOrbit = false;
    state.animMode = kAnimIdle;
    state.playing = true;
    state.animTime = 0.0f;
    state.skeletonVisible = false;
    applyPreset(state, 0);
}

fw::Vec3 sunDirection(float elevation, float azimuth) {
    const float cosElevation = std::cos(elevation);
    return {cosElevation * std::sin(azimuth), std::sin(elevation), cosElevation * std::cos(azimuth)};
}

bool readExact(std::ifstream& file, void* dst, size_t bytes) {
    return static_cast<bool>(file.read(static_cast<char*>(dst), static_cast<std::streamsize>(bytes)));
}

// ---------------------------------------------------------------------------
// Backdrop geometry
// ---------------------------------------------------------------------------
void buildBackdropGeometry(AppState& state) {
    // Checkerboard floor quad (XZ plane, +Y normal) at the origin.
    const float h = kFloorHalfSize;
    const float u = kFloorUvMax;
    auto floorVertex = [](float x, float z, float tu, float tv) {
        fw::Vertex v = {};
        v.position[0] = x; v.position[1] = 0.0f; v.position[2] = z;
        v.normal[0] = 0.0f; v.normal[1] = 1.0f; v.normal[2] = 0.0f;
        v.color[0] = 1.0f; v.color[1] = 1.0f; v.color[2] = 1.0f;
        v.uv[0] = tu; v.uv[1] = tv;
        return v;
    };
    state.floorVertices = {
        floorVertex(-h, -h, 0.0f, 0.0f),
        floorVertex(-h, h, 0.0f, u),
        floorVertex(h, h, u, u),
        floorVertex(h, -h, u, 0.0f),
    };
    state.floorIndices = {0, 1, 2, 0, 2, 3};

    // Contact-shadow quad (rewritten every frame along the sun direction).
    state.blobVertices.resize(4);
    for (fw::Vertex& v : state.blobVertices) {
        v.normal[0] = 0.0f; v.normal[1] = 1.0f; v.normal[2] = 0.0f;
        v.color[0] = 1.0f; v.color[1] = 1.0f; v.color[2] = 1.0f;
    }
    state.blobVertices[0].uv[0] = 0.0f; state.blobVertices[0].uv[1] = 0.0f;
    state.blobVertices[1].uv[0] = 0.0f; state.blobVertices[1].uv[1] = 1.0f;
    state.blobVertices[2].uv[0] = 1.0f; state.blobVertices[2].uv[1] = 1.0f;
    state.blobVertices[3].uv[0] = 1.0f; state.blobVertices[3].uv[1] = 0.0f;
    state.blobIndices = {0, 1, 2, 0, 2, 3};
}

void updateBlobShadow(AppState& state, const fw::Vec3& sun) {
    // Project the character's footprint slightly away from the sun; tilt the
    // ellipse along the shadow direction with a small height-dependent lift.
    float sx = -sun.x;
    float sz = -sun.z;
    const float horizontal = std::sqrt(sx * sx + sz * sz);
    if (horizontal < 1.0e-3f) {
        sx = 0.0f; sz = 1.0f;
    } else {
        sx /= horizontal; sz /= horizontal;
    }
    const float elevation = std::max(sun.y, 0.05f);
    const float stretch = std::clamp(0.95f / elevation, 1.0f, 1.9f);
    const float offset = std::clamp(0.22f * horizontal / elevation, 0.04f, 0.55f);
    const float halfLength = 0.56f * stretch;
    const float halfWidth = 0.43f;
    const float cx = sx * offset;
    const float cz = sz * offset;
    const float px = -sz;  // perpendicular in XZ
    const float pz = sx;
    const float y = 0.004f;

    auto setCorner = [&](int index, float along, float across) {
        fw::Vertex& v = state.blobVertices[index];
        v.position[0] = cx + sx * along * halfLength + px * across * halfWidth;
        v.position[1] = y;
        v.position[2] = cz + sz * along * halfLength + pz * across * halfWidth;
    };
    setCorner(0, -1.0f, -1.0f);
    setCorner(1, -1.0f, 1.0f);
    setCorner(2, 1.0f, 1.0f);
    setCorner(3, 1.0f, -1.0f);
}

// ---------------------------------------------------------------------------
// Model loading
// ---------------------------------------------------------------------------
bool loadModel(const std::filesystem::path& path, AppState& state, std::string& error) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        error = "cannot open " + path.string();
        return false;
    }

    FileHeader header = {};
    if (!readExact(file, &header, sizeof(header)) || std::memcmp(header.magic, "FISH2MDL", 8) != 0 ||
        header.version != 1) {
        error = "invalid model header";
        return false;
    }
    if (header.boneCount == 0 || header.boneCount > kMaxBones || header.materialCount != kMaterialCount ||
        header.frameCount == 0) {
        error = "unexpected model counts";
        return false;
    }

    state.boneCount = header.boneCount;
    state.frameCount = header.frameCount;
    state.triangleCount = header.triangleCount;
    state.animFps = header.fps > 0.0f ? header.fps : 24.0f;
    state.bones.resize(header.boneCount);

    for (uint32_t i = 0; i < header.boneCount; ++i) {
        FileBone fb = {};
        if (!readExact(file, &fb, sizeof(fb))) {
            error = "truncated bone table";
            return false;
        }
        Bone& bone = state.bones[i];
        bone.parent = fb.parent;
        std::memcpy(bone.restT, fb.restT, sizeof(bone.restT));
        bone.restR = quatNormalize({fb.restR[0], fb.restR[1], fb.restR[2], fb.restR[3]});
        std::memcpy(bone.restS, fb.restS, sizeof(bone.restS));
        std::memcpy(bone.invRestWorld.m, fb.invRestWorld, sizeof(bone.invRestWorld.m));
        bone.length = fb.length;
        char nameBuffer[41] = {};
        std::memcpy(nameBuffer, fb.name, 40);
        bone.name = nameBuffer;
    }

    for (uint32_t i = 0; i < header.materialCount; ++i) {
        FileMaterial fm = {};
        if (!readExact(file, &fm, sizeof(fm))) {
            error = "truncated material table";
            return false;
        }
    }

    // Read submeshes and merge by material (3 draw groups).
    for (uint32_t s = 0; s < header.submeshCount; ++s) {
        FileSubmesh fs = {};
        if (!readExact(file, &fs, sizeof(fs))) {
            error = "truncated submesh table";
            return false;
        }
        if (fs.materialIndex >= kMaterialCount) {
            error = "invalid material index";
            return false;
        }
        MaterialGroup& group = state.groups[fs.materialIndex];
        const uint32_t baseVertex = static_cast<uint32_t>(group.vertices.size());
        const size_t oldSize = group.vertices.size();
        group.vertices.resize(oldSize + fs.vertexCount);
        if (fs.vertexCount > 0 &&
            !readExact(file, group.vertices.data() + oldSize, static_cast<size_t>(fs.vertexCount) * sizeof(FileVertex))) {
            error = "truncated vertex data";
            return false;
        }
        std::vector<uint32_t> subIndices(fs.indexCount);
        if (fs.indexCount > 0 &&
            !readExact(file, subIndices.data(), static_cast<size_t>(fs.indexCount) * sizeof(uint32_t))) {
            error = "truncated index data";
            return false;
        }
        group.indices.reserve(group.indices.size() + fs.indexCount);
        for (uint32_t idx : subIndices) {
            group.indices.push_back(baseVertex + idx);
        }
    }

    for (uint32_t i = 0; i < state.boneCount; ++i) {
        const int32_t parent = state.bones[i].parent;
        if (parent >= static_cast<int32_t>(i)) {
            error = "bones are not in topological order";
            return false;
        }
    }

    state.animSamples.resize(static_cast<size_t>(header.frameCount) * header.boneCount);
    if (!readExact(file, state.animSamples.data(), state.animSamples.size() * sizeof(FilePose))) {
        error = "truncated animation samples";
        return false;
    }

    for (auto& group : state.groups) {
        group.skinned.resize(group.vertices.size());
    }
    return true;
}

// ---------------------------------------------------------------------------
// Animation: sampled jog action + procedural idle / hair / tail motion
// ---------------------------------------------------------------------------
int chainPhaseFor(const std::string& name) {
    if (name.rfind("hair_FR", 0) == 0) return 1;
    if (name.rfind("hair_FL", 0) == 0) return 4;
    if (name.rfind("hair_B", 0) == 0) {
        const char digit = name.size() > 6 ? name[6] : '0';
        return 7 + (digit - '0') * 3;
    }
    return 0;
}

float trailingSegment(const std::string& name) {
    const size_t pos = name.rfind('_');
    if (pos == std::string::npos || pos + 1 >= name.size()) {
        return 0.0f;
    }
    return static_cast<float>(name[pos + 1] - '0');
}

void sampleBasis(const AppState& state, float timeSeconds, std::vector<Basis>& outBasis) {
    const uint32_t n = state.boneCount;
    outBasis.assign(n, Basis{});

    if (state.animMode == kAnimJog && !state.animSamples.empty()) {
        const float framePosition = std::fmod(timeSeconds * state.animFps, static_cast<float>(state.frameCount));
        const float positive = framePosition < 0.0f ? framePosition + static_cast<float>(state.frameCount)
                                                    : framePosition;
        const uint32_t i0 = static_cast<uint32_t>(positive) % state.frameCount;
        const uint32_t i1 = (i0 + 1) % state.frameCount;
        const float alpha = positive - std::floor(positive);
        const FilePose* p0 = state.animSamples.data() + static_cast<size_t>(i0) * n;
        const FilePose* p1 = state.animSamples.data() + static_cast<size_t>(i1) * n;
        for (uint32_t b = 0; b < n; ++b) {
            Basis& basis = outBasis[b];
            for (int k = 0; k < 3; ++k) {
                basis.t[k] = p0[b].t[k] + (p1[b].t[k] - p0[b].t[k]) * alpha;
                basis.s[k] = p0[b].s[k] + (p1[b].s[k] - p0[b].s[k]) * alpha;
            }
            const Quat q0 = quatNormalize({p0[b].r[0], p0[b].r[1], p0[b].r[2], p0[b].r[3]});
            const Quat q1 = quatNormalize({p1[b].r[0], p1[b].r[1], p1[b].r[2], p1[b].r[3]});
            basis.r = quatSlerp(q0, q1, alpha);
        }
    }

    if (state.animMode == kAnimRest) {
        return;  // rest pose (A-pose)
    }

    const float t = state.sceneTime;
    const bool idle = state.animMode == kAnimIdle;

    for (uint32_t b = 0; b < n; ++b) {
        const std::string& name = state.bones[b].name;
        Basis& basis = outBasis[b];

        if (name.rfind("hair_", 0) == 0) {
            const float seg = trailingSegment(name);
            const float phase = static_cast<float>(chainPhaseFor(name)) * 0.9f;
            const float amp = (0.020f + 0.017f * seg) * (idle ? 1.0f : 1.35f);
            const float angleX = amp * std::sin(t * 2.15f - seg * 0.85f + phase) +
                                 amp * 0.4f * std::sin(t * 3.3f - seg * 1.1f);
            const float angleZ = amp * 0.55f * std::sin(t * 1.65f - seg * 0.6f + phase * 1.7f);
            const Quat sway = quatMul(quatAxisAngle(1.0f, 0.0f, 0.0f, angleX),
                                      quatAxisAngle(0.0f, 0.0f, 1.0f, angleZ));
            basis.r = quatMul(basis.r, sway);
        } else if (name.rfind("tail_", 0) == 0) {
            const float seg = trailingSegment(name);
            const float amp = 0.050f + 0.026f * seg;
            const float angleX = amp * std::sin(t * 2.0f - seg * 0.85f);
            const float angleZ = amp * 0.85f * std::sin(t * 1.35f - seg * 0.6f + 0.7f);
            const Quat sway = quatMul(quatAxisAngle(1.0f, 0.0f, 0.0f, angleX),
                                      quatAxisAngle(0.0f, 0.0f, 1.0f, angleZ));
            basis.r = quatMul(basis.r, sway);
        } else if (idle) {
            // Gentle idle on top of the rest pose (no root motion: feet stay planted).
            if (name == "chest" || name == "upper_chest") {
                const float breath = 0.017f * std::sin(t * 1.55f + (name == "chest" ? 0.0f : 0.35f));
                basis.r = quatMul(basis.r, quatAxisAngle(1.0f, 0.0f, 0.0f, breath));
            } else if (name == "spine") {
                basis.r = quatMul(basis.r, quatAxisAngle(0.0f, 0.0f, 1.0f, 0.022f * std::sin(t * 0.85f)));
            } else if (name == "neck") {
                basis.r = quatMul(basis.r, quatAxisAngle(0.0f, 0.0f, 1.0f, 0.030f * std::sin(t * 0.62f)));
            } else if (name == "head") {
                const Quat look = quatMul(quatAxisAngle(0.0f, 0.0f, 1.0f, 0.060f * std::sin(t * 0.62f)),
                                          quatAxisAngle(1.0f, 0.0f, 0.0f, 0.030f * std::sin(t * 0.83f + 1.1f)));
                basis.r = quatMul(basis.r, look);
            }
        }
    }
}

void computePose(AppState& state, const std::vector<Basis>& basis) {
    // Character stands on the checkerboard at the world origin.
    state.rootMatrix = fw::scaling(kCharScale) * blenderToWorldRotation();

    for (uint32_t b = 0; b < state.boneCount; ++b) {
        Bone& bone = state.bones[b];
        const fw::Mat4 restLocal = mat4FromTRS(bone.restT, bone.restR, bone.restS);
        const fw::Mat4 basisMatrix = mat4FromTRS(basis[b].t, quatNormalize(basis[b].r), basis[b].s);
        const fw::Mat4 local = restLocal * basisMatrix;
        bone.poseWorld = bone.parent >= 0 ? state.bones[bone.parent].poseWorld * local : local;
        bone.skin = bone.poseWorld * bone.invRestWorld;
    }
}

// ---------------------------------------------------------------------------
// CPU skinning + skeleton overlay geometry
// ---------------------------------------------------------------------------
void skinAllGroups(AppState& state) {
    const float* root = state.rootMatrix.m;
    for (int g = 0; g < kMaterialCount; ++g) {
        MaterialGroup& group = state.groups[g];
        const size_t count = group.vertices.size();
        for (size_t i = 0; i < count; ++i) {
            const FileVertex& v = group.vertices[i];
            float skinnedPos[3] = {0.0f, 0.0f, 0.0f};
            float skinnedNormal[3] = {0.0f, 0.0f, 0.0f};
            for (int k = 0; k < 4; ++k) {
                const float w = v.weights[k];
                if (w <= 0.0f) {
                    continue;
                }
                const uint32_t joint = v.joints[k];
                if (joint >= state.boneCount) {
                    continue;
                }
                const float* sm = state.bones[joint].skin.m;
                float p[3];
                float n[3];
                transformPoint(sm, v.pos, p);
                transformDir(sm, v.normal, n);
                skinnedPos[0] += p[0] * w;
                skinnedPos[1] += p[1] * w;
                skinnedPos[2] += p[2] * w;
                skinnedNormal[0] += n[0] * w;
                skinnedNormal[1] += n[1] * w;
                skinnedNormal[2] += n[2] * w;
            }
            float worldPos[3];
            float worldNormal[3];
            transformPoint(root, skinnedPos, worldPos);
            transformDir(root, skinnedNormal, worldNormal);
            const float lenSq = worldNormal[0] * worldNormal[0] + worldNormal[1] * worldNormal[1] +
                                worldNormal[2] * worldNormal[2];
            const float invLen = lenSq > 1.0e-12f ? 1.0f / std::sqrt(lenSq) : 0.0f;
            fw::Vertex& out = group.skinned[i];
            out.position[0] = worldPos[0];
            out.position[1] = worldPos[1];
            out.position[2] = worldPos[2];
            out.normal[0] = worldNormal[0] * invLen;
            out.normal[1] = worldNormal[1] * invLen;
            out.normal[2] = worldNormal[2] * invLen;
            out.color[0] = 1.0f;
            out.color[1] = 1.0f;
            out.color[2] = 1.0f;
            out.uv[0] = v.uv[0];
            out.uv[1] = 1.0f - v.uv[1];  // Blender UVs are bottom-up; WIC rows are top-down
        }
    }
}

void boneRegionColor(const std::string& name, float out[3]) {
    auto isArm = [&](const char* suffix) {
        return name == std::string("shoulder") + suffix || name == std::string("upper_arm") + suffix ||
               name == std::string("forearm") + suffix || name == std::string("hand") + suffix;
    };
    auto isLeg = [&](const char* suffix) {
        return name == std::string("thigh") + suffix || name == std::string("shin") + suffix ||
               name == std::string("foot") + suffix || name == std::string("toe") + suffix;
    };
    if (name.rfind("hair_", 0) == 0) {
        out[0] = 1.35f; out[1] = 0.42f; out[2] = 1.05f;   // pink
    } else if (name.rfind("tail_", 0) == 0) {
        out[0] = 0.78f; out[1] = 0.55f; out[2] = 1.55f;   // violet
    } else if (isArm(".L") || isArm(".R")) {
        out[0] = 0.35f; out[1] = 1.35f; out[2] = 0.65f;   // green
    } else if (isLeg(".L") || isLeg(".R")) {
        out[0] = 1.55f; out[1] = 0.85f; out[2] = 0.25f;   // amber
    } else {
        out[0] = 0.25f; out[1] = 1.15f; out[2] = 1.50f;   // cyan (spine chain)
    }
}

void appendOctahedron(std::vector<fw::Vertex>& vertices, std::vector<uint32_t>& indices, const float head[3],
                      const float dir[3], float length, float width, const float color[3]) {
    const float refX = std::fabs(dir[1]) < 0.9f ? 0.0f : 1.0f;
    const float refY = std::fabs(dir[1]) < 0.9f ? 1.0f : 0.0f;
    const float refZ = 0.0f;
    float ax = dir[1] * refZ - dir[2] * refY;
    float ay = dir[2] * refX - dir[0] * refZ;
    float az = dir[0] * refY - dir[1] * refX;
    const float alen = std::sqrt(ax * ax + ay * ay + az * az);
    const float invA = alen > 1.0e-6f ? 1.0f / alen : 0.0f;
    ax *= invA; ay *= invA; az *= invA;
    const float bx = dir[1] * az - dir[2] * ay;
    const float by = dir[2] * ax - dir[0] * az;
    const float bz = dir[0] * ay - dir[1] * ax;

    const float ringDistance = length * 0.20f;
    const float cx = head[0] + dir[0] * ringDistance;
    const float cy = head[1] + dir[1] * ringDistance;
    const float cz = head[2] + dir[2] * ringDistance;

    const uint32_t base = static_cast<uint32_t>(vertices.size());
    auto pushVertex = [&](float x, float y, float z, float shade) {
        fw::Vertex v = {};
        v.position[0] = x; v.position[1] = y; v.position[2] = z;
        v.normal[0] = 0.0f; v.normal[1] = 1.0f; v.normal[2] = 0.0f;
        v.color[0] = color[0] * shade;
        v.color[1] = color[1] * shade;
        v.color[2] = color[2] * shade;
        vertices.push_back(v);
    };
    pushVertex(head[0], head[1], head[2], 1.15f);
    pushVertex(head[0] + dir[0] * length, head[1] + dir[1] * length, head[2] + dir[2] * length, 1.15f);
    pushVertex(cx + ax * width, cy + ay * width, cz + az * width, 0.95f);
    pushVertex(cx + bx * width, cy + by * width, cz + bz * width, 0.75f);
    pushVertex(cx - ax * width, cy - ay * width, cz - az * width, 0.95f);
    pushVertex(cx - bx * width, cy - by * width, cz - bz * width, 0.75f);

    for (uint32_t r = 0; r < 4; ++r) {
        const uint32_t a = base + 2 + r;
        const uint32_t b = base + 2 + (r + 1) % 4;
        indices.push_back(base + 0);
        indices.push_back(a);
        indices.push_back(b);
        indices.push_back(base + 1);
        indices.push_back(b);
        indices.push_back(a);
    }
}

void buildSkeletonOverlay(AppState& state) {
    state.skeletonVertices.clear();
    state.skeletonIndices.clear();
    if (!state.skeletonVisible) {
        return;
    }
    const float* root = state.rootMatrix.m;
    const float jointColor[3] = {1.35f, 1.40f, 1.50f};
    for (uint32_t b = 0; b < state.boneCount; ++b) {
        const Bone& bone = state.bones[b];
        const float* pw = bone.poseWorld.m;
        float headB[3] = {pw[12], pw[13], pw[14]};
        float tailB[3] = {pw[12] + pw[4] * bone.length, pw[13] + pw[5] * bone.length, pw[14] + pw[6] * bone.length};
        float headW[3], tailW[3];
        transformPoint(root, headB, headW);
        transformPoint(root, tailB, tailW);
        float dir[3] = {tailW[0] - headW[0], tailW[1] - headW[1], tailW[2] - headW[2]};
        float len = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
        if (len > 1.0e-5f) {
            dir[0] /= len; dir[1] /= len; dir[2] /= len;
        } else {
            dir[0] = 0.0f; dir[1] = 1.0f; dir[2] = 0.0f;
            len = 0.01f;
        }
        float color[3];
        boneRegionColor(bone.name, color);
        if (bone.name.rfind("hair_", 0) == 0) {
            color[0] *= 0.92f; color[1] *= 0.92f; color[2] *= 0.92f;
        }
        const float widthScale = bone.name.rfind("hair_", 0) == 0 ? 0.075f : 0.115f;
        const float width = std::max(0.008f, len * widthScale) * kCharScale;
        appendOctahedron(state.skeletonVertices, state.skeletonIndices, headW, dir, len * kCharScale, width, color);

        float jointDir[3] = {0.0f, 1.0f, 0.0f};
        float jointHead[3] = {headW[0], headW[1] - 0.022f * kCharScale, headW[2]};
        appendOctahedron(state.skeletonVertices, state.skeletonIndices, jointHead, jointDir, 0.044f * kCharScale,
                         0.020f * kCharScale, jointColor);
    }
}

// ---------------------------------------------------------------------------
// HUD
// ---------------------------------------------------------------------------
const char* animModeName(int mode) {
    switch (mode) {
        case kAnimJog: return "动作 FISH2_posetest_jog (24fps)";
        case kAnimIdle: return "待机 Idle (程序化呼吸/摆尾/发丝)";
        default: return "绑定姿势 Rest (A-pose)";
    }
}

void updateHudLines(AppState& state) {
    const char* presetName = state.presetIndex >= 0 ? kPresets[state.presetIndex].name : "自定义";
    const float animDuration = state.frameCount > 0 ? static_cast<float>(state.frameCount) / state.animFps : 0.0f;
    const float animPos = animDuration > 0.0f ? std::fmod(state.animTime, animDuration) : 0.0f;
    if (state.animMode == kAnimJog) {
        std::snprintf(state.infoLine, sizeof(state.infoLine),
                      "%u tris · %u 骨骼 · PBR GGX 金属度/粗糙度 + 法线贴图 · %s %.1fs/%.1fs%s",
                      state.triangleCount, state.boneCount, animModeName(state.animMode), animPos, animDuration,
                      state.playing ? "" : " (暂停)");
    } else {
        std::snprintf(state.infoLine, sizeof(state.infoLine),
                      "%u tris · %u 骨骼 · PBR GGX 金属度/粗糙度 + 法线贴图 · %s%s",
                      state.triangleCount, state.boneCount, animModeName(state.animMode),
                      state.playing ? "" : " (暂停)");
    }
    std::snprintf(state.statusLine, sizeof(state.statusLine),
                  "预设 %s · 太阳 %.0f°/%.0f° · 曝光 %.2f · 棋盘地面 240 m · 骨架%s",
                  presetName, state.sunElevation * 180.0f / kPi, state.sunAzimuth * 180.0f / kPi, state.exposure,
                  state.skeletonVisible ? "显示" : "隐藏");
}

}  // namespace

// ---------------------------------------------------------------------------
// App entry points
// ---------------------------------------------------------------------------
FW_APP_EXPORT const fw::AppInfo* fwAppInfo() {
    static const fw::AppInfo info = {"Whale Girl PBR Stage", FW_APP_ABI_VERSION};
    return &info;
}

FW_APP_EXPORT bool fwAppInit(const fw::EngineApi* api, void** outState) {
    if (api == nullptr || outState == nullptr || api->abiVersion != FW_APP_ABI_VERSION) {
        return false;
    }

    auto state = std::make_unique<AppState>();
    state->api = api;

    const char* assetDir = api->getAssetDirectory != nullptr ? api->getAssetDirectory(api->user) : nullptr;
    if (assetDir == nullptr) {
        return false;
    }
    const std::filesystem::path assetRoot(assetDir);

    std::string error;
    if (!loadModel(assetRoot / "whale_girl" / "fish2.model", *state, error)) {
        if (api->logMessage != nullptr) {
            const std::string message = "Failed to load whale girl model: " + error;
            api->logMessage(api->user, fw::LogLevel::Error, message.c_str());
        }
        return false;
    }

    auto loadMaterial = [&](int index) -> bool {
        static const char* kNames[kMaterialCount] = {"body", "outfit", "parts"};
        char basePath[96];
        char auxPath[96];
        std::snprintf(basePath, sizeof(basePath), "whale_girl/whale_%s_base.png", kNames[index]);
        std::snprintf(auxPath, sizeof(auxPath), "whale_girl/whale_%s_aux.png", kNames[index]);
        const uint32_t base = api->loadTexture(api->user, basePath, fw::TEXTURE_SRGB | fw::TEXTURE_CLAMP);
        const uint32_t aux = api->loadTexture(api->user, auxPath, fw::TEXTURE_CLAMP);
        if (base == 0 || aux == 0 || api->attachAuxTexture == nullptr) {
            return false;
        }
        state->groups[index].textureId = api->attachAuxTexture(api->user, base, aux);
        return state->groups[index].textureId != 0;
    };
    for (int i = 0; i < kMaterialCount; ++i) {
        if (!loadMaterial(i)) {
            if (api->logMessage != nullptr) {
                api->logMessage(api->user, fw::LogLevel::Error, "Failed to load whale girl PBR textures.");
            }
            return false;
        }
    }

    // Backdrop: repeating checkerboard PBR texture pair, gradient sky, blob shadow.
    {
        const uint32_t checkerBase = api->loadTexture(api->user, "whale_girl/checker_base.png", fw::TEXTURE_SRGB);
        const uint32_t checkerAux = api->loadTexture(api->user, "whale_girl/checker_aux.png", 0);
        state->skyTexture = api->loadTexture(api->user, "whale_girl/studio_sky.png",
                                             fw::TEXTURE_SRGB | fw::TEXTURE_CLAMP);
        state->shadowTexture = api->loadTexture(api->user, "whale_girl/shadow_blob.png", fw::TEXTURE_CLAMP);
        if (checkerBase == 0 || checkerAux == 0 || state->skyTexture == 0 || state->shadowTexture == 0 ||
            api->attachAuxTexture == nullptr) {
            if (api->logMessage != nullptr) {
                api->logMessage(api->user, fw::LogLevel::Error, "Failed to load whale girl backdrop textures.");
            }
            return false;
        }
        state->checkerTexture = api->attachAuxTexture(api->user, checkerBase, checkerAux);
    }
    buildBackdropGeometry(*state);

    resetScene(*state);
    // Optional debugging overrides (used by capture scripts / smoke tests).
    if (const char* mode = std::getenv("WG_MODE")) {
        state->animMode = std::clamp(static_cast<int>(std::atoi(mode)), 0, 2);
    }
    if (const char* skel = std::getenv("WG_SKEL")) {
        state->skeletonVisible = std::atoi(skel) != 0;
    }
    if (const char* yaw = std::getenv("WG_YAW")) {
        state->yaw = static_cast<float>(std::atof(yaw));
    }
    if (const char* pitch = std::getenv("WG_PITCH")) {
        state->pitch = static_cast<float>(std::atof(pitch));
    }
    if (const char* dist = std::getenv("WG_DIST")) {
        state->distance = static_cast<float>(std::atof(dist));
    }
    if (const char* preset = std::getenv("WG_PRESET")) {
        applyPreset(*state, std::clamp(std::atoi(preset), 0, kPresetCount - 1));
    }
    if (const char* tval = std::getenv("WG_TIME")) {
        state->animTime = static_cast<float>(std::atof(tval));
        state->sceneTime = static_cast<float>(std::atof(tval));
    }
    if (const char* pause = std::getenv("WG_PAUSE")) {
        state->playing = std::atoi(pause) == 0;
    }
    updateHudLines(*state);

    if (api->setWindowTitle != nullptr) {
        api->setWindowTitle(api->user, "大肥鱼 · 鲸鱼女孩 PBR 渲染演示");
    }
    if (api->logMessage != nullptr) {
        char message[320];
        std::snprintf(message, sizeof(message),
                      "Whale Girl PBR stage initialized: %u tris, %u bones, %u anim frames @ %.0f fps; checker stage %u.",
                      state->triangleCount, state->boneCount, state->frameCount, state->animFps,
                      state->checkerTexture);
        api->logMessage(api->user, fw::LogLevel::Info, message);
    }

    *outState = state.release();
    return true;
}

FW_APP_EXPORT void fwAppFrame(void* opaqueState, const fw::FrameInfo* info, fw::FrameOutput* output) {
    auto* state = static_cast<AppState*>(opaqueState);
    if (state == nullptr || info == nullptr || output == nullptr) {
        return;
    }

    const float dt = std::min(info->deltaTime, 0.1f);
    state->sceneTime += dt;
    const fw::Input& input = info->input;

    // --- Input: animation modes / toggles / lighting preset ---------------
    if (input.keyPressed['1'] != 0) {
        state->animMode = kAnimJog;
        state->playing = true;
    }
    if (input.keyPressed['2'] != 0) {
        state->animMode = kAnimIdle;
        state->playing = true;
    }
    if (input.keyPressed['3'] != 0) {
        state->animMode = kAnimRest;
    }
    if (input.keyPressed[VK_SPACE] != 0) {
        state->playing = !state->playing;
    }
    if (input.keyPressed['K'] != 0) {
        state->skeletonVisible = !state->skeletonVisible;
    }
    if (input.keyPressed['O'] != 0) {
        state->autoOrbit = !state->autoOrbit;
    }
    if (input.keyPressed['R'] != 0) {
        resetScene(*state);
    }
    for (int i = 0; i < kPresetCount; ++i) {
        if (input.keyPressed['4' + i] != 0) {
            applyPreset(*state, i);
        }
    }
    if (input.keyPressed[VK_OEM_4] != 0) {
        state->exposure = std::clamp(state->exposure - 0.10f, 0.50f, 2.00f);
        state->presetIndex = -1;
    }
    if (input.keyPressed[VK_OEM_6] != 0) {
        state->exposure = std::clamp(state->exposure + 0.10f, 0.50f, 2.00f);
        state->presetIndex = -1;
    }

    // Arrow keys steer the sun.
    const int sunDelta = (input.keys[VK_UP] != 0 ? 1 : 0) - (input.keys[VK_DOWN] != 0 ? 1 : 0);
    const int azimuthDelta = (input.keys[VK_RIGHT] != 0 ? 1 : 0) - (input.keys[VK_LEFT] != 0 ? 1 : 0);
    if (sunDelta != 0) {
        state->sunElevation = std::clamp(state->sunElevation + static_cast<float>(sunDelta) * dt * 0.35f,
                                         kSunElevationMin, kSunElevationMax);
        state->presetIndex = -1;
    }
    if (azimuthDelta != 0) {
        state->sunAzimuth += static_cast<float>(azimuthDelta) * dt * 0.35f;
        state->presetIndex = -1;
    }

    // --- Camera orbit / zoom around the character ---------------------------
    if (input.mouseButtons[0] != 0) {
        if (!state->dragging) {
            state->dragging = true;
            state->lastMouseX = input.mouseX;
            state->lastMouseY = input.mouseY;
        }
        state->yaw -= (input.mouseX - state->lastMouseX) * 0.005f;
        state->pitch = std::clamp(state->pitch + (input.mouseY - state->lastMouseY) * 0.004f, -0.30f, 1.15f);
        state->lastMouseX = input.mouseX;
        state->lastMouseY = input.mouseY;
    } else {
        state->dragging = false;
    }
    if (input.scrollDelta != 0.0f) {
        state->distance = std::clamp(state->distance * std::exp(-input.scrollDelta * 0.12f), 1.15f, 12.0f);
    }
    if (state->autoOrbit && !state->dragging) {
        state->yaw += dt * 0.16f;
    }

    // --- Animation time / pose / skinning / skeleton ------------------------
    if (state->playing) {
        state->animTime += dt;
    }
    static thread_local std::vector<Basis> basis;
    sampleBasis(*state, state->animTime, basis);
    computePose(*state, basis);
    skinAllGroups(*state);
    buildSkeletonOverlay(*state);

    const fw::Vec3 sun = sunDirection(state->sunElevation, state->sunAzimuth);
    updateBlobShadow(*state, sun);

    // --- Camera --------------------------------------------------------------
    const fw::Vec3 target = {0.0f, kCharHeight * 0.54f, 0.0f};
    const float cosPitch = std::cos(state->pitch);
    const fw::Vec3 eye = {
        target.x + state->distance * cosPitch * std::sin(state->yaw),
        std::max(target.y + state->distance * std::sin(state->pitch), kMinEyeHeight),
        target.z + state->distance * cosPitch * std::cos(state->yaw),
    };
    const fw::Mat4 view = fw::lookAt(eye, target, {0.0f, 1.0f, 0.0f});
    const float aspect = info->height > 0 ? static_cast<float>(info->width) / static_cast<float>(info->height) : 1.0f;
    const fw::Mat4 projection = fw::perspective(fw::radians(50.0f), aspect, 0.05f, 800.0f);
    const fw::Mat4 viewProj = projection * view;
    updateHudLines(*state);

    // --- Frame output: ordinary daylight lighting ----------------------------
    output->meshCount = 0;
    output->labelCount = 0;
    output->overlayCount = 0;
    output->clearColor[0] = 0.42f;
    output->clearColor[1] = 0.60f;
    output->clearColor[2] = 0.82f;
    output->clearColor[3] = 1.0f;
    output->skyTextureId = state->skyTexture;
    std::memcpy(output->viewProj, viewProj.data(), sizeof(output->viewProj));
    output->cameraPosition[0] = eye.x;
    output->cameraPosition[1] = eye.y;
    output->cameraPosition[2] = eye.z;
    output->time = state->sceneTime;

    output->lightPosition[0] = eye.x + sun.x * 500000.0f;
    output->lightPosition[1] = eye.y + sun.y * 500000.0f;
    output->lightPosition[2] = eye.z + sun.z * 500000.0f;
    output->lightIntensity = 1.0f;
    output->lightColor[0] = 1.0f;
    output->lightColor[1] = 1.0f;
    output->lightColor[2] = 1.0f;
    output->exposure = state->exposure;
    output->ambientColor[0] = 0.020f;
    output->ambientColor[1] = 0.030f;
    output->ambientColor[2] = 0.050f;
    // output->cloud.enabled stays 0: no volumetric cloud pass in this scene.

    // Hemispheric PBR environment: daylight sky above, checker-floor bounce below.
    const float sunStrength = 0.45f + 0.55f * std::clamp(std::sin(state->sunElevation), 0.0f, 1.0f);
    const float warm = 1.0f - std::clamp(state->sunElevation / 0.5f, 0.0f, 1.0f);
    output->pbrSkyAmbient[0] = (0.16f + 0.20f * warm) * sunStrength;
    output->pbrSkyAmbient[1] = (0.28f - 0.04f * warm) * sunStrength;
    output->pbrSkyAmbient[2] = (0.52f - 0.18f * warm) * sunStrength;
    output->pbrGroundAmbient[0] = (0.44f + 0.12f * warm) * sunStrength;
    output->pbrGroundAmbient[1] = (0.46f - 0.02f * warm) * sunStrength;
    output->pbrGroundAmbient[2] = (0.50f - 0.14f * warm) * sunStrength;

    // Sky pass grade: neutral daylight, warming toward peach/slate at low sun.
    const float warmSky = 1.0f - std::clamp((state->sunElevation - 0.05f) / 0.55f, 0.0f, 1.0f);
    output->skyTint[0] = 1.0f + 0.50f * warmSky;
    output->skyTint[1] = 1.0f - 0.38f * warmSky;
    output->skyTint[2] = 1.0f - 0.55f * warmSky;

    const fw::Mat4 identity = fw::Mat4::identity();

    // --- Checkerboard floor (PBR, 1 quad) ------------------------------------
    {
        fw::MeshDraw& mesh = output->meshes[output->meshCount++];
        mesh.vertices = state->floorVertices.data();
        mesh.vertexCount = static_cast<uint32_t>(state->floorVertices.size());
        mesh.indices = state->floorIndices.data();
        mesh.indexCount = static_cast<uint32_t>(state->floorIndices.size());
        std::memcpy(mesh.model, identity.m, sizeof(mesh.model));
        mesh.textureId = state->checkerTexture;
        mesh.materialFlags = fw::MATERIAL_PBR;
        mesh.baseColor[0] = 1.0f;
        mesh.baseColor[1] = 1.0f;
        mesh.baseColor[2] = 1.0f;
        mesh.baseColor[3] = 1.0f;
        mesh.specular = 1.0f;
        mesh.emissive = 1.0f;
        mesh.roughness = 1.0f;  // texture alpha roughness as-is
        mesh.metallic = 1.0f;   // texture alpha metallic (0) as-is
    }

    // --- Character meshes (3 PBR draws) --------------------------------------
    for (int g = 0; g < kMaterialCount; ++g) {
        const MaterialGroup& group = state->groups[g];
        if (group.vertices.empty() || group.indices.empty()) {
            continue;
        }
        fw::MeshDraw& mesh = output->meshes[output->meshCount++];
        mesh.vertices = group.skinned.data();
        mesh.vertexCount = static_cast<uint32_t>(group.vertices.size());
        mesh.indices = group.indices.data();
        mesh.indexCount = static_cast<uint32_t>(group.indices.size());
        std::memcpy(mesh.model, identity.m, sizeof(mesh.model));
        mesh.textureId = group.textureId;
        mesh.materialFlags = fw::MATERIAL_PBR;
        mesh.baseColor[0] = 1.0f;
        mesh.baseColor[1] = 1.0f;
        mesh.baseColor[2] = 1.0f;
        mesh.baseColor[3] = 1.0f;
        mesh.specular = 1.0f;
        mesh.emissive = 1.0f;
        mesh.roughness = 1.0f;  // multiplier on texture roughness (alpha)
        mesh.metallic = 1.0f;   // multiplier on texture metallic (alpha)
    }

    // --- Soft blob contact shadow (unlit black quad, alpha blended) ----------
    {
        fw::MeshDraw& mesh = output->meshes[output->meshCount++];
        mesh.vertices = state->blobVertices.data();
        mesh.vertexCount = static_cast<uint32_t>(state->blobVertices.size());
        mesh.indices = state->blobIndices.data();
        mesh.indexCount = static_cast<uint32_t>(state->blobIndices.size());
        std::memcpy(mesh.model, identity.m, sizeof(mesh.model));
        mesh.textureId = state->shadowTexture;
        mesh.materialFlags = fw::MATERIAL_UNLIT | fw::MATERIAL_TRANSPARENT;
        mesh.baseColor[0] = 0.0f;
        mesh.baseColor[1] = 0.0f;
        mesh.baseColor[2] = 0.0f;
        // Low sun -> longer shadow, so soften it a little for balanced contact.
        mesh.baseColor[3] = 0.42f + 0.30f * std::clamp(sun.y * 2.0f, 0.0f, 1.0f);
        mesh.emissive = 1.0f;
    }

    // --- Skeleton overlay (unlit, drawn through the character) ---------------
    if (state->skeletonVisible && !state->skeletonVertices.empty() && output->meshCount < FW_MAX_MESHES_PER_FRAME) {
        fw::MeshDraw& mesh = output->meshes[output->meshCount++];
        mesh.vertices = state->skeletonVertices.data();
        mesh.vertexCount = static_cast<uint32_t>(state->skeletonVertices.size());
        mesh.indices = state->skeletonIndices.data();
        mesh.indexCount = static_cast<uint32_t>(state->skeletonIndices.size());
        std::memcpy(mesh.model, identity.m, sizeof(mesh.model));
        mesh.textureId = 0;  // white texture
        mesh.materialFlags = fw::MATERIAL_UNLIT | fw::MATERIAL_OVERLAY;
        mesh.baseColor[0] = 1.0f;
        mesh.baseColor[1] = 1.0f;
        mesh.baseColor[2] = 1.0f;
        mesh.baseColor[3] = 0.82f;
        mesh.emissive = 1.0f;
    }

    // --- Bone labels (when skeleton is shown) --------------------------------
    if (state->skeletonVisible) {
        struct BoneLabel {
            const char* bone;
            const char* text;
            float color[4];
        };
        static const BoneLabel kLabels[] = {
            {"head", "头 head", {0.35f, 0.95f, 1.0f, 1.0f}},
            {"chest", "胸 chest", {0.35f, 0.95f, 1.0f, 1.0f}},
            {"hips", "腰 hips", {0.35f, 0.95f, 1.0f, 1.0f}},
            {"hand.L", "左手 hand.L", {0.45f, 1.0f, 0.55f, 1.0f}},
            {"hand.R", "右手 hand.R", {0.45f, 1.0f, 0.55f, 1.0f}},
            {"foot.L", "左脚 foot.L", {1.0f, 0.72f, 0.30f, 1.0f}},
            {"foot.R", "右脚 foot.R", {1.0f, 0.72f, 0.30f, 1.0f}},
            {"tail_2", "鱼尾 tail_2", {0.78f, 0.62f, 1.0f, 1.0f}},
        };
        for (const BoneLabel& label : kLabels) {
            if (output->labelCount >= FW_MAX_LABELS_PER_FRAME) {
                break;
            }
            for (const Bone& bone : state->bones) {
                if (bone.name == label.bone) {
                    float headB[3] = {bone.poseWorld.m[12], bone.poseWorld.m[13], bone.poseWorld.m[14]};
                    float headW[3];
                    transformPoint(state->rootMatrix.m, headB, headW);
                    fw::LabelDraw& draw = output->labels[output->labelCount++];
                    draw.position[0] = headW[0];
                    draw.position[1] = headW[1] + 0.02f;
                    draw.position[2] = headW[2];
                    std::memcpy(draw.color, label.color, sizeof(draw.color));
                    draw.sizePx = 14.0f;
                    draw.text = label.text;
                    break;
                }
            }
        }
    }

    // --- HUD overlays --------------------------------------------------------
    auto addOverlay = [&](const char* text, float x, float y, float sizePx, float r, float g, float b, float a) {
        if (output->overlayCount >= FW_MAX_OVERLAYS_PER_FRAME) {
            return;
        }
        fw::OverlayText& overlay = output->overlays[output->overlayCount++];
        overlay.text = text;
        overlay.x = x;
        overlay.y = y;
        overlay.sizePx = sizePx;
        overlay.color[0] = r;
        overlay.color[1] = g;
        overlay.color[2] = b;
        overlay.color[3] = a;
    };

    const char* titleText = "大肥鱼 · 鲸鱼女孩   PBR 渲染演示";
    addOverlay(titleText, 0.0265f, 0.0300f, 25.0f, 0.01f, 0.02f, 0.03f, 0.86f);
    addOverlay(titleText, 0.0250f, 0.0280f, 25.0f, 1.0f, 0.94f, 0.78f, 1.0f);

    addOverlay(state->infoLine, 0.0265f, 0.0840f, 15.5f, 0.01f, 0.02f, 0.03f, 0.86f);
    addOverlay(state->infoLine, 0.0250f, 0.0820f, 15.5f, 1.0f, 1.0f, 1.0f, 1.0f);

    addOverlay(state->statusLine, 0.0265f, 0.1180f, 12.5f, 0.01f, 0.02f, 0.03f, 0.86f);
    addOverlay(state->statusLine, 0.0250f, 0.1160f, 12.5f, 0.93f, 0.96f, 1.0f, 0.95f);

    const char* controlsText =
        "1 动作 · 2 待机 · 3 绑定姿势 · K 骨架 · Space 暂停 · 4-7 光照预设 · 方向键 太阳 · [ ] 曝光 · "
        "拖拽 环绕 · 滚轮 缩放 · O 自动环绕 · R 重置";
    addOverlay(controlsText, 0.0266f, 0.9270f, 11.5f, 0.01f, 0.02f, 0.03f, 0.86f);
    addOverlay(controlsText, 0.0250f, 0.9250f, 11.5f, 0.94f, 0.96f, 0.99f, 0.95f);

    const char* creditText =
        "Model 大肥鱼 v2 © azwosile/DeepSeek-whale-girl-3D (CC BY-NC-SA 4.0, non-commercial) · "
        "PBR GGX · 棋盘地面/天空为程序化生成";
    addOverlay(creditText, 0.0266f, 0.9570f, 10.5f, 0.01f, 0.02f, 0.03f, 0.86f);
    addOverlay(creditText, 0.0250f, 0.9550f, 10.5f, 0.82f, 0.88f, 0.93f, 0.95f);
}

FW_APP_EXPORT void fwAppShutdown(void* opaqueState) {
    auto* state = static_cast<AppState*>(opaqueState);
    if (state != nullptr) {
        if (state->api != nullptr && state->api->logMessage != nullptr) {
            state->api->logMessage(state->api->user, fw::LogLevel::Info, "Whale Girl PBR stage shutting down.");
        }
        delete state;
    }
}
