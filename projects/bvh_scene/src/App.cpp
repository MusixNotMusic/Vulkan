// BVH Ray-Traced Gallery: a complex, multi-object, multi-light ray-traced
// interior rendered by a camera-facing full-screen quad using
// MATERIAL_PBR_BVH_SCENE in shaders/scene.frag.
//
// On startup this module builds the entire scene procedurally on the CPU:
//   * ~130 primitives (spheres, axis-aligned boxes, capped cylinders and
//     triangles for faceted gems) arranged in an art-gallery room: a central
//     chrome sphere, glass spheres/cube with glowing cores, stacked cubes,
//     octahedron crystal, gold spire, rose-gold icosahedron, disc stacks,
//     a halo of hanging spheres and floor props.
//   * 30+ materials (checkerboard glossy floor, paneled blue walls, ceiling
//     tile grid, polished metals, glass with Fresnel refraction, matte
//     plastics) and 6 explicit light sources (ceiling area light, two glowing
//     wall windows, three hanging orb lights).
//   * A SAH (surface area heuristic) BVH is built over the primitives and the
//     BVH nodes + primitives + materials + lights are packed into a 128x128
//     dynamic RGBA8 data texture (16-bit quantized node AABBs and float32
//     records) traversed by shaders/scene.frag.
//
// Controls:
//   drag / wheel   orbit / zoom            WASD / Shift  pan / fast pan
//   1 / 2 / 3      lighting presets (warm gallery / neon night / cool daylight)
//   T              cycle lighting preset   M  render mode (full BVH / direct
//                  lighting + soft shadows / brute-force traversal without BVH)
//   G              cycle supersampling (1x / 2x / 4x)
//   Q              cycle shadow quality (performance / balanced / quality)
//   V              cycle accelerator (SAH BVH / DDA grid / Octree / VDB / SDF)
//   Space          pause pulsing orb lights
//   O auto orbit   R reset                [ ] exposure
// Debug env vars: BVH_LIGHT(0..2), BVH_RENDER(0..2), BVH_AA(1..4), BVH_QUALITY(0..2),
// BVH_ACCEL(0..4), BVH_YAW, BVH_PITCH, BVH_DIST, BVH_EXPO, BVH_PANX, BVH_PANZ,
// BVH_TIME, BVH_PAUSE.

#include "framework/AppApi.h"
#include "framework/Math.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr float kPi = 3.14159265358979323846f;
// Data texture is 256x256 so the existing BVH scene region keeps its offsets
// and the selected comparison accelerator is packed after kAccelTex.
constexpr int kTexW = 256;
constexpr int kTexH = 256;

// Packed data layout (float32 = 1 texel, node records = 4 texels / 16 bytes).
constexpr int kNodeTex = 8;
constexpr int kMaxNodes = 512;
constexpr int kPrimTex = kNodeTex + kMaxNodes * 4;  // 2056
constexpr int kMaxPrims = 256;
constexpr int kMatTex = kPrimTex + kMaxPrims * 5;   // 3336
constexpr int kMaxMats = 40;
constexpr int kLightTex = kMatTex + kMaxMats * 6;   // 3576
constexpr int kMaxLights = 8;
constexpr float kBvhQMin = -8.0f;
constexpr float kBvhQStep = 16.0f / 65535.0f;
constexpr uint16_t kPrimFlagTransparent = 1u << 9;
constexpr uint16_t kPrimFlagEmissive = 1u << 10;

// Comparison accelerator region (selected mode is packed here on demand).
constexpr int kAccelTex = 4096;
constexpr int kAccelRegionTexels = kTexW * kTexH - kAccelTex;
constexpr int kAccelRegionBytes = kAccelRegionTexels * 4;
constexpr float kWorldMin[3] = {-6.8f, -0.25f, -6.8f};
constexpr float kWorldMax[3] = {6.8f, 5.45f, 6.8f};

constexpr int kDdaNx = 24;
constexpr int kDdaNy = 12;
constexpr int kDdaNz = 24;
constexpr int kDdaCells = kDdaNx * kDdaNy * kDdaNz;
constexpr int kDdaCellTex = 16;
constexpr int kDdaPrimTex = kDdaCellTex + kDdaCells;

constexpr int kOctNodeTex = 16;
constexpr int kOctMaxNodes = 512;
constexpr int kOctPrimTex = kOctNodeTex + kOctMaxNodes * 4;

constexpr int kVdbNx = 32;
constexpr int kVdbNy = 16;
constexpr int kVdbNz = 32;
constexpr int kVdbRootX = 8;
constexpr int kVdbRootY = 4;
constexpr int kVdbRootZ = 8;
constexpr int kVdbRootTex = 16;
constexpr int kVdbLeafTex = kVdbRootTex + kVdbRootX * kVdbRootY * kVdbRootZ;

constexpr int kSdfNx = 32;
constexpr int kSdfNy = 16;
constexpr int kSdfNz = 32;
constexpr int kSdfAtlasTex = 256;
constexpr int kSdfAtlasHeight = 64;
constexpr float kSdfMaxDist = 1.0f;
constexpr float kSdfCellX = (kWorldMax[0] - kWorldMin[0]) / static_cast<float>(kSdfNx);
constexpr float kSdfCellY = (kWorldMax[1] - kWorldMin[1]) / static_cast<float>(kSdfNy);
constexpr float kSdfCellZ = (kWorldMax[2] - kWorldMin[2]) / static_cast<float>(kSdfNz);
// Primitive dilation used only while sampling the coarse SDF grid: expanding
// thin/small primitives so every one of them contains at least one voxel
// centre guarantees a zero crossing for sub-voxel halo spheres and trims.
// Exact ray tests during refinement still hit the true primitive surfaces.
constexpr float kSdfDilateSphere = 0.37f;   // > half voxel diagonal (~0.349)
constexpr float kSdfDilateCylR = 0.32f;     // > half xz cell diagonal (~0.301)
constexpr float kSdfDilateHalfX = 0.223f;   // > half cell x
constexpr float kSdfDilateHalfY = 0.187f;   // > half cell y
constexpr float kSdfDilateHalfZ = 0.223f;   // > half cell z

constexpr float kFovYDeg = 46.0f;
constexpr float kMinDistance = 1.8f;
constexpr float kMaxDistance = 6.0f;
constexpr float kMaxPan = 1.2f;
constexpr float kTargetY = 1.45f;

