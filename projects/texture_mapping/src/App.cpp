// PBRT Chapter 10 — texture coordinate generation with four distinct scenes.
//
// Four dedicated studio scenes live in shaders/texmapping_scene.glsl
// (MATERIAL_PBR_TEXMAPPING_SCENE branch in shaders/scene.frag). Each scene has
// its own object, material and texture behaviour:
//   1 UVMapping          : yaw-rotated ceramic cube with six distinct art-deco
//                          tiles selected from an explicit 3x2 face atlas
//   2 PlanarMapping      : blue-and-white porcelain vase, planar-projected
//                          floral medallion along -Z onto the XY plane
//   3 SphericalMapping   : polished walnut wood sphere (procedural real-colour
//                          wood grain wrapped with theta / phi coordinates)
//   4 CylindricalMapping : complex octagonal moka pot (boiler, band, upper
//                          chamber, rim, lid, knob, handle, spout, brass safety
//                          valve) wrapped by cylindrical brushed-steel mapping
//
// A single CPU-generated 2048x2048 atlas texture (dynamic RGBA8 with engine
// mip chain) holds all assets: wood panel, brushed metal panel, porcelain
// pattern panel and 3x2 UV tile atlas. pc.specular selects scene 0..3.
//
// Keys: 1 = UVMapping, 2 = PlanarMapping, 3 = SphericalMapping,
//       4 = CylindricalMapping, Tab = cycle, R = reset.
// Debug override: TEXMAPPING_MODE=uv|planar|spherical|cylindrical (or 0..3).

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
constexpr float kTopBarFraction = 0.095f;
constexpr float kBottomBarFraction = 0.105f;
constexpr int kAtlasSize = 2048;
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
    fw::Vertex barVertices[4] = {};
    uint32_t barIndices[6] = {0, 1, 2, 0, 2, 3};
    fw::Vertex topBarVertices[4] = {};

    int mode = 0;  // 0 UV, 1 Planar, 2 Spherical, 3 Cylindrical
    char titleLine[256] = {};
    char sceneLine[256] = {};
    char infoLine[512] = {};
};

float fractf(float v) {
    return v - std::floor(v);
}

