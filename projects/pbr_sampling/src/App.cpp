// PBR Book Chapter 8 — one fixed scene, eight sampling strategies in one frame.
//
// The scene, camera, materials, area light, path depth and sample budget are
// identical across all tiles. The shaders/scene.frag MATERIAL_PBR_SAMPLING_SCENE
// branch (shaders/sampling_scene.glsl) ray traces a Cornell-style room with a
// Stanford Dragon triangle mesh (clustered decimation + CPU BVH packed into a
// 512x512 RGBA8 dynamic data texture) and splits the viewport into a 4x2 grid:
//   1 Uniform Random hemisphere path tracing
//   2 Stratified / jittered hemisphere path tracing
//   3 Halton (2,3) low-discrepancy hemisphere path tracing
//   4 Sobol (Gray-code 2D) low-discrepancy hemisphere path tracing
//   5 Hammersley (i/N, base-2 radical inverse) hemisphere path tracing
//   6 Cosine-weighted hemisphere importance sampling
//   7 Area-light NEE + cosine BSDF continuation
//   8 MIS (balance heuristic, NEE + BSDF)
//
// Keys:
//   1-8     solo view of one strategy
//   0 / Tab back to 4x2 comparison grid
//   N       cycle samples per pixel (1 / 4 / 16 / 64)
//   Space   reseed deterministic sample sequence
//   R       reset view, SPP and seed
//
// Debug environment overrides: SAMPLE_SPP, SAMPLE_SEED, SAMPLE_VIEW (grid|1..8).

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
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace {

constexpr float kFovYDeg = 42.0f;
constexpr float kBarFraction = 0.085f;   // must match SAMP_BAR_FRACTION in shader
constexpr int kSppValues[] = {1, 4, 16, 64};
constexpr int kSppCount = static_cast<int>(sizeof(kSppValues) / sizeof(kSppValues[0]));
constexpr int kDefaultSppIndex = 2;      // 16 spp
constexpr uint32_t kDefaultSeed = 1337u;

enum class SamplingType : int {
    UniformRandom = 0,       // T0: uniform random hemisphere
    StratifiedJittered = 1,  // T1: stratified / jittered hemisphere
    LowDiscrepancyHalton = 2, // T2: Halton (2,3) low-discrepancy
    LowDiscrepancySobol = 3,  // T3: Sobol (Gray-code 2D) low-discrepancy
    LowDiscrepancyHammersley = 4, // T4: Hammersley (i/N, base-2 radical inverse)
    CosineHemisphere = 5,    // T5: cosine-weighted hemisphere importance sampling
    AreaLightNEE = 6,        // T6: explicit area-light next-event estimation
    MISBalance = 7,          // T7: multiple importance sampling (balance heuristic)
};

struct MethodInfo {
    SamplingType samplingType;
    const char* samplingTypeLabel;
    const char* tileLabel;
    const char* name;
    const char* detail;
};

constexpr MethodInfo kMethods[8] = {
    {SamplingType::UniformRandom, "T0 均匀半球随机", "1  采样类型 T0 · Uniform Random", "Uniform Random",
     "均匀随机半球采样（纯 Monte Carlo 路径追踪）"},
    {SamplingType::StratifiedJittered, "T1 分层抖动", "2  采样类型 T1 · Stratified / Jittered",
     "Stratified / Jittered", "分层抖动采样（8.3.1）"},
    {SamplingType::LowDiscrepancyHalton, "T2 低差异 Halton", "3  采样类型 T2 · Halton (2,3)",
     "Halton Low-Discrepancy", "Halton (2,3) 低差异序列（8.3.2）"},
    {SamplingType::LowDiscrepancySobol, "T3 Sobol 低差异", "4  采样类型 T3 · Sobol (Gray-code)",
     "Sobol Low-Discrepancy", "Sobol 2D 低差异序列（Gray code + 方向数 + CP 旋转，8.3.2）"},
    {SamplingType::LowDiscrepancyHammersley, "T4 Hammersley 低差异", "5  采样类型 T4 · Hammersley",
     "Hammersley Low-Discrepancy", "Hammersley 2D 低差异序列（i/N, Φ₂(i) + CP 旋转，8.3.2）"},
    {SamplingType::CosineHemisphere, "T5 余弦加权半球", "6  采样类型 T5 · Cosine Hemisphere",
     "Cosine-Weighted Hemisphere", "余弦加权半球重要性采样（8.6）"},
    {SamplingType::AreaLightNEE, "T6 面光源 NEE", "7  采样类型 T6 · Area Light NEE", "Area Light NEE",
     "面光源显式采样（Next Event Estimation）"},
    {SamplingType::MISBalance, "T7 MIS 平衡启发式", "8  采样类型 T7 · MIS (Balance)", "MIS (Balance Heuristic)",
     "多重重要性采样：NEE + BSDF（平衡启发式）"},
};

// ---------------------------------------------------------------------------
// Stanford Dragon mesh -> decimated clustered mesh -> SAH-like median BVH ->
// packed 512x512 RGBA8 data texture (texelFetch in sampling_scene.glsl).
//
// Layout (512x512 RGBA8):
//   texels 16 .. 16 + 16384*4 - 1 : BVH nodes, 4 texels (16 bytes) each:
//       u16 bmin.xyz (3x), u16 bmax.xyz (3x), u16 c0, u16 raw1
//       quantised against kDragonBBoxMin/Max; leaf raw1 = 0x8000 | count
//   texels 65552 ..               : triangles, 9 texels (36 bytes) each:
//       18 x u16 = 9 positions (bbox-unorm) + 9 normals (signed unorm)
// ---------------------------------------------------------------------------
constexpr int kBvhTexSize = 512;
constexpr int kBvhNodeBase = 16;
constexpr int kBvhMaxNodes = 8192;
constexpr int kBvhTriBase = kBvhNodeBase + kBvhMaxNodes * 4;
constexpr int kClusterGridX = 44;
constexpr int kClusterGridY = 32;
constexpr int kClusterGridZ = 20;
constexpr float kDragonScale = 0.64f;
constexpr float kDragonZOffset = -0.10f;
constexpr float kDragonBBoxMin[3] = {-0.706f, 0.0f, -0.418f};
constexpr float kDragonBBoxMax[3] = {0.706f, 0.995f, 0.218f};

struct DragonModelHeader {
    char magic[4];
    uint32_t version;
    uint32_t vertexCount;
    uint32_t indexCount;
};

struct DragonSourceVertex {
    float p[3];
    float n[3];
    float uv[2];
};

struct DragonVertex {
    float p[3];
    float n[3];
};

struct DragonTriangle {
    uint16_t v0, v1, v2;
    float bmin[3], bmax[3];
    float cx, cy, cz;
};

struct DragonBvhNode {
    float bmin[3], bmax[3];
    int firstTri;
    int count;
    int escape;
};

bool buildDragonBvhTexture(const std::filesystem::path& modelPath, std::vector<uint8_t>& pixels,
                           uint32_t& outTriangles, uint32_t& outNodes, std::string& error) {
    std::ifstream file(modelPath, std::ios::binary);
    if (!file) {
        error = "cannot open " + modelPath.string();
        return false;
    }
    DragonModelHeader header = {};
    file.read(reinterpret_cast<char*>(&header), sizeof(header));
    if (!file || std::memcmp(header.magic, "DRG1", 4) != 0 || header.version != 1 || header.vertexCount == 0 ||
        header.indexCount == 0 || (header.indexCount % 3) != 0) {
        error = "invalid DRG1 dragon model";
        return false;
    }
    std::vector<DragonSourceVertex> src(header.vertexCount);
    file.read(reinterpret_cast<char*>(src.data()),
              static_cast<std::streamsize>(src.size() * sizeof(DragonSourceVertex)));
    std::vector<uint32_t> indices(header.indexCount);
    file.read(reinterpret_cast<char*>(indices.data()),
              static_cast<std::streamsize>(indices.size() * sizeof(uint32_t)));
    if (!file) {
        error = "truncated dragon model data";
        return false;
    }

    float minP[3] = {1.0e30f, 1.0e30f, 1.0e30f};
    float maxP[3] = {-1.0e30f, -1.0e30f, -1.0e30f};
    for (const DragonSourceVertex& v : src) {
        for (int c = 0; c < 3; ++c) {
            minP[c] = std::min(minP[c], v.p[c]);
            maxP[c] = std::max(maxP[c], v.p[c]);
        }
    }
    const float span[3] = {std::max(maxP[0] - minP[0], 1.0e-5f), std::max(maxP[1] - minP[1], 1.0e-5f),
                           std::max(maxP[2] - minP[2], 1.0e-5f)};
    const int gridCount = kClusterGridX * kClusterGridY * kClusterGridZ;
    std::vector<int> grid(static_cast<size_t>(gridCount), -1);
    std::vector<int> remap(src.size(), 0);
    std::vector<DragonVertex> vertices;
    std::vector<uint32_t> counts;
    vertices.reserve(8192);
    counts.reserve(8192);
    for (size_t i = 0; i < src.size(); ++i) {
        const DragonSourceVertex& v = src[i];
        int ix = std::clamp(static_cast<int>((v.p[0] - minP[0]) / span[0] * kClusterGridX), 0, kClusterGridX - 1);
        int iy = std::clamp(static_cast<int>((v.p[1] - minP[1]) / span[1] * kClusterGridY), 0, kClusterGridY - 1);
        int iz = std::clamp(static_cast<int>((v.p[2] - minP[2]) / span[2] * kClusterGridZ), 0, kClusterGridZ - 1);
        const int slot = ix + iy * kClusterGridX + iz * kClusterGridX * kClusterGridY;
        int ci = grid[static_cast<size_t>(slot)];
        if (ci < 0) {
            ci = static_cast<int>(vertices.size());
            grid[static_cast<size_t>(slot)] = ci;
            vertices.push_back({{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}});
            counts.push_back(0);
        }
        remap[i] = ci;
        DragonVertex& dst = vertices[static_cast<size_t>(ci)];
        for (int c = 0; c < 3; ++c) {
            dst.p[c] += v.p[c];
        }
        ++counts[static_cast<size_t>(ci)];
    }
    for (size_t i = 0; i < vertices.size(); ++i) {
        const float inv = 1.0f / static_cast<float>(std::max(counts[i], 1u));
        DragonVertex& v = vertices[i];
        v.p[0] *= inv * kDragonScale;
        v.p[1] *= inv * kDragonScale;
        v.p[2] = v.p[2] * inv * kDragonScale + kDragonZOffset;
        v.n[0] = v.n[1] = v.n[2] = 0.0f;
    }

    std::vector<uint64_t> keys;
    keys.reserve(indices.size() / 3);
    for (size_t i = 0; i < indices.size(); i += 3) {
        uint32_t a = static_cast<uint32_t>(remap[indices[i]]);
        uint32_t b = static_cast<uint32_t>(remap[indices[i + 1]]);
        uint32_t c = static_cast<uint32_t>(remap[indices[i + 2]]);
        if (a == b || b == c || a == c) {
            continue;
        }
        if (a > b) std::swap(a, b);
        if (b > c) std::swap(b, c);
        if (a > b) std::swap(a, b);
        keys.push_back(static_cast<uint64_t>(a) | (static_cast<uint64_t>(b) << 16) |
                       (static_cast<uint64_t>(c) << 32));
    }
    std::sort(keys.begin(), keys.end());
    keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
    if (keys.empty() || keys.size() > 60000) {
        error = "cluster decimation produced no usable triangles";
        return false;
    }

    std::vector<DragonTriangle> triangles;
    triangles.reserve(keys.size());
    for (uint64_t key : keys) {
        DragonTriangle tri = {};
        tri.v0 = static_cast<uint16_t>(key & 0xFFFFu);
        tri.v1 = static_cast<uint16_t>((key >> 16) & 0xFFFFu);
        tri.v2 = static_cast<uint16_t>((key >> 32) & 0xFFFFu);
        const float* p0 = vertices[tri.v0].p;
        const float* p1 = vertices[tri.v1].p;
        const float* p2 = vertices[tri.v2].p;
        const float e1[3] = {p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]};
        const float e2[3] = {p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2]};
        const float nx = e1[1] * e2[2] - e1[2] * e2[1];
        const float ny = e1[2] * e2[0] - e1[0] * e2[2];
        const float nz = e1[0] * e2[1] - e1[1] * e2[0];
        for (uint16_t vi : {tri.v0, tri.v1, tri.v2}) {
            vertices[vi].n[0] += nx;
            vertices[vi].n[1] += ny;
            vertices[vi].n[2] += nz;
        }
        for (int c = 0; c < 3; ++c) {
            tri.bmin[c] = std::min({p0[c], p1[c], p2[c]});
            tri.bmax[c] = std::max({p0[c], p1[c], p2[c]});
        }
        tri.cx = (p0[0] + p1[0] + p2[0]) / 3.0f;
        tri.cy = (p0[1] + p1[1] + p2[1]) / 3.0f;
        tri.cz = (p0[2] + p1[2] + p2[2]) / 3.0f;
        triangles.push_back(tri);
    }
    for (DragonVertex& v : vertices) {
        const float len = std::sqrt(v.n[0] * v.n[0] + v.n[1] * v.n[1] + v.n[2] * v.n[2]);
        if (len > 1.0e-12f) {
            v.n[0] /= len;
            v.n[1] /= len;
            v.n[2] /= len;
        } else {
            v.n[0] = 0.0f;
            v.n[1] = 1.0f;
            v.n[2] = 0.0f;
        }
    }

    std::vector<uint32_t> order(triangles.size());
    for (size_t i = 0; i < order.size(); ++i) {
        order[i] = static_cast<uint32_t>(i);
    }
    std::vector<DragonBvhNode> nodes;
    nodes.reserve(16384);
    bool overflow = false;
    std::function<int(int, int, int)> build = [&](int first, int count, int depth) -> int {
        if (nodes.size() >= static_cast<size_t>(kBvhMaxNodes)) {
            overflow = true;
            return -1;
        }
        const int nodeIndex = static_cast<int>(nodes.size());
        nodes.push_back({});
        float bmin[3] = {1.0e30f, 1.0e30f, 1.0e30f};
        float bmax[3] = {-1.0e30f, -1.0e30f, -1.0e30f};
        float cmin[3] = {1.0e30f, 1.0e30f, 1.0e30f};
        float cmax[3] = {-1.0e30f, -1.0e30f, -1.0e30f};
        for (int i = first; i < first + count; ++i) {
            const DragonTriangle& t = triangles[order[static_cast<size_t>(i)]];
            for (int c = 0; c < 3; ++c) {
                bmin[c] = std::min(bmin[c], t.bmin[c]);
                bmax[c] = std::max(bmax[c], t.bmax[c]);
            }
            cmin[0] = std::min(cmin[0], t.cx); cmax[0] = std::max(cmax[0], t.cx);
            cmin[1] = std::min(cmin[1], t.cy); cmax[1] = std::max(cmax[1], t.cy);
            cmin[2] = std::min(cmin[2], t.cz); cmax[2] = std::max(cmax[2], t.cz);
        }
        if (count <= 4 || depth >= 24) {
            nodes[static_cast<size_t>(nodeIndex)] = {bmin[0], bmin[1], bmin[2], bmax[0], bmax[1], bmax[2], first,
                                                     count, nodeIndex + 1};
            return nodeIndex;
        }
        int axis = 0;
        if (cmax[1] - cmin[1] > cmax[axis] - cmin[axis]) axis = 1;
        if (cmax[2] - cmin[2] > cmax[axis] - cmin[axis]) axis = 2;
        const int mid = first + count / 2;
        std::nth_element(order.begin() + first, order.begin() + mid, order.begin() + first + count,
                         [&](uint32_t a, uint32_t b) {
                             const DragonTriangle& ta = triangles[a];
                             const DragonTriangle& tb = triangles[b];
                             const float va = axis == 0 ? ta.cx : (axis == 1 ? ta.cy : ta.cz);
                             const float vb = axis == 0 ? tb.cx : (axis == 1 ? tb.cy : tb.cz);
                             return va < vb;
                         });
        build(first, mid - first, depth + 1);
        build(mid, first + count - mid, depth + 1);
        if (overflow) {
            return -1;
        }
        // DFS preorder layout: left child = nodeIndex + 1, right child follows
        // the left subtree; escape = first node after this subtree. The shader
        // traverses without a dynamically indexed stack array (which Intel GPUs
        // spill to slow local memory).
        nodes[static_cast<size_t>(nodeIndex)] = {bmin[0], bmin[1], bmin[2], bmax[0], bmax[1], bmax[2], 0, 0,
                                                 static_cast<int>(nodes.size())};
        return nodeIndex;
    };
    if (build(0, static_cast<int>(triangles.size()), 0) != 0 || overflow || order.empty()) {
        error = "dragon BVH build failed";
        return false;
    }

    pixels.assign(static_cast<size_t>(kBvhTexSize) * kBvhTexSize * 4, 0);
    auto putU16 = [&](size_t byteOffset, uint16_t value) {
        pixels[byteOffset] = static_cast<uint8_t>(value & 0xFFu);
        pixels[byteOffset + 1] = static_cast<uint8_t>((value >> 8) & 0xFFu);
    };
    auto quantize = [](float v, float lo, float hi) -> uint16_t {
        const float t = std::clamp((v - lo) / std::max(hi - lo, 1.0e-6f), 0.0f, 1.0f);
        return static_cast<uint16_t>(std::lround(t * 65535.0f));
    };
    putU16(0, static_cast<uint16_t>(nodes.size()));
    putU16(2, static_cast<uint16_t>(order.size()));
    for (size_t i = 0; i < nodes.size(); ++i) {
        const DragonBvhNode& n = nodes[i];
        const size_t byteBase = static_cast<size_t>(kBvhNodeBase + static_cast<int>(i) * 4) * 4;
        for (int c = 0; c < 3; ++c) {
            putU16(byteBase + static_cast<size_t>(c * 2), quantize(n.bmin[c], kDragonBBoxMin[c], kDragonBBoxMax[c]));
            putU16(byteBase + static_cast<size_t>(6 + c * 2),
                   quantize(n.bmax[c], kDragonBBoxMin[c], kDragonBBoxMax[c]));
        }
        const int escape = std::clamp(n.escape, 0, kBvhMaxNodes - 1);
        if (n.count > 0) {
            const int encoded = 0x8000 | ((n.count - 1) << 13) | escape;
            putU16(byteBase + 12, static_cast<uint16_t>(n.firstTri));
            putU16(byteBase + 14, static_cast<uint16_t>(encoded));
        } else {
            putU16(byteBase + 12, 0);
            putU16(byteBase + 14, static_cast<uint16_t>(escape));
        }
    }
    for (size_t i = 0; i < order.size(); ++i) {
        const DragonTriangle& t = triangles[order[i]];
        const uint16_t vi[3] = {t.v0, t.v1, t.v2};
        uint16_t values[18] = {};
        for (int v = 0; v < 3; ++v) {
            const DragonVertex& vert = vertices[vi[v]];
            for (int c = 0; c < 3; ++c) {
                values[v * 3 + c] = quantize(vert.p[c], kDragonBBoxMin[c], kDragonBBoxMax[c]);
                const float nEncoded = std::clamp(vert.n[c] * 0.5f + 0.5f, 0.0f, 1.0f);
                values[9 + v * 3 + c] = static_cast<uint16_t>(std::lround(nEncoded * 65535.0f));
            }
        }
        const size_t byteBase = static_cast<size_t>(kBvhTriBase + static_cast<int>(i) * 9) * 4;
        for (int j = 0; j < 9; ++j) {
            putU16(byteBase + static_cast<size_t>(j * 4), values[j * 2]);
            putU16(byteBase + static_cast<size_t>(j * 4 + 2), values[j * 2 + 1]);
        }
    }
    outTriangles = static_cast<uint32_t>(order.size());
    outNodes = static_cast<uint32_t>(nodes.size());
    return true;
}