struct V3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float dot3(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross3(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float length3(V3 a) { return std::sqrt(dot3(a, a)); }
V3 normalize3(V3 a) {
    const float l = length3(a);
    return l > 1.0e-8f ? V3{a.x / l, a.y / l, a.z / l} : V3{0.0f, 0.0f, 0.0f};
}

struct Material {
    float albedo[3] = {0.8f, 0.8f, 0.8f};
    float roughness = 0.5f;
    float metallic = 0.0f;
    float transmission = 0.0f;
    float emission[3] = {0.0f, 0.0f, 0.0f};
    float ior = 1.0f;
    float pattern = 0.0f;
    float pulse = 0.0f;
};

struct Prim {
    int type = 0;  // 0 sphere, 1 box, 2 Y cylinder, 3 triangle
    int mat = 0;
    float g[9] = {};
    float bmin[3] = {};
    float bmax[3] = {};
    float centroid[3] = {};
};

struct Light {
    int type = 0;  // 0 sphere, 1 rectangle (center +/- A +/- B)
    float center[3] = {};
    float a[3] = {};
    float b[3] = {};
    float color[3] = {1.0f, 1.0f, 1.0f};
};

struct BvhNode {
    float bmin[3] = {};
    float bmax[3] = {};
    int c0 = 0;
    int c1 = 0;
    bool leaf = false;
};

struct CameraBlocker {
    float center[3] = {};
    float radius = 0.0f;
};

struct SceneData {
    std::vector<Prim> prims;
    std::vector<Material> mats;
    std::vector<Light> lights;
    std::vector<CameraBlocker> cameraBlockers;  // closed mesh groups (gems) for orbit camera collision
    int mCeilEmit = -1;
    int mBackEmit = -1;
    int mLeftEmit = -1;
    int mOrbAEmit = -1;
    int mOrbBEmit = -1;
    int mOrbCEmit = -1;
    int mCoreEmit = -1;
};

struct LightPreset {
    const char* name;
    float exposure;
    float skyAmbient[3];
    float groundAmbient[3];
    float ceiling[3];
    float backWindow[3];
    float leftWindow[3];
    float orbA[3];
    float orbB[3];
    float orbC[3];
    float core[3];
};

constexpr LightPreset kLightingPresets[] = {
    {"暖光画廊", 0.98f, {0.045f, 0.060f, 0.095f}, {0.032f, 0.028f, 0.026f},
     {3.00f, 2.70f, 2.25f}, {0.38f, 0.90f, 1.75f}, {2.45f, 1.05f, 0.28f},
     {4.60f, 2.20f, 0.55f}, {0.25f, 2.40f, 4.20f}, {3.80f, 0.35f, 2.40f},
     {3.20f, 0.80f, 0.45f}},
    {"霓虹夜展", 1.08f, {0.040f, 0.028f, 0.100f}, {0.040f, 0.020f, 0.045f},
     {0.80f, 0.45f, 1.10f}, {0.22f, 1.50f, 2.60f}, {2.70f, 0.40f, 1.80f},
     {5.20f, 1.40f, 0.35f}, {0.18f, 3.40f, 4.80f}, {4.80f, 0.35f, 3.60f},
     {4.50f, 0.50f, 1.80f}},
    {"冷白日光", 0.92f, {0.100f, 0.120f, 0.150f}, {0.065f, 0.070f, 0.078f},
     {3.60f, 3.75f, 4.05f}, {1.65f, 2.25f, 3.05f}, {2.50f, 2.10f, 1.45f},
     {3.40f, 2.90f, 2.00f}, {1.60f, 2.80f, 3.70f}, {3.20f, 2.10f, 3.10f},
     {3.00f, 2.20f, 1.80f}},
};
constexpr int kLightingCount = static_cast<int>(sizeof(kLightingPresets) / sizeof(kLightingPresets[0]));

int addMaterial(SceneData& s, float r, float g, float b, float roughness, float metallic, float transmission,
                float ior, float pattern, float pulse, float er = 0.0f, float eg = 0.0f, float eb = 0.0f) {
    Material m;
    m.albedo[0] = r;
    m.albedo[1] = g;
    m.albedo[2] = b;
    m.roughness = roughness;
    m.metallic = metallic;
    m.transmission = transmission;
    m.emission[0] = er;
    m.emission[1] = eg;
    m.emission[2] = eb;
    m.ior = ior;
    m.pattern = pattern;
    m.pulse = pulse;
    s.mats.push_back(m);
    return static_cast<int>(s.mats.size()) - 1;
}

void computeBounds(Prim& p) {
    if (p.type == 0) {
        const float r = p.g[3];
        for (int k = 0; k < 3; ++k) {
            p.bmin[k] = p.g[k] - r;
            p.bmax[k] = p.g[k] + r;
        }
    } else if (p.type == 1) {
        for (int k = 0; k < 3; ++k) {
            p.bmin[k] = std::min(p.g[k], p.g[k + 3]);
            p.bmax[k] = std::max(p.g[k], p.g[k + 3]);
        }
    } else if (p.type == 2) {
        const float cx = p.g[0];
        const float cz = p.g[1];
        const float r = p.g[4];
        p.bmin[0] = cx - r;
        p.bmax[0] = cx + r;
        p.bmin[1] = std::min(p.g[2], p.g[3]);
        p.bmax[1] = std::max(p.g[2], p.g[3]);
        p.bmin[2] = cz - r;
        p.bmax[2] = cz + r;
    } else {
        for (int k = 0; k < 3; ++k) {
            p.bmin[k] = std::min(p.g[k], std::min(p.g[k + 3], p.g[k + 6]));
            p.bmax[k] = std::max(p.g[k], std::max(p.g[k + 3], p.g[k + 6]));
        }
    }
    for (int k = 0; k < 3; ++k) {
        p.centroid[k] = 0.5f * (p.bmin[k] + p.bmax[k]);
    }
}

void pushPrim(SceneData& s, Prim p) {
    computeBounds(p);
    s.prims.push_back(p);
}

void addSphere(SceneData& s, float x, float y, float z, float r, int mat) {
    Prim p;
    p.type = 0;
    p.mat = mat;
    p.g[0] = x;
    p.g[1] = y;
    p.g[2] = z;
    p.g[3] = r;
    pushPrim(s, p);
}

void addBox(SceneData& s, float x0, float y0, float z0, float x1, float y1, float z1, int mat) {
    Prim p;
    p.type = 1;
    p.mat = mat;
    p.g[0] = std::min(x0, x1);
    p.g[1] = std::min(y0, y1);
    p.g[2] = std::min(z0, z1);
    p.g[3] = std::max(x0, x1);
    p.g[4] = std::max(y0, y1);
    p.g[5] = std::max(z0, z1);
    pushPrim(s, p);
}

void addCylinder(SceneData& s, float cx, float cz, float y0, float y1, float r, int mat) {
    Prim p;
    p.type = 2;
    p.mat = mat;
    p.g[0] = cx;
    p.g[1] = cz;
    p.g[2] = std::min(y0, y1);
    p.g[3] = std::max(y0, y1);
    p.g[4] = r;
    pushPrim(s, p);
}

void addTriangle(SceneData& s, V3 a, V3 b, V3 c, int mat) {
    Prim p;
    p.type = 3;
    p.mat = mat;
    p.g[0] = a.x; p.g[1] = a.y; p.g[2] = a.z;
    p.g[3] = b.x; p.g[4] = b.y; p.g[5] = b.z;
    p.g[6] = c.x; p.g[7] = c.y; p.g[8] = c.z;
    pushPrim(s, p);
}

void addOrientedTriangle(SceneData& s, V3 a, V3 b, V3 c, V3 center, int mat) {
    V3 n = cross3(b - a, c - a);
    V3 mid = (a + b + c) * (1.0f / 3.0f);
    if (dot3(n, mid - center) < 0.0f) {
        std::swap(b, c);
    }
    addTriangle(s, a, b, c, mat);
}

void addOctahedron(SceneData& s, float cx, float cy, float cz, float radius, float halfH, int mat) {
    V3 center{cx, cy, cz};
    V3 top{cx, cy + halfH, cz};
    V3 bottom{cx, cy - halfH, cz};
    V3 ring[4] = {{cx + radius, cy, cz}, {cx, cy, cz + radius}, {cx - radius, cy, cz}, {cx, cy, cz - radius}};
    for (int i = 0; i < 4; ++i) {
        const V3& r0 = ring[i];
        const V3& r1 = ring[(i + 1) % 4];
        addOrientedTriangle(s, top, r0, r1, center, mat);
        addOrientedTriangle(s, bottom, r1, r0, center, mat);
    }
    CameraBlocker b;
    b.center[0] = cx; b.center[1] = cy; b.center[2] = cz;
    b.radius = std::max(radius, halfH);
    s.cameraBlockers.push_back(b);
}

void addIcosahedron(SceneData& s, float cx, float cy, float cz, float radius, int mat) {
    V3 center{cx, cy, cz};
    const float phi = 0.5f * (1.0f + std::sqrt(5.0f));
    V3 raw[12] = {
        {-1.0f, phi, 0.0f}, {1.0f, phi, 0.0f}, {-1.0f, -phi, 0.0f}, {1.0f, -phi, 0.0f},
        {0.0f, -1.0f, phi}, {0.0f, 1.0f, phi}, {0.0f, -1.0f, -phi}, {0.0f, 1.0f, -phi},
        {phi, 0.0f, -1.0f}, {phi, 0.0f, 1.0f}, {-phi, 0.0f, -1.0f}, {-phi, 0.0f, 1.0f},
    };
    V3 v[12];
    for (int i = 0; i < 12; ++i) {
        v[i] = center + normalize3(raw[i]) * radius;
    }
    const int faces[20][3] = {
        {0, 11, 5}, {0, 5, 1}, {0, 1, 7}, {0, 7, 10}, {0, 10, 11},
        {1, 5, 9}, {5, 11, 4}, {11, 10, 2}, {10, 7, 6}, {7, 1, 8},
        {3, 9, 4}, {3, 4, 2}, {3, 2, 6}, {3, 6, 8}, {3, 8, 9},
        {4, 9, 5}, {2, 4, 11}, {6, 2, 10}, {8, 6, 7}, {9, 8, 1},
    };
    for (int i = 0; i < 20; ++i) {
        addOrientedTriangle(s, v[faces[i][0]], v[faces[i][1]], v[faces[i][2]], center, mat);
    }
    CameraBlocker b;
    b.center[0] = cx; b.center[1] = cy; b.center[2] = cz;
    b.radius = radius;
    s.cameraBlockers.push_back(b);
}

float fractf(float v) { return v - std::floor(v); }

void buildScene(SceneData& s) {
    // --- Materials -----------------------------------------------------------
    const int mFloor = addMaterial(s, 0.60f, 0.56f, 0.50f, 0.14f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f);
    const int mWall = addMaterial(s, 0.100f, 0.125f, 0.175f, 0.55f, 0.0f, 0.0f, 1.0f, 2.0f, 0.0f);
    const int mCeiling = addMaterial(s, 0.045f, 0.055f, 0.075f, 0.78f, 0.0f, 0.0f, 1.0f, 3.0f, 0.0f);
    const int mTrim = addMaterial(s, 0.025f, 0.030f, 0.040f, 0.30f, 0.35f, 0.0f, 1.0f, 0.0f, 0.0f);
    const int mPedWhite = addMaterial(s, 0.68f, 0.66f, 0.62f, 0.24f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f);
    const int mPedDark = addMaterial(s, 0.035f, 0.040f, 0.050f, 0.11f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f);
    const int mPedTerra = addMaterial(s, 0.50f, 0.16f, 0.06f, 0.42f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f);
    const int mChrome = addMaterial(s, 0.92f, 0.94f, 0.97f, 0.025f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f);
    const int mGold = addMaterial(s, 1.00f, 0.72f, 0.28f, 0.075f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f);
    const int mRoseGold = addMaterial(s, 0.95f, 0.52f, 0.40f, 0.09f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f);
    const int mCopper = addMaterial(s, 0.88f, 0.40f, 0.20f, 0.12f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f);
    const int mSteel = addMaterial(s, 0.60f, 0.64f, 0.72f, 0.16f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f);
    const int mGlassClear = addMaterial(s, 0.86f, 0.95f, 1.00f, 0.02f, 0.0f, 1.0f, 1.50f, 0.0f, 0.0f);
    const int mGlassCyan = addMaterial(s, 0.45f, 0.86f, 1.00f, 0.02f, 0.0f, 1.0f, 1.58f, 0.0f, 0.0f);
    const int mGlassCube = addMaterial(s, 0.72f, 0.86f, 1.00f, 0.02f, 0.0f, 1.0f, 1.52f, 0.0f, 0.0f);
    const int mCoral = addMaterial(s, 0.90f, 0.15f, 0.09f, 0.22f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f);
    const int mTeal = addMaterial(s, 0.015f, 0.34f, 0.38f, 0.28f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f);
    const int mMustard = addMaterial(s, 0.82f, 0.50f, 0.045f, 0.26f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f);
    const int mLavender = addMaterial(s, 0.40f, 0.24f, 0.76f, 0.26f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f);
    const int mCream = addMaterial(s, 0.76f, 0.68f, 0.55f, 0.30f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f);
    const int mMint = addMaterial(s, 0.17f, 0.60f, 0.40f, 0.28f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f);
    const int mCobalt = addMaterial(s, 0.028f, 0.11f, 0.66f, 0.18f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f);
    const int mPink = addMaterial(s, 0.88f, 0.19f, 0.44f, 0.20f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f);
    const int mCharcoal = addMaterial(s, 0.040f, 0.045f, 0.055f, 0.38f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f);

    s.mCeilEmit = addMaterial(s, 1.0f, 1.0f, 1.0f, 0.90f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f);
    s.mBackEmit = addMaterial(s, 1.0f, 1.0f, 1.0f, 0.90f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f);
    s.mLeftEmit = addMaterial(s, 1.0f, 1.0f, 1.0f, 0.90f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f);
    s.mOrbAEmit = addMaterial(s, 1.0f, 1.0f, 1.0f, 0.90f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f);
    s.mOrbBEmit = addMaterial(s, 1.0f, 1.0f, 1.0f, 0.90f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f);
    s.mOrbCEmit = addMaterial(s, 1.0f, 1.0f, 1.0f, 0.90f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f);
    s.mCoreEmit = addMaterial(s, 1.0f, 1.0f, 1.0f, 0.90f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f);

    // --- Room shell ----------------------------------------------------------
    addBox(s, -6.8f, -0.25f, -6.8f, 6.8f, 0.0f, 6.8f, mFloor);
    addBox(s, -6.8f, 5.2f, -6.8f, 6.8f, 5.45f, 6.8f, mCeiling);
    addBox(s, -6.8f, 0.0f, -6.8f, 6.8f, 5.2f, -6.5f, mWall);
    addBox(s, -6.8f, 0.0f, 6.5f, 6.8f, 5.2f, 6.8f, mWall);
    addBox(s, -6.8f, 0.0f, -6.8f, -6.5f, 5.2f, 6.8f, mWall);
    addBox(s, 6.5f, 0.0f, -6.8f, 6.8f, 5.2f, 6.8f, mWall);
    // skirting boards
    addBox(s, -6.5f, 0.0f, -6.5f, 6.5f, 0.16f, -6.43f, mTrim);
    addBox(s, -6.5f, 0.0f, 6.43f, 6.5f, 0.16f, 6.5f, mTrim);
    addBox(s, -6.5f, 0.0f, -6.5f, -6.43f, 0.16f, 6.5f, mTrim);
    addBox(s, 6.43f, 0.0f, -6.5f, 6.5f, 0.16f, 6.5f, mTrim);

    // --- Ceiling area light fixture -----------------------------------------
    addBox(s, -2.4f, 5.06f, -0.8f, 2.4f, 5.20f, 2.0f, s.mCeilEmit);
    addBox(s, -2.48f, 5.08f, -0.88f, -2.40f, 5.20f, 2.08f, mTrim);
    addBox(s, 2.40f, 5.08f, -0.88f, 2.48f, 5.20f, 2.08f, mTrim);
    addBox(s, -2.48f, 5.08f, -0.88f, 2.48f, 5.20f, -0.80f, mTrim);
    addBox(s, -2.48f, 5.08f, 2.00f, 2.48f, 5.20f, 2.08f, mTrim);

    // --- Back wall glowing window (cool) -------------------------------------
    addBox(s, -3.4f, 1.0f, -6.50f, 0.6f, 4.2f, -6.40f, s.mBackEmit);
    addBox(s, -2.10f, 1.0f, -6.40f, -2.02f, 4.2f, -6.33f, mTrim);
    addBox(s, -0.78f, 1.0f, -6.40f, -0.70f, 4.2f, -6.33f, mTrim);
    addBox(s, -3.4f, 2.56f, -6.40f, 0.6f, 2.64f, -6.33f, mTrim);
    addBox(s, -3.48f, 0.92f, -6.42f, 0.68f, 1.00f, -6.30f, mTrim);
    addBox(s, -3.48f, 4.20f, -6.42f, 0.68f, 4.28f, -6.30f, mTrim);

    // --- Left wall glowing window (warm) -------------------------------------
    addBox(s, -6.50f, 0.9f, -2.6f, -6.40f, 4.1f, 1.4f, s.mLeftEmit);
    addBox(s, -6.40f, 0.9f, -1.32f, -6.33f, 4.1f, -1.24f, mTrim);
    addBox(s, -6.40f, 0.9f, 0.04f, -6.33f, 4.1f, 0.12f, mTrim);
    addBox(s, -6.40f, 2.46f, -2.6f, -6.33f, 2.54f, 1.4f, mTrim);
    addBox(s, -6.42f, 0.82f, -2.68f, -6.30f, 0.90f, 1.48f, mTrim);
    addBox(s, -6.42f, 4.10f, -2.68f, -6.30f, 4.18f, 1.48f, mTrim);

    // --- Decorative non-emissive wall panels (right / front walls) -----------
    addBox(s, 6.44f, 1.3f, -2.6f, 6.50f, 3.9f, -0.6f, mCobalt);
    addBox(s, 6.44f, 1.3f, 0.4f, 6.50f, 3.9f, 2.4f, mCoral);
    addBox(s, -2.8f, 1.2f, 6.44f, -1.2f, 3.9f, 6.50f, mTeal);
    addBox(s, 1.0f, 1.2f, 6.44f, 2.8f, 3.9f, 6.50f, mLavender);

    // --- Pedestals and exhibits ----------------------------------------------
    // Center: pedestal + large chrome sphere.
    addCylinder(s, 0.0f, 0.0f, 0.0f, 0.52f, 0.82f, mPedWhite);
    addSphere(s, 0.0f, 1.18f, 0.0f, 0.66f, mChrome);

    // Left-front: glass sphere with glowing core.
    addCylinder(s, -2.45f, 0.55f, 0.0f, 0.54f, 0.62f, mPedDark);
    addSphere(s, -2.45f, 1.04f, 0.55f, 0.50f, mGlassClear);
    addSphere(s, -2.45f, 1.04f, 0.55f, 0.14f, s.mCoreEmit);

    // Right-front: stacked cubes.
    addCylinder(s, 2.35f, 0.15f, 0.0f, 0.50f, 0.64f, mPedWhite);
    addBox(s, 2.03f, 0.50f, -0.17f, 2.67f, 1.14f, 0.47f, mCoral);
    addBox(s, 2.13f, 1.14f, -0.07f, 2.57f, 1.58f, 0.37f, mCobalt);
    addBox(s, 2.22f, 1.58f, 0.02f, 2.48f, 1.84f, 0.28f, mGold);

    // Back-left: glass cyan octahedron crystal.
    addCylinder(s, -2.55f, -2.95f, 0.0f, 0.72f, 0.58f, mPedTerra);
    addOctahedron(s, -2.55f, 1.38f, -2.95f, 0.40f, 0.66f, mGlassCyan);

    // Back-right: gold elongated octahedron spire.
    addCylinder(s, 2.55f, -2.95f, 0.0f, 0.58f, 0.58f, mPedWhite);
    addOctahedron(s, 2.55f, 1.53f, -2.95f, 0.34f, 0.95f, mGold);

    // Front-left: matte teal sphere + small chrome sphere on the floor.
    addCylinder(s, -3.15f, 2.55f, 0.0f, 0.46f, 0.62f, mPedDark);
    addSphere(s, -3.15f, 0.98f, 2.55f, 0.52f, mTeal);
    addSphere(s, -2.38f, 0.24f, 3.25f, 0.24f, mChrome);

    // Front-right: glass cube with glowing core.
    addCylinder(s, 3.05f, 2.45f, 0.0f, 0.596f, 0.62f, mPedWhite);
    addBox(s, 2.72f, 0.60f, 2.12f, 3.38f, 1.26f, 2.78f, mGlassCube);
    addSphere(s, 3.05f, 0.93f, 2.45f, 0.13f, s.mOrbAEmit);

    // Mid-left: rose-gold icosahedron on pedestal.
    addCylinder(s, -4.0f, -1.75f, 0.0f, 0.78f, 0.52f, mPedWhite);
    addIcosahedron(s, -4.0f, 1.16f, -1.75f, 0.38f, mRoseGold);

    // Mid-right: stacked coloured discs + small glass sphere.
    addCylinder(s, 4.05f, -1.45f, 0.0f, 0.42f, 0.52f, mPedDark);
    addCylinder(s, 4.05f, -1.45f, 0.42f, 0.56f, 0.42f, mCream);
    addCylinder(s, 4.05f, -1.45f, 0.56f, 0.70f, 0.34f, mCoral);
    addCylinder(s, 4.05f, -1.45f, 0.70f, 0.84f, 0.26f, mLavender);
    addSphere(s, 4.05f, 1.01f, -1.45f, 0.17f, mGlassClear);

    // --- Hanging orb lights + suspension rods --------------------------------
    addSphere(s, -0.20f, 3.55f, 1.00f, 0.21f, s.mOrbAEmit);
    addCylinder(s, -0.20f, 1.00f, 3.76f, 5.20f, 0.014f, mTrim);
    addSphere(s, 1.90f, 3.05f, -0.90f, 0.17f, s.mOrbBEmit);
    addCylinder(s, 1.90f, -0.90f, 3.22f, 5.20f, 0.012f, mTrim);
    addSphere(s, -2.00f, 3.25f, -0.90f, 0.19f, s.mOrbCEmit);
    addCylinder(s, -2.00f, -0.90f, 3.44f, 5.20f, 0.013f, mTrim);

    // --- Hanging halo of small spheres around the main installation ----------
    const int haloMats[] = {mChrome, mGold, mCoral, mTeal, mMustard, mLavender, mMint, mRoseGold,
                            mSteel, mCopper, mGlassCyan, mPink, mCobalt, mCream, mGlassClear};
    const int haloCount = static_cast<int>(sizeof(haloMats) / sizeof(haloMats[0]));
    const V3 obstacles[6] = {
        {-0.20f, 3.55f, 1.00f}, {1.90f, 3.05f, -0.90f}, {-2.00f, 3.25f, -0.90f},
        {2.55f, 1.75f, -2.95f}, {-2.55f, 1.55f, -2.95f}, {2.35f, 1.75f, 0.15f},
    };
    for (int i = 0; i < 44; ++i) {
        const float fi = static_cast<float>(i);
        const float ang = fi * 2.39996323f + 0.55f;
        const float rad = 1.65f + 0.55f * fractf(fi * 0.317f + 0.11f) + ((i % 3) == 0 ? 0.42f : 0.0f);
        float y = 2.25f + 0.068f * fi + 0.24f * std::sin(fi * 1.71f + 0.5f);
        if (y > 4.65f) {
            y = 4.25f - 0.07f * static_cast<float>(i % 5);
        }
        const float x = rad * std::cos(ang);
        const float z = rad * std::sin(ang);
        const float rr = 0.105f + 0.05f * fractf(fi * 0.618f + 0.23f);
        V3 pos{x, y, z};
        bool blocked = false;
        for (int k = 0; k < 6; ++k) {
            const V3 d = pos - obstacles[k];
            if (length3(d) < rr + 0.62f) {
                blocked = true;
                break;
            }
        }
        if (blocked) {
            continue;
        }
        addSphere(s, x, y, z, rr, haloMats[(i * 5 + 3) % haloCount]);
    }

    // --- Floor props around the room edges -----------------------------------
    addBox(s, -5.25f, 0.0f, -5.15f, -4.35f, 0.92f, -4.25f, mCobalt);
    addBox(s, 4.45f, 0.0f, -4.75f, 5.15f, 0.72f, -4.05f, mTeal);
    addBox(s, 4.58f, 0.72f, -4.62f, 5.02f, 1.12f, -4.18f, mMustard);
    addCylinder(s, -5.55f, 3.10f, 0.0f, 1.75f, 0.26f, mPedTerra);
    addCylinder(s, 5.45f, -3.05f, 0.0f, 1.05f, 0.22f, mMint);
    addCylinder(s, -5.65f, -0.40f, 0.0f, 2.60f, 0.20f, mPedDark);
    addCylinder(s, 5.60f, 0.90f, 0.0f, 2.20f, 0.18f, mPedWhite);
    addSphere(s, -4.75f, 0.55f, -3.55f, 0.55f, mMustard);
    addSphere(s, 4.82f, 0.46f, 3.78f, 0.46f, mLavender);
    addSphere(s, 0.85f, 0.36f, -4.55f, 0.36f, mCoral);
    addSphere(s, -1.15f, 0.34f, 4.55f, 0.34f, mMint);
    addSphere(s, 1.55f, 0.28f, 4.95f, 0.28f, mPink);
    addBox(s, -1.90f, 0.0f, 4.75f, -0.95f, 0.55f, 5.25f, mCharcoal);
    addBox(s, 3.85f, 0.0f, 4.95f, 4.65f, 0.80f, 5.55f, mCopper);

    // --- Light list (matches the emissive geometry above) --------------------
    auto addRectLight = [&](float cx, float cy, float cz, float ax, float ay, float az,
                            float bx, float by, float bz) {
        Light l;
        l.type = 1;
        l.center[0] = cx; l.center[1] = cy; l.center[2] = cz;
        l.a[0] = ax; l.a[1] = ay; l.a[2] = az;
        l.b[0] = bx; l.b[1] = by; l.b[2] = bz;
        s.lights.push_back(l);
    };
    auto addSphereLight = [&](float cx, float cy, float cz, float r) {
        Light l;
        l.type = 0;
        l.center[0] = cx; l.center[1] = cy; l.center[2] = cz;
        l.a[0] = r; l.a[1] = 0.0f; l.a[2] = 0.0f;
        l.b[0] = 0.0f; l.b[1] = 0.0f; l.b[2] = 0.0f;
        s.lights.push_back(l);
    };
    addRectLight(0.0f, 5.06f, 0.60f, 2.4f, 0.0f, 0.0f, 0.0f, 0.0f, 1.4f);
    addRectLight(-1.4f, 2.60f, -6.40f, 2.0f, 0.0f, 0.0f, 0.0f, 1.6f, 0.0f);
    addRectLight(-6.40f, 2.50f, -0.60f, 0.0f, 1.6f, 0.0f, 0.0f, 0.0f, 2.0f);
    addSphereLight(-0.20f, 3.55f, 1.00f, 0.21f);
    addSphereLight(1.90f, 3.05f, -0.90f, 0.17f);
    addSphereLight(-2.00f, 3.25f, -0.90f, 0.19f);
}

// --- SAH BVH build -----------------------------------------------------------

float aabbArea(const float bmin[3], const float bmax[3]) {
    const float dx = std::max(0.0f, bmax[0] - bmin[0]);
    const float dy = std::max(0.0f, bmax[1] - bmin[1]);
    const float dz = std::max(0.0f, bmax[2] - bmin[2]);
    return 2.0f * (dx * dy + dy * dz + dz * dx);
}

struct BvhBuilder {
    SceneData* scene = nullptr;
    std::vector<BvhNode>* nodes = nullptr;
    std::vector<int>* order = nullptr;
    int maxDepth = 0;
    int leafCount = 0;

    int build(int lo, int hi, int depth) {
        maxDepth = std::max(maxDepth, depth);
        float bmin[3] = {1.0e30f, 1.0e30f, 1.0e30f};
        float bmax[3] = {-1.0e30f, -1.0e30f, -1.0e30f};
        float cmin[3] = {1.0e30f, 1.0e30f, 1.0e30f};
        float cmax[3] = {-1.0e30f, -1.0e30f, -1.0e30f};
        for (int i = lo; i < hi; ++i) {
            const Prim& p = scene->prims[(*order)[i]];
            for (int k = 0; k < 3; ++k) {
                bmin[k] = std::min(bmin[k], p.bmin[k]);
                bmax[k] = std::max(bmax[k], p.bmax[k]);
                cmin[k] = std::min(cmin[k], p.centroid[k]);
                cmax[k] = std::max(cmax[k], p.centroid[k]);
            }
        }
        const int nodeIdx = static_cast<int>(nodes->size());
        nodes->push_back(BvhNode{});
        BvhNode& node = (*nodes)[nodeIdx];
        for (int k = 0; k < 3; ++k) {
            node.bmin[k] = bmin[k];
            node.bmax[k] = bmax[k];
        }
        const int count = hi - lo;
        if (count <= 3) {
            node.leaf = true;
            node.c0 = lo;
            node.c1 = count;
            ++leafCount;
            return nodeIdx;
        }

        // 12-bucket SAH sweep over the three axes.
        constexpr int kBins = 12;
        float bestCost = 1.0e30f;
        int bestAxis = -1;
        int bestSplit = 0;
        for (int axis = 0; axis < 3; ++axis) {
            const float extent = cmax[axis] - cmin[axis];
            if (extent < 1.0e-5f) {
                continue;
            }
            float binMin[kBins][3];
            float binMax[kBins][3];
            int binCount[kBins];
            for (int b = 0; b < kBins; ++b) {
                binCount[b] = 0;
                for (int k = 0; k < 3; ++k) {
                    binMin[b][k] = 1.0e30f;
                    binMax[b][k] = -1.0e30f;
                }
            }
            const float invExtent = static_cast<float>(kBins) / extent;
            for (int i = lo; i < hi; ++i) {
                const Prim& p = scene->prims[(*order)[i]];
                int b = static_cast<int>((p.centroid[axis] - cmin[axis]) * invExtent);
                b = std::clamp(b, 0, kBins - 1);
                ++binCount[b];
                for (int k = 0; k < 3; ++k) {
                    binMin[b][k] = std::min(binMin[b][k], p.bmin[k]);
                    binMax[b][k] = std::max(binMax[b][k], p.bmax[k]);
                }
            }
            float leftArea[kBins];
            int leftCount[kBins];
            float accMin[3] = {1.0e30f, 1.0e30f, 1.0e30f};
            float accMax[3] = {-1.0e30f, -1.0e30f, -1.0e30f};
            int accCount = 0;
            for (int b = 0; b < kBins - 1; ++b) {
                accCount += binCount[b];
                for (int k = 0; k < 3; ++k) {
                    accMin[k] = std::min(accMin[k], binMin[b][k]);
                    accMax[k] = std::max(accMax[k], binMax[b][k]);
                }
                leftCount[b] = accCount;
                leftArea[b] = accCount > 0 ? aabbArea(accMin, accMax) : 0.0f;
            }
            accMin[0] = accMin[1] = accMin[2] = 1.0e30f;
            accMax[0] = accMax[1] = accMax[2] = -1.0e30f;
            accCount = 0;
            for (int b = kBins - 1; b >= 1; --b) {
                accCount += binCount[b];
                for (int k = 0; k < 3; ++k) {
                    accMin[k] = std::min(accMin[k], binMin[b][k]);
                    accMax[k] = std::max(accMax[k], binMax[b][k]);
                }
                const float rightArea = accCount > 0 ? aabbArea(accMin, accMax) : 0.0f;
                const int lc = leftCount[b - 1];
                if (lc == 0 || accCount == 0) {
                    continue;
                }
                const float cost = leftArea[b - 1] * static_cast<float>(lc) +
                                   rightArea * static_cast<float>(accCount);
                if (cost < bestCost) {
                    bestCost = cost;
                    bestAxis = axis;
                    bestSplit = b;
                }
            }
        }
        const float parentArea = aabbArea(bmin, bmax);
        if (bestAxis < 0 || (bestCost >= parentArea * static_cast<float>(count) && count <= 8)) {
            node.leaf = true;
            node.c0 = lo;
            node.c1 = count;
            ++leafCount;
            return nodeIdx;
        }
        const float extent = cmax[bestAxis] - cmin[bestAxis];
        const float splitPos = cmin[bestAxis] + extent * (static_cast<float>(bestSplit) / static_cast<float>(kBins));
        auto* ord = order;
        const SceneData* scn = scene;
        auto midIt = std::partition(ord->begin() + lo, ord->begin() + hi, [&](int primIdx) {
            return scn->prims[primIdx].centroid[bestAxis] < splitPos;
        });
        int mid = static_cast<int>(midIt - ord->begin());
        if (mid == lo || mid == hi) {
            mid = lo + count / 2;
        }
        const int left = build(lo, mid, depth + 1);
        const int right = build(mid, hi, depth + 1);
        nodes->at(nodeIdx).leaf = false;
        nodes->at(nodeIdx).c0 = left;
        nodes->at(nodeIdx).c1 = right;
        return nodeIdx;
    }
};

// --- Packing helpers ---------------------------------------------------------

void putU16(std::vector<uint8_t>& bytes, int byteOffset, uint16_t v) {
    bytes[static_cast<size_t>(byteOffset)] = static_cast<uint8_t>(v & 0xFFu);
    bytes[static_cast<size_t>(byteOffset) + 1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
}

void putFloat(std::vector<uint8_t>& bytes, int texel, float v) {
    uint32_t u = 0;
    std::memcpy(&u, &v, sizeof(u));
    const int o = texel * 4;
    bytes[static_cast<size_t>(o)] = static_cast<uint8_t>(u & 0xFFu);
    bytes[static_cast<size_t>(o) + 1] = static_cast<uint8_t>((u >> 8) & 0xFFu);
    bytes[static_cast<size_t>(o) + 2] = static_cast<uint8_t>((u >> 16) & 0xFFu);
    bytes[static_cast<size_t>(o) + 3] = static_cast<uint8_t>((u >> 24) & 0xFFu);
}

uint16_t quantizeBvh(float v) {
    const float n = (v - kBvhQMin) / kBvhQStep;
    const float clamped = std::clamp(n, 0.0f, 65535.0f);
    return static_cast<uint16_t>(std::lround(clamped));
}

uint16_t quantUnit(float v) {
    return static_cast<uint16_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 65535.0f));
}

uint16_t quantColor(float v) {
    return quantUnit(v / 16.0f);
}

void packScene(const SceneData& s, const std::vector<BvhNode>& nodes, const std::vector<int>& order,
               const std::vector<uint8_t>& accelRegion, std::vector<uint8_t>& bytes) {
    bytes.assign(static_cast<size_t>(kTexW) * static_cast<size_t>(kTexH) * 4u, 0u);
    putFloat(bytes, 0, static_cast<float>(nodes.size()));
    putFloat(bytes, 1, static_cast<float>(s.prims.size()));
    putFloat(bytes, 2, static_cast<float>(s.mats.size()));
    putFloat(bytes, 3, static_cast<float>(s.lights.size()));

    auto putAt = [&](int recordTexel, int u16Index, uint16_t value) {
        putU16(bytes, recordTexel * 4 + u16Index * 2, value);
    };

    // BVH nodes: 4 texels (16 bytes) each: quantized AABB + children.
    for (size_t i = 0; i < nodes.size(); ++i) {
        const BvhNode& n = nodes[i];
        const int byteBase = (kNodeTex + static_cast<int>(i) * 4) * 4;
        putU16(bytes, byteBase + 0, quantizeBvh(n.bmin[0]));
        putU16(bytes, byteBase + 2, quantizeBvh(n.bmin[1]));
        putU16(bytes, byteBase + 4, quantizeBvh(n.bmin[2]));
        putU16(bytes, byteBase + 6, quantizeBvh(n.bmax[0]));
        putU16(bytes, byteBase + 8, quantizeBvh(n.bmax[1]));
        putU16(bytes, byteBase + 10, quantizeBvh(n.bmax[2]));
        putU16(bytes, byteBase + 12, static_cast<uint16_t>(n.c0));
        uint16_t c1 = static_cast<uint16_t>(n.c1 & 0x7FFF);
        if (n.leaf) {
            c1 = static_cast<uint16_t>(c1 | 0x8000u);
        }
        putU16(bytes, byteBase + 14, c1);
    }

    // Primitives: 5 texels (10 u16) each: header (flags << 9 | mat << 2 | type) + 9 coords.
    for (size_t pos = 0; pos < order.size(); ++pos) {
        const Prim& p = s.prims[static_cast<size_t>(order[pos])];
        const Material& m = s.mats[static_cast<size_t>(p.mat)];
        const int base = kPrimTex + static_cast<int>(pos) * 5;
        uint16_t header = static_cast<uint16_t>((p.mat << 2) | (p.type & 3));
        if (m.transmission > 0.5f) {
            header |= kPrimFlagTransparent;
        }
        if (std::max(m.emission[0], std::max(m.emission[1], m.emission[2])) > 0.0005f) {
            header |= kPrimFlagEmissive;
        }
        putAt(base, 0, header);
        for (int j = 0; j < 9; ++j) {
            putAt(base, 1 + j, quantizeBvh(p.g[j]));
        }
    }

    // Materials: 6 texels (12 u16) each, 16-bit normalized fields.
    for (size_t i = 0; i < s.mats.size(); ++i) {
        const Material& m = s.mats[i];
        const int base = kMatTex + static_cast<int>(i) * 6;
        putAt(base, 0, quantUnit(m.albedo[0]));
        putAt(base, 1, quantUnit(m.albedo[1]));
        putAt(base, 2, quantUnit(m.albedo[2]));
        putAt(base, 3, quantUnit(m.roughness));
        putAt(base, 4, quantUnit(m.metallic));
        putAt(base, 5, quantUnit(m.transmission));
        putAt(base, 6, quantColor(m.emission[0]));
        putAt(base, 7, quantColor(m.emission[1]));
        putAt(base, 8, quantColor(m.emission[2]));
        putAt(base, 9, quantUnit(m.ior - 1.0f));
        putAt(base, 10, quantUnit(m.pattern * 0.25f));
        putAt(base, 11, quantUnit(m.pulse));
    }

    // Lights: 7 texels (13 u16 + pad) each.
    for (size_t i = 0; i < s.lights.size(); ++i) {
        const Light& l = s.lights[i];
        const int base = kLightTex + static_cast<int>(i) * 7;
        putAt(base, 0, quantUnit(l.type == 1 ? 1.0f : 0.0f));
        putAt(base, 1, quantizeBvh(l.center[0]));
        putAt(base, 2, quantizeBvh(l.center[1]));
        putAt(base, 3, quantizeBvh(l.center[2]));
        putAt(base, 4, quantizeBvh(l.a[0]));
        putAt(base, 5, quantizeBvh(l.a[1]));
        putAt(base, 6, quantizeBvh(l.a[2]));
        putAt(base, 7, quantizeBvh(l.b[0]));
        putAt(base, 8, quantizeBvh(l.b[1]));
        putAt(base, 9, quantizeBvh(l.b[2]));
        putAt(base, 10, quantColor(l.color[0]));
        putAt(base, 11, quantColor(l.color[1]));
        putAt(base, 12, quantColor(l.color[2]));
        putAt(base, 13, 0);
    }

    if (!accelRegion.empty() && accelRegion.size() == static_cast<size_t>(kAccelRegionBytes)) {
        std::memcpy(bytes.data() + static_cast<size_t>(kAccelTex) * 4u, accelRegion.data(),
                    accelRegion.size());
    }
}

// --- Comparison accelerators: DDA grid / octree / sparse VDB / SDF -------------

void putAccelTexel(std::vector<uint8_t>& region, int relTexel, uint8_t r, uint8_t g, uint8_t b,
                   uint8_t a) {
    const size_t o = static_cast<size_t>(relTexel) * 4u;
    region[o + 0] = r;
    region[o + 1] = g;
    region[o + 2] = b;
    region[o + 3] = a;
}

void putAccelHeader(std::vector<uint8_t>& region, int relTexel, int start, int count) {
    const size_t o = static_cast<size_t>(relTexel) * 4u;
    putU16(region, relTexel * 4, static_cast<uint16_t>(start));
    region[o + 2] = static_cast<uint8_t>(count);
    region[o + 3] = 0;
}

void buildUniformCellLists(const std::vector<Prim>& prims, int nx, int ny, int nz,
                           std::vector<std::vector<uint16_t>>& cells) {
    cells.assign(static_cast<size_t>(nx * ny * nz), {});
    const float dx = (kWorldMax[0] - kWorldMin[0]) / static_cast<float>(nx);
    const float dy = (kWorldMax[1] - kWorldMin[1]) / static_cast<float>(ny);
    const float dz = (kWorldMax[2] - kWorldMin[2]) / static_cast<float>(nz);
    for (size_t pi = 0; pi < prims.size(); ++pi) {
        const Prim& p = prims[pi];
        const int x0 = std::clamp(static_cast<int>(std::floor((p.bmin[0] - kWorldMin[0]) / dx)), 0, nx - 1);
        const int x1 = std::clamp(static_cast<int>(std::floor((p.bmax[0] - kWorldMin[0] - 1.0e-4f) / dx)), 0, nx - 1);
        const int y0 = std::clamp(static_cast<int>(std::floor((p.bmin[1] - kWorldMin[1]) / dy)), 0, ny - 1);
        const int y1 = std::clamp(static_cast<int>(std::floor((p.bmax[1] - kWorldMin[1] - 1.0e-4f) / dy)), 0, ny - 1);
        const int z0 = std::clamp(static_cast<int>(std::floor((p.bmin[2] - kWorldMin[2]) / dz)), 0, nz - 1);
        const int z1 = std::clamp(static_cast<int>(std::floor((p.bmax[2] - kWorldMin[2] - 1.0e-4f) / dz)), 0, nz - 1);
        const int ex1 = std::max(x0, x1);
        const int ey1 = std::max(y0, y1);
        const int ez1 = std::max(z0, z1);
        for (int z = z0; z <= ez1; ++z) {
            for (int y = y0; y <= ey1; ++y) {
                for (int x = x0; x <= ex1; ++x) {
                    cells[static_cast<size_t>((z * ny + y) * nx + x)].push_back(static_cast<uint16_t>(pi));
                }
            }
        }
    }
}

bool buildDdaAccel(const std::vector<Prim>& gpuPrims, std::vector<uint8_t>& region,
                   std::string& stats) {
    if (gpuPrims.size() > 255) {
        return false;
    }
    region.assign(kAccelRegionBytes, 0);
    std::vector<std::vector<uint16_t>> cells;
    buildUniformCellLists(gpuPrims, kDdaNx, kDdaNy, kDdaNz, cells);
    int candCount = 0;
    size_t refs = 0;
    size_t maxPerCell = 0;
    for (int i = 0; i < kDdaCells; ++i) {
        const auto& list = cells[static_cast<size_t>(i)];
        const size_t count = list.size();
        maxPerCell = std::max(maxPerCell, count);
        if (count > 255) {
            return false;
        }
        if (count == 0) {
            putAccelHeader(region, kDdaCellTex + i, 0, 0);
            continue;
        }
        const int start = kDdaPrimTex + candCount;
        if (start + static_cast<int>(count) > kAccelRegionTexels) {
            return false;
        }
        for (uint16_t pid : list) {
            putAccelTexel(region, kDdaPrimTex + candCount, static_cast<uint8_t>(pid), 0, 0, 0);
            ++candCount;
        }
        putAccelHeader(region, kDdaCellTex + i, start, static_cast<int>(count));
        refs += count;
    }
    char buf[160];
    std::snprintf(buf, sizeof(buf), "%dx%dx%d, %zu refs, max %zu/cell", kDdaNx, kDdaNy, kDdaNz,
                  refs, maxPerCell);
    stats = buf;
    return true;
}

float pointTriangleDistance(const V3& p, const V3& a, const V3& b, const V3& c) {
    const V3 ab = b - a;
    const V3 ac = c - a;
    const V3 ap = p - a;
    const float d1 = dot3(ab, ap);
    const float d2 = dot3(ac, ap);
    if (d1 <= 0.0f && d2 <= 0.0f) {
        return length3(ap);
    }
    const V3 bp = p - b;
    const float d3 = dot3(ab, bp);
    const float d4 = dot3(ac, bp);
    if (d3 >= 0.0f && d4 <= d3) {
        return length3(bp);
    }
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) {
        const float v = d1 / std::max(d1 - d3, 1.0e-8f);
        return length3(p - (a + ab * v));
    }
    const V3 cp = p - c;
    const float d5 = dot3(ab, cp);
    const float d6 = dot3(ac, cp);
    if (d6 >= 0.0f && d5 <= d6) {
        return length3(cp);
    }
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) {
        const float w = d2 / std::max(d2 - d6, 1.0e-8f);
        return length3(p - (a + ac * w));
    }
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f) {
        const float w = (d4 - d3) / std::max((d4 - d3) + (d5 - d6), 1.0e-8f);
        return length3(p - (b + (c - b) * w));
    }
    const float denom = 1.0f / std::max(va + vb + vc, 1.0e-8f);
    const float v = vb * denom;
    const float w = vc * denom;
    return length3(p - (a + ab * v + ac * w));
}