float smoothStep(float e0, float e1, float x) {
    const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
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

// ---------------------------------------------------------------------------
// Deterministic value noise / fBm (shared by wood, brushed metal and patterns)
// ---------------------------------------------------------------------------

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
// 1. Wood panel (top-left 1024x1024): realistic walnut / cherry grain
// ---------------------------------------------------------------------------

Rgb woodRamp(float t) {
    struct Stop {
        float t;
        Rgb c;
    };
    static const Stop stops[] = {
        {0.00f, {0.020f, 0.007f, 0.0028f}},
        {0.25f, {0.072f, 0.026f, 0.0100f}},
        {0.50f, {0.148f, 0.058f, 0.0220f}},
        {0.72f, {0.245f, 0.105f, 0.0420f}},
        {0.90f, {0.335f, 0.160f, 0.0650f}},
        {1.00f, {0.400f, 0.205f, 0.0900f}},
    };
    const int count = static_cast<int>(sizeof(stops) / sizeof(stops[0]));
    if (t <= stops[0].t) {
        return stops[0].c;
    }
    for (int i = 0; i < count - 1; ++i) {
        if (t <= stops[i + 1].t) {
            const float f = (t - stops[i].t) / (stops[i + 1].t - stops[i].t);
            return mixRgb(stops[i].c, stops[i + 1].c, f);
        }
    }
    return stops[count - 1].c;
}

Rgb evalWood(float u, float v) {
    // Wood panel is 2048x1024 (2:1 equirectangular-friendly). X=2u gives
    // equal angular density to v so knots look round on the sphere.
    const float xw = u * 2.0f;
    const float w1 = fbm(xw * 1.1f + 11.3f, v * 2.4f + 3.7f, 2, 3);
    const float w2 = fbm(xw * 3.2f + 4.1f, v * 7.8f + 8.2f, 2, 9);
    float band = v * 6.8f + 0.35f * u + 1.05f * (w1 - 0.5f) + 0.20f * (w2 - 0.5f);

    // Two soft knots with ring cores. Coordinates are scaled so the knots
    // remain roughly circular on the spherical mapping.
    float knotDark = 0.0f;
    static const float knots[2][3] = {
        {0.70f, 0.34f, 1.00f},
        {0.22f, 0.68f, 0.65f},
    };
    for (int k = 0; k < 2; ++k) {
        const float dx = (u - knots[k][0]) * 2.0f;
        const float dy = (v - knots[k][1]);
        const float rho = std::sqrt(dx * dx + dy * dy) / 1.30f;
        const float ks = knots[k][2];
        const float infl = std::exp(-(rho * 2.8f) * (rho * 2.8f));
        band += ks * 0.55f * infl;
        const float ringK = 0.5f + 0.5f * std::cos(rho * 40.0f);
        const float kFade = std::exp(-(rho * 3.1f) * (rho * 3.1f));
        const float core = std::exp(-(rho * 5.2f) * (rho * 5.2f));
        knotDark = std::max(knotDark, ks * (0.55f * kFade * (0.35f + 0.65f * ringK) + 0.50f * core));
    }

    const float wave = 0.5f + 0.5f * std::cos(band * 2.0f * kPi);
    const float darkLine = std::pow(1.0f - wave, 3.0f);

    // Broad + fine horizontal fibres, sparse dark pores.
    const float f1 = fbm(u * 28.0f, v * 165.0f, 2, 21);
    const float f2 = fbm(u * 6.0f, v * 58.0f + 5.0f, 2, 31);
    const float f3 = fbm(u * 78.0f, v * 240.0f, 1, 41);
    const float fiber = (f1 - 0.5f) * 0.32f + (f2 - 0.5f) * 0.18f + (f3 - 0.5f) * 0.08f;
    const float pore = std::pow(std::clamp(valueNoise(u * 42.0f, v * 230.0f, 55), 0.0f, 1.0f), 6.0f);

    const float lowVar = fbm(xw * 0.85f + 2.0f, v * 1.1f + 9.0f, 2, 61);
    const float t = std::clamp(0.57f + 0.17f * (wave - 0.5f) - 0.22f * darkLine +
                                   0.62f * fiber + 0.14f * (lowVar - 0.5f),
                               0.0f, 1.0f);
    Rgb col = woodRamp(t);
    col = scaleRgb(col, 1.0f - 0.58f * pore);

    col = mixRgb(col, {0.045f, 0.016f, 0.006f}, 0.62f * knotDark);
    const float sheen = std::max(f2 - 0.55f, 0.0f) * 2.0f;
    col = addRgb(col, {0.028f, 0.016f, 0.006f}, sheen);
    const float lf = fbm(xw * 0.9f + 7.3f, v * 1.5f + 2.1f, 2, 77);
    return scaleRgb(col, 0.90f + 0.20f * lf);
}

// ---------------------------------------------------------------------------
// 2. Brushed metal panel (top-right 1024x1024): stainless steel for the moka pot
// ---------------------------------------------------------------------------

Rgb evalMetal(float u, float v) {
    // Panel is 1024x336, so vertical frequencies are scaled relative to 1024.
    const float brush = fbm(u * 2.2f + 3.1f, v * 150.0f, 2, 11) - 0.5f;
    const float brush2 = fbm(u * 9.0f + 7.2f, v * 40.0f, 2, 23) - 0.5f;
    const float band = fbm(u * 3.5f + 1.3f, v * 0.27f + 5.1f, 2, 37) - 0.5f;
    const float mottle = fbm(u * 5.0f + 4.0f, v * 1.65f + 1.0f, 3, 43) - 0.5f;
    const float scuff = fbm(u * 180.0f + 2.0f, v * 3.3f + 8.0f, 2, 51) - 0.5f;

    float val = 0.55f + 0.27f * brush + 0.13f * brush2 + 0.17f * band +
                0.12f * mottle + 0.05f * scuff;
    const float scratch = std::pow(std::clamp(valueNoise(u * 7.0f, v * 230.0f, 67), 0.0f, 1.0f), 12.0f);
    val -= 0.33f * scratch;
    const float smudge = fbm(u * 2.0f + 9.0f, v * 1.0f + 2.0f, 2, 73);
    val -= 0.08f * std::clamp(smudge - 0.55f, 0.0f, 1.0f);
    val = std::clamp(val, 0.18f, 0.95f);
    return {val * 0.94f, val * 0.96f, val * 1.00f};
}

// ---------------------------------------------------------------------------
// 3. Blue-and-white porcelain panel (bottom-left 1024x1024)
// ---------------------------------------------------------------------------

Rgb evalPorcelain(float u, float v) {
    const Rgb white = {0.820f, 0.820f, 0.770f};
    const Rgb white2 = {0.740f, 0.780f, 0.800f};
    const Rgb deep = {0.012f, 0.035f, 0.130f};
    const Rgb cobalt = {0.035f, 0.110f, 0.360f};
    const Rgb blue = {0.090f, 0.220f, 0.550f};
    const Rgb sky = {0.250f, 0.420f, 0.680f};
    const Rgb pale = {0.580f, 0.680f, 0.800f};

    // Pattern occupies the central 86% so the full medallion fits inside the
    // vase silhouette under the planar projection.
    const float x = (u - 0.5f) / 0.86f;
    const float y = (v - 0.5f) / 0.86f;
    const float r = std::sqrt(x * x + y * y);
    const float th = std::atan2(y, x);
    const float aa = 0.0020f;

    Rgb col = white;
    const float var = 0.5f + 0.5f * std::sin(x * 13.0f + y * 7.0f) * std::sin(y * 11.0f - x * 5.0f);
    col = mixRgb(col, white2, var * 0.25f);

    // Concentric border rings.
    col = mixRgb(col, blue, (1.0f - smoothStep(0.003f - aa, 0.003f + aa, std::fabs(r - 0.475f))) * 0.85f);
    col = mixRgb(col, cobalt, (1.0f - smoothStep(0.002f - aa, 0.002f + aa, std::fabs(r - 0.465f))) * 0.85f);

    // Scalloped dots around the outer border.
    const float dotWave = 0.5f + 0.5f * std::cos(th * 24.0f);
    const float dotDist = std::sqrt((r - 0.458f) * (r - 0.458f) + (dotWave - 0.5f) * (dotWave - 0.5f) * 0.0036f);
    col = mixRgb(col, cobalt, (1.0f - smoothStep(0.008f - aa, 0.008f + aa, dotDist)) * 0.90f);

    // Outer lotus petals (8 petals, pointing up).
    {
        const float th0 = th - kPi * 0.5f;
        const float wave = 0.5f + 0.5f * std::cos(th0 * 8.0f);
        const float inner = 0.245f;
        const float outer = 0.405f;
        const float w = std::pow(wave, 0.62f);
        const float boundary = inner + (outer - inner) * w;
        const float maskR = (1.0f - smoothStep(boundary - aa, boundary + aa, r)) *
                            smoothStep(inner - aa, inner + aa, r);
        const float tt = std::clamp((r - inner) / (outer - inner), 0.0f, 1.0f);
        const Rgb fill = mixRgb(white, pale, 0.35f + 0.45f * tt);
        const float sector = std::fabs(std::fmod(th0 + kPi / 8.0f + 8.0f * kPi, kPi / 4.0f) - kPi / 8.0f);
        const float vein = std::exp(-std::pow(sector / (0.012f + 0.020f * (1.0f - tt)), 2.0f)) * maskR;
        col = mixRgb(col, fill, maskR * 0.95f);
        col = mixRgb(col, sky, vein * 0.45f);
        const float edge = 1.0f - smoothStep(0.0045f - aa, 0.0045f + aa, std::fabs(r - boundary));
        col = mixRgb(col, cobalt, edge * 0.95f);
    }

    // Middle petals (8 petals, offset 22.5 degrees).
    {
        const float th1 = th - kPi * 0.5f - kPi * 0.125f;
        const float wave1 = 0.5f + 0.5f * std::cos(th1 * 8.0f);
        const float inner1 = 0.125f;
        const float outer1 = 0.225f;
        const float w1 = std::pow(wave1, 0.65f);
        const float bound1 = inner1 + (outer1 - inner1) * w1;
        const float mask1 = (1.0f - smoothStep(bound1 - aa, bound1 + aa, r)) *
                            smoothStep(inner1 - aa, inner1 + aa, r);
        const float t1 = std::clamp((r - inner1) / (outer1 - inner1), 0.0f, 1.0f);
        const Rgb fill1 = mixRgb(blue, cobalt, 0.30f + 0.55f * t1);
        const float sector1 = std::fabs(std::fmod(th1 + kPi / 8.0f + 8.0f * kPi, kPi / 4.0f) - kPi / 8.0f);
        const float vein1 = std::exp(-std::pow(sector1 / 0.018f, 2.0f)) * mask1;
        col = mixRgb(col, fill1, mask1 * 0.96f);
        col = mixRgb(col, white, vein1 * 0.55f);
        const float edge1a = 1.0f - smoothStep(0.005f - aa, 0.005f + aa, std::fabs(r - bound1));
        col = mixRgb(col, deep, edge1a * 0.95f);
        const float bound1b = inner1 + 0.035f + (outer1 - inner1 - 0.045f) * w1;
        const float edge1b = 1.0f - smoothStep(0.0022f - aa, 0.0022f + aa, std::fabs(r - bound1b));
        col = mixRgb(col, white, edge1b * mask1 * 0.70f);
    }

    // Inner petals (8 petals, original orientation).
    {
        const float th0 = th - kPi * 0.5f;
        const float wave2 = 0.5f + 0.5f * std::cos(th0 * 8.0f);
        const float inner2 = 0.028f;
        const float outer2 = 0.125f;
        const float bound2 = inner2 + (outer2 - inner2) * std::pow(wave2, 0.70f);
        const float mask2 = (1.0f - smoothStep(bound2 - aa, bound2 + aa, r)) *
                            smoothStep(inner2 - aa, inner2 + aa, r);
        const float t2 = std::clamp((r - inner2) / (outer2 - inner2), 0.0f, 1.0f);
        const Rgb fill2 = mixRgb(cobalt, deep, 0.20f + 0.70f * t2);
        col = mixRgb(col, fill2, mask2 * 0.97f);
        const float edge2 = 1.0f - smoothStep(0.004f - aa, 0.004f + aa, std::fabs(r - bound2));
        col = mixRgb(col, white, edge2 * 0.85f);
        const float sector2 = std::fabs(std::fmod(th0 + kPi / 8.0f + 8.0f * kPi, kPi / 4.0f) - kPi / 8.0f);
        const float vein2 = std::exp(-std::pow(sector2 / 0.016f, 2.0f)) * mask2;
        col = mixRgb(col, sky, vein2 * 0.50f);
    }

    // Centre discs.
    col = mixRgb(col, white, 1.0f - smoothStep(0.032f - aa, 0.032f + aa, r));
    col = mixRgb(col, cobalt, 1.0f - smoothStep(0.024f - aa, 0.024f + aa, r));

    // Small dots in the outer scallop ring.
    for (int k = 0; k < 16; ++k) {
        const float ang = static_cast<float>(k) * (2.0f * kPi / 16.0f) + kPi / 16.0f;
        const float cx = 0.438f * std::cos(ang);
        const float cy = 0.438f * std::sin(ang);
        const float d = std::sqrt((x - cx) * (x - cx) + (y - cy) * (y - cy));
        const float m = 1.0f - smoothStep(0.010f - aa, 0.010f + aa, d);
        col = mixRgb(col, (k & 1) ? blue : cobalt, m * 0.90f);
    }

    // Corner blue dots (visible near vase shoulders under planar projection).
    for (int sy = -1; sy <= 1; sy += 2) {
        for (int sx = -1; sx <= 1; sx += 2) {
            const float cx = 0.43f * static_cast<float>(sx);
            const float cy = 0.43f * static_cast<float>(sy);
            const float d = std::sqrt((x - cx) * (x - cx) + (y - cy) * (y - cy));
            const float outer = 1.0f - smoothStep(0.034f - aa, 0.034f + aa, d);
            const float inner = 1.0f - smoothStep(0.016f - aa, 0.016f + aa, d);
            col = mixRgb(col, blue, outer * 0.80f);
            col = mixRgb(col, cobalt, inner * 0.85f);
        }
    }

    return col;
}

// ---------------------------------------------------------------------------
// 4. Six art-deco ceramic face tiles (bottom-right quadrant, 3x2 layout)
// ---------------------------------------------------------------------------

void drawTileFrame(Rgb& col, float u, float v) {
    const Rgb navy = {0.010f, 0.018f, 0.035f};
    const Rgb gold = {0.880f, 0.520f, 0.100f};
    const float e = std::min(std::min(u, 1.0f - u), std::min(v, 1.0f - v));
    if (e < 0.038f) {
        col = navy;
    } else if (e < 0.055f) {
        col = gold;
    } else if (e < 0.066f) {
        col = mixRgb(col, navy, 0.55f);
    }
}

void applyDisc(Rgb& col, float r, float radius, const Rgb& c, float aa = 0.0024f) {
    col = mixRgb(col, c, 1.0f - smoothStep(radius - aa, radius + aa, r));
}

void applyRing(Rgb& col, float r, float r0, float r1, const Rgb& c, float aa = 0.0024f) {
    const float m = smoothStep(r0 - aa, r0 + aa, r) * (1.0f - smoothStep(r1 - aa, r1 + aa, r));
    col = mixRgb(col, c, m);
}

Rgb evalTile(int tile, float u, float v) {
    const Rgb navy = {0.010f, 0.018f, 0.035f};
    const Rgb teal = {0.015f, 0.100f, 0.130f};
    const Rgb deepTeal = {0.010f, 0.048f, 0.075f};
    const Rgb cream = {0.720f, 0.650f, 0.500f};
    const Rgb coral = {0.800f, 0.170f, 0.055f};
    const Rgb gold = {0.880f, 0.520f, 0.100f};

    const float px = u - 0.5f;
    const float py = v - 0.5f;
    const float r = std::sqrt(px * px + py * py);
    const float th = std::atan2(py, px);
    const float aa = 0.0022f;

    Rgb col = navy;

    if (tile == 0) {
        // Coral sunburst on navy with gold rays and concentric medallion.
        col = navy;
        const float wedge = th / (kPi / 8.0f);
        const float fi = std::floor(wedge);
        const float f = wedge - fi;
        const int wi = ((static_cast<int>(fi) % 16) + 16) % 16;
        const Rgb rayCol = (wi & 1) ? gold : coral;
        const float angMask = 1.0f - smoothStep(0.31f, 0.36f, std::fabs(f - 0.5f));
        const float rMask = smoothStep(0.11f, 0.14f, r) * (1.0f - smoothStep(0.40f, 0.44f, r));
        col = mixRgb(col, rayCol, angMask * rMask);
        applyRing(col, r, 0.445f, 0.462f, gold, aa);
        applyDisc(col, r, 0.165f, cream, aa);
        applyDisc(col, r, 0.135f, navy, aa);
        applyDisc(col, r, 0.110f, coral, aa);
        applyDisc(col, r, 0.070f, gold, aa);
        applyDisc(col, r, 0.035f, cream, aa);
    } else if (tile == 1) {
        // Teal harlequin lattice with gold lines and central diamond.
        const float a = (px + py) * 3.2f + 12.0f;
        const float b = (px - py) * 3.2f + 12.0f;
        const int ia = static_cast<int>(std::floor(a));
        const int ib = static_cast<int>(std::floor(b));
        const float fa = a - static_cast<float>(ia);
        const float fb = b - static_cast<float>(ib);
        col = (((ia + ib) & 1) == 0) ? mixRgb(teal, navy, 0.10f) : scaleRgb(cream, 0.88f);
        const float line = std::min(std::min(fa, 1.0f - fa), std::min(fb, 1.0f - fb));
        col = mixRgb(col, gold, (1.0f - smoothStep(0.035f, 0.062f, line)) * 0.92f);
        const float d = std::fabs(px) + std::fabs(py);
        col = mixRgb(col, gold, 1.0f - smoothStep(0.255f - aa, 0.255f + aa, d));
        col = mixRgb(col, coral, 1.0f - smoothStep(0.220f - aa, 0.220f + aa, d));
        col = mixRgb(col, navy, 1.0f - smoothStep(0.185f - aa, 0.185f + aa, d));
        col = mixRgb(col, cream, 1.0f - smoothStep(0.145f - aa, 0.145f + aa, d));
        col = mixRgb(col, teal, 1.0f - smoothStep(0.105f - aa, 0.105f + aa, d));
        col = mixRgb(col, gold, 1.0f - smoothStep(0.060f - aa, 0.060f + aa, d));
    } else if (tile == 2) {
        // Gold/cream chevron waves with navy/coral bands and centre disc.
        const float wave = std::fabs(fractf(u * 2.0f + 0.25f) - 0.5f) * 2.0f;
        const float c = v * 4.0f + wave * 0.38f;
        const int ci = static_cast<int>(std::floor(c));
        const float cf = c - static_cast<float>(ci);
        const int idx = ((ci % 4) + 4) % 4;
        const Rgb bands[4] = {navy, gold, coral, teal};
        col = bands[idx];
        const float edge = std::min(cf, 1.0f - cf);
        col = mixRgb(col, cream, (1.0f - smoothStep(0.035f, 0.065f, edge)) * 0.90f);
        applyRing(col, r, 0.190f, 0.212f, gold, aa);
        applyDisc(col, r, 0.190f, navy, aa);
        applyRing(col, r, 0.130f, 0.148f, cream, aa);
        applyDisc(col, r, 0.108f, coral, aa);
        applyDisc(col, r, 0.050f, gold, aa);
    } else if (tile == 3) {
        // Deep-teal target of concentric cream / gold / coral rings.
        col = deepTeal;
        applyDisc(col, r, 0.452f, cream, aa);
        applyDisc(col, r, 0.402f, gold, aa);
        applyDisc(col, r, 0.348f, navy, aa);
        applyDisc(col, r, 0.292f, cream, aa);
        applyDisc(col, r, 0.235f, teal, aa);
        applyDisc(col, r, 0.180f, coral, aa);
        applyDisc(col, r, 0.130f, gold, aa);
        applyDisc(col, r, 0.075f, navy, aa);
        applyDisc(col, r, 0.032f, cream, aa);
    } else if (tile == 4) {
        // Diagonal coral / cream / teal / gold stripes with a centre emblem.
        const float s = (u + v) * 3.5f;
        const int si = static_cast<int>(std::floor(s));
        const float sf = s - static_cast<float>(si);
        const int idx = ((si % 4) + 4) % 4;
        const Rgb bands[4] = {coral, cream, teal, gold};
        col = bands[idx];
        const float edge = std::min(sf, 1.0f - sf);
        col = mixRgb(col, navy, (1.0f - smoothStep(0.032f, 0.055f, edge)) * 0.95f);
        applyDisc(col, r, 0.190f, navy, aa);
        applyDisc(col, r, 0.165f, gold, aa);
        applyDisc(col, r, 0.140f, cream, aa);
        applyDisc(col, r, 0.100f, coral, aa);
        applyDisc(col, r, 0.045f, gold, aa);
    } else {
        // Mosaic: 4x4 checked cells, dots and navy grout.
        const float gx = u * 4.0f;
        const float gy = v * 4.0f;
        const int ix = static_cast<int>(std::floor(gx));
        const int iy = static_cast<int>(std::floor(gy));
        const float fx = gx - static_cast<float>(ix);
        const float fy = gy - static_cast<float>(iy);
        const bool even = ((ix + iy) & 1) == 0;
        const Rgb base = even ? teal : scaleRgb(cream, 0.90f);
        col = base;
        const float dx = fx - 0.5f;
        const float dy = fy - 0.5f;
        const float dc = std::sqrt(dx * dx + dy * dy);
        const Rgb accent = even ? gold : coral;
        const float dotMask = 1.0f - smoothStep(0.285f - aa, 0.285f + aa, dc);
        col = mixRgb(col, accent, dotMask);
        const float coreMask = 1.0f - smoothStep(0.115f - aa, 0.115f + aa, dc);
        col = mixRgb(col, even ? navy : cream, coreMask);
        const float grout = std::min(std::min(fx, 1.0f - fx), std::min(fy, 1.0f - fy));
        col = mixRgb(col, navy, 1.0f - smoothStep(0.040f, 0.070f, grout));
        // Bold central diamond keeps the mosaic readable when foreshortened.
        const float d = std::fabs(px) + std::fabs(py);
        col = mixRgb(col, gold, 1.0f - smoothStep(0.185f - aa, 0.185f + aa, d));
        col = mixRgb(col, navy, 1.0f - smoothStep(0.150f - aa, 0.150f + aa, d));
        col = mixRgb(col, cream, 1.0f - smoothStep(0.115f - aa, 0.115f + aa, d));
        col = mixRgb(col, coral, 1.0f - smoothStep(0.065f - aa, 0.065f + aa, d));
    }

    drawTileFrame(col, u, v);
    return col;
}

// ---------------------------------------------------------------------------
// Atlas assembly (2048x2048): wood | metal / porcelain | 6 UV tiles
// ---------------------------------------------------------------------------

void buildAtlasTexture(std::vector<uint8_t>& pixels) {
    pixels.assign(static_cast<size_t>(kAtlasSize) * kAtlasSize * 4, 0);
    // Fill the atlas background with deep navy so gutters never bleed white.
    for (size_t i = 0; i < static_cast<size_t>(kAtlasSize) * kAtlasSize; ++i) {
        pixels[i * 4 + 0] = 3;
        pixels[i * 4 + 1] = 5;
        pixels[i * 4 + 2] = 10;
        pixels[i * 4 + 3] = 255;
    }

    auto store = [&](int x, int y, const Rgb& c) {
        uint8_t* dst = &pixels[(static_cast<size_t>(y) * kAtlasSize + x) * 4];
        dst[0] = static_cast<uint8_t>(std::clamp(c.r, 0.0f, 1.0f) * 255.0f + 0.5f);
        dst[1] = static_cast<uint8_t>(std::clamp(c.g, 0.0f, 1.0f) * 255.0f + 0.5f);
        dst[2] = static_cast<uint8_t>(std::clamp(c.b, 0.0f, 1.0f) * 255.0f + 0.5f);
        dst[3] = 255;
    };

    // Layout (2048x2048):
    //   top half     : wood panel 2048x1024 (2:1 equirect-friendly resolution)
    //   bottom-left  : porcelain panel 1024x1024
    //   bottom-right : metal panel 1024x336 + six 320x320 UV tiles below it
    constexpr int panel = 1024;
    const float offsets[2] = {0.25f, 0.75f};

    std::thread woodThread([&]() {
        for (int y = 0; y < panel; ++y) {
            const float v = (static_cast<float>(y) + 0.5f) / panel;
            for (int x = 0; x < 2 * panel; ++x) {
                const float u = (static_cast<float>(x) + 0.5f) / (2.0f * panel);
                store(x, y, evalWood(u, v));
            }
        }
    });

    std::thread metalThread([&]() {
        constexpr int metalHeight = 336;
        for (int y = 0; y < metalHeight; ++y) {
            const float v = (static_cast<float>(y) + 0.5f) / metalHeight;
            for (int x = 0; x < panel; ++x) {
                const float u = (static_cast<float>(x) + 0.5f) / panel;
                store(panel + x, panel + y, evalMetal(u, v));
            }
        }
    });

    std::thread porcelainThread([&]() {
        for (int y = 0; y < panel; ++y) {
            const float v = (static_cast<float>(y) + 0.5f) / panel;
            for (int x = 0; x < panel; ++x) {
                const float u = (static_cast<float>(x) + 0.5f) / panel;
                store(x, panel + y, evalPorcelain(u, v));
            }
        }
    });

    std::thread tilesThread([&]() {
        constexpr int tileSize = 320;
        for (int tile = 0; tile < 6; ++tile) {
            const int col = tile % 3;
            const int row = tile / 3;
            const int px0 = 1040 + col * 336;
            const int py0 = 1372 + row * 344;
            for (int y = 0; y < tileSize; ++y) {
                for (int x = 0; x < tileSize; ++x) {
                    Rgb acc = {0.0f, 0.0f, 0.0f};
                    for (int sy = 0; sy < 2; ++sy) {
                        for (int sx = 0; sx < 2; ++sx) {
                            const float u = (static_cast<float>(x) + offsets[sx]) / tileSize;
                            const float v = (static_cast<float>(y) + offsets[sy]) / tileSize;
                            const Rgb c = evalTile(tile, u, v);
                            acc.r += c.r;
                            acc.g += c.g;
                            acc.b += c.b;
                        }
                    }
                    store(px0 + x, py0 + y, scaleRgb(acc, 0.25f));
                }
            }
        }
    });

    woodThread.join();
    metalThread.join();
    porcelainThread.join();
    tilesThread.join();
}

void updateHudText(AppState& state) {
    std::snprintf(state.titleLine, sizeof(state.titleLine),
                  "PBRT 第 10 章 · 纹理坐标生成（Texture Coordinate Generation）");
    switch (state.mode) {
        case 0:
            std::snprintf(state.sceneLine, sizeof(state.sceneLine),
                          "Scene 1 / 4 · UVMapping — 图集立方体：六面各取一块独立装饰瓷砖（显式 0..1 UV）");
            std::snprintf(state.infoLine, sizeof(state.infoLine),
                          "UVMapping：3×2 面图集让立方体六个面各自显示不同图案；逐面显式 (u, v) 直接取自面内坐标，随物体旋转无拉伸");
            break;
        case 1:
            std::snprintf(state.sceneLine, sizeof(state.sceneLine),
                          "Scene 2 / 4 · PlanarMapping — 青花瓷瓶：团花图案沿 -Z 投影到 XY 平面");
            std::snprintf(state.infoLine, sizeof(state.infoLine),
                          "PlanarMapping：u = 0.5 + x / 1.30，v = 0.5 - (y - 0.815) / 1.30；瓶身正面图案 1:1，两侧与轮廓沿深度方向拉伸");
            break;
        case 2:
            std::snprintf(state.sceneLine, sizeof(state.sceneLine),
                          "Scene 3 / 4 · SphericalMapping — 胡桃木球：真实木纹按球面坐标包裹");
            std::snprintf(state.infoLine, sizeof(state.infoLine),
                          "SphericalMapping：φ = atan2(x, z)，θ = acos(y / r)；u = fract(φ/2π + 0.5)，v = θ/π；木纹赤道 2:1 拉伸、两极汇聚");
            break;
        default:
            std::snprintf(state.sceneLine, sizeof(state.sceneLine),
                          "Scene 4 / 4 · CylindricalMapping — 摩卡壶：八角壶身 + 手柄 + 壶嘴 + 黄铜安全阀（拉丝不锈钢）");
            std::snprintf(state.infoLine, sizeof(state.infoLine),
                          "CylindricalMapping：壶身/壶盖 u = fract(φ/2π + 0.5)，v = (yTop - y) / 高度；拉丝钢纹理环绕八角壶身，接缝在背面");
            break;
    }
}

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

}  // namespace

