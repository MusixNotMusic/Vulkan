// PBRT Chapter 10.4 — Image Texture (MIP maps + Point / Bilinear / Trilinear /
// EWA anisotropic filtering, wrap modes, scale and invert) with PBRT 10.5.4
// bump mapping on the floor tiles derived from height data stored in texture
// alpha.
//
// The shader branch MATERIAL_PBR_IMAGETEX_SCENE (shaders/image_texture_scene.glsl)
// traces a dark studio with a strongly foreshortened ornamental-tile floor, a
// glossy image-mapped orb on a pedestal and a framed planar panel showing the
// full image at magnification. A single 1024x1024 CPU-generated ornamental tile
// image (dynamic RGBA8, 11 GPU mip levels, colour RGB + tile-relief height in A)
// is evaluated with the PBRT 10.4 image texture pipeline:
//   0 2x2 comparison grid : Point / Bilinear / Trilinear / EWA 8x
//   1 Point, 2 Bilinear, 3 Trilinear, 4 EWA (maxAnisotropy 8), 5 Footprint Debug
//   W cycles wrap mode (Repeat / Clamp / Black)
//   I toggles invert (1 - rgb), B toggles bump mapping, [ / ] texture scale,
//   R resets
//
// Keys: 0 grid, 1..4 solo filters, 5 footprint debug heat-map, Tab cycles;
//       W wrap, I invert, B bump, [ / ] texture scale, R reset.
// Debug env overrides: IMAGETEX_VIEW, IMAGETEX_WRAP, IMAGETEX_SCALE,
// IMAGETEX_INVERT, IMAGETEX_BUMP.

#include "framework/AppApi.h"
#include "framework/Math.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <thread>
#include <vector>

namespace {

constexpr float kFovYDeg = 38.0f;
constexpr float kTopBarFraction = 0.090f;
constexpr float kBottomBarFraction = 0.105f;
constexpr int kImageSize = 1024;
constexpr float kPi = 3.14159265358979323846f;

struct Rgb {
    float r;
    float g;
    float b;
};

struct AppState {
    const fw::EngineApi* api = nullptr;
    uint32_t textureId = 0;

    fw::Vertex quadVertices[4] = {};
    uint32_t quadIndices[6] = {0, 1, 2, 0, 2, 3};
    fw::Vertex topBarVertices[4] = {};
    fw::Vertex bottomBarVertices[4] = {};
    fw::Vertex badgeVertices[4][4] = {};
    fw::Vertex dividerVertices[2][4] = {};
    uint32_t overlayIndices[6] = {0, 1, 2, 0, 2, 3};

    int viewMode = 0;  // 0 grid, 1 Point, 2 Bilinear, 3 Trilinear, 4 EWA, 5 debug
    int wrapMode = 0;  // 0 Repeat, 1 Clamp, 2 Black
    float texScale = 1.0f;
    bool invert = false;
    bool bump = true;  // floor tile bump mapping from texture alpha height data