float primSignedDistance(const Prim& p, const V3& q) {
    if (p.type == 0) {
        const V3 c{p.g[0], p.g[1], p.g[2]};
        return length3(q - c) - std::max(p.g[3], kSdfDilateSphere);
    }
    if (p.type == 1) {
        const float cx = 0.5f * (p.g[0] + p.g[3]);
        const float cy = 0.5f * (p.g[1] + p.g[4]);
        const float cz = 0.5f * (p.g[2] + p.g[5]);
        const float hx = std::max(0.5f * (p.g[3] - p.g[0]), kSdfDilateHalfX);
        const float hy = std::max(0.5f * (p.g[4] - p.g[1]), kSdfDilateHalfY);
        const float hz = std::max(0.5f * (p.g[5] - p.g[2]), kSdfDilateHalfZ);
        const float dx = std::max(cx - hx - q.x, q.x - (cx + hx));
        const float dy = std::max(cy - hy - q.y, q.y - (cy + hy));
        const float dz = std::max(cz - hz - q.z, q.z - (cz + hz));
        const float ox = std::max(dx, 0.0f);
        const float oy = std::max(dy, 0.0f);
        const float oz = std::max(dz, 0.0f);
        const float outside = std::sqrt(ox * ox + oy * oy + oz * oz);
        const float inside = std::min(std::max(dx, std::max(dy, dz)), 0.0f);
        return outside + inside;
    }
    if (p.type == 2) {
        const float radius = std::max(p.g[4], kSdfDilateCylR);
        const float radial = std::sqrt((q.x - p.g[0]) * (q.x - p.g[0]) +
                                       (q.z - p.g[1]) * (q.z - p.g[1])) - radius;
        const float cy = 0.5f * (p.g[2] + p.g[3]);
        const float halfH = std::max(0.5f * (p.g[3] - p.g[2]), kSdfDilateHalfY);
        const float axial = std::abs(q.y - cy) - halfH;
        const float ox = std::max(radial, 0.0f);
        const float oy = std::max(axial, 0.0f);
        const float outside = std::sqrt(ox * ox + oy * oy);
        const float inside = std::min(std::max(radial, axial), 0.0f);
        return outside + inside;
    }
    const V3 a{p.g[0], p.g[1], p.g[2]};
    const V3 b{p.g[3], p.g[4], p.g[5]};
    const V3 c{p.g[6], p.g[7], p.g[8]};
    // A single triangle has no well-defined interior, so keep its distance
    // unsigned and dilate it like a thin shell. That gives the coarse SDF grid
    // a negative band around the face so the zero crossing cannot be skipped;
    // exact triangle refinement resolves the true hit.
    return pointTriangleDistance(q, a, b, c) - kSdfDilateSphere;
}

