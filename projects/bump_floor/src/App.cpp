// PBRT Chapter 10.5.4 — Bump Mapping on a complex, orbitable multi-tier tiled
// hall floor.
//
// Scene (shaders/bump_floor_scene.glsl, MATERIAL_PBR_BUMPFLOOR_SCENE):
//   * infinite dark-slate mosaic plaza floor (panel 3)
//   * inlaid ornamental border ring from 4.0 m to 5.4 m (panel 2) with a
//     polished brass inlay line at 5.4 m
//   * Tier 1: 8.0 m square platform, y 0..0.14, marble checker + brass frames
//   * Tier 2: 5.6 m square platform rotated 45 deg, y 0.14..0.28, rosette tiles
//   * Tier 3: 2.8 m square platform, y 0.28..0.42, one giant rosette medallion
//   * risers use an embossed border/molding strip
// Every surface carries height data in an auxiliary RGBA atlas:
//   R height, G cavity/occlusion, B roughness, A metallic
// The shader converts the height into perturbed shading normals using PBRT's
// forward-difference BumpMap() formula (Chapter 10.5.4).
//
// Camera: full 3D orbit around the floor (left-drag rotate, wheel zoom, Space
// toggles slow auto-rotation). Keys: B bump on/off, V or 1/2/3 switch view
// (Lit PBR / Height / Shading Normal), R reset.
// Env overrides: BUMPFLOOR_YAW, BUMPFLOOR_PITCH, BUMPFLOOR_DISTANCE,
//   BUMPFLOOR_AUTOROT, BUMPFLOOR_BUMP, BUMPFLOOR_VIEW (lit|height|normal),
//   BUMPFLOOR_DUMP (prefix for optional TGA atlas dumps).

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
constexpr int kPanelSize = 1024;
constexpr int kAtlasSize = 2048;
constexpr float kPi = 3.14159265358979323846f;

struct Rgb {
    float r;
    float g;
    float b;
};

struct PanelSample {
    Rgb color;
    float height = 0.5f;
    float cavity = 0.0f;
    float roughness = 0.4f;
    float metallic = 0.0f;
};

struct AppState {
    const fw::EngineApi* api = nullptr;
    uint32_t textureId = 0;

    fw::Vertex quadVertices[4] = {};
    uint32_t quadIndices[6] = {0, 1, 2, 0, 2, 3};
    fw::Vertex topBarVertices[4] = {};
    fw::Vertex bottomBarVertices[4] = {};
    uint32_t overlayIndices[6] = {0, 1, 2, 0, 2, 3};

    // Orbit camera.
    float yaw = 0.68f;
    float pitch = 0.62f;
    float distance = 18.2f;
    bool autoOrbit = true;
    bool dragging = false;
    float lastMouseX = 0.0f;
    float lastMouseY = 0.0f;

    bool bumpOn = true;
    int viewMode = 0;  // 0 Lit PBR, 1 Height debug, 2 Shading normal debug

    char titleLine[256] = {};
    char sceneLine[512] = {};
    char infoLine[768] = {};
};

// ---------------------------------------------------------------------------
// Small math / noise helpers
// ---------------------------------------------------------------------------

float fractf(float v) {
    return v - std::floor(v);
}