struct AppState {
    const fw::EngineApi* api = nullptr;
    uint32_t dragonTexture = 0;
    uint32_t dragonTriangleCount = 0;
    uint32_t dragonNodeCount = 0;

    fw::Vertex quadVertices[4] = {};
    uint32_t quadIndices[6] = {0, 1, 2, 0, 2, 3};
    fw::Vertex barVertices[4] = {};
    uint32_t barIndices[6] = {0, 1, 2, 0, 2, 3};

    int sppIndex = kDefaultSppIndex;
    int viewMode = 0;  // 0 = 4x2 grid, 1..8 = solo method
    uint32_t seed = kDefaultSeed;

    char titleLine[256] = {};
    char infoLine[512] = {};
    char soloLabel[160] = {};
};

int nearestSppIndex(int value) {
    int best = kDefaultSppIndex;
    int bestDiff = 1 << 30;
    for (int i = 0; i < kSppCount; ++i) {
        const int diff = std::abs(kSppValues[i] - value);
        if (diff < bestDiff) {
            bestDiff = diff;
            best = i;
        }
    }
    return best;
}

void logInfo(const AppState& state, const char* message) {
    if (state.api != nullptr && state.api->logMessage != nullptr) {
        state.api->logMessage(state.api->user, fw::LogLevel::Info, message);
    }
}