bool buildVdbAccel(const std::vector<Prim>& gpuPrims, std::vector<uint8_t>& region,
                   std::string& stats) {
    if (gpuPrims.size() > 255) {
        return false;
    }
    region.assign(kAccelRegionBytes, 0);
    std::vector<std::vector<uint16_t>> cells;
    buildUniformCellLists(gpuPrims, kVdbNx, kVdbNy, kVdbNz, cells);
    bool rootActive[kVdbRootX * kVdbRootY * kVdbRootZ] = {};
    for (int idx = 0; idx < kVdbNx * kVdbNy * kVdbNz; ++idx) {
        if (cells[static_cast<size_t>(idx)].empty()) {
            continue;
        }
        const int x = idx % kVdbNx;
        const int y = (idx / kVdbNx) % kVdbNy;
        const int z = idx / (kVdbNx * kVdbNy);
        const int rootIdx = ((z >> 2) * kVdbRootY + (y >> 2)) * kVdbRootX + (x >> 2);
        rootActive[rootIdx] = true;
    }
    int rootOrdinal[kVdbRootX * kVdbRootY * kVdbRootZ];
    for (int i = 0; i < kVdbRootX * kVdbRootY * kVdbRootZ; ++i) {
        rootOrdinal[i] = -1;
    }
    int activeRoots = 0;
    for (int i = 0; i < kVdbRootX * kVdbRootY * kVdbRootZ; ++i) {
        if (rootActive[i]) {
            rootOrdinal[i] = activeRoots++;
        }
    }
    const int candBase = kVdbLeafTex + activeRoots * 64;
    if (candBase > kAccelRegionTexels) {
        return false;
    }
    for (int r = 0; r < kVdbRootX * kVdbRootY * kVdbRootZ; ++r) {
        const int tableTexel = kVdbRootTex + r;
        if (rootOrdinal[r] < 0) {
            putU16(region, tableTexel * 4, 0xFFFFu);
            continue;
        }
        const int leafBase = kVdbLeafTex + rootOrdinal[r] * 64;
        putU16(region, tableTexel * 4, static_cast<uint16_t>(leafBase));
        region[static_cast<size_t>(tableTexel) * 4u + 2] = 0;
        region[static_cast<size_t>(tableTexel) * 4u + 3] = 0;
    }
    int candCount = 0;
    int activeLeaves = 0;
    size_t refs = 0;
    size_t maxPerLeaf = 0;
    for (int idx = 0; idx < kVdbNx * kVdbNy * kVdbNz; ++idx) {
        const auto& list = cells[static_cast<size_t>(idx)];
        if (list.empty()) {
            continue;
        }
        const size_t count = list.size();
        maxPerLeaf = std::max(maxPerLeaf, count);
        if (count > 255) {
            return false;
        }
        const int x = idx % kVdbNx;
        const int y = (idx / kVdbNx) % kVdbNy;
        const int z = idx / (kVdbNx * kVdbNy);
        const int rootIdx = ((z >> 2) * kVdbRootY + (y >> 2)) * kVdbRootX + (x >> 2);
        const int ord = rootOrdinal[rootIdx];
        if (ord < 0) {
            return false;
        }
        const int leafIdx = ((z & 3) << 4) | ((y & 3) << 2) | (x & 3);
        const int headerTexel = kVdbLeafTex + ord * 64 + leafIdx;
        const int start = candBase + candCount;
        if (start + static_cast<int>(count) > kAccelRegionTexels) {
            return false;
        }
        for (uint16_t pid : list) {
            putAccelTexel(region, candBase + candCount, static_cast<uint8_t>(pid), 0, 0, 0);
            ++candCount;
        }
        putAccelHeader(region, headerTexel, start, static_cast<int>(count));
        ++activeLeaves;
        refs += count;
    }
    char buf[160];
    std::snprintf(buf, sizeof(buf), "%dx%dx%d, %d roots, %d leaves, %zu refs", kVdbNx, kVdbNy,
                  kVdbNz, activeRoots, activeLeaves, refs);
    stats = buf;
    return true;
}