float smoothStep(float e0, float e1, float x) {
    const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float mixf(float a, float b, float t) {
    return a + (b - a) * t;
}

Rgb mixRgb(const Rgb& a, const Rgb& b, float t) {
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
}

Rgb scaleRgb(const Rgb& a, float s) {
    return {a.r * s, a.g * s, a.b * s};
}

Rgb addRgb(const Rgb& a, const Rgb& b, float s = 1.0f) {
    return {a.r + b.r * s, a.g + b.g * s, a.b + b.b * s};
}

float discMask(float r, float radius, float aa) {
    return 1.0f - smoothStep(radius - aa, radius + aa, r);
}

float ringMask(float r, float r0, float r1, float aa) {
    return smoothStep(r0 - aa, r0 + aa, r) * (1.0f - smoothStep(r1 - aa, r1 + aa, r));
}

uint32_t hashMix(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

float hash2(int x, int y, int seed) {
    uint32_t n = static_cast<uint32_t>(x) * 374761393u +
                 static_cast<uint32_t>(y) * 668265263u +
                 static_cast<uint32_t>(seed) * 1013904223u;
    n = hashMix(n);
    return static_cast<float>(n & 0x00FFFFFFu) * (1.0f / 16777215.0f);
}

float valueNoise(float x, float y, int seed) {
    const int xi = static_cast<int>(std::floor(x));
    const int yi = static_cast<int>(std::floor(y));
    const float xf = x - static_cast<float>(xi);
    const float yf = y - static_cast<float>(yi);
    const float u = xf * xf * xf * (xf * (xf * 6.0f - 15.0f) + 10.0f);
    const float v = yf * yf * yf * (yf * (yf * 6.0f - 15.0f) + 10.0f);
    const float n00 = hash2(xi, yi, seed);
    const float n10 = hash2(xi + 1, yi, seed);
    const float n01 = hash2(xi, yi + 1, seed);
    const float n11 = hash2(xi + 1, yi + 1, seed);
    const float a = n00 + (n10 - n00) * u;
    const float b = n01 + (n11 - n01) * u;
    return a + (b - a) * v;
}

float fbm(float x, float y, int octaves, int seed) {
    float amp = 0.5f;
    float freq = 1.0f;
    float sum = 0.0f;
    float norm = 0.0f;
    for (int i = 0; i < octaves; ++i) {
        sum += amp * valueNoise(x * freq, y * freq, seed + i * 17);
        norm += amp;
        amp *= 0.5f;
        freq *= 2.0f;
    }
    return sum / norm;
}

// ---------------------------------------------------------------------------
// Panel 0: ornamental rosette tile (RGB + height relief)
// ---------------------------------------------------------------------------

Rgb evalRosette(float u, float v, float& outHeight) {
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
    const float aa = 1.3f / static_cast<float>(kPanelSize);
    const float hSoft = 0.008f;

    Rgb col = cream;
    const float var = 0.5f + 0.5f * std::sin(2.0f * kPi * u * 2.0f) *
                                  std::sin(2.0f * kPi * v * 2.0f);
    col = mixRgb(col, ivory, var * 0.18f);
    float h = 0.50f;

    // Subtle diagonal lattice.
    {
        auto lineDist = [](float c, float period) {
            return std::fabs(c / period - std::round(c / period)) * period;
        };
        const float lat = std::min(lineDist(u + v, 0.25f), lineDist(u - v, 0.25f));
        const float latMask = 1.0f - smoothStep(0.003f, 0.007f, lat);
        col = mixRgb(col, teal, latMask * 0.22f);
        h += (0.47f - h) * latMask * 0.55f;
    }

    // Raised annulus + 64-sector embossed checker ring.
    col = mixRgb(col, cream, ringMask(r, 0.385f, 0.425f, aa));
    h += (0.55f - h) * ringMask(r, 0.385f, 0.425f, hSoft);
    {
        const int sector = static_cast<int>(std::floor((th / (2.0f * kPi) + 0.5f) * 64.0f));
        const float band = smoothStep(0.385f - aa, 0.385f + aa, r) *
                           (1.0f - smoothStep(0.425f - aa, 0.425f + aa, r));
        col = mixRgb(col, ((sector & 1) == 0) ? navy : ivory, band);
        const float hBand = smoothStep(0.385f - hSoft, 0.385f + hSoft, r) *
                            (1.0f - smoothStep(0.425f - hSoft, 0.425f + hSoft, r));
        h += (((sector & 1) == 0 ? 0.41f : 0.67f) - h) * hBand * 0.90f;
    }
    col = mixRgb(col, gold, (1.0f - smoothStep(0.009f - aa, 0.009f + aa, std::fabs(r - 0.385f))));
    col = mixRgb(col, navy, (1.0f - smoothStep(0.005f - aa, 0.005f + aa, std::fabs(r - 0.4275f))));
    h += (0.65f - h) * (1.0f - smoothStep(0.007f, 0.015f, std::fabs(r - 0.3815f)));
    h += (0.62f - h) * (1.0f - smoothStep(0.006f, 0.014f, std::fabs(r - 0.4275f)));

    // Raised dots around the medallion.
    for (int k = 0; k < 24; ++k) {
        const float ang = static_cast<float>(k) * (2.0f * kPi / 24.0f) + kPi / 24.0f;
        const float cx = 0.455f * std::cos(ang);
        const float cy = 0.455f * std::sin(ang);
        const float d = std::sqrt((x - cx) * (x - cx) + (y - cy) * (y - cy));
        col = mixRgb(col, (k & 1) ? coral : teal, discMask(d, 0.011f, aa));
        h += 0.17f * (1.0f - smoothStep(0.0f, 0.016f, d));
    }

    // Medallion rings.
    col = mixRgb(col, navy, ringMask(r, 0.334f, 0.348f, aa));
    col = mixRgb(col, gold, ringMask(r, 0.325f, 0.334f, aa));
    col = mixRgb(col, teal, discMask(r, 0.325f, aa));
    h += (0.38f - h) * ringMask(r, 0.334f, 0.348f, hSoft);
    h += (0.68f - h) * ringMask(r, 0.325f, 0.334f, hSoft);
    h += (0.58f - h) * discMask(r, 0.325f, hSoft);

    // 16-point star.
    {
        const float wave = 0.5f + 0.5f * std::cos(16.0f * th);
        const float rStar = 0.115f + 0.205f * std::pow(wave, 0.62f);
        const float mask = (1.0f - smoothStep(rStar - aa, rStar + aa, r)) *
                           smoothStep(0.02f, 0.04f, r);
        col = mixRgb(col, gold, mask);
        const float period = 2.0f * kPi / 16.0f;
        float wrap = std::fmod(th + kPi / 16.0f + 8.0f * 2.0f * kPi, period);
        if (wrap < 0.0f) wrap += period;
        const float sector = std::fabs(wrap - kPi / 16.0f);
        const float vein = std::exp(-std::pow(sector / 0.018f, 2.0f)) * mask;
        col = mixRgb(col, coral, vein * 0.70f);
        const float maskH = (1.0f - smoothStep(rStar - hSoft, rStar + hSoft, r)) *
                            smoothStep(0.015f, 0.03f, r);
        h += 0.11f * maskH - 0.018f * vein;
    }

    // Inner 8-point star.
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
        h += 0.09f * mask2H + 0.020f * outline * cap * 0.80f;
    }

    // Centre boss.
    col = mixRgb(col, cream, discMask(r, 0.052f, aa));
    col = mixRgb(col, navy, ringMask(r, 0.030f, 0.040f, aa));
    col = mixRgb(col, gold, discMask(r, 0.022f, aa));
    h += (0.77f - h) * discMask(r, 0.052f, hSoft);
    h += (0.49f - h) * ringMask(r, 0.030f, 0.040f, 0.004f);
    h += (0.89f - h) * discMask(r, 0.022f, 0.004f);

    // Corner quarter medallions.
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

    // Edge-midpoint lozenges.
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

    // Periodic tile frame.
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

// ---------------------------------------------------------------------------
// Panel 1: checker marble tiles with inset brass frames (Tier 1 top)
// ---------------------------------------------------------------------------

PanelSample evalChecker(float u, float v) {
    PanelSample s;
    const float lu = fractf(u * 2.0f);
    const float lv = fractf(v * 2.0f);
    const int cx = static_cast<int>(std::floor(u * 2.0f)) & 1;
    const int cy = static_cast<int>(std::floor(v * 2.0f)) & 1;
    const bool odd = ((cx + cy) & 1) != 0;
    const float g = std::min(std::min(lu, 1.0f - lu), std::min(lv, 1.0f - lv)) * 0.5f;

    // Subtle marble veining.
    const float m1 = fbm(u * 3.0f + 5.1f, v * 3.0f + 2.3f, 3, 17);
    const float m2 = fbm(u * 6.0f + 1.7f, v * 6.0f + 8.4f, 2, 29);
    const float ridge1 = std::pow(std::clamp(1.0f - std::fabs(2.0f * m1 - 1.0f), 0.0f, 1.0f), 5.0f);
    const float ridge2 = std::pow(std::clamp(1.0f - std::fabs(2.0f * m2 - 1.0f), 0.0f, 1.0f), 7.0f);
    const float vein = ridge1 + 0.45f * ridge2;

    Rgb marble;
    if (odd) {
        marble = mixRgb({0.62f, 0.55f, 0.42f}, {0.78f, 0.72f, 0.58f},
                        std::clamp(m1 * 1.15f, 0.0f, 1.0f));
        marble = mixRgb(marble, {0.50f, 0.40f, 0.27f}, std::clamp(vein * 0.62f, 0.0f, 1.0f));
    } else {
        marble = mixRgb({0.018f, 0.085f, 0.105f}, {0.045f, 0.170f, 0.190f},
                        std::clamp(m1 * 1.15f, 0.0f, 1.0f));
        marble = mixRgb(marble, {0.24f, 0.42f, 0.43f}, std::clamp(vein * 0.65f, 0.0f, 1.0f));
    }

    const Rgb brass = {0.74f, 0.46f, 0.10f};
    const float goldMask = 1.0f - smoothStep(0.006f, 0.011f, std::fabs(g - 0.058f));
    const float groutMask = 1.0f - smoothStep(0.010f, 0.020f, g);

    Rgb col = mixRgb(marble, brass, goldMask);
    col = mixRgb(col, {0.010f, 0.016f, 0.028f}, groutMask);

    float h = mixf(0.12f, 0.60f, smoothStep(0.012f, 0.048f, g));
    h = mixf(h, 0.70f, goldMask);

    float rough = mixf(0.26f, 0.85f, groutMask);
    rough = mixf(rough, 0.15f, goldMask);

    s.color = col;
    s.height = std::clamp(h, 0.05f, 0.95f);
    s.cavity = std::clamp(1.0f - smoothStep(0.014f, 0.055f, g), 0.0f, 1.0f);
    s.roughness = std::clamp(rough, 0.05f, 0.95f);
    s.metallic = goldMask * (1.0f - groutMask);
    return s;
}

// ---------------------------------------------------------------------------
// Panel 2: embossed border / molding frieze (risers + border ring)
// ---------------------------------------------------------------------------

PanelSample evalBorder(float u, float v) {
    PanelSample s;
    const Rgb navy = {0.014f, 0.028f, 0.045f};
    const Rgb teal = {0.016f, 0.095f, 0.120f};
    const Rgb coral = {0.80f, 0.19f, 0.06f};
    const Rgb brass = {0.74f, 0.46f, 0.10f};

    Rgb col = navy;
    float h = 0.46f;
    float rough = 0.50f;
    float metal = 0.0f;

    // Horizontal gold moldings near the top and bottom.
    float mold = (1.0f - smoothStep(0.018f, 0.032f, std::fabs(v - 0.058f))) +
                 (1.0f - smoothStep(0.018f, 0.032f, std::fabs(v - 0.942f)));
    mold = std::clamp(mold, 0.0f, 1.0f);
    col = mixRgb(col, brass, mold);
    h = mixf(h, 0.68f, mold);
    rough = mixf(rough, 0.17f, mold);
    metal = std::max(metal, mold);

    // Dentil bands: alternating raised brass blocks and recessed dark gaps.
    float band = smoothStep(0.106f, 0.120f, v) * (1.0f - smoothStep(0.190f, 0.204f, v)) +
                 smoothStep(0.796f, 0.810f, v) * (1.0f - smoothStep(0.880f, 0.894f, v));
    band = std::clamp(band, 0.0f, 1.0f);
    {
        const float cu = fractf(u * 16.0f);
        const int bi = static_cast<int>(std::floor(u * 16.0f)) & 1;
        const float block = smoothStep(0.10f, 0.22f, cu) * (1.0f - smoothStep(0.78f, 0.90f, cu)) * band;
        if (bi == 0) {
            col = mixRgb(col, brass, block);
            h = mixf(h, 0.70f, block);
            rough = mixf(rough, 0.16f, block);
            metal = mixf(metal, 1.0f, block);
        } else {
            col = mixRgb(col, {0.008f, 0.014f, 0.028f}, block);
            h = mixf(h, 0.24f, block);
            rough = mixf(rough, 0.75f, block);
            metal *= (1.0f - block);
        }
    }

    // Central diamond chain band.
    float bandMid = smoothStep(0.235f, 0.265f, v) * (1.0f - smoothStep(0.735f, 0.765f, v));
    col = mixRgb(col, teal, bandMid);
    h = mixf(h, 0.44f, bandMid);
    rough = mixf(rough, 0.34f, bandMid);
    metal *= (1.0f - bandMid);

    const float fx = fractf(u * 8.0f) - 0.5f;
    const float fy = v - 0.5f;
    const float d = std::fabs(fx) / 0.34f + std::fabs(fy) / 0.225f;

    const float m1 = (1.0f - smoothStep(0.93f, 1.02f, d)) * bandMid;
    const float m2 = (1.0f - smoothStep(0.76f, 0.86f, d)) * bandMid;
    const float m3 = (1.0f - smoothStep(0.49f, 0.59f, d)) * bandMid;
    const float m4 = (1.0f - smoothStep(0.20f, 0.30f, d)) * bandMid;

    col = mixRgb(col, brass, m1);
    h = mixf(h, 0.66f, m1);
    rough = mixf(rough, 0.17f, m1);
    metal = mixf(metal, 1.0f, m1);

    col = mixRgb(col, {0.012f, 0.10f, 0.125f}, m2);
    h = mixf(h, 0.50f, m2);
    rough = mixf(rough, 0.32f, m2);
    metal = mixf(metal, 0.0f, m2);

    col = mixRgb(col, coral, m3);
    h = mixf(h, 0.62f, m3);
    rough = mixf(rough, 0.27f, m3);
    metal = mixf(metal, 0.0f, m3);

    col = mixRgb(col, brass, m4);
    h = mixf(h, 0.76f, m4);
    rough = mixf(rough, 0.16f, m4);
    metal = mixf(metal, 1.0f, m4);

    // Small connector diamonds between main diamonds.
    {
        const float bx = 0.5f - std::fabs(fx);
        const float dl = std::fabs(bx) / 0.10f + std::fabs(fy) / 0.135f;
        const float link = (1.0f - smoothStep(0.90f, 1.05f, dl)) * bandMid;
        col = mixRgb(col, brass, link);
        h = mixf(h, 0.68f, link);
        rough = mixf(rough, 0.17f, link);
        metal = mixf(metal, 1.0f, link);
    }

    s.color = col;
    s.height = std::clamp(h, 0.05f, 0.95f);
    s.cavity = std::clamp((0.56f - h) * 3.0f, 0.0f, 1.0f);
    s.roughness = std::clamp(rough, 0.05f, 0.95f);
    s.metallic = std::clamp(metal, 0.0f, 1.0f);
    return s;
}

// ---------------------------------------------------------------------------
// Panel 3: dark slate mosaic for the outer plaza floor
// ---------------------------------------------------------------------------

PanelSample evalSlate(float u, float v) {
    PanelSample s;
    const float lu = fractf(u * 2.0f);
    const float lv = fractf(v * 2.0f);
    const int cx = static_cast<int>(std::floor(u * 2.0f)) & 1;
    const int cy = static_cast<int>(std::floor(v * 2.0f)) & 1;
    const bool odd = ((cx + cy) & 1) != 0;
    const float g = std::min(std::min(lu, 1.0f - lu), std::min(lv, 1.0f - lv)) * 0.5f;

    const float m1 = fbm(u * 2.8f + 3.1f, v * 2.8f + 7.7f, 3, 41);
    const float m2 = fbm(u * 6.0f + 1.1f, v * 6.0f + 4.2f, 2, 53);
    const float ridge = std::pow(std::clamp(1.0f - std::fabs(2.0f * m1 - 1.0f), 0.0f, 1.0f), 4.0f);

    Rgb stone;
    if (odd) {
        stone = mixRgb({0.012f, 0.045f, 0.055f}, {0.028f, 0.092f, 0.105f}, m1);
        stone = mixRgb(stone, {0.10f, 0.20f, 0.21f}, ridge * 0.50f);
    } else {
        stone = mixRgb({0.014f, 0.022f, 0.030f}, {0.034f, 0.050f, 0.062f}, m1);
        stone = mixRgb(stone, {0.075f, 0.11f, 0.13f}, ridge * 0.55f);
    }

    const float pinstripe = 1.0f - smoothStep(0.004f, 0.008f, std::fabs(g - 0.060f));
    const float dm = std::fabs(lu - 0.5f) + std::fabs(lv - 0.5f);
    const float stud = 1.0f - smoothStep(0.085f, 0.105f, dm);
    const float bronzeMask = std::max(pinstripe, stud);
    const float groutMask = 1.0f - smoothStep(0.011f, 0.022f, g);

    Rgb col = mixRgb(stone, {0.43f, 0.28f, 0.075f}, bronzeMask * 0.92f);
    col = mixRgb(col, {0.006f, 0.010f, 0.018f}, groutMask);

    float h = mixf(0.10f, 0.56f, smoothStep(0.014f, 0.050f, g));
    h = mixf(h, 0.65f, bronzeMask);

    float rough = 0.52f;
    rough = mixf(rough, 0.24f, bronzeMask);
    rough = mixf(rough, 0.82f, groutMask);

    s.color = col;
    s.height = std::clamp(h, 0.05f, 0.95f);
    s.cavity = std::clamp(1.0f - smoothStep(0.014f, 0.058f, g), 0.0f, 1.0f);
    s.roughness = std::clamp(rough, 0.05f, 0.95f);
    s.metallic = bronzeMask * (1.0f - groutMask) * 0.92f;
    return s;
}

// ---------------------------------------------------------------------------
// Atlas generation: 2x2 panels of 1024x1024 in a 2048x2048 image
// ---------------------------------------------------------------------------

void buildFloorAtlases(std::vector<uint8_t>& colorPixels, std::vector<uint8_t>& auxPixels) {
    colorPixels.resize(static_cast<size_t>(kAtlasSize) * kAtlasSize * 4);
    auxPixels.resize(static_cast<size_t>(kAtlasSize) * kAtlasSize * 4);

    const unsigned hw = std::max(1u, std::thread::hardware_concurrency());
    const int threadCount = static_cast<int>(std::min(8u, hw));
    std::vector<std::thread> workers;
    workers.reserve(static_cast<size_t>(threadCount));
    for (int t = 0; t < threadCount; ++t) {
        const int y0 = (kAtlasSize * t) / threadCount;
        const int y1 = (kAtlasSize * (t + 1)) / threadCount;
        workers.emplace_back([&, y0, y1]() {
            for (int y = y0; y < y1; ++y) {
                const int panelRow = y >= kPanelSize ? 1 : 0;
                const int ly = y - panelRow * kPanelSize;
                const float v = (static_cast<float>(ly) + 0.5f) / kPanelSize;
                for (int x = 0; x < kAtlasSize; ++x) {
                    const int panelCol = x >= kPanelSize ? 1 : 0;
                    const int lx = x - panelCol * kPanelSize;
                    const float u = (static_cast<float>(lx) + 0.5f) / kPanelSize;
                    const int panel = panelRow * 2 + panelCol;

                    PanelSample s;
                    if (panel == 0) {
                        s.color = evalRosette(u, v, s.height);
                        s.cavity = std::clamp((0.55f - s.height) * 2.5f, 0.0f, 1.0f);
                        s.roughness = mixf(0.52f, 0.26f, smoothStep(0.28f, 0.62f, s.height));
                        s.metallic = 0.0f;
                    } else if (panel == 1) {
                        s = evalChecker(u, v);
                    } else if (panel == 2) {
                        s = evalBorder(u, v);
                    } else {
                        s = evalSlate(u, v);
                    }

                    const size_t idx = (static_cast<size_t>(y) * kAtlasSize + x) * 4;
                    colorPixels[idx + 0] = static_cast<uint8_t>(std::clamp(s.color.r, 0.0f, 1.0f) * 255.0f + 0.5f);
                    colorPixels[idx + 1] = static_cast<uint8_t>(std::clamp(s.color.g, 0.0f, 1.0f) * 255.0f + 0.5f);
                    colorPixels[idx + 2] = static_cast<uint8_t>(std::clamp(s.color.b, 0.0f, 1.0f) * 255.0f + 0.5f);
                    colorPixels[idx + 3] = 255;

                    auxPixels[idx + 0] = static_cast<uint8_t>(std::clamp(s.height, 0.0f, 1.0f) * 255.0f + 0.5f);
                    auxPixels[idx + 1] = static_cast<uint8_t>(std::clamp(s.cavity, 0.0f, 1.0f) * 255.0f + 0.5f);
                    auxPixels[idx + 2] = static_cast<uint8_t>(std::clamp(s.roughness, 0.0f, 1.0f) * 255.0f + 0.5f);
                    auxPixels[idx + 3] = static_cast<uint8_t>(std::clamp(s.metallic, 0.0f, 1.0f) * 255.0f + 0.5f);
                }
            }
        });
    }
    for (std::thread& worker : workers) {
        worker.join();
    }
}

bool writeTga(const char* path, const std::vector<uint8_t>& rgba) {
    FILE* f = std::fopen(path, "wb");
    if (f == nullptr) {
        return false;
    }
    uint8_t header[18] = {};
    header[2] = 2;
    header[12] = static_cast<uint8_t>(kAtlasSize & 0xFF);
    header[13] = static_cast<uint8_t>((kAtlasSize >> 8) & 0xFF);
    header[14] = static_cast<uint8_t>(kAtlasSize & 0xFF);
    header[15] = static_cast<uint8_t>((kAtlasSize >> 8) & 0xFF);
    header[16] = 32;
    header[17] = 0x28;
    std::fwrite(header, 1, sizeof(header), f);
    std::vector<uint8_t> bgra(rgba.size());
    for (size_t i = 0; i < rgba.size(); i += 4) {
        bgra[i + 0] = rgba[i + 2];
        bgra[i + 1] = rgba[i + 1];
        bgra[i + 2] = rgba[i + 0];
        bgra[i + 3] = 255;
    }
    std::fwrite(bgra.data(), 1, bgra.size(), f);
    std::fclose(f);
    return true;
}

// ---------------------------------------------------------------------------
// HUD
// ---------------------------------------------------------------------------

void updateHudText(AppState& state) {
    std::snprintf(state.titleLine, sizeof(state.titleLine),
                  "PBRT 第 10.5.4 节 · Bump Mapping 多层地砖大厅");
    const char* viewName = state.viewMode == 0 ? "完整光照 PBR"
                         : (state.viewMode == 1 ? "Height 高度场" : "Normal 着色法线");
    std::snprintf(state.sceneLine, sizeof(state.sceneLine),
                  "视图：%s · Bump=%s · 自动旋转=%s · 左键拖拽 360° 旋转 / 滚轮缩放",
                  viewName, state.bumpOn ? "On" : "Off", state.autoOrbit ? "On" : "Off");
    if (state.viewMode == 0) {
        std::snprintf(state.infoLine, sizeof(state.infoLine),
                      "Alpha 高度 → PBRT 前向差分：du/dv = ½(|∂st/∂x|+|∂st/∂y|)，dpdu'/dpdv' 加高度斜率×振幅 → 新法线；柔和阴影 + 缝隙遮蔽 + 粗糙度/金属度");
    } else if (state.viewMode == 1) {
        std::snprintf(state.infoLine, sizeof(state.infoLine),
                      "Height：辅助图集 R 通道高度场（凹槽黑 → 凸起白）；同图集 G=缝隙遮蔽，B=粗糙度，A=金属度（黄铜镶嵌/线脚）");
    } else {
        std::snprintf(state.infoLine, sizeof(state.infoLine),
                      "Normal：着色法线 N' = normalize(cross(dpdv', dpdu')) 映射到 RGB；Bump On 可看到地砖倒角、砖缝与浮雕法线的彩色起伏");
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

void resetView(AppState& state) {
    state.yaw = 0.68f;
    state.pitch = 0.62f;
    state.distance = 18.2f;
    state.autoOrbit = true;
    state.bumpOn = true;
    state.viewMode = 0;
    state.dragging = false;
}

}  // namespace

FW_APP_EXPORT const fw::AppInfo* fwAppInfo() {
    static const fw::AppInfo info = {"Bump Floor (PBRT Ch.10.5.4)", FW_APP_ABI_VERSION};
    return &info;
}

FW_APP_EXPORT bool fwAppInit(const fw::EngineApi* api, void** outState) {
    if (api == nullptr || outState == nullptr || api->abiVersion != FW_APP_ABI_VERSION) {
        return false;
    }
    if (api->createDynamicTexture2D == nullptr || api->attachAuxTexture == nullptr) {
        if (api->logMessage != nullptr) {
            api->logMessage(api->user, fw::LogLevel::Error,
                            "Bump floor: dynamic texture / aux texture API unavailable.");
        }
        return false;
    }

    auto state = std::make_unique<AppState>();
    state->api = api;

    std::vector<uint8_t> colorPixels;
    std::vector<uint8_t> auxPixels;
    buildFloorAtlases(colorPixels, auxPixels);
    if (const char* dumpPrefix = std::getenv("BUMPFLOOR_DUMP")) {
        char path[512];
        std::snprintf(path, sizeof(path), "%s_color.tga", dumpPrefix);
        writeTga(path, colorPixels);
        std::snprintf(path, sizeof(path), "%s_aux.tga", dumpPrefix);
        writeTga(path, auxPixels);
    }

    const uint32_t colorTex =
        api->createDynamicTexture2D(api->user, static_cast<uint32_t>(kAtlasSize),
                                    static_cast<uint32_t>(kAtlasSize), colorPixels.data());
    const uint32_t auxTex =
        api->createDynamicTexture2D(api->user, static_cast<uint32_t>(kAtlasSize),
                                    static_cast<uint32_t>(kAtlasSize), auxPixels.data());
    if (colorTex == 0 || colorTex == FW_INVALID_TEXTURE || auxTex == 0 || auxTex == FW_INVALID_TEXTURE) {
        if (api->logMessage != nullptr) {
            api->logMessage(api->user, fw::LogLevel::Error,
                            "Bump floor: failed to create colour or aux texture atlas.");
        }
        return false;
    }
    state->textureId = api->attachAuxTexture(api->user, colorTex, auxTex);
    if (state->textureId == 0 || state->textureId == FW_INVALID_TEXTURE) {
        if (api->logMessage != nullptr) {
            api->logMessage(api->user, fw::LogLevel::Error,
                            "Bump floor: attachAuxTexture failed.");
        }
        return false;
    }

    if (const char* v = std::getenv("BUMPFLOOR_YAW")) {
        state->yaw = static_cast<float>(std::atof(v));
    }
    if (const char* v = std::getenv("BUMPFLOOR_PITCH")) {
        state->pitch = std::clamp(static_cast<float>(std::atof(v)), 0.10f, 1.30f);
    }
    if (const char* v = std::getenv("BUMPFLOOR_DISTANCE")) {
        state->distance = std::clamp(static_cast<float>(std::atof(v)), 4.8f, 20.0f);
    }
    if (const char* v = std::getenv("BUMPFLOOR_AUTOROT")) {
        state->autoOrbit = !(std::strcmp(v, "0") == 0 || std::strcmp(v, "false") == 0);
    }
    if (const char* v = std::getenv("BUMPFLOOR_BUMP")) {
        state->bumpOn = !(std::strcmp(v, "0") == 0 || std::strcmp(v, "false") == 0);
    }
    if (const char* v = std::getenv("BUMPFLOOR_VIEW")) {
        if (std::strcmp(v, "height") == 0 || std::strcmp(v, "1") == 0) {
            state->viewMode = 1;
        } else if (std::strcmp(v, "normal") == 0 || std::strcmp(v, "2") == 0) {
            state->viewMode = 2;
        } else {
            state->viewMode = 0;
        }
    }
    updateHudText(*state);

    if (api->setWindowTitle != nullptr) {
        api->setWindowTitle(api->user,
                            "PBRT Ch.10.5.4 Bump Mapping - Multi-tier Tiled Floor (Orbit)");
    }
    if (api->logMessage != nullptr) {
        char message[360];
        std::snprintf(message, sizeof(message),
                      "Bump floor initialized: view %d, bump %d, yaw %.2f pitch %.2f dist %.1f; two 2048x2048 atlases (colour + height/cavity/roughness/metal, 12 mips) id %u/%u attached %u.",
                      state->viewMode, state->bumpOn ? 1 : 0, state->yaw, state->pitch, state->distance,
                      colorTex, auxTex, state->textureId);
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

    // Orbit camera: drag to rotate, wheel to zoom.
    if (input.mouseButtons[0] != 0) {
        if (!state->dragging) {
            state->dragging = true;
            state->lastMouseX = input.mouseX;
            state->lastMouseY = input.mouseY;
        }
        state->yaw -= (input.mouseX - state->lastMouseX) * 0.005f;
        state->pitch = std::clamp(state->pitch + (input.mouseY - state->lastMouseY) * 0.004f, 0.10f, 1.30f);
        state->lastMouseX = input.mouseX;
        state->lastMouseY = input.mouseY;
    } else {
        state->dragging = false;
    }
    if (input.scrollDelta != 0.0f) {
        state->distance = std::clamp(state->distance * std::exp(-input.scrollDelta * 0.12f), 4.8f, 20.0f);
    }
    if (state->autoOrbit && !state->dragging) {
        state->yaw += info->deltaTime * 0.12f;
    }

    if (input.keyPressed['B'] != 0) {
        state->bumpOn = !state->bumpOn;
        changed = true;
    }
    if (input.keyPressed['V'] != 0) {
        state->viewMode = (state->viewMode + 1) % 3;
        changed = true;
    }
    if (input.keyPressed['1'] != 0) {
        state->viewMode = 0;
        changed = true;
    }
    if (input.keyPressed['2'] != 0) {
        state->viewMode = 1;
        changed = true;
    }
    if (input.keyPressed['3'] != 0) {
        state->viewMode = 2;
        changed = true;
    }
    if (input.keyPressed[VK_SPACE] != 0) {
        state->autoOrbit = !state->autoOrbit;
        changed = true;
    }
    if (input.keyPressed['R'] != 0) {
        resetView(*state);
        changed = true;
    }
    if (changed) {
        updateHudText(*state);
    }

    const int width = static_cast<int>(info->width);
    const int height = static_cast<int>(info->height);
    const float aspect = width > 0 && height > 0 ? static_cast<float>(width) / static_cast<float>(height) : 1.6f;

    const fw::Vec3 target = {0.0f, 0.26f, 0.0f};
    const float cosPitch = std::cos(state->pitch);
    const fw::Vec3 eye = {
        target.x + state->distance * cosPitch * std::sin(state->yaw),
        std::max(target.y + state->distance * std::sin(state->pitch), 0.55f),
        target.z + state->distance * cosPitch * std::cos(state->yaw),
    };
    const fw::Vec3 forward = fw::normalize(target - eye);
    const fw::Vec3 right = fw::normalize(fw::cross(forward, {0.0f, 1.0f, 0.0f}));
    const fw::Vec3 up = fw::cross(right, forward);

    const fw::Mat4 view = fw::lookAt(eye, target, {0.0f, 1.0f, 0.0f});
    const fw::Mat4 projection = fw::perspective(fw::radians(kFovYDeg), aspect, 0.05f, 150.0f);
    const fw::Mat4 viewProj = projection * view;

    buildCameraQuad(state->quadVertices, eye, forward, right, up, 1.0f, aspect, -1.0f, 1.0f);
    buildScreenRect(state->topBarVertices, eye, forward, right, up, 0.6f, aspect,
                    0.0f, 0.0f, 1.0f, kTopBarFraction);
    buildScreenRect(state->bottomBarVertices, eye, forward, right, up, 0.6f, aspect,
                    0.0f, 1.0f - kBottomBarFraction, 1.0f, 1.0f);

    output->meshCount = 0;
    output->labelCount = 0;
    output->overlayCount = 0;
    output->clearColor[0] = 0.004f;
    output->clearColor[1] = 0.007f;
    output->clearColor[2] = 0.012f;
    output->clearColor[3] = 1.0f;
    output->skyTextureId = 0;
    std::memcpy(output->viewProj, viewProj.data(), sizeof(output->viewProj));
    output->cameraPosition[0] = eye.x;
    output->cameraPosition[1] = eye.y;
    output->cameraPosition[2] = eye.z;
    output->time = info->totalTime;
    output->lightPosition[0] = 0.0f;
    output->lightPosition[1] = 3.0f;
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
        quad.materialFlags = fw::MATERIAL_PBR | fw::MATERIAL_PBR_BUMPFLOOR_SCENE;
        quad.baseColor[0] = 1.0f;
        quad.baseColor[1] = 1.0f;
        quad.baseColor[2] = 1.0f;
        quad.baseColor[3] = 1.0f;
        quad.specular = static_cast<float>(state->viewMode);
        quad.roughness = state->bumpOn ? 1.0f : 0.0f;
        quad.emissive = 1.0f;
        quad.metallic = 0.0f;
    }

    addOverlayMesh(output, state->topBarVertices, state->overlayIndices, 0.004f, 0.007f, 0.012f, 0.88f);
    addOverlayMesh(output, state->bottomBarVertices, state->overlayIndices, 0.005f, 0.008f, 0.014f, 0.94f);

    addOverlay(output, state->titleLine, 0.018f, 0.015f, 19.0f, 1.0f, 0.92f, 0.72f, 1.0f);
    addOverlay(output, state->sceneLine, 0.018f, 0.052f, 11.5f, 0.86f, 0.92f, 1.0f, 0.95f);
    addOverlay(output, state->infoLine, 0.012f, 0.914f, 11.0f, 0.93f, 0.96f, 1.0f, 0.98f);
    addOverlay(output, "左键拖拽旋转 · 滚轮缩放 · Space 自动旋转 · B Bump 开关 · 1/2/3 或 V 切换 光照/高度/法线 · R 重置",
               0.012f, 0.949f, 10.5f, 0.74f, 0.84f, 0.96f, 0.96f);
}

FW_APP_EXPORT void fwAppShutdown(void* opaqueState) {
    auto* state = static_cast<AppState*>(opaqueState);
    if (state != nullptr) {
        if (state->api != nullptr && state->api->logMessage != nullptr) {
            state->api->logMessage(state->api->user, fw::LogLevel::Info,
                                   "Bump floor scene shutting down.");
        }
        delete state;
    }
}