void updateHudText(AppState& state) {
    const int spp = kSppValues[state.sppIndex];
    if (state.viewMode >= 1 && state.viewMode <= 8) {
        const MethodInfo& m = kMethods[state.viewMode - 1];
        std::snprintf(state.titleLine, sizeof(state.titleLine),
                      "PBR Book 第8章采样对比 · 单独查看：采样类型 %s（%s）", m.samplingTypeLabel, m.name);
        std::snprintf(state.infoLine, sizeof(state.infoLine),
                      "采样类型 %s · %s · SPP %d · Seed %u · 0/Tab 返回 4×2 · N 切换 SPP · Space 换种子 · R 重置",
                      m.samplingTypeLabel, m.detail, spp, state.seed);
        std::snprintf(state.soloLabel, sizeof(state.soloLabel), "PBR Ch.8  采样类型 %s  ·  %s  (%d spp)",
                      m.samplingTypeLabel, m.name, spp);
    } else {
        std::snprintf(state.titleLine, sizeof(state.titleLine),
                      "PBR Book 第8章采样对比 · 同一场景 / 同一相机 / 相同采样预算 · 采样类型 T0–T7");
        std::snprintf(state.infoLine, sizeof(state.infoLine),
                      "采样类型 T0–T7 · SPP %d · Seed %u · 1-8 单独查看 · 0/Tab 返回 4×2 · N 切换 SPP (1/4/16/64) · Space 换种子 · R 重置",
                      spp, state.seed);
        state.soloLabel[0] = '\0';
    }
}