struct OctreeNode {
    float bmin[3] = {};
    float bmax[3] = {};
    int firstChild = 0;
    int mask = 0;
    int primStart = 0;
    int primCount = 0;
    bool leaf = false;
};

class OctreeBuilder {
public:
    explicit OctreeBuilder(const std::vector<Prim>& p) : prims(p) {}

    const std::vector<Prim>& prims;
    std::vector<OctreeNode> nodes;
    std::vector<uint8_t> primList;
    int maxDepth = 0;
    int leafCount = 0;

    bool build(int nodeIdx, const std::vector<int>& ids, int depth) {
        maxDepth = std::max(maxDepth, depth);
        OctreeNode node;
        for (int k = 0; k < 3; ++k) {
            node.bmin[k] = 1.0e30f;
            node.bmax[k] = -1.0e30f;
        }
        for (int id : ids) {
            const Prim& p = prims[static_cast<size_t>(id)];
            for (int k = 0; k < 3; ++k) {
                node.bmin[k] = std::min(node.bmin[k], p.bmin[k]);
                node.bmax[k] = std::max(node.bmax[k], p.bmax[k]);
            }
        }
        if (ids.size() <= 8 || depth >= 4) {
            return makeLeaf(nodeIdx, node, ids);
        }
        const float mid[3] = {
            0.5f * (node.bmin[0] + node.bmax[0]),
            0.5f * (node.bmin[1] + node.bmax[1]),
            0.5f * (node.bmin[2] + node.bmax[2]),
        };
        std::vector<int> buckets[8];
        for (int id : ids) {
            const Prim& p = prims[static_cast<size_t>(id)];
            int child = 0;
            if (p.centroid[0] >= mid[0]) child |= 1;
            if (p.centroid[1] >= mid[1]) child |= 2;
            if (p.centroid[2] >= mid[2]) child |= 4;
            buckets[child].push_back(id);
        }
        int nchild = 0;
        int mask = 0;
        for (int b = 0; b < 8; ++b) {
            if (!buckets[b].empty()) {
                ++nchild;
                mask |= 1 << b;
            }
        }
        if (nchild <= 1 || nodes.size() + static_cast<size_t>(nchild) > static_cast<size_t>(kOctMaxNodes)) {
            return makeLeaf(nodeIdx, node, ids);
        }
        const int firstChild = static_cast<int>(nodes.size());
        node.firstChild = firstChild;
        node.mask = mask;
        node.leaf = false;
        nodes.resize(nodes.size() + static_cast<size_t>(nchild));
        nodes[static_cast<size_t>(nodeIdx)] = node;
        int cursor = firstChild;
        for (int b = 0; b < 8; ++b) {
            if (!buckets[b].empty()) {
                if (!build(cursor, buckets[b], depth + 1)) {
                    return false;
                }
                ++cursor;
            }
        }
        return true;
    }

private:
    bool makeLeaf(int nodeIdx, OctreeNode node, const std::vector<int>& ids) {
        if (primList.size() + ids.size() > kAccelRegionTexels) {
            return false;
        }
        node.leaf = true;
        node.primStart = static_cast<int>(primList.size());
        node.primCount = static_cast<int>(ids.size());
        for (int id : ids) {
            primList.push_back(static_cast<uint8_t>(id));
        }
        nodes[static_cast<size_t>(nodeIdx)] = node;
        ++leafCount;
        return true;
    }
};