FW_APP_EXPORT const fw::AppInfo* fwAppInfo() {
    static const fw::AppInfo info = {"Texture Mapping (PBRT Ch.10)", FW_APP_ABI_VERSION};
    return &info;
}

FW_APP_EXPORT bool fwAppInit(const fw::EngineApi* api, void** outState) {
    if (api == nullptr || outState == nullptr || api->abiVersion != FW_APP_ABI_VERSION) {
        return false;
    }
    if (api->createDynamicTexture2D == nullptr) {
        if (api->logMessage != nullptr) {
            api->logMessage(api->user, fw::LogLevel::Error,
                            "Texture mapping: createDynamicTexture2D API unavailable.");
        }
        return false;
    }

    auto state = std::make_unique<AppState>();
    state->api = api;

    std::vector<uint8_t> pixels;
    buildAtlasTexture(pixels);
    state->textureId =
        api->createDynamicTexture2D(api->user, static_cast<uint32_t>(kAtlasSize),
                                    static_cast<uint32_t>(kAtlasSize), pixels.data());
    if (state->textureId == 0 || state->textureId == FW_INVALID_TEXTURE) {
        if (api->logMessage != nullptr) {
            api->logMessage(api->user, fw::LogLevel::Error,
                            "Texture mapping: failed to create texture atlas.");
        }
        return false;
    }

    if (const char* v = std::getenv("TEXMAPPING_MODE")) {
        if (std::strcmp(v, "uv") == 0 || std::strcmp(v, "0") == 0) {
            state->mode = 0;
        } else if (std::strcmp(v, "planar") == 0 || std::strcmp(v, "1") == 0) {
            state->mode = 1;
        } else if (std::strcmp(v, "spherical") == 0 || std::strcmp(v, "sphere") == 0 ||
                   std::strcmp(v, "2") == 0) {
            state->mode = 2;
        } else if (std::strcmp(v, "cylindrical") == 0 || std::strcmp(v, "cylinder") == 0 ||
                   std::strcmp(v, "3") == 0) {
            state->mode = 3;
        }
    }
    updateHudText(*state);

    if (api->setWindowTitle != nullptr) {
        api->setWindowTitle(api->user,
                            "PBRT Ch.10 Texture Mapping - UV / Planar / Spherical / Cylindrical");
    }
    if (api->logMessage != nullptr) {
        char message[320];
        std::snprintf(message, sizeof(message),
                      "Texture mapping initialized: scene %d, 2048x2048 atlas texture (wood/metal/porcelain/6 tiles, mips) id %u.",
                      state->mode, state->textureId);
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
    if (input.keyPressed['1'] != 0) {
        state->mode = 0;
        changed = true;
    }
    if (input.keyPressed['2'] != 0) {
        state->mode = 1;
        changed = true;
    }
    if (input.keyPressed['3'] != 0) {
        state->mode = 2;
        changed = true;
    }
    if (input.keyPressed['4'] != 0) {
        state->mode = 3;
        changed = true;
    }
    if (input.keyPressed[VK_TAB] != 0) {
        state->mode = (state->mode + 1) % 4;
        changed = true;
    }
    if (input.keyPressed['R'] != 0) {
        state->mode = 0;
        changed = true;
    }
    if (changed) {
        updateHudText(*state);
    }

    const int width = static_cast<int>(info->width);
    const int height = static_cast<int>(info->height);
    const float aspect = width > 0 && height > 0 ? static_cast<float>(width) / static_cast<float>(height) : 1.6f;

    const fw::Vec3 eye = {0.0f, 1.46f, 3.72f};
    const fw::Vec3 target = {0.0f, 0.83f, 0.0f};
    const fw::Vec3 forward = fw::normalize(target - eye);
    const fw::Vec3 right = fw::normalize(fw::cross(forward, {0.0f, 1.0f, 0.0f}));
    const fw::Vec3 up = fw::cross(right, forward);

    const fw::Mat4 view = fw::lookAt(eye, target, {0.0f, 1.0f, 0.0f});
    const fw::Mat4 projection = fw::perspective(fw::radians(kFovYDeg), aspect, 0.05f, 20.0f);
    const fw::Mat4 viewProj = projection * view;

    buildCameraQuad(state->quadVertices, eye, forward, right, up, 1.0f, aspect, -1.0f, 1.0f);
    buildCameraQuad(state->barVertices, eye, forward, right, up, 0.6f, aspect,
                    -1.0f, -1.0f + 2.0f * kBottomBarFraction);
    buildCameraQuad(state->topBarVertices, eye, forward, right, up, 0.6f, aspect,
                    1.0f - 2.0f * kTopBarFraction, 1.0f);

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
    output->lightPosition[1] = 2.4f;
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
        quad.materialFlags = fw::MATERIAL_PBR | fw::MATERIAL_PBR_TEXMAPPING_SCENE;
        quad.baseColor[0] = 1.0f;
        quad.baseColor[1] = 1.0f;
        quad.baseColor[2] = 1.0f;
        quad.baseColor[3] = 1.0f;
        quad.specular = static_cast<float>(state->mode);
        quad.emissive = 1.0f;
        quad.roughness = 0.0f;
        quad.metallic = 0.0f;
    }

    {
        fw::MeshDraw& bar = output->meshes[output->meshCount++];
        bar.vertices = state->barVertices;
        bar.vertexCount = 4;
        bar.indices = state->barIndices;
        bar.indexCount = 6;
        std::memcpy(bar.model, identity.data(), sizeof(bar.model));
        bar.textureId = 0;
        bar.materialFlags = fw::MATERIAL_UNLIT | fw::MATERIAL_OVERLAY;
        bar.baseColor[0] = 0.005f;
        bar.baseColor[1] = 0.008f;
        bar.baseColor[2] = 0.014f;
        bar.baseColor[3] = 0.94f;
        bar.emissive = 1.0f;
    }

    {
        fw::MeshDraw& topBar = output->meshes[output->meshCount++];
        topBar.vertices = state->topBarVertices;
        topBar.vertexCount = 4;
        topBar.indices = state->barIndices;
        topBar.indexCount = 6;
        std::memcpy(topBar.model, identity.data(), sizeof(topBar.model));
        topBar.textureId = 0;
        topBar.materialFlags = fw::MATERIAL_UNLIT | fw::MATERIAL_OVERLAY;
        topBar.baseColor[0] = 0.004f;
        topBar.baseColor[1] = 0.007f;
        topBar.baseColor[2] = 0.012f;
        topBar.baseColor[3] = 0.88f;
        topBar.emissive = 1.0f;
    }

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

    addOverlay(state->titleLine, 0.018f, 0.016f, 19.0f, 1.0f, 0.92f, 0.72f, 1.0f);
    addOverlay(state->sceneLine, 0.018f, 0.054f, 11.5f, 0.86f, 0.92f, 1.0f, 0.95f);

    addOverlay(state->infoLine, 0.012f, 0.916f, 11.0f, 0.93f, 0.96f, 1.0f, 0.98f);
    addOverlay("1 UVMapping · 2 PlanarMapping · 3 SphericalMapping · 4 CylindricalMapping · Tab 切换 · R 重置",
               0.012f, 0.951f, 10.5f, 0.74f, 0.84f, 0.96f, 0.96f);
}

FW_APP_EXPORT void fwAppShutdown(void* opaqueState) {
    auto* state = static_cast<AppState*>(opaqueState);
    if (state != nullptr) {
        if (state->api != nullptr && state->api->logMessage != nullptr) {
            state->api->logMessage(state->api->user, fw::LogLevel::Info,
                                   "Texture mapping scene shutting down.");
        }
        delete state;
    }
}