void buildCameraQuad(fw::Vertex* vertices, const fw::Vec3& eye, const fw::Vec3& forward,
                     const fw::Vec3& right, const fw::Vec3& up, float planeD, float aspect,
                     float ndcY0, float ndcY1) {
    const float halfH = planeD * std::tan(fw::radians(kFovYDeg) * 0.5f);
    const float halfW = halfH * aspect;
    const fw::Vec3 center = eye + forward * planeD;
    const float x0 = -halfW;
    const float x1 = halfW;
    const float y0 = ndcY0 * halfH;
    const float y1 = ndcY1 * halfH;
    const fw::Vec3 corners[4] = {
        center + right * x0 + up * y0,
        center + right * x1 + up * y0,
        center + right * x1 + up * y1,
        center + right * x0 + up * y1,
    };
    const float uvs[4][2] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}};
    for (int i = 0; i < 4; ++i) {
        fw::Vertex& v = vertices[i];
        v.position[0] = corners[i].x;
        v.position[1] = corners[i].y;
        v.position[2] = corners[i].z;
        v.normal[0] = forward.x;
        v.normal[1] = forward.y;
        v.normal[2] = forward.z;
        v.color[0] = 1.0f;
        v.color[1] = 1.0f;
        v.color[2] = 1.0f;
        v.uv[0] = uvs[i][0];
        v.uv[1] = uvs[i][1];
    }
}

}  // namespace