bool buildOctreeAccel(const std::vector<Prim>& gpuPrims, std::vector<uint8_t>& region,
                      std::string& stats) {
    if (gpuPrims.size() > 255) {
        return false;
    }
    region.assign(kAccelRegionBytes, 0);
    OctreeBuilder builder(gpuPrims);
    builder.nodes.resize(1);
    std::vector<int> ids;
    ids.reserve(gpuPrims.size());
    for (size_t i = 0; i < gpuPrims.size(); ++i) {
        ids.push_back(static_cast<int>(i));
    }
    if (!builder.build(0, ids, 0)) {
        return false;
    }
    if (builder.nodes.size() > static_cast<size_t>(kOctMaxNodes)) {
        return false;
    }
    for (size_t i = 0; i < builder.nodes.size(); ++i) {
        const OctreeNode& n = builder.nodes[i];
        const int byteBase = (kOctNodeTex + static_cast<int>(i) * 4) * 4;
        putU16(region, byteBase + 0, quantizeBvh(n.bmin[0]));
        putU16(region, byteBase + 2, quantizeBvh(n.bmin[1]));
        putU16(region, byteBase + 4, quantizeBvh(n.bmin[2]));
        putU16(region, byteBase + 6, quantizeBvh(n.bmax[0]));
        putU16(region, byteBase + 8, quantizeBvh(n.bmax[1]));
        putU16(region, byteBase + 10, quantizeBvh(n.bmax[2]));
        const uint16_t field0 = n.leaf ? static_cast<uint16_t>(kOctPrimTex + n.primStart)
                                       : static_cast<uint16_t>(n.firstChild);
        putU16(region, byteBase + 12, field0);
        region[static_cast<size_t>(byteBase) + 14] =
            static_cast<uint8_t>(n.leaf ? n.primCount : n.mask);
        region[static_cast<size_t>(byteBase) + 15] = n.leaf ? 0xFFu : 0x00u;
    }
    for (size_t i = 0; i < builder.primList.size(); ++i) {
        putAccelTexel(region, kOctPrimTex + static_cast<int>(i), builder.primList[i], 0, 0, 0);
    }
    char buf[160];
    std::snprintf(buf, sizeof(buf), "%zu nodes, %d leaves, depth %d, %zu refs", builder.nodes.size(),
                  builder.leafCount, builder.maxDepth, builder.primList.size());
    stats = buf;
    return true;
}

bool buildSdfAccel(const SceneData& scene, const std::vector<Prim>& gpuPrims,
                   std::vector<uint8_t>& region, std::string& stats) {
    if (gpuPrims.size() > 255) {
        return false;
    }
    region.assign(kAccelRegionBytes, 0);
    std::vector<int> transparent;
    for (size_t i = 0; i < gpuPrims.size(); ++i) {
        if (scene.mats[static_cast<size_t>(gpuPrims[i].mat)].transmission > 0.5f) {
            transparent.push_back(static_cast<int>(i));
        }
    }
    if (transparent.size() > 255) {
        return false;
    }
    putAccelTexel(region, 0, static_cast<uint8_t>(transparent.size()), 0, 0, 0);
    for (size_t i = 0; i < transparent.size(); ++i) {
        putAccelTexel(region, 1 + static_cast<int>(i), static_cast<uint8_t>(transparent[i]), 0, 0, 0);
    }
    const float dx = (kWorldMax[0] - kWorldMin[0]) / static_cast<float>(kSdfNx);
    const float dy = (kWorldMax[1] - kWorldMin[1]) / static_cast<float>(kSdfNy);
    const float dz = (kWorldMax[2] - kWorldMin[2]) / static_cast<float>(kSdfNz);
    auto quantDo = [](float d) -> uint8_t {
        const float n = std::clamp(d / kSdfMaxDist * 0.5f + 0.5f, 0.0f, 1.0f);
        return static_cast<uint8_t>(std::lround(n * 255.0f));
    };
    for (int z = 0; z < kSdfNz; ++z) {
        for (int y = 0; y < kSdfNy; ++y) {
            for (int x = 0; x < kSdfNx; ++x) {
                const V3 p{
                    kWorldMin[0] + (static_cast<float>(x) + 0.5f) * dx,
                    kWorldMin[1] + (static_cast<float>(y) + 0.5f) * dy,
                    kWorldMin[2] + (static_cast<float>(z) + 0.5f) * dz,
                };
                float best = 1.0e30f;
                int bestId = 255;
                for (size_t i = 0; i < gpuPrims.size(); ++i) {
                    const Prim& pr = gpuPrims[i];
                    if (scene.mats[static_cast<size_t>(pr.mat)].transmission > 0.5f) {
                        continue;
                    }
                    const float d = primSignedDistance(pr, p);
                    if (d < best) {
                        best = d;
                        bestId = static_cast<int>(i);
                    }
                }
                const int relTexel = kSdfAtlasTex +
                    (((z >> 3) * kSdfNy + y) * 256) + ((z & 7) * kSdfNx + x);
                putAccelTexel(region, relTexel, quantDo(best), 0,
                              static_cast<uint8_t>(bestId), 0);
            }
        }
    }
    char buf[160];
    std::snprintf(buf, sizeof(buf), "%dx%dx%d, %zu opaque, %zu glass, max %.1f m", kSdfNx, kSdfNy,
                  kSdfNz, gpuPrims.size() - transparent.size(), transparent.size(), kSdfMaxDist);
    stats = buf;
    return true;
}

void setEmission(SceneData& s, int matId, const float rgb[3]) {
    if (matId < 0 || matId >= static_cast<int>(s.mats.size())) {
        return;
    }
    Material& m = s.mats[static_cast<size_t>(matId)];
    m.emission[0] = rgb[0];
    m.emission[1] = rgb[1];
    m.emission[2] = rgb[2];
}

void applyLightingPreset(SceneData& s, int index) {
    if (index < 0 || index >= kLightingCount) {
        return;
    }
    const LightPreset& p = kLightingPresets[index];
    setEmission(s, s.mCeilEmit, p.ceiling);
    setEmission(s, s.mBackEmit, p.backWindow);
    setEmission(s, s.mLeftEmit, p.leftWindow);
    setEmission(s, s.mOrbAEmit, p.orbA);
    setEmission(s, s.mOrbBEmit, p.orbB);
    setEmission(s, s.mOrbCEmit, p.orbC);
    setEmission(s, s.mCoreEmit, p.core);
    if (s.lights.size() >= 6) {
        for (int k = 0; k < 3; ++k) {
            s.lights[0].color[k] = p.ceiling[k];
            s.lights[1].color[k] = p.backWindow[k];
            s.lights[2].color[k] = p.leftWindow[k];
            s.lights[3].color[k] = p.orbA[k];
            s.lights[4].color[k] = p.orbB[k];
            s.lights[5].color[k] = p.orbC[k];
        }
    }
}

struct AppState {
    const fw::EngineApi* api = nullptr;
    uint32_t dataTexture = 0;
    SceneData scene;
    std::vector<BvhNode> nodes;
    std::vector<int> primOrder;
    std::vector<uint8_t> packedBytes;
    std::vector<uint8_t> accelData[5];
    std::string accelStats[5];
    float accelBuildMs[5] = {};
    int accelMode = 0;   // 0 SAH BVH, 1 DDA grid, 2 octree, 3 VDB sparse, 4 SDF sphere tracing
    int leafCount = 0;
    int bvhMaxDepth = 0;
    float buildMs = 0.0f;
    int presetIndex = 0;
    int renderMode = 0;  // 0 full BVH, 1 direct only, 2 brute force
    int aa = 1;          // supersampling: 1 / 2 / 3 / 4 samples
    int quality = 1;     // shadow quality: 0 performance (1 tap / no orb shadows),
                         // 1 balanced (2 taps), 2 quality (4 taps)

    fw::Vertex quadVertices[4] = {};
    uint32_t quadIndices[6] = {0, 1, 2, 0, 2, 3};
    fw::Vertex hudPanelVertices[4] = {};
    uint32_t hudPanelIndices[6] = {0, 1, 2, 0, 2, 3};

    float yaw = 0.58f;
    float pitch = 0.20f;
    float distance = 5.90f;
    float panX = 0.0f;
    float panZ = 0.0f;
    bool dragging = false;
    float lastMouseX = 0.0f;
    float lastMouseY = 0.0f;
    bool autoOrbit = false;

    float exposure = kLightingPresets[0].exposure;
    float sceneTime = 0.0f;
    bool paused = false;

    char infoLine[384] = {};
    char controlsLine[384] = {};
};

const char* modeName(int mode) {
    switch (mode) {
        case 1:
            return "仅直接光 + 软阴影";
        case 2:
            return "暴力遍历 (无 BVH)";
        default:
            return "完整光追 (BVH)";
    }
}

const char* qualityName(int quality) {
    switch (quality) {
        case 0:
            return "性能";
        case 2:
            return "画质";
        default:
            return "均衡";
    }
}

const char* accelName(int accel) {
    switch (accel) {
        case 1:
            return "DDA 网格";
        case 2:
            return "Octree";
        case 3:
            return "VDB 稀疏";
        case 4:
            return "SDF 球追踪";
        default:
            return "SAH BVH";
    }
}

void updateHud(AppState& state) {
    std::snprintf(state.infoLine, sizeof(state.infoLine),
                  "BVH 节点 %d (叶 %d / 深度 %d) · 图元 %d · 材质 %d · 光源 %d · 构建 %.1f ms · %s · %s · 阴影 %s · AA %dx · 加速 %s",
                  static_cast<int>(state.nodes.size()), state.leafCount, state.bvhMaxDepth,
                  static_cast<int>(state.scene.prims.size()), static_cast<int>(state.scene.mats.size()),
                  static_cast<int>(state.scene.lights.size()), state.buildMs,
                  modeName(state.renderMode),
                  kLightingPresets[std::clamp(state.presetIndex, 0, kLightingCount - 1)].name,
                  qualityName(state.quality), state.aa, accelName(state.accelMode));
    std::snprintf(state.controlsLine, sizeof(state.controlsLine),
                  "1/2/3 光照 · T 切换 · M 模式 · V 加速结构 · G AA · Q 阴影质量 · 拖拽旋转 · 滚轮缩放 · "
                  "WASD 平移 · O 自动环绕 · Space 暂停 · [ ] 曝光 %.2f · R 重置", state.exposure);
}

void repackAndUpload(AppState& state, bool upload) {
    packScene(state.scene, state.nodes, state.primOrder, state.accelData[state.accelMode],
              state.packedBytes);
    if (upload && state.api != nullptr && state.dataTexture != 0 &&
        state.api->updateDynamicTexture2D != nullptr) {
        state.api->updateDynamicTexture2D(state.api->user, state.dataTexture, state.packedBytes.data());
    }
}

bool uploadPreset(AppState& state, int presetIndex, bool upload) {
    if (presetIndex < 0 || presetIndex >= kLightingCount) {
        return false;
    }
    state.presetIndex = presetIndex;
    applyLightingPreset(state.scene, presetIndex);
    packScene(state.scene, state.nodes, state.primOrder, state.accelData[state.accelMode],
              state.packedBytes);
    state.exposure = kLightingPresets[presetIndex].exposure;
    updateHud(state);
    if (upload && state.api != nullptr && state.dataTexture != 0 && state.api->updateDynamicTexture2D != nullptr) {
        state.api->updateDynamicTexture2D(state.api->user, state.dataTexture, state.packedBytes.data());
    }
    return true;
}

void resetState(AppState& state) {
    state.yaw = 0.58f;
    state.pitch = 0.20f;
    state.distance = 5.90f;
    state.panX = 0.0f;
    state.panZ = 0.0f;
    state.autoOrbit = false;
    state.dragging = false;
    state.renderMode = 0;
    state.aa = 1;
    state.quality = 1;
    const bool needUpload = (state.presetIndex != 0 || state.accelMode != 0);
    state.accelMode = 0;
    state.paused = false;
    state.presetIndex = 0;
    applyLightingPreset(state.scene, 0);
    packScene(state.scene, state.nodes, state.primOrder, state.accelData[state.accelMode],
              state.packedBytes);
    state.exposure = kLightingPresets[0].exposure;
    if (needUpload && state.api != nullptr && state.dataTexture != 0 && state.api->updateDynamicTexture2D != nullptr) {
        state.api->updateDynamicTexture2D(state.api->user, state.dataTexture, state.packedBytes.data());
    }
    updateHud(state);
}