    char titleLine[256] = {};
    char sceneLine[512] = {};
    char infoLine[768] = {};
};

const char* const kWrapNames[3] = {"Repeat", "Clamp", "Black"};

float smoothStep(float e0, float e1, float x) {
    const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

Rgb mixRgb(const Rgb& a, const Rgb& b, float t) {
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
}

float discMask(float r, float radius, float aa) {
    return 1.0f - smoothStep(radius - aa, radius + aa, r);
}

float ringMask(float r, float r0, float r1, float aa) {
    return smoothStep(r0 - aa, r0 + aa, r) * (1.0f - smoothStep(r1 - aa, r1 + aa, r));
}

// ---------------------------------------------------------------------------
// 1024x1024 ornamental tile image texture (seamless repeat, rich fine detail
// so that minification / anisotropic filtering differences are obvious).
// ---------------------------------------------------------------------------

Rgb evalImageTile(float u, float v, float& outHeight) {
    const Rgb cream = {0.78f, 0.72f, 0.58f};
    const Rgb ivory = {0.86f, 0.82f, 0.70f};
    const Rgb navy = {0.012f, 0.022f, 0.050f};
    const Rgb teal = {0.012f, 0.095f, 0.125f};
    const Rgb coral = {0.82f, 0.16f, 0.045f};
    const Rgb gold = {0.90f, 0.55f, 0.10f};

    const float x = u - 0.5f;
    const float y = v - 0.5f;
    const float r = std::sqrt(x * x + y * y);
    const float th = std::atan2(y, x);
    const float aa = 1.3f / static_cast<float>(kImageSize);

    Rgb col = cream;
    const float var = 0.5f + 0.5f * std::sin(2.0f * kPi * u * 2.0f) *
                                  std::sin(2.0f * kPi * v * 2.0f);
    col = mixRgb(col, ivory, var * 0.18f);

    // Height field stored in the texture alpha channel (fed to PBRT 10.5.4
    // bump mapping). Wide smooth transitions give clean bevels/domes instead of
    // single-texel spikes. Units are normalized (scaled in the shader).
    const float hSoft = 0.008f;
    float h = 0.50f;

    // Subtle diagonal lattice in the cream field (periodic, tileable).
    {
        auto lineDist = [](float c, float period) {
            return std::fabs(c / period - std::round(c / period)) * period;
        };
        const float lat = std::min(lineDist(u + v, 0.25f), lineDist(u - v, 0.25f));
        const float latMask = 1.0f - smoothStep(0.003f, 0.007f, lat);
        col = mixRgb(col, teal, latMask * 0.22f);
        h += (0.47f - h) * latMask * 0.55f;
    }

    // Decorative ring under the checker strip.
    col = mixRgb(col, cream, ringMask(r, 0.385f, 0.425f, aa));
    h += (0.55f - h) * ringMask(r, 0.385f, 0.425f, hSoft);

    // 64-sector ivory / navy checker ring: alternating raised / recessed teeth.
    {
        const int sector = static_cast<int>(std::floor((th / (2.0f * kPi) + 0.5f) * 64.0f));
        const float band = smoothStep(0.385f - aa, 0.385f + aa, r) *
                           (1.0f - smoothStep(0.425f - aa, 0.425f + aa, r));
        if ((sector & 1) == 0) {
            col = mixRgb(col, navy, band);
        } else {
            col = mixRgb(col, ivory, band);
        }
        const float hBand = smoothStep(0.385f - hSoft, 0.385f + hSoft, r) *
                            (1.0f - smoothStep(0.425f - hSoft, 0.425f + hSoft, r));
        h += (((sector & 1) == 0 ? 0.41f : 0.67f) - h) * hBand * 0.90f;
    }
    col = mixRgb(col, gold, (1.0f - smoothStep(0.009f - aa, 0.009f + aa, std::fabs(r - 0.385f))));
    col = mixRgb(col, gold, (1.0f - smoothStep(0.005f - aa, 0.005f + aa, std::fabs(r - 0.378f))));
    col = mixRgb(col, navy, (1.0f - smoothStep(0.005f - aa, 0.005f + aa, std::fabs(r - 0.4275f))));
    h += (0.65f - h) * (1.0f - smoothStep(0.007f, 0.015f, std::fabs(r - 0.3815f)));
    h += (0.62f - h) * (1.0f - smoothStep(0.006f, 0.014f, std::fabs(r - 0.4275f)));

    // 24 alternating coral / teal raised dots around the medallion.
    for (int k = 0; k < 24; ++k) {
        const float ang = static_cast<float>(k) * (2.0f * kPi / 24.0f) + kPi / 24.0f;
        const float cx = 0.455f * std::cos(ang);
        const float cy = 0.455f * std::sin(ang);
        const float d = std::sqrt((x - cx) * (x - cx) + (y - cy) * (y - cy));
        col = mixRgb(col, (k & 1) ? coral : teal, discMask(d, 0.011f, aa));
        const float dome = 1.0f - smoothStep(0.0f, 0.016f, d);
        h += 0.17f * dome;
    }

    // Outer medallion rings.
    col = mixRgb(col, navy, ringMask(r, 0.334f, 0.348f, aa));
    col = mixRgb(col, gold, ringMask(r, 0.325f, 0.334f, aa));
    col = mixRgb(col, teal, discMask(r, 0.325f, aa));
    h += (0.38f - h) * ringMask(r, 0.334f, 0.348f, hSoft);
    h += (0.68f - h) * ringMask(r, 0.325f, 0.334f, hSoft);
    h += (0.58f - h) * discMask(r, 0.325f, hSoft);

    // 16-point gold star with thin coral veins (raised, veins slightly cut in).
    {
        const float wave = 0.5f + 0.5f * std::cos(16.0f * th);
        const float rStar = 0.115f + 0.205f * std::pow(wave, 0.62f);
        const float mask = (1.0f - smoothStep(rStar - aa, rStar + aa, r)) *
                           smoothStep(0.02f, 0.04f, r);
        col = mixRgb(col, gold, mask);
        const float period = 2.0f * kPi / 16.0f;
        float wrap = std::fmod(th + kPi / 16.0f + 8.0f * 2.0f * kPi, period);
        if (wrap < 0.0f) {
            wrap += period;
        }
        const float sector = std::fabs(wrap - kPi / 16.0f);
        const float vein = std::exp(-std::pow(sector / 0.018f, 2.0f)) * mask;
        col = mixRgb(col, coral, vein * 0.70f);
        // Soft bevel for the embossed star (wider transition than the colour edge).
        const float maskH = (1.0f - smoothStep(rStar - hSoft, rStar + hSoft, r)) *
                            smoothStep(0.015f, 0.03f, r);
        h += 0.11f * maskH;
        h -= 0.018f * vein;
    }

    // Inner 8-point coral star with ivory outline (raised second layer).
    {
        const float wave2 = 0.5f + 0.5f * std::cos(8.0f * th + kPi);
        const float rStar2 = 0.045f + 0.135f * std::pow(wave2, 0.70f);
        const float mask2 = (1.0f - smoothStep(rStar2 - aa, rStar2 + aa, r)) *
                            smoothStep(0.005f, 0.02f, r);
        col = mixRgb(col, coral, mask2);
        const float outline = 1.0f - smoothStep(0.006f - aa, 0.006f + aa, std::fabs(r - rStar2));
        const float cap = 1.0f - smoothStep(rStar2 + 0.01f, rStar2 + 0.02f, r);
        col = mixRgb(col, ivory, outline * cap * 0.80f);
        const float mask2H = (1.0f - smoothStep(rStar2 - hSoft, rStar2 + hSoft, r)) *
                             smoothStep(0.003f, 0.015f, r);
        h += 0.09f * mask2H;
        h += 0.020f * outline * cap * 0.80f;
    }

    // Centre boss (stepped dome).
    col = mixRgb(col, cream, discMask(r, 0.052f, aa));
    col = mixRgb(col, navy, ringMask(r, 0.030f, 0.040f, aa));
    col = mixRgb(col, gold, discMask(r, 0.022f, aa));
    h += (0.77f - h) * discMask(r, 0.052f, hSoft);
    h += (0.49f - h) * ringMask(r, 0.030f, 0.040f, 0.004f);
    h += (0.89f - h) * discMask(r, 0.022f, 0.004f);

    // Quarter medallions at the four corners (join across tiled edges).
    {
        const float qx = std::min(u, 1.0f - u);
        const float qy = std::min(v, 1.0f - v);
        const float rc = std::sqrt(qx * qx + qy * qy);
        col = mixRgb(col, gold, discMask(rc, 0.165f, aa));
        col = mixRgb(col, coral, discMask(rc, 0.145f, aa));
        col = mixRgb(col, navy, discMask(rc, 0.125f, aa));
        col = mixRgb(col, gold, discMask(rc, 0.100f, aa));
        col = mixRgb(col, teal, discMask(rc, 0.070f, aa));
        col = mixRgb(col, coral, discMask(rc, 0.038f, aa));
        col = mixRgb(col, cream, discMask(rc, 0.016f, aa));
        h += (0.64f - h) * discMask(rc, 0.165f, hSoft);
        h += (0.57f - h) * discMask(rc, 0.145f, hSoft);
        h += (0.40f - h) * discMask(rc, 0.125f, hSoft);
        h += (0.72f - h) * discMask(rc, 0.100f, hSoft);
        h += (0.61f - h) * discMask(rc, 0.070f, hSoft);
        h += (0.53f - h) * discMask(rc, 0.038f, hSoft);
        h += (0.86f - h) * discMask(rc, 0.016f, hSoft);
    }

    // Edge-midpoint lozenges (repeat across tile seams).
    {
        static const float loz[4][2] = {
            {0.0f, 0.5f}, {1.0f, 0.5f}, {0.5f, 0.0f}, {0.5f, 1.0f},
        };
        for (int i = 0; i < 4; ++i) {
            const float d = std::fabs(u - loz[i][0]) + std::fabs(v - loz[i][1]);
            col = mixRgb(col, navy, discMask(d, 0.068f, aa));
            col = mixRgb(col, gold, discMask(d, 0.054f, aa));
            col = mixRgb(col, coral, discMask(d, 0.036f, aa));
            col = mixRgb(col, cream, discMask(d, 0.016f, aa));
            h += (0.36f - h) * discMask(d, 0.068f, hSoft);
            h += (0.64f - h) * discMask(d, 0.054f, hSoft);
            h += (0.55f - h) * discMask(d, 0.036f, hSoft);
            h += (0.82f - h) * discMask(d, 0.016f, hSoft);
        }
    }

    // Periodic tile frame: deep grout line at the tile seam, raised gold rim,
    // recessed teal channel and a thin raised inner gold bead.
    {
        const float edge = std::min(std::min(u, 1.0f - u), std::min(v, 1.0f - v));
        col = mixRgb(col, navy, 1.0f - smoothStep(0.022f - aa, 0.022f + aa, edge));
        col = mixRgb(col, gold, 1.0f - smoothStep(0.009f - aa, 0.009f + aa, std::fabs(edge - 0.028f)));
        col = mixRgb(col, teal, 1.0f - smoothStep(0.003f - aa, 0.003f + aa, std::fabs(edge - 0.042f)));
        col = mixRgb(col, gold, 1.0f - smoothStep(0.0018f - aa, 0.0018f + aa, std::fabs(edge - 0.050f)));
        h += (0.22f - h) * (1.0f - smoothStep(0.022f - 0.006f, 0.022f + 0.006f, edge));
        h += (0.68f - h) * (1.0f - smoothStep(0.006f, 0.014f, std::fabs(edge - 0.030f)));
        h += (0.38f - h) * (1.0f - smoothStep(0.003f, 0.010f, std::fabs(edge - 0.042f)));
        h += (0.62f - h) * (1.0f - smoothStep(0.002f, 0.009f, std::fabs(edge - 0.050f)));
    }

    outHeight = std::clamp(h, 0.05f, 0.95f);
    return col;
}

void buildOrnamentTexture(std::vector<uint8_t>& pixels) {
    pixels.resize(static_cast<size_t>(kImageSize) * kImageSize * 4);
    const unsigned hw = std::max(1u, std::thread::hardware_concurrency());
    const int threadCount = static_cast<int>(std::min(8u, hw));
    std::vector<std::thread> workers;
    workers.reserve(static_cast<size_t>(threadCount));
    for (int t = 0; t < threadCount; ++t) {
        const int y0 = (kImageSize * t) / threadCount;
        const int y1 = (kImageSize * (t + 1)) / threadCount;
        workers.emplace_back([&pixels, y0, y1]() {
            for (int y = y0; y < y1; ++y) {
                const float v = (static_cast<float>(y) + 0.5f) / kImageSize;
                for (int x = 0; x < kImageSize; ++x) {
                    const float u = (static_cast<float>(x) + 0.5f) / kImageSize;
                    float height = 0.5f;
                    const Rgb c = evalImageTile(u, v, height);
                    uint8_t* dst = &pixels[(static_cast<size_t>(y) * kImageSize + x) * 4];
                    dst[0] = static_cast<uint8_t>(std::clamp(c.r, 0.0f, 1.0f) * 255.0f + 0.5f);
                    dst[1] = static_cast<uint8_t>(std::clamp(c.g, 0.0f, 1.0f) * 255.0f + 0.5f);
                    dst[2] = static_cast<uint8_t>(std::clamp(c.b, 0.0f, 1.0f) * 255.0f + 0.5f);
                    dst[3] = static_cast<uint8_t>(std::clamp(height, 0.0f, 1.0f) * 255.0f + 0.5f);
                }
            }
        });
    }
    for (std::thread& worker : workers) {
        worker.join();
    }
}

// ---------------------------------------------------------------------------
// HUD
// ---------------------------------------------------------------------------

void updateHudText(AppState& state) {
    std::snprintf(state.titleLine, sizeof(state.titleLine),
                  "PBRT 第 10.4 节 · 图像纹理（Image Texture · MIP Map Filtering）");
    const char* wrap = kWrapNames[std::clamp(state.wrapMode, 0, 2)];
    const char* inv = state.invert ? "On" : "Off";
    const char* bump = state.bump ? "On" : "Off";

    if (state.viewMode == 0) {
        std::snprintf(state.sceneLine, sizeof(state.sceneLine),
                      "当前：2×2 对比网格（Point / Bilinear / Trilinear / EWA 8×） · Bump=%s · Wrap=%s · Scale=%.2f · Invert=%s",
                      bump, wrap, state.texScale, inv);
        std::snprintf(state.infoLine, sizeof(state.infoLine),
                      "1024² 像素纹理 + 11 级 mip：左上 Point · 右上 Bilinear · 左下 Trilinear · 右下 EWA 8×；地砖由 Alpha 高度数据做 Bump Mapping（键 B 开关）");
    } else if (state.viewMode == 1) {
        std::snprintf(state.sceneLine, sizeof(state.sceneLine),
                      "当前：Point 点采样 · Bump=%s · Wrap=%s · Scale=%.2f · Invert=%s",
                      bump, wrap, state.texScale, inv);
        std::snprintf(state.infoLine, sizeof(state.infoLine),
                      "Point：width = 2·max(|∂st/∂x|,|∂st/∂y|)，level = 10 + log2(width) → 选定 mip 后最近邻取 1 texel（近处清晰、级别跳变明显）");
    } else if (state.viewMode == 2) {
        std::snprintf(state.sceneLine, sizeof(state.sceneLine),
                      "当前：Bilinear 双线性 · Bump=%s · Wrap=%s · Scale=%.2f · Invert=%s",
                      bump, wrap, state.texScale, inv);
        std::snprintf(state.infoLine, sizeof(state.infoLine),
                      "Bilinear：同一 PBRT 宽度公式选 mip 级别 → 该级 2×2 texel 三角滤波（双线性插值）；级别切换处可见跳变/带状过渡");
    } else if (state.viewMode == 3) {
        std::snprintf(state.sceneLine, sizeof(state.sceneLine),
                      "当前：Trilinear 三线性 · Bump=%s · Wrap=%s · Scale=%.2f · Invert=%s",
                      bump, wrap, state.texScale, inv);
        std::snprintf(state.infoLine, sizeof(state.infoLine),
                      "Trilinear：对 floor(level) 与 floor(level)+1 两级分别双线性滤波，再按 level 小数部分混合（过渡平滑但掠射角过度模糊）");
    } else if (state.viewMode == 4) {
        std::snprintf(state.sceneLine, sizeof(state.sceneLine),
                      "当前：EWA 各向异性（maxAnisotropy=8×） · Bump=%s · Wrap=%s · Scale=%.2f · Invert=%s",
                      bump, wrap, state.texScale, inv);
        std::snprintf(state.infoLine, sizeof(state.infoLine),
                      "EWA：由 (dst0,dst1) 构造椭圆高斯足迹；短轴定 LOD、长轴限制 8×，在 mip 上按 exp(-2r²)-exp(-2) 加权累加 texel（掠射角细节清晰）");
    } else {
        std::snprintf(state.sceneLine, sizeof(state.sceneLine),
                      "当前：Footprint Debug（EWA MIP LOD 热力图） · Bump=%s · Wrap=%s · Scale=%.2f · Invert=%s",
                      bump, wrap, state.texScale, inv);
        std::snprintf(state.infoLine, sizeof(state.infoLine),
                      "Footprint Debug：颜色 = EWA mip level（蓝 0 → 青 1.5 → 绿 3 → 黄 4.5 → 红 6+）；混入白色 = 各向异性比（长轴/短轴，最大 8×）");
    }
}

// ---------------------------------------------------------------------------
// Geometry helpers
// ---------------------------------------------------------------------------

void buildCameraQuad(fw::Vertex* vertices, const fw::Vec3& eye, const fw::Vec3& forward,
                     const fw::Vec3& right, const fw::Vec3& up, float planeD, float aspect,
                     float ndcY0, float ndcY1) {
    const float halfH = planeD * std::tan(fw::radians(kFovYDeg) * 0.5f);
    const float halfW = halfH * aspect;
    const fw::Vec3 center = eye + forward * planeD;
    const fw::Vec3 corners[4] = {
        center - right * halfW + up * (ndcY0 * halfH),
        center + right * halfW + up * (ndcY0 * halfH),
        center + right * halfW + up * (ndcY1 * halfH),
        center - right * halfW + up * (ndcY1 * halfH),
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

// Rect given in top-down screen fractions (sx0..sx1, sy0..sy1).
void buildScreenRect(fw::Vertex* vertices, const fw::Vec3& eye, const fw::Vec3& forward,
                     const fw::Vec3& right, const fw::Vec3& up, float planeD, float aspect,
                     float sx0, float sy0, float sx1, float sy1) {
    const float halfH = planeD * std::tan(fw::radians(kFovYDeg) * 0.5f);
    const float halfW = halfH * aspect;
    const fw::Vec3 center = eye + forward * planeD;
    const float ndcX[2] = {sx0 * 2.0f - 1.0f, sx1 * 2.0f - 1.0f};
    const float ndcY[2] = {1.0f - sy0 * 2.0f, 1.0f - sy1 * 2.0f};
    const float px[4] = {ndcX[0], ndcX[1], ndcX[1], ndcX[0]};
    const float py[4] = {ndcY[0], ndcY[0], ndcY[1], ndcY[1]};
    const float uvs[4][2] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}};
    for (int i = 0; i < 4; ++i) {
        const fw::Vec3 pos = center + right * (px[i] * halfW) + up * (py[i] * halfH);
        fw::Vertex& v = vertices[i];
        v.position[0] = pos.x;
        v.position[1] = pos.y;
        v.position[2] = pos.z;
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

void addOverlay(fw::FrameOutput* output, const char* text, float x, float y, float sizePx,
                float r, float g, float b, float a) {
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
}

void addOverlayMesh(fw::FrameOutput* output, const fw::Vertex* vertices, const uint32_t* indices,
                    float r, float g, float b, float a) {
    fw::MeshDraw& mesh = output->meshes[output->meshCount++];
    mesh.vertices = vertices;
    mesh.vertexCount = 4;
    mesh.indices = indices;
    mesh.indexCount = 6;
    const fw::Mat4 identity = fw::Mat4::identity();
    std::memcpy(mesh.model, identity.data(), sizeof(mesh.model));
    mesh.textureId = 0;
    mesh.materialFlags = fw::MATERIAL_UNLIT | fw::MATERIAL_OVERLAY;
    mesh.baseColor[0] = r;
    mesh.baseColor[1] = g;
    mesh.baseColor[2] = b;
    mesh.baseColor[3] = a;
    mesh.emissive = 1.0f;
}

}  // namespace

FW_APP_EXPORT const fw::AppInfo* fwAppInfo() {
    static const fw::AppInfo info = {"Image Texture (PBRT Ch.10.4)", FW_APP_ABI_VERSION};
    return &info;
}

FW_APP_EXPORT bool fwAppInit(const fw::EngineApi* api, void** outState) {
    if (api == nullptr || outState == nullptr || api->abiVersion != FW_APP_ABI_VERSION) {
        return false;
    }
    if (api->createDynamicTexture2D == nullptr) {
        if (api->logMessage != nullptr) {
            api->logMessage(api->user, fw::LogLevel::Error,
                            "Image texture: createDynamicTexture2D API unavailable.");
        }
        return false;
    }

    auto state = std::make_unique<AppState>();
    state->api = api;

    std::vector<uint8_t> pixels;
    buildOrnamentTexture(pixels);
    if (const char* dumpPath = std::getenv("IMAGETEX_DUMP_HEIGHT")) {
        if (FILE* f = std::fopen(dumpPath, "wb")) {
            uint8_t header[18] = {};
            header[2] = 2;
            header[12] = static_cast<uint8_t>(kImageSize & 0xFF);
            header[13] = static_cast<uint8_t>((kImageSize >> 8) & 0xFF);
            header[14] = static_cast<uint8_t>(kImageSize & 0xFF);
            header[15] = static_cast<uint8_t>((kImageSize >> 8) & 0xFF);
            header[16] = 32;
            header[17] = 0x28;
            std::fwrite(header, 1, sizeof(header), f);
            std::vector<uint8_t> bgra(pixels.size());
            for (size_t i = 0; i < pixels.size(); i += 4) {
                const uint8_t a = pixels[i + 3];
                bgra[i + 0] = a;
                bgra[i + 1] = a;
                bgra[i + 2] = a;
                bgra[i + 3] = 255;
            }
            std::fwrite(bgra.data(), 1, bgra.size(), f);
            std::fclose(f);
        }
    }
    state->textureId =
        api->createDynamicTexture2D(api->user, static_cast<uint32_t>(kImageSize),
                                    static_cast<uint32_t>(kImageSize), pixels.data());
    if (state->textureId == 0 || state->textureId == FW_INVALID_TEXTURE) {
        if (api->logMessage != nullptr) {
            api->logMessage(api->user, fw::LogLevel::Error,
                            "Image texture: failed to create ornamental tile image.");
        }
        return false;
    }

    if (const char* v = std::getenv("IMAGETEX_VIEW")) {
        if (std::strcmp(v, "grid") == 0 || std::strcmp(v, "0") == 0) {
            state->viewMode = 0;
        } else if (std::strcmp(v, "point") == 0 || std::strcmp(v, "1") == 0) {
            state->viewMode = 1;
        } else if (std::strcmp(v, "bilinear") == 0 || std::strcmp(v, "2") == 0) {
            state->viewMode = 2;
        } else if (std::strcmp(v, "trilinear") == 0 || std::strcmp(v, "3") == 0) {
            state->viewMode = 3;
        } else if (std::strcmp(v, "ewa") == 0 || std::strcmp(v, "4") == 0) {
            state->viewMode = 4;
        } else if (std::strcmp(v, "debug") == 0 || std::strcmp(v, "5") == 0) {
            state->viewMode = 5;
        }
    }
    if (const char* v = std::getenv("IMAGETEX_WRAP")) {
        if (std::strcmp(v, "repeat") == 0 || std::strcmp(v, "0") == 0) {
            state->wrapMode = 0;
        } else if (std::strcmp(v, "clamp") == 0 || std::strcmp(v, "1") == 0) {
            state->wrapMode = 1;
        } else if (std::strcmp(v, "black") == 0 || std::strcmp(v, "2") == 0) {
            state->wrapMode = 2;
        }
    }
    if (const char* v = std::getenv("IMAGETEX_SCALE")) {
        state->texScale = std::clamp(static_cast<float>(std::atof(v)), 0.25f, 1.75f);
    }
    if (const char* v = std::getenv("IMAGETEX_INVERT")) {
        state->invert = (std::strcmp(v, "1") == 0 || std::strcmp(v, "true") == 0 ||
                         std::strcmp(v, "on") == 0);
    }
    if (const char* v = std::getenv("IMAGETEX_BUMP")) {
        state->bump = !(std::strcmp(v, "0") == 0 || std::strcmp(v, "false") == 0 ||
                        std::strcmp(v, "off") == 0);
    }
    updateHudText(*state);

    if (api->setWindowTitle != nullptr) {
        api->setWindowTitle(api->user,
                            "PBRT Ch.10.4 Image Texture - Point / Bilinear / Trilinear / EWA");
    }
    if (api->logMessage != nullptr) {
        char message[320];
        std::snprintf(message, sizeof(message),
                      "Image texture initialized: view %d, wrap %d, scale %.2f, invert %d, bump %d; 1024x1024 ornamental tile + height alpha (11 mips) id %u.",
                      state->viewMode, state->wrapMode, state->texScale, state->invert ? 1 : 0,
                      state->bump ? 1 : 0, state->textureId);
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
    if (input.keyPressed['0'] != 0) {
        state->viewMode = 0;
        changed = true;
    }
    if (input.keyPressed['1'] != 0) {
        state->viewMode = 1;
        changed = true;
    }
    if (input.keyPressed['2'] != 0) {
        state->viewMode = 2;
        changed = true;
    }
    if (input.keyPressed['3'] != 0) {
        state->viewMode = 3;
        changed = true;
    }
    if (input.keyPressed['4'] != 0) {
        state->viewMode = 4;
        changed = true;
    }
    if (input.keyPressed['5'] != 0) {
        state->viewMode = 5;
        changed = true;
    }
    if (input.keyPressed[VK_TAB] != 0) {
        state->viewMode = (state->viewMode + 1) % 6;
        changed = true;
    }
    if (input.keyPressed['W'] != 0) {
        state->wrapMode = (state->wrapMode + 1) % 3;
        changed = true;
    }
    if (input.keyPressed['I'] != 0) {
        state->invert = !state->invert;
        changed = true;
    }
    if (input.keyPressed['B'] != 0) {
        state->bump = !state->bump;
        changed = true;
    }
    if (input.keyPressed[VK_OEM_4] != 0) {
        state->texScale = std::clamp(state->texScale - 0.125f, 0.25f, 1.75f);
        changed = true;
    }
    if (input.keyPressed[VK_OEM_6] != 0) {
        state->texScale = std::clamp(state->texScale + 0.125f, 0.25f, 1.75f);
        changed = true;
    }
    if (input.keyPressed['R'] != 0) {
        state->viewMode = 0;
        state->wrapMode = 0;
        state->texScale = 1.0f;
        state->invert = false;
        state->bump = true;
        changed = true;
    }
    if (changed) {
        updateHudText(*state);
    }

    const int width = static_cast<int>(info->width);
    const int height = static_cast<int>(info->height);
    const float aspect = width > 0 && height > 0 ? static_cast<float>(width) / static_cast<float>(height) : 1.6f;

    const fw::Vec3 eye = {0.0f, 1.38f, 4.45f};
    const fw::Vec3 target = {0.0f, 0.80f, -0.10f};
    const fw::Vec3 forward = fw::normalize(target - eye);
    const fw::Vec3 right = fw::normalize(fw::cross(forward, {0.0f, 1.0f, 0.0f}));
    const fw::Vec3 up = fw::cross(right, forward);

    const fw::Mat4 view = fw::lookAt(eye, target, {0.0f, 1.0f, 0.0f});
    const fw::Mat4 projection = fw::perspective(fw::radians(kFovYDeg), aspect, 0.05f, 60.0f);
    const fw::Mat4 viewProj = projection * view;

    // Full-screen camera ray quad (uv 0..1, bottom-left origin matching rays).
    buildCameraQuad(state->quadVertices, eye, forward, right, up, 1.0f, aspect, -1.0f, 1.0f);
    // HUD bars and grid UI.
    buildScreenRect(state->topBarVertices, eye, forward, right, up, 0.6f, aspect,
                    0.0f, 0.0f, 1.0f, kTopBarFraction);
    buildScreenRect(state->bottomBarVertices, eye, forward, right, up, 0.6f, aspect,
                    0.0f, 1.0f - kBottomBarFraction, 1.0f, 1.0f);

    const bool grid = (state->viewMode == 0);
    if (grid) {
        // Thin center dividers, kept between the top and bottom HUD bars.
        buildScreenRect(state->dividerVertices[0], eye, forward, right, up, 0.6f, aspect,
                        0.4992f, kTopBarFraction, 0.5008f, 1.0f - kBottomBarFraction);
        buildScreenRect(state->dividerVertices[1], eye, forward, right, up, 0.6f, aspect,
                        0.0f, 0.4992f, 1.0f, 0.5008f);
        const float bx0[2] = {0.013f, 0.513f};
        const float by0[2] = {kTopBarFraction + 0.004f, 0.506f};
        for (int row = 0; row < 2; ++row) {
            for (int col = 0; col < 2; ++col) {
                const int idx = row * 2 + col;
                buildScreenRect(state->badgeVertices[idx], eye, forward, right, up, 0.6f, aspect,
                                bx0[col], by0[row], bx0[col] + 0.196f, by0[row] + 0.034f);
            }
        }
    }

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
    output->lightPosition[1] = 2.6f;
    output->lightPosition[2] = 0.0f;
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

    {
        fw::MeshDraw& quad = output->meshes[output->meshCount++];
        quad.vertices = state->quadVertices;
        quad.vertexCount = 4;
        quad.indices = state->quadIndices;
        quad.indexCount = 6;
        std::memcpy(quad.model, identity.data(), sizeof(quad.model));
        quad.textureId = state->textureId;
        quad.materialFlags = fw::MATERIAL_PBR | fw::MATERIAL_PBR_IMAGETEX_SCENE;
        quad.baseColor[0] = 1.0f;
        quad.baseColor[1] = 1.0f;
        quad.baseColor[2] = 1.0f;
        quad.baseColor[3] = 1.0f;
        quad.specular = static_cast<float>(state->viewMode);
        quad.roughness = static_cast<float>(state->wrapMode);
        quad.metallic = state->texScale;
        quad.emissive = state->invert ? 1.0f : 0.0f;
        quad.transmission = state->bump ? 1.0f : 0.0f;
    }

    addOverlayMesh(output, state->topBarVertices, state->overlayIndices, 0.004f, 0.007f, 0.012f, 0.88f);
    addOverlayMesh(output, state->bottomBarVertices, state->overlayIndices, 0.005f, 0.008f, 0.014f, 0.94f);

    if (grid) {
        addOverlayMesh(output, state->dividerVertices[0], state->overlayIndices, 0.002f, 0.004f, 0.008f, 0.62f);
        addOverlayMesh(output, state->dividerVertices[1], state->overlayIndices, 0.002f, 0.004f, 0.008f, 0.62f);
        for (int i = 0; i < 4; ++i) {
            addOverlayMesh(output, state->badgeVertices[i], state->overlayIndices, 0.004f, 0.007f, 0.013f, 0.78f);
        }
    }

    addOverlay(output, state->titleLine, 0.018f, 0.015f, 19.0f, 1.0f, 0.92f, 0.72f, 1.0f);
    addOverlay(output, state->sceneLine, 0.018f, 0.052f, 11.5f, 0.86f, 0.92f, 1.0f, 0.95f);
    addOverlay(output, state->infoLine, 0.012f, 0.914f, 11.0f, 0.93f, 0.96f, 1.0f, 0.98f);
    addOverlay(output, "1 Point · 2 Bilinear · 3 Trilinear · 4 EWA · 0 网格 · 5 Debug · W Wrap · I Invert · B Bump · [ ] Scale · R 重置",
               0.012f, 0.949f, 10.5f, 0.74f, 0.84f, 0.96f, 0.96f);

    if (grid) {
        static const char* const labels[4] = {
            "1  Point · 点采样",
            "2  Bilinear · 双线性",
            "3  Trilinear · 三线性",
            "4  EWA · 各向异性 8×",
        };
        const float bx0[2] = {0.013f, 0.513f};
        const float by0[2] = {kTopBarFraction + 0.004f, 0.506f};
        for (int row = 0; row < 2; ++row) {
            for (int col = 0; col < 2; ++col) {
                addOverlay(output, labels[row * 2 + col], bx0[col] + 0.010f, by0[row] + 0.007f,
                           12.5f, 1.0f, 0.92f, 0.72f, 1.0f);
            }
        }
    }
}

FW_APP_EXPORT void fwAppShutdown(void* opaqueState) {
    auto* state = static_cast<AppState*>(opaqueState);
    if (state != nullptr) {
        if (state->api != nullptr && state->api->logMessage != nullptr) {
            state->api->logMessage(state->api->user, fw::LogLevel::Info,
                                   "Image texture scene shutting down.");
        }
        delete state;
    }
}