FW_APP_EXPORT const fw::AppInfo* fwAppInfo() {
    static const fw::AppInfo info = {"PBR Sampling (Chapter 8)", FW_APP_ABI_VERSION};
    return &info;
}

FW_APP_EXPORT bool fwAppInit(const fw::EngineApi* api, void** outState) {
    if (api == nullptr || outState == nullptr || api->abiVersion != FW_APP_ABI_VERSION) {
        return false;
    }

    auto state = std::make_unique<AppState>();
    state->api = api;

    const char* assetDir = api->getAssetDirectory != nullptr ? api->getAssetDirectory(api->user) : nullptr;
    if (assetDir == nullptr || api->createDynamicTexture2D == nullptr) {
        if (api->logMessage != nullptr) {
            api->logMessage(api->user, fw::LogLevel::Error,
                            "PBR sampling: asset directory or dynamic texture API unavailable.");
        }
        return false;
    }
    {
        std::vector<uint8_t> bvhPixels;
        std::string bvhError;
        if (!buildDragonBvhTexture(std::filesystem::path(assetDir) / "stanford_dragon" / "dragon.model",
                                   bvhPixels, state->dragonTriangleCount, state->dragonNodeCount, bvhError)) {
            if (api->logMessage != nullptr) {
                const std::string message = "PBR sampling: failed to build stanford dragon BVH: " + bvhError;
                api->logMessage(api->user, fw::LogLevel::Error, message.c_str());
            }
            return false;
        }
        state->dragonTexture =
            api->createDynamicTexture2D(api->user, static_cast<uint32_t>(kBvhTexSize),
                                        static_cast<uint32_t>(kBvhTexSize), bvhPixels.data());
        if (state->dragonTexture == 0 || state->dragonTexture == FW_INVALID_TEXTURE) {
            if (api->logMessage != nullptr) {
                api->logMessage(api->user, fw::LogLevel::Error,
                                "PBR sampling: failed to create dragon BVH data texture.");
            }
            return false;
        }
    }

    if (const char* v = std::getenv("SAMPLE_SPP")) {
        state->sppIndex = nearestSppIndex(std::atoi(v));
    }
    if (const char* v = std::getenv("SAMPLE_SEED")) {
        state->seed = static_cast<uint32_t>(std::strtoul(v, nullptr, 10));
    }
    if (const char* v = std::getenv("SAMPLE_VIEW")) {
        if (std::strcmp(v, "grid") == 0 || std::strcmp(v, "0") == 0) {
            state->viewMode = 0;
        } else {
            const int m = std::atoi(v);
            if (m >= 1 && m <= 8) {
                state->viewMode = m;
            }
        }
    }
    updateHudText(*state);

    if (api->setWindowTitle != nullptr) {
        api->setWindowTitle(api->user, "PBR Book Ch.8 Sampling — Same Scene Comparison (Uniform / Stratified / Halton / Sobol / Hammersley / Cosine / NEE / MIS)");
    }
    if (api->logMessage != nullptr) {
        char message[400];
        std::snprintf(message, sizeof(message),
                      "PBR sampling initialized: %s, SPP %d, seed %u, 8 strategies, Cornell room with Stanford dragon "
                      "(%u tris, %u BVH nodes).",
                      state->viewMode == 0 ? "4x2 grid" : "solo view", kSppValues[state->sppIndex], state->seed,
                      state->dragonTriangleCount, state->dragonNodeCount);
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

    const fw::Input& input = info->input;
    bool changed = false;
    for (int i = 0; i < 8; ++i) {
        if (input.keyPressed['1' + i] != 0) {
            state->viewMode = i + 1;
            changed = true;
        }
    }
    if (input.keyPressed['0'] != 0 || input.keyPressed[VK_TAB] != 0) {
        state->viewMode = 0;
        changed = true;
    }
    if (input.keyPressed['N'] != 0) {
        state->sppIndex = (state->sppIndex + 1) % kSppCount;
        changed = true;
    }
    if (input.keyPressed[VK_SPACE] != 0) {
        state->seed += 7919u;
        changed = true;
    }
    if (input.keyPressed['R'] != 0) {
        state->sppIndex = kDefaultSppIndex;
        state->viewMode = 0;
        state->seed = kDefaultSeed;
        changed = true;
    }
    if (changed) {
        updateHudText(*state);
    }

    const int width = static_cast<int>(info->width);
    const int height = static_cast<int>(info->height);
    const float gridHeight = 1.0f - kBarFraction;
    const bool grid = state->viewMode == 0;
    const float tileW = grid ? static_cast<float>(width) / 4.0f : static_cast<float>(width);
    const float tileH = grid ? static_cast<float>(height) * gridHeight * 0.5f
                             : static_cast<float>(height) * gridHeight;
    const float tileAspect = tileW / std::max(tileH, 1.0f);

    // Fixed shared camera; every tile uses the exact same view. Eye distance is
    // chosen for the 4x2 tile aspect (portrait-ish tiles) so the room fills
    // the frame; solo mode uses the same camera.
    const fw::Vec3 eye = {0.0f, 0.92f, 3.60f};
    const fw::Vec3 target = {0.0f, 0.94f, -0.20f};
    const fw::Vec3 forward = fw::normalize(target - eye);
    const fw::Vec3 right = fw::normalize(fw::cross(forward, {0.0f, 1.0f, 0.0f}));
    const fw::Vec3 up = fw::cross(right, forward);

    const fw::Mat4 view = fw::lookAt(eye, target, {0.0f, 1.0f, 0.0f});
    const fw::Mat4 projection = fw::perspective(fw::radians(kFovYDeg), tileAspect, 0.1f, 30.0f);
    const fw::Mat4 viewProj = projection * view;

    // Fullscreen quad covering the window under the tile-aspect projection.
    buildCameraQuad(state->quadVertices, eye, forward, right, up, 1.0f, tileAspect, -1.0f, 1.0f);
    // Bottom HUD strip (dark translucent overlay).
    buildCameraQuad(state->barVertices, eye, forward, right, up, 0.6f, tileAspect,
                    -1.0f, -1.0f + 2.0f * kBarFraction);

    output->meshCount = 0;
    output->labelCount = 0;
    output->overlayCount = 0;
    output->clearColor[0] = 0.004f;
    output->clearColor[1] = 0.006f;
    output->clearColor[2] = 0.010f;
    output->clearColor[3] = 1.0f;
    output->skyTextureId = 0;
    std::memcpy(output->viewProj, viewProj.data(), sizeof(output->viewProj));
    output->cameraPosition[0] = eye.x;
    output->cameraPosition[1] = eye.y;
    output->cameraPosition[2] = eye.z;
    output->time = info->totalTime;
    output->lightPosition[0] = 0.0f;
    output->lightPosition[1] = 2.0f;
    output->lightPosition[2] = -0.22f;
    output->lightIntensity = 1.0f;
    output->lightColor[0] = 1.0f;
    output->lightColor[1] = 1.0f;
    output->lightColor[2] = 1.0f;
    output->exposure = 1.0f;
    output->ambientColor[0] = 0.0f;
    output->ambientColor[1] = 0.0f;
    output->ambientColor[2] = 0.0f;
    output->cloud.enabled = 0;

    const fw::Mat4 identity = fw::Mat4::identity();

    // Ray-traced sampling comparison quad.
    {
        fw::MeshDraw& quad = output->meshes[output->meshCount++];
        quad.vertices = state->quadVertices;
        quad.vertexCount = 4;
        quad.indices = state->quadIndices;
        quad.indexCount = 6;
        std::memcpy(quad.model, identity.data(), sizeof(quad.model));
        quad.textureId = state->dragonTexture;
        quad.materialFlags = fw::MATERIAL_PBR | fw::MATERIAL_PBR_SAMPLING_SCENE;
        quad.baseColor[0] = 1.0f;
        quad.baseColor[1] = 1.0f;
        quad.baseColor[2] = 1.0f;
        quad.baseColor[3] = static_cast<float>(kSppValues[state->sppIndex]);
        quad.specular = static_cast<float>(state->viewMode);
        quad.emissive = 1.0f;
        quad.roughness = static_cast<float>(state->seed);
        quad.metallic = 0.0f;
    }

    // Dark bottom HUD bar.
    {
        fw::MeshDraw& bar = output->meshes[output->meshCount++];
        bar.vertices = state->barVertices;
        bar.vertexCount = 4;
        bar.indices = state->barIndices;
        bar.indexCount = 6;
        std::memcpy(bar.model, identity.data(), sizeof(bar.model));
        bar.textureId = 0;
        bar.materialFlags = fw::MATERIAL_UNLIT | fw::MATERIAL_OVERLAY;
        bar.baseColor[0] = 0.006f;
        bar.baseColor[1] = 0.009f;
        bar.baseColor[2] = 0.015f;
        bar.baseColor[3] = 0.88f;
        bar.emissive = 1.0f;
    }

    // HUD text (6 tile labels + 2 global lines = 8 overlays in grid mode).
    auto addOverlay = [&](const char* text, float x, float y, float sizePx, float r, float g, float b, float a) {
        if (text == nullptr || text[0] == '\0' || output->overlayCount >= FW_MAX_OVERLAYS_PER_FRAME) {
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

    if (grid) {
        const float tileScreenH = gridHeight * 0.5f;
        for (int row = 0; row < 2; ++row) {
            for (int col = 0; col < 4; ++col) {
                const int index = row * 4 + col;
                addOverlay(kMethods[index].tileLabel, static_cast<float>(col) / 4.0f + 0.0045f,
                           static_cast<float>(row) * tileScreenH + 0.0045f, 10.5f, 0.92f, 0.96f, 1.0f, 0.96f);
            }
        }
    } else {
        addOverlay(state->soloLabel, 0.012f, 0.008f, 15.0f, 0.93f, 0.96f, 1.0f, 0.98f);
    }

    addOverlay(state->titleLine, 0.012f, 0.9165f, 14.5f, 1.0f, 0.91f, 0.70f, 1.0f);
    addOverlay(state->infoLine, 0.012f, 0.9420f, 10.5f, 0.88f, 0.93f, 1.0f, 0.96f);
    addOverlay("1-8 单独查看 / 0 返回总览 / N SPP / Space 换种子 / R 重置", 0.012f, 0.9625f, 10.0f,
               0.72f, 0.80f, 0.90f, 0.92f);
}

FW_APP_EXPORT void fwAppShutdown(void* opaqueState) {
    auto* state = static_cast<AppState*>(opaqueState);
    if (state != nullptr) {
        if (state->api != nullptr && state->api->logMessage != nullptr) {
            state->api->logMessage(state->api->user, fw::LogLevel::Info, "PBR sampling scene shutting down.");
        }
        delete state;
    }
}