fw::Vec3 sunDirection(float elevation, float azimuth) {
    const float cosEl = std::cos(elevation);
    return {cosEl * std::sin(azimuth), std::sin(elevation), cosEl * std::cos(azimuth)};
}

// Keeps the orbital camera inside the room and outside exhibits/emissive
// fixtures. Without this check the orbit can leave the room through a wall
// (dark exterior) or enter an emissive sphere/window box (full-white frame).
bool cameraBlockedAt(const SceneData& scene, const fw::Vec3& p, float margin) {
    if (p.x < -6.5f + margin || p.x > 6.5f - margin ||
        p.z < -6.5f + margin || p.z > 6.5f - margin ||
        p.y < margin || p.y > 5.2f - margin) {
        return true;
    }
    for (const Prim& pr : scene.prims) {
        if (pr.type == 0) {
            const float dx = p.x - pr.g[0];
            const float dy = p.y - pr.g[1];
            const float dz = p.z - pr.g[2];
            const float rr = pr.g[3] + margin;
            if (dx * dx + dy * dy + dz * dz < rr * rr) {
                return true;
            }
        } else if (pr.type == 1) {
            if (p.x >= pr.g[0] - margin && p.x <= pr.g[3] + margin &&
                p.y >= pr.g[1] - margin && p.y <= pr.g[4] + margin &&
                p.z >= pr.g[2] - margin && p.z <= pr.g[5] + margin) {
                return true;
            }
        } else if (pr.type == 2) {
            const float dx = p.x - pr.g[0];
            const float dz = p.z - pr.g[1];
            const float rr = pr.g[4] + margin;
            if (dx * dx + dz * dz < rr * rr &&
                p.y >= pr.g[2] - margin && p.y <= pr.g[3] + margin) {
                return true;
            }
        }
    }
    for (const CameraBlocker& b : scene.cameraBlockers) {
        const float dx = p.x - b.center[0];
        const float dy = p.y - b.center[1];
        const float dz = p.z - b.center[2];
        const float rr = b.radius + margin;
        if (dx * dx + dy * dy + dz * dz < rr * rr) {
            return true;
        }
    }
    return false;
}

float resolveCameraDistance(const SceneData& scene, const fw::Vec3& target, const fw::Vec3& dir,
                            float desired) {
    constexpr float margin = 0.14f;
    constexpr float minDistance = 0.65f;
    auto blocked = [&](float r) {
        const fw::Vec3 p = target + dir * r;
        return cameraBlockedAt(scene, p, margin);
    };
    if (!blocked(desired)) {
        return desired;
    }
    // Pull the camera toward the orbit target until it leaves the obstacle /
    // room boundary, then refine the free boundary with a short bisection.
    constexpr int kSteps = 160;
    const float span = desired - minDistance;
    float freeR = minDistance;
    float blockedR = desired;
    bool found = false;
    for (int i = 1; i <= kSteps; ++i) {
        const float t = desired - span * (static_cast<float>(i) / static_cast<float>(kSteps));
        if (!blocked(t)) {
            freeR = t;
            blockedR = desired - span * (static_cast<float>(i - 1) / static_cast<float>(kSteps));
            found = true;
            break;
        }
    }
    if (!found) {
        return minDistance;
    }
    for (int i = 0; i < 7; ++i) {
        const float mid = 0.5f * (freeR + blockedR);
        if (blocked(mid)) {
            blockedR = mid;
        } else {
            freeR = mid;
        }
    }
    return freeR;
}

}  // namespace

FW_APP_EXPORT const fw::AppInfo* fwAppInfo() {
    static const fw::AppInfo info = {"BVH Ray-Traced Gallery (Lights / Multi-Object)", FW_APP_ABI_VERSION};
    return &info;
}

FW_APP_EXPORT bool fwAppInit(const fw::EngineApi* api, void** outState) {
    if (api == nullptr || outState == nullptr || api->abiVersion != FW_APP_ABI_VERSION) {
        return false;
    }
    auto state = std::make_unique<AppState>();
    state->api = api;

    const auto t0 = std::chrono::high_resolution_clock::now();
    buildScene(state->scene);
    state->primOrder.resize(state->scene.prims.size());
    for (size_t i = 0; i < state->primOrder.size(); ++i) {
        state->primOrder[i] = static_cast<int>(i);
    }
    state->nodes.reserve(state->scene.prims.size() * 2 + 4);
    BvhBuilder builder;
    builder.scene = &state->scene;
    builder.nodes = &state->nodes;
    builder.order = &state->primOrder;
    builder.build(0, static_cast<int>(state->scene.prims.size()), 0);
    state->leafCount = builder.leafCount;
    state->bvhMaxDepth = builder.maxDepth;
    const auto t1 = std::chrono::high_resolution_clock::now();
    state->buildMs = std::chrono::duration<float, std::milli>(t1 - t0).count();

    if (static_cast<int>(state->nodes.size()) > kMaxNodes ||
        static_cast<int>(state->scene.prims.size()) > kMaxPrims ||
        static_cast<int>(state->scene.mats.size()) > kMaxMats ||
        static_cast<int>(state->scene.lights.size()) > kMaxLights) {
        if (api->logMessage != nullptr) {
            api->logMessage(api->user, fw::LogLevel::Error, "bvh_scene: BVH/primitive/material/light limits exceeded.");
        }
        return false;
    }

    std::vector<Prim> gpuPrims(state->primOrder.size());
    for (size_t i = 0; i < state->primOrder.size(); ++i) {
        gpuPrims[i] = state->scene.prims[static_cast<size_t>(state->primOrder[i])];
    }
    auto measureBuild = [&](bool ok, const char* label) {
        if (!ok && api->logMessage != nullptr) {
            char err[160];
            std::snprintf(err, sizeof(err), "bvh_scene: failed to build %s accelerator.", label);
            api->logMessage(api->user, fw::LogLevel::Error, err);
        }
        return ok;
    };
    {
        const auto a0 = std::chrono::high_resolution_clock::now();
        const bool okDda = buildDdaAccel(gpuPrims, state->accelData[1], state->accelStats[1]);
        const auto a1 = std::chrono::high_resolution_clock::now();
        state->accelBuildMs[1] = std::chrono::duration<float, std::milli>(a1 - a0).count();
        const auto b0 = std::chrono::high_resolution_clock::now();
        const bool okOct = buildOctreeAccel(gpuPrims, state->accelData[2], state->accelStats[2]);
        const auto b1 = std::chrono::high_resolution_clock::now();
        state->accelBuildMs[2] = std::chrono::duration<float, std::milli>(b1 - b0).count();
        const auto c0 = std::chrono::high_resolution_clock::now();
        const bool okVdb = buildVdbAccel(gpuPrims, state->accelData[3], state->accelStats[3]);
        const auto c1 = std::chrono::high_resolution_clock::now();
        state->accelBuildMs[3] = std::chrono::duration<float, std::milli>(c1 - c0).count();
        const auto d0 = std::chrono::high_resolution_clock::now();
        const bool okSdf = buildSdfAccel(state->scene, gpuPrims, state->accelData[4], state->accelStats[4]);
        const auto d1 = std::chrono::high_resolution_clock::now();
        state->accelBuildMs[4] = std::chrono::duration<float, std::milli>(d1 - d0).count();
        if (!measureBuild(okDda, "DDA") || !measureBuild(okOct, "Octree") ||
            !measureBuild(okVdb, "VDB") || !measureBuild(okSdf, "SDF")) {
            return false;
        }
    }
    if (const char* v = std::getenv("BVH_ACCEL")) {
        state->accelMode = std::clamp(std::atoi(v), 0, 4);
    }

    applyLightingPreset(state->scene, 0);
    packScene(state->scene, state->nodes, state->primOrder, state->accelData[state->accelMode],
              state->packedBytes);

    if (api->createDynamicTexture2D == nullptr || api->updateDynamicTexture2D == nullptr) {
        if (api->logMessage != nullptr) {
            api->logMessage(api->user, fw::LogLevel::Error, "bvh_scene: dynamic 2D texture API unavailable.");
        }
        return false;
    }
    state->dataTexture = api->createDynamicTexture2D(api->user, kTexW, kTexH, state->packedBytes.data());
    if (state->dataTexture == 0 || state->dataTexture == FW_INVALID_TEXTURE) {
        if (api->logMessage != nullptr) {
            api->logMessage(api->user, fw::LogLevel::Error, "bvh_scene: failed to create BVH data texture.");
        }
        return false;
    }

    // Env overrides for screenshots / deterministic smoke tests.
    if (const char* v = std::getenv("BVH_YAW")) state->yaw = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("BVH_PITCH")) state->pitch = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("BVH_DIST")) state->distance = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("BVH_PANX")) state->panX = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("BVH_PANZ")) state->panZ = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("BVH_TIME")) state->sceneTime = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("BVH_PAUSE")) state->paused = std::atoi(v) != 0;
    if (const char* v = std::getenv("BVH_RENDER")) state->renderMode = std::clamp(std::atoi(v), 0, 2);
    int preset = 0;
    if (const char* v = std::getenv("BVH_LIGHT")) preset = std::clamp(std::atoi(v), 0, kLightingCount - 1);
    if (preset != 0) {
        uploadPreset(*state, preset, true);
    }
    if (const char* v = std::getenv("BVH_EXPO")) state->exposure = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("BVH_AA")) state->aa = std::clamp(std::atoi(v), 1, 4);
    if (const char* v = std::getenv("BVH_QUALITY")) state->quality = std::clamp(std::atoi(v), 0, 2);

    state->pitch = std::clamp(state->pitch, 0.04f, 1.15f);
    state->distance = std::clamp(state->distance, kMinDistance, kMaxDistance);
    state->panX = std::clamp(state->panX, -kMaxPan, kMaxPan);
    state->panZ = std::clamp(state->panZ, -kMaxPan, kMaxPan);
    updateHud(*state);

    if (api->setWindowTitle != nullptr) {
        api->setWindowTitle(api->user,
                            "BVH 实时光线追踪展厅 · 多物体与多光源（可切换加速结构 · 反射/折射/软阴影）");
    }
    if (api->logMessage != nullptr) {
        char message[384];
        std::snprintf(message, sizeof(message),
                      "BVH gallery initialized: %d primitives, %d BVH nodes (%d leaves, max depth %d), %d materials, "
                      "%d lights, build %.2f ms, data texture %dx%d, accel %s.",
                      static_cast<int>(state->scene.prims.size()), static_cast<int>(state->nodes.size()),
                      state->leafCount, state->bvhMaxDepth, static_cast<int>(state->scene.mats.size()),
                      static_cast<int>(state->scene.lights.size()), state->buildMs, kTexW, kTexH,
                      accelName(state->accelMode));
        api->logMessage(api->user, fw::LogLevel::Info, message);
        char accelMsg[768];
        std::snprintf(accelMsg, sizeof(accelMsg),
                      "BVH accelerators: DDA(%s) %.2f ms; Octree(%s) %.2f ms; VDB(%s) %.2f ms; SDF(%s) %.2f ms.",
                      state->accelStats[1].c_str(), state->accelBuildMs[1],
                      state->accelStats[2].c_str(), state->accelBuildMs[2],
                      state->accelStats[3].c_str(), state->accelBuildMs[3],
                      state->accelStats[4].c_str(), state->accelBuildMs[4]);
        api->logMessage(api->user, fw::LogLevel::Info, accelMsg);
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
    if (!state->paused) {
        state->sceneTime += dt;
    }
    const fw::Input& input = info->input;

    // --- Input ---------------------------------------------------------------
    bool hudDirty = false;
    for (int i = 0; i < kLightingCount; ++i) {
        if (input.keyPressed['1' + i] != 0 && state->presetIndex != i) {
            uploadPreset(*state, i, true);
            hudDirty = true;
        }
    }
    if (input.keyPressed['T'] != 0) {
        uploadPreset(*state, (state->presetIndex + 1) % kLightingCount, true);
        hudDirty = true;
    }
    if (input.keyPressed['M'] != 0) {
        state->renderMode = (state->renderMode + 1) % 3;
        hudDirty = true;
    }
    if (input.keyPressed['G'] != 0) {
        state->aa = (state->aa >= 4) ? 1 : (state->aa == 1 ? 2 : (state->aa == 2 ? 4 : 1));
        hudDirty = true;
    }
    if (input.keyPressed['Q'] != 0) {
        state->quality = (state->quality + 1) % 3;
        hudDirty = true;
    }
    if (input.keyPressed['V'] != 0) {
        state->accelMode = (state->accelMode + 1) % 5;
        repackAndUpload(*state, true);
        hudDirty = true;
        if (state->api != nullptr && state->api->logMessage != nullptr) {
            char message[192];
            if (state->accelMode == 0) {
                std::snprintf(message, sizeof(message), "Accelerator: %s (SAH BVH, %.2f ms)",
                              accelName(state->accelMode), state->buildMs);
            } else {
                std::snprintf(message, sizeof(message), "Accelerator: %s (%s, %.2f ms)",
                              accelName(state->accelMode),
                              state->accelStats[state->accelMode].c_str(),
                              state->accelBuildMs[state->accelMode]);
            }
            state->api->logMessage(state->api->user, fw::LogLevel::Info, message);
        }
    }
    if (input.keyPressed['O'] != 0) state->autoOrbit = !state->autoOrbit;
    if (input.keyPressed[VK_SPACE] != 0) state->paused = !state->paused;
    if (input.keyPressed['R'] != 0) {
        resetState(*state);
        hudDirty = false;
    }
    if (input.keyPressed[VK_OEM_4] != 0) {
        state->exposure = std::clamp(state->exposure - 0.08f, 0.25f, 2.50f);
        hudDirty = true;
    }
    if (input.keyPressed[VK_OEM_6] != 0) {
        state->exposure = std::clamp(state->exposure + 0.08f, 0.25f, 2.50f);
        hudDirty = true;
    }

    // --- Camera --------------------------------------------------------------
    if (input.mouseButtons[0] != 0) {
        if (!state->dragging) {
            state->dragging = true;
            state->lastMouseX = input.mouseX;
            state->lastMouseY = input.mouseY;
        }
        const float dx = input.mouseX - state->lastMouseX;
        const float dy = input.mouseY - state->lastMouseY;
        state->yaw -= dx * 0.0055f;
        state->pitch = std::clamp(state->pitch + dy * 0.0045f, 0.04f, 1.15f);
        state->lastMouseX = input.mouseX;
        state->lastMouseY = input.mouseY;
    } else {
        state->dragging = false;
    }
    if (input.scrollDelta != 0.0f) {
        state->distance = std::clamp(state->distance * std::exp(-input.scrollDelta * 0.12f), kMinDistance, kMaxDistance);
    }
    if (state->autoOrbit && !state->dragging) {
        state->yaw += dt * 0.16f;
    }
    const float panSpeed = (input.keys[VK_SHIFT] != 0 ? 2.6f : 1.15f) * dt;
    const float panFwdX = -std::sin(state->yaw);
    const float panFwdZ = -std::cos(state->yaw);
    const float panRightX = std::cos(state->yaw);
    const float panRightZ = -std::sin(state->yaw);
    if (input.keys['W'] != 0) {
        state->panX += panFwdX * panSpeed;
        state->panZ += panFwdZ * panSpeed;
    }
    if (input.keys['S'] != 0) {
        state->panX -= panFwdX * panSpeed;
        state->panZ -= panFwdZ * panSpeed;
    }
    if (input.keys['D'] != 0) {
        state->panX += panRightX * panSpeed;
        state->panZ += panRightZ * panSpeed;
    }
    if (input.keys['A'] != 0) {
        state->panX -= panRightX * panSpeed;
        state->panZ -= panRightZ * panSpeed;
    }
    state->panX = std::clamp(state->panX, -kMaxPan, kMaxPan);
    state->panZ = std::clamp(state->panZ, -kMaxPan, kMaxPan);
    if (hudDirty) {
        updateHud(*state);
    }

    const fw::Vec3 target = {state->panX, kTargetY, state->panZ};
    const float cp = std::cos(state->pitch);
    const float sp = std::sin(state->pitch);
    const fw::Vec3 orbitDir = {cp * std::sin(state->yaw), sp, cp * std::cos(state->yaw)};
    const float effectiveDistance = resolveCameraDistance(state->scene, target, orbitDir, state->distance);
    const fw::Vec3 eye = target + orbitDir * effectiveDistance;
    const fw::Vec3 forward = fw::normalize(target - eye);
    const fw::Vec3 right = fw::normalize(fw::cross(forward, {0.0f, 1.0f, 0.0f}));
    const fw::Vec3 up = fw::cross(right, forward);

    const float aspect = info->height > 0 ? static_cast<float>(info->width) / static_cast<float>(info->height) : 1.0f;
    const fw::Mat4 view = fw::lookAt(eye, target, {0.0f, 1.0f, 0.0f});
    const fw::Mat4 projection = fw::perspective(fw::radians(kFovYDeg), aspect, 0.05f, 60.0f);
    const fw::Mat4 viewProj = projection * view;

    // Camera-facing quad 1 m in front of the eye covering the view frustum.
    const float planeD = 1.0f;
    const float halfH = planeD * std::tan(fw::radians(kFovYDeg) * 0.5f);
    const float halfW = halfH * aspect;
    const fw::Vec3 center = eye + forward * planeD;
    const fw::Vec3 corners[4] = {
        center - right * halfW - up * halfH,
        center + right * halfW - up * halfH,
        center + right * halfW + up * halfH,
        center - right * halfW + up * halfH,
    };
    for (int i = 0; i < 4; ++i) {
        fw::Vertex& v = state->quadVertices[i];
        v.position[0] = corners[i].x;
        v.position[1] = corners[i].y;
        v.position[2] = corners[i].z;
        v.normal[0] = forward.x;
        v.normal[1] = forward.y;
        v.normal[2] = forward.z;
        v.color[0] = 1.0f;
        v.color[1] = 1.0f;
        v.color[2] = 1.0f;
        v.uv[0] = (i == 0 || i == 3) ? 0.0f : 1.0f;
        v.uv[1] = (i < 2) ? 0.0f : 1.0f;
    }

    const LightPreset& preset = kLightingPresets[std::clamp(state->presetIndex, 0, kLightingCount - 1)];

    // --- Frame output --------------------------------------------------------
    output->meshCount = 0;
    output->labelCount = 0;
    output->overlayCount = 0;
    output->clearColor[0] = 0.008f;
    output->clearColor[1] = 0.010f;
    output->clearColor[2] = 0.016f;
    output->clearColor[3] = 1.0f;
    output->skyTextureId = 0;
    std::memcpy(output->viewProj, viewProj.data(), sizeof(output->viewProj));
    output->cameraPosition[0] = eye.x;
    output->cameraPosition[1] = eye.y;
    output->cameraPosition[2] = eye.z;
    output->time = state->sceneTime;
    const fw::Vec3 sun = sunDirection(0.9f, 0.5f);
    output->lightPosition[0] = sun.x * 10000.0f;
    output->lightPosition[1] = sun.y * 10000.0f;
    output->lightPosition[2] = sun.z * 10000.0f;
    output->lightIntensity = 1.0f;
    for (int i = 0; i < 3; ++i) {
        output->lightColor[i] = 1.0f;
        output->skyTint[i] = 1.0f;
        output->pbrSkyAmbient[i] = preset.skyAmbient[i];
        output->pbrGroundAmbient[i] = preset.groundAmbient[i];
    }
    output->exposure = state->exposure;
    output->ambientColor[0] = 0.01f;
    output->ambientColor[1] = 0.012f;
    output->ambientColor[2] = 0.02f;
    output->cloud.enabled = 0;

    fw::MeshDraw& quad = output->meshes[output->meshCount++];
    quad.vertices = state->quadVertices;
    quad.vertexCount = 4;
    quad.indices = state->quadIndices;
    quad.indexCount = 6;
    const fw::Mat4 identity = fw::Mat4::identity();
    std::memcpy(quad.model, identity.data(), sizeof(quad.model));
    quad.textureId = state->dataTexture;
    quad.materialFlags = fw::MATERIAL_PBR | fw::MATERIAL_PBR_BVH_SCENE;
    quad.baseColor[0] = 1.0f;
    quad.baseColor[1] = 1.0f;
    quad.baseColor[2] = 1.0f;
    quad.baseColor[3] = static_cast<float>(state->aa);
    quad.specular = static_cast<float>(state->renderMode);
    quad.emissive = 1.0f;
    quad.roughness = static_cast<float>(state->quality);
    quad.metallic = static_cast<float>(state->accelMode);

    // Semi-transparent HUD backdrop card (overlay mesh drawn after the scene).
    {
        const float pd = 0.6f;
        const float ph = pd * std::tan(fw::radians(kFovYDeg) * 0.5f);
        const float pw = ph * aspect;
        const fw::Vec3 pc = eye + forward * pd;
        const float u0 = 0.016f;
        const float u1 = 0.600f;
        const float v0 = 0.018f;
        const float v1 = 0.138f;
        const float us[4] = {u0, u1, u1, u0};
        const float vs[4] = {v0, v0, v1, v1};
        for (int i = 0; i < 4; ++i) {
            const float nx = us[i] * 2.0f - 1.0f;
            const float ny = 1.0f - vs[i] * 2.0f;
            const fw::Vec3 pos = pc + right * (nx * pw) + up * (ny * ph);
            fw::Vertex& v = state->hudPanelVertices[i];
            v.position[0] = pos.x;
            v.position[1] = pos.y;
            v.position[2] = pos.z;
            v.normal[0] = forward.x;
            v.normal[1] = forward.y;
            v.normal[2] = forward.z;
            v.color[0] = 1.0f;
            v.color[1] = 1.0f;
            v.color[2] = 1.0f;
            v.uv[0] = 0.0f;
            v.uv[1] = 0.0f;
        }
        fw::MeshDraw& panel = output->meshes[output->meshCount++];
        panel.vertices = state->hudPanelVertices;
        panel.vertexCount = 4;
        panel.indices = state->hudPanelIndices;
        panel.indexCount = 6;
        std::memcpy(panel.model, identity.data(), sizeof(panel.model));
        panel.textureId = 0;
        panel.materialFlags = fw::MATERIAL_UNLIT | fw::MATERIAL_OVERLAY;
        panel.baseColor[0] = 0.010f;
        panel.baseColor[1] = 0.014f;
        panel.baseColor[2] = 0.026f;
        panel.baseColor[3] = 0.52f;
        panel.emissive = 1.0f;
    }

    // --- HUD text (outline + foreground, 12 overlays total) ------------------
    auto addOverlay = [&](const char* text, float x, float y, float sizePx, float r, float g, float b, float a) {
        if (text == nullptr || output->overlayCount >= FW_MAX_OVERLAYS_PER_FRAME) {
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
    auto addTextLine = [&](const char* text, float x, float y, float sizePx, float r, float g, float b) {
        addOverlay(text, x + 0.0016f, y, sizePx, 0.01f, 0.012f, 0.02f, 0.95f);
        addOverlay(text, x - 0.0016f, y, sizePx, 0.01f, 0.012f, 0.02f, 0.95f);
        addOverlay(text, x, y + 0.0022f, sizePx, 0.01f, 0.012f, 0.02f, 0.95f);
        addOverlay(text, x, y - 0.0022f, sizePx, 0.01f, 0.012f, 0.02f, 0.95f);
        addOverlay(text, x, y, sizePx, r, g, b, 1.0f);
    };
    const char* titleText = "BVH 实时光线追踪展厅 · 多物体 · 多光源 · 反射 / 折射 / 软阴影";
    addOverlay(titleText, 0.0265f, 0.0300f, 24.0f, 0.01f, 0.012f, 0.02f, 0.90f);
    addOverlay(titleText, 0.0250f, 0.0280f, 24.0f, 1.0f, 0.93f, 0.74f, 1.0f);
    addTextLine(state->infoLine, 0.0250f, 0.0820f, 11.5f, 0.95f, 0.97f, 1.0f);
    addTextLine(state->controlsLine, 0.0250f, 0.1100f, 10.5f, 0.82f, 0.90f, 0.98f);
}

FW_APP_EXPORT void fwAppShutdown(void* opaqueState) {
    auto* state = static_cast<AppState*>(opaqueState);
    if (state != nullptr) {
        if (state->api != nullptr && state->api->logMessage != nullptr) {
            state->api->logMessage(state->api->user, fw::LogLevel::Info, "BVH ray-traced gallery shutting down.");
        }
        delete state;
    }
}
