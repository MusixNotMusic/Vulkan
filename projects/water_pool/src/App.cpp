// Water Pool PBR showcase: a tiled stone pool and procedurally shaded water
// surface combining the three PBR transport lobes:
//   BRDF  : Fresnel-weighted GGX water reflection (sun highlight + sky env)
//   BTDF  : Snell refraction into the pool, mosaic tile basin, caustics and
//           wavelength-dependent Beer-Lambert absorption
//   BSSRDF: multiple-scattering volume in-scatter in the water interior
//
// The water surface is a single horizontal quad drawn with
// MATERIAL_PBR | MATERIAL_PBR_WATER_POOL; shaders/scene.frag analytically
// renders the underwater tiled basin, waves, caustics and all three lobes.
// The surrounding deck and raised coping are ordinary PBR meshes with
// procedurally generated stone textures.
//
// Controls:
//   1 / 2 / 3   BRDF only / BTDF only / BRDF + BTDF
//   S           full BRDF + BTDF + BSSRDF (default)
//   T           cycle lighting preset (noon / golden hour / azure)
//   arrows      sun elevation / azimuth
//   [ ]         exposure
//   drag/wheel  orbit / zoom, O auto orbit, Space freeze waves, R reset
// Debug env vars: WP_MODE(0..3), WP_LIGHT(0..2), WP_YAW, WP_PITCH, WP_DIST,
// WP_EXPO, WP_TIME, WP_PAUSE.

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
#include <memory>
#include <string>
#include <vector>

namespace {

constexpr float kPi = 3.14159265358979323846f;

// Must match the constants in shaders/scene.frag (shadePoolWater).
constexpr float kPoolHalfX = 4.0f;
constexpr float kPoolHalfZ = 2.5f;
constexpr float kPoolWaterY = -0.10f;
constexpr float kPoolBottomY = -1.50f;
constexpr float kDeckHalfX = 13.0f;
constexpr float kDeckHalfZ = 10.0f;
constexpr float kDeckPeriod = 1.2f;
constexpr float kPoolHoleHalfX = 3.94f;
constexpr float kPoolHoleHalfZ = 2.44f;
constexpr float kCopingOuterX = 4.30f;
constexpr float kCopingOuterZ = 2.80f;
constexpr float kCopingTopY = 0.024f;

constexpr float kMinEyeHeight = 0.20f;
constexpr float kDeckCrossY = 0.10f;
// Free camera never rests inside this thin band around the water plane: the
// first-person eye snaps across it in one step so the water surface is never
// clipped by the projection near plane while crossing between air and water.
constexpr float kWaterlineGuard = 0.005f;
constexpr float kFreeCamMaxY = 3.6f;
constexpr float kWideHalfX = 9.5f;
constexpr float kWideHalfZ = 7.5f;
constexpr float kSunElevationMin = 0.04f;
constexpr float kSunElevationMax = 1.35f;

constexpr int kModeBrdf = 0;
constexpr int kModeBtdf = 1;
constexpr int kModeCombined = 2;
constexpr int kModeFull = 3;

struct LightingPreset {
    const char* name;
    float exposure;
    float sunElevation;
    float sunAzimuth;
    float pbrSkyAmbient[3];
    float pbrGroundAmbient[3];
    float skyTint[3];
};

constexpr LightingPreset kLightingPresets[] = {
    {"晴日午后", 0.82f, 0.36f, -0.60f, {0.26f, 0.36f, 0.50f}, {0.17f, 0.16f, 0.14f}, {1.00f, 1.00f, 1.00f}},
    {"金色黄昏", 0.94f, 0.20f, -0.75f, {0.28f, 0.25f, 0.28f}, {0.22f, 0.15f, 0.10f}, {1.08f, 0.95f, 0.80f}},
    {"湛蓝晴空", 0.78f, 0.68f, 0.85f, {0.24f, 0.34f, 0.52f}, {0.15f, 0.16f, 0.18f}, {0.94f, 0.99f, 1.06f}},
};
constexpr int kLightingCount = static_cast<int>(sizeof(kLightingPresets) / sizeof(kLightingPresets[0]));

struct AppState {
    const fw::EngineApi* api = nullptr;
    uint32_t deckTexture = 0;
    uint32_t skyTexture = 0;

    std::vector<fw::Vertex> stageVertices;  // deck + coping
    std::vector<uint32_t> stageIndices;
    std::vector<fw::Vertex> interiorVertices;  // underwater tile walls + floor
    std::vector<uint32_t> interiorIndices;
    std::vector<fw::Vertex> waterVertices;
    std::vector<uint32_t> waterIndices;

    // Orbit camera above the pool.
    float yaw = 2.45f;
    float pitch = 0.34f;
    float distance = 10.2f;
    bool dragging = false;
    float lastMouseX = 0.0f;
    float lastMouseY = 0.0f;
    bool autoOrbit = false;

    // Underwater free-look / free-fly camera inside the pool.
    bool underwater = false;
    fw::Vec3 underwaterPos = {0.0f, -0.62f, 0.0f};
    float underwaterYaw = -0.60f;
    float underwaterPitch = 0.72f;

    // Presentation state.
    int mode = kModeFull;
    int lightingIndex = 0;
    float exposure = kLightingPresets[0].exposure;
    float sunElevation = kLightingPresets[0].sunElevation;
    float sunAzimuth = kLightingPresets[0].sunAzimuth;
    float skyTint[3] = {1.0f, 1.0f, 1.0f};
    float skyAmbient[3] = {0.26f, 0.36f, 0.50f};
    float groundAmbient[3] = {0.17f, 0.16f, 0.14f};

    float sceneTime = 0.0f;
    bool paused = false;
    char infoLine[320] = {};
    char statusLine[320] = {};
};

void applyLightingPreset(AppState& state, int index) {
    if (index < 0 || index >= kLightingCount) {
        return;
    }
    const LightingPreset& preset = kLightingPresets[index];
    state.lightingIndex = index;
    state.exposure = preset.exposure;
    state.sunElevation = preset.sunElevation;
    state.sunAzimuth = preset.sunAzimuth;
    for (int i = 0; i < 3; ++i) {
        state.skyAmbient[i] = preset.pbrSkyAmbient[i];
        state.groundAmbient[i] = preset.pbrGroundAmbient[i];
        state.skyTint[i] = preset.skyTint[i];
    }
}

// Free camera may swim up through the water surface and fly above the pool.
// Below deck height it is confined to the pool interior so it can never pass
// sideways through the basin walls or descend through the deck outside the
// pool opening; above deck height it can explore a wider area around the pool.
void clampFreeCameraPos(fw::Vec3& p) {
    p.y = std::clamp(p.y, kPoolBottomY + 0.16f, kFreeCamMaxY);
    const bool insidePoolPlan = std::fabs(p.x) <= kPoolHalfX - 0.30f && std::fabs(p.z) <= kPoolHalfZ - 0.30f;
    if (!insidePoolPlan && p.y < kDeckCrossY) {
        p.y = kDeckCrossY;
    }
    if (p.y < kDeckCrossY) {
        p.x = std::clamp(p.x, -kPoolHalfX + 0.30f, kPoolHalfX - 0.30f);
        p.z = std::clamp(p.z, -kPoolHalfZ + 0.30f, kPoolHalfZ - 0.30f);
    } else {
        p.x = std::clamp(p.x, -kWideHalfX, kWideHalfX);
        p.z = std::clamp(p.z, -kWideHalfZ, kWideHalfZ);
    }
}

void keepEyeOffWaterline(fw::Vec3& p, float previousY) {
    if (std::fabs(p.y - kPoolWaterY) >= kWaterlineGuard) {
        return;
    }
    const float deltaY = p.y - previousY;
    if (deltaY > 1.0e-6f) {
        p.y = kPoolWaterY + kWaterlineGuard;
    } else if (deltaY < -1.0e-6f) {
        p.y = kPoolWaterY - kWaterlineGuard;
    } else {
        p.y = (previousY >= kPoolWaterY) ? kPoolWaterY + kWaterlineGuard : kPoolWaterY - kWaterlineGuard;
    }
}

void resetScene(AppState& state) {
    state.yaw = 2.45f;
    state.pitch = 0.34f;
    state.distance = 10.2f;
    state.autoOrbit = false;
    state.underwater = false;
    state.underwaterPos = {0.0f, -0.62f, 0.0f};
    state.underwaterYaw = -0.60f;
    state.underwaterPitch = 0.72f;
    state.mode = kModeFull;
    state.paused = false;
    applyLightingPreset(state, 0);
}

fw::Vec3 sunDirection(float elevation, float azimuth) {
    const float cosElevation = std::cos(elevation);
    return {cosElevation * std::sin(azimuth), std::sin(elevation), cosElevation * std::cos(azimuth)};
}

const char* modeName(int mode) {
    switch (mode) {
        case kModeBrdf:
            return "BRDF 反射（水面高光+环境反射）";
        case kModeBtdf:
            return "BTDF 折射（仅透射+吸收）";
        case kModeCombined:
            return "BRDF + BTDF（反射+折射）";
        default:
            return "BRDF + BTDF + BSSRDF（完整水体散射）";
    }
}

const LightingPreset& currentLighting(const AppState& state) {
    return kLightingPresets[std::clamp(state.lightingIndex, 0, kLightingCount - 1)];
}

void updateHudLines(AppState& state) {
    const LightingPreset& lighting = currentLighting(state);
    const bool brdfOn = state.mode == kModeBrdf || state.mode == kModeCombined || state.mode == kModeFull;
    const bool btdfOn = state.mode == kModeBtdf || state.mode == kModeCombined || state.mode == kModeFull;
    const bool bssrdfOn = state.mode == kModeFull;
    const char* cameraText = "岸上环绕";
    if (state.underwater) {
        cameraText = state.underwaterPos.y < kPoolWaterY ? "自由视角·水下" : "自由视角·水面外";
    }
    std::snprintf(state.infoLine, sizeof(state.infoLine),
                  "泳池 8×5 m · 水深 1.4 m · 模式 %s · 反射 %s / 折射 %s / 散射 %s · 水体吸收距离 %.2f m · 波面粗糙度 %.2f",
                  modeName(state.mode), brdfOn ? "开" : "关", btdfOn ? "开" : "关", bssrdfOn ? "开" : "关",
                  1.8f, 0.06f);
    std::snprintf(state.statusLine, sizeof(state.statusLine),
                  "光照 %s · 相机 %s · 太阳 仰角 %.0f° / 方位 %.0f° · 曝光 %.2f · IOR 1.333 · %s · "
                  "1/2/3 BRDF/BTDF/组合 · S BSSRDF · U 自由视角（可穿越水面）· T 光照",
                  lighting.name, cameraText, state.sunElevation * 180.0f / kPi,
                  state.sunAzimuth * 180.0f / kPi, state.exposure, state.paused ? "波浪暂停" : "波浪动画");
}

void appendQuad(std::vector<fw::Vertex>& vertices, std::vector<uint32_t>& indices, float x0, float z0, float x1,
                float z1, float y, float uvScale) {
    const uint32_t base = static_cast<uint32_t>(vertices.size());
    auto makeVertex = [&](float x, float z) {
        fw::Vertex v = {};
        v.position[0] = x;
        v.position[1] = y;
        v.position[2] = z;
        v.normal[0] = 0.0f;
        v.normal[1] = 1.0f;
        v.normal[2] = 0.0f;
        v.color[0] = 1.0f;
        v.color[1] = 1.0f;
        v.color[2] = 1.0f;
        v.uv[0] = x * uvScale;
        v.uv[1] = z * uvScale;
        return v;
    };
    vertices.push_back(makeVertex(x0, z0));
    vertices.push_back(makeVertex(x0, z1));
    vertices.push_back(makeVertex(x1, z1));
    vertices.push_back(makeVertex(x1, z0));
    indices.insert(indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
}

void buildGeometry(AppState& state) {
    const float uvScale = 1.0f / kDeckPeriod;
    // Deck around the pool opening; the hole is slightly smaller than the
    // water plane so the deck overhangs and hides the water edge seamlessly.
    appendQuad(state.stageVertices, state.stageIndices, -kDeckHalfX, -kDeckHalfZ, -kPoolHoleHalfX, kDeckHalfZ, 0.0f,
               uvScale);
    appendQuad(state.stageVertices, state.stageIndices, kPoolHoleHalfX, -kDeckHalfZ, kDeckHalfX, kDeckHalfZ, 0.0f,
               uvScale);
    appendQuad(state.stageVertices, state.stageIndices, -kPoolHoleHalfX, -kDeckHalfZ, kPoolHoleHalfX, -kPoolHoleHalfZ,
               0.0f, uvScale);
    appendQuad(state.stageVertices, state.stageIndices, -kPoolHoleHalfX, kPoolHoleHalfZ, kPoolHoleHalfX, kDeckHalfZ,
               0.0f, uvScale);

    // Flat raised stone coping ring on top of the deck around the opening
    // (covers the deck/water seam, no exposed vertical side faces).
    appendQuad(state.stageVertices, state.stageIndices, -kCopingOuterX, -kCopingOuterZ, -kPoolHoleHalfX,
               kCopingOuterZ, kCopingTopY, uvScale);
    appendQuad(state.stageVertices, state.stageIndices, kPoolHoleHalfX, -kCopingOuterZ, kCopingOuterX,
               kCopingOuterZ, kCopingTopY, uvScale);
    appendQuad(state.stageVertices, state.stageIndices, -kPoolHoleHalfX, -kCopingOuterZ, kPoolHoleHalfX,
               -kPoolHoleHalfZ, kCopingTopY, uvScale);
    appendQuad(state.stageVertices, state.stageIndices, -kPoolHoleHalfX, kPoolHoleHalfZ, kPoolHoleHalfX,
               kCopingOuterZ, kCopingTopY, uvScale);

    // Underwater tile basin (floor + four walls) for the underwater camera.
    // From above these meshes are hidden behind the opaque water quad.
    appendQuad(state.interiorVertices, state.interiorIndices, -kPoolHalfX, -kPoolHalfZ, kPoolHalfX, kPoolHalfZ,
               kPoolBottomY, 1.0f);
    auto addInteriorWall = [&](const float p[4][3], const float n[3]) {
        const uint32_t base = static_cast<uint32_t>(state.interiorVertices.size());
        for (int i = 0; i < 4; ++i) {
            fw::Vertex v = {};
            v.position[0] = p[i][0];
            v.position[1] = p[i][1];
            v.position[2] = p[i][2];
            v.normal[0] = n[0];
            v.normal[1] = n[1];
            v.normal[2] = n[2];
            v.color[0] = 1.0f;
            v.color[1] = 1.0f;
            v.color[2] = 1.0f;
            v.uv[0] = p[i][0] * 0.25f;
            v.uv[1] = p[i][1] * 0.25f;
            state.interiorVertices.push_back(v);
        }
        state.interiorIndices.insert(state.interiorIndices.end(),
                                     {base, base + 1, base + 2, base, base + 2, base + 3});
    };
    const float yb = kPoolBottomY;
    // Extend the tile walls up to the deck plane (y = 0). The 10 cm band
    // between the waterline (-0.10 m) and the deck is visible when the eye is
    // near or just above the water surface; stopping the walls at the
    // waterline used to leave a see-through gap while crossing the surface.
    const float yw = 0.0f;
    const float xw = kPoolHalfX;
    const float zw = kPoolHalfZ;
    const float nPosX[3] = {1.0f, 0.0f, 0.0f};
    const float nNegX[3] = {-1.0f, 0.0f, 0.0f};
    const float nPosZ[3] = {0.0f, 0.0f, 1.0f};
    const float nNegZ[3] = {0.0f, 0.0f, -1.0f};
    const float leftWall[4][3] = {{-xw, yb, -zw}, {-xw, yb, zw}, {-xw, yw, zw}, {-xw, yw, -zw}};
    const float rightWall[4][3] = {{xw, yb, zw}, {xw, yb, -zw}, {xw, yw, -zw}, {xw, yw, zw}};
    const float frontWall[4][3] = {{-xw, yb, -zw}, {xw, yb, -zw}, {xw, yw, -zw}, {-xw, yw, -zw}};
    const float backWall[4][3] = {{xw, yb, zw}, {-xw, yb, zw}, {-xw, yw, zw}, {xw, yw, zw}};
    addInteriorWall(leftWall, nPosX);
    addInteriorWall(rightWall, nNegX);
    addInteriorWall(frontWall, nPosZ);
    addInteriorWall(backWall, nNegZ);

    // Water surface quad at y = kPoolWaterY spanning slightly beyond the deck
    // hole so its edge is hidden under the overhanging deck/coping.
    appendQuad(state.waterVertices, state.waterIndices, -kPoolHalfX, -kPoolHalfZ, kPoolHalfX, kPoolHalfZ,
               kPoolWaterY, 1.0f);
    // Set water quad UVs in [0,1] (unused by the analytic water shader).
    for (fw::Vertex& v : state.waterVertices) {
        v.uv[0] = (v.position[0] + kPoolHalfX) / (2.0f * kPoolHalfX);
        v.uv[1] = (v.position[2] + kPoolHalfZ) / (2.0f * kPoolHalfZ);
    }
}

}  // namespace

FW_APP_EXPORT const fw::AppInfo* fwAppInfo() {
    static const fw::AppInfo info = {"Water Pool BRDF/BTDF/BSSRDF PBR", FW_APP_ABI_VERSION};
    return &info;
}

FW_APP_EXPORT bool fwAppInit(const fw::EngineApi* api, void** outState) {
    if (api == nullptr || outState == nullptr || api->abiVersion != FW_APP_ABI_VERSION) {
        return false;
    }
    auto state = std::make_unique<AppState>();
    state->api = api;
    const char* assetDir = api->getAssetDirectory != nullptr ? api->getAssetDirectory(api->user) : nullptr;
    if (assetDir == nullptr || api->loadTexture == nullptr || api->attachAuxTexture == nullptr) {
        return false;
    }
    const std::filesystem::path assetRoot(assetDir);
    (void)assetRoot;

    const uint32_t deckBase = api->loadTexture(api->user, "water_pool/deck_base.png", fw::TEXTURE_SRGB);
    const uint32_t deckAux = api->loadTexture(api->user, "water_pool/deck_aux.png", 0);
    state->skyTexture = api->loadTexture(api->user, "water_pool/pool_sky.png", fw::TEXTURE_SRGB | fw::TEXTURE_CLAMP);
    if (deckBase == 0 || deckBase == FW_INVALID_TEXTURE || deckAux == 0 || deckAux == FW_INVALID_TEXTURE ||
        state->skyTexture == 0 || state->skyTexture == FW_INVALID_TEXTURE) {
        if (api->logMessage != nullptr) {
            api->logMessage(api->user, fw::LogLevel::Error, "Water pool: failed to load procedural deck/sky textures.");
        }
        return false;
    }
    state->deckTexture = api->attachAuxTexture(api->user, deckBase, deckAux);
    if (state->deckTexture == 0) {
        return false;
    }

    buildGeometry(*state);
    resetScene(*state);

    // Optional debug overrides for capture scripts / smoke tests.
    if (const char* v = std::getenv("WP_MODE")) {
        state->mode = std::clamp(std::atoi(v), kModeBrdf, kModeFull);
    }
    if (const char* v = std::getenv("WP_LIGHT")) {
        applyLightingPreset(*state, std::clamp(std::atoi(v), 0, kLightingCount - 1));
    }
    if (const char* v = std::getenv("WP_YAW")) state->yaw = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("WP_PITCH")) state->pitch = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("WP_DIST")) state->distance = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("WP_EXPO")) state->exposure = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("WP_TIME")) state->sceneTime = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("WP_PAUSE")) state->paused = std::atoi(v) != 0;
    if (const char* v = std::getenv("WP_FREECAM")) state->underwater = std::atoi(v) != 0;
    if (const char* v = std::getenv("WP_UNDERWATER")) state->underwater = std::atoi(v) != 0;
    if (const char* v = std::getenv("WP_UYAW")) state->underwaterYaw = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("WP_UPITCH")) state->underwaterPitch = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("WP_UPOSX")) state->underwaterPos.x = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("WP_UPOSY")) state->underwaterPos.y = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("WP_UPOSZ")) state->underwaterPos.z = static_cast<float>(std::atof(v));
    clampFreeCameraPos(state->underwaterPos);
    keepEyeOffWaterline(state->underwaterPos, state->underwaterPos.y);
    updateHudLines(*state);

    if (api->setWindowTitle != nullptr) {
        api->setWindowTitle(api->user, "泳池水体 PBR · BRDF / BTDF / BSSRDF · U 自由视角可穿越水面进出水下");
    }
    if (api->logMessage != nullptr) {
        char message[320];
        std::snprintf(message, sizeof(message),
                      "Water pool initialized: stage %zu verts, water %zu verts, mode '%s', lighting '%s'.",
                      state->stageVertices.size(), state->waterVertices.size(), modeName(state->mode),
                      currentLighting(*state).name);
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
    if (!state->paused) {
        state->sceneTime += dt;
    }
    const fw::Input& input = info->input;

    // --- Input ---------------------------------------------------------------
    if (input.keyPressed['1'] != 0) state->mode = kModeBrdf;
    if (input.keyPressed['2'] != 0) state->mode = kModeBtdf;
    if (input.keyPressed['3'] != 0) state->mode = kModeCombined;
    if (input.keyPressed['S'] != 0) state->mode = kModeFull;
    if (input.keyPressed['T'] != 0) {
        applyLightingPreset(*state, (state->lightingIndex + 1) % kLightingCount);
    }
    if (input.keyPressed[VK_SPACE] != 0) {
        state->paused = !state->paused;
    }
    if (input.keyPressed['U'] != 0) {
        state->underwater = !state->underwater;
    }
    if (input.keyPressed['O'] != 0) {
        state->autoOrbit = !state->autoOrbit;
    }
    if (input.keyPressed['R'] != 0) {
        resetScene(*state);
    }
    if (input.keyPressed[VK_OEM_4] != 0) {  // [
        state->exposure = std::clamp(state->exposure - 0.08f, 0.35f, 2.20f);
    }
    if (input.keyPressed[VK_OEM_6] != 0) {  // ]
        state->exposure = std::clamp(state->exposure + 0.08f, 0.35f, 2.20f);
    }
    const int sunDelta = (input.keys[VK_UP] != 0 ? 1 : 0) - (input.keys[VK_DOWN] != 0 ? 1 : 0);
    const int azimuthDelta = (input.keys[VK_RIGHT] != 0 ? 1 : 0) - (input.keys[VK_LEFT] != 0 ? 1 : 0);
    if (sunDelta != 0) {
        state->sunElevation = std::clamp(state->sunElevation + static_cast<float>(sunDelta) * dt * 0.35f,
                                         kSunElevationMin, kSunElevationMax);
    }
    if (azimuthDelta != 0) {
        state->sunAzimuth += static_cast<float>(azimuthDelta) * dt * 0.45f;
    }

    // --- Camera control: orbit above water / free-fly underwater ------------
    if (input.mouseButtons[0] != 0) {
        if (!state->dragging) {
            state->dragging = true;
            state->lastMouseX = input.mouseX;
            state->lastMouseY = input.mouseY;
        }
        const float dx = input.mouseX - state->lastMouseX;
        const float dy = input.mouseY - state->lastMouseY;
        if (state->underwater) {
            state->underwaterYaw -= dx * 0.0045f;
            state->underwaterPitch = std::clamp(state->underwaterPitch - dy * 0.0045f, -1.10f, 1.30f);
        } else {
            state->yaw -= dx * 0.005f;
            state->pitch = std::clamp(state->pitch + dy * 0.004f, 0.14f, 1.05f);
        }
        state->lastMouseX = input.mouseX;
        state->lastMouseY = input.mouseY;
    } else {
        state->dragging = false;
    }
    if (state->underwater) {
        // Free camera: swim across the water surface freely. W/S follow the
        // full look direction (look up + W rises out of the water), A/D strafe
        // horizontally, E/Q move world-up/down, Shift boosts, wheel dolly.
        const float previousY = state->underwaterPos.y;
        const float cp = std::cos(state->underwaterPitch);
        const float sp = std::sin(state->underwaterPitch);
        const fw::Vec3 forward = {std::sin(state->underwaterYaw) * cp, sp, std::cos(state->underwaterYaw) * cp};
        const fw::Vec3 right = {-std::cos(state->underwaterYaw), 0.0f, std::sin(state->underwaterYaw)};
        const float speed = (input.keys[VK_SHIFT] != 0 ? 2.6f : 1.15f) * dt;
        if (input.keys['W'] != 0) state->underwaterPos = state->underwaterPos + forward * speed;
        if (input.keys['S'] != 0) state->underwaterPos = state->underwaterPos - forward * speed;
        if (input.keys['D'] != 0) state->underwaterPos = state->underwaterPos + right * speed;
        if (input.keys['A'] != 0) state->underwaterPos = state->underwaterPos - right * speed;
        if (input.keys['E'] != 0) state->underwaterPos.y += speed * 0.85f;
        if (input.keys['Q'] != 0) state->underwaterPos.y -= speed * 0.85f;
        if (input.scrollDelta != 0.0f) {
            state->underwaterPos = state->underwaterPos + forward * (input.scrollDelta * 0.35f);
        }
        clampFreeCameraPos(state->underwaterPos);
        keepEyeOffWaterline(state->underwaterPos, previousY);
    } else {
        if (input.scrollDelta != 0.0f) {
            state->distance = std::clamp(state->distance * std::exp(-input.scrollDelta * 0.12f), 6.0f, 18.0f);
        }
        if (state->autoOrbit && !state->dragging) {
            state->yaw += dt * 0.18f;
        }
    }

    // --- Camera matrices -----------------------------------------------------
    const float aspectValue = info->height > 0 ? static_cast<float>(info->width) / static_cast<float>(info->height) : 1.0f;
    fw::Vec3 eye;
    fw::Mat4 view;
    float cameraFov = 50.0f;
    if (state->underwater) {
        eye = state->underwaterPos;
        const float cosPitch = std::cos(state->underwaterPitch);
        const fw::Vec3 forward = {std::sin(state->underwaterYaw) * cosPitch,
                                  std::sin(state->underwaterPitch),
                                  std::cos(state->underwaterYaw) * cosPitch};
        view = fw::lookAt(eye, eye + forward, {0.0f, 1.0f, 0.0f});
        cameraFov = 62.0f;
    } else {
        const fw::Vec3 target = {0.0f, -0.35f, 0.0f};
        const float cosPitch = std::cos(state->pitch);
        eye = {
            target.x + state->distance * cosPitch * std::sin(state->yaw),
            std::max(target.y + state->distance * std::sin(state->pitch), kMinEyeHeight),
            target.z + state->distance * cosPitch * std::cos(state->yaw),
        };
        view = fw::lookAt(eye, target, {0.0f, 1.0f, 0.0f});
    }
    // Free-camera near plane: shrink it when the eye approaches the water
    // plane so the water surface is never clipped away near the camera while
    // crossing the interface (which otherwise leaves a sky/floor hole).
    // keepEyeOffWaterline() guarantees |eye.y - waterY| >= kWaterlineGuard,
    // and this near plane stays well below that distance.
    float nearPlane = 0.05f;
    if (state->underwater) {
        const float surfaceDist = std::fabs(eye.y - kPoolWaterY);
        nearPlane = std::clamp(surfaceDist * 0.30f, 0.002f, 0.05f);
    }
    const fw::Mat4 projection = fw::perspective(fw::radians(cameraFov), aspectValue, nearPlane, 400.0f);
    const fw::Mat4 viewProj = projection * view;

    const fw::Vec3 sun = sunDirection(state->sunElevation, state->sunAzimuth);
    updateHudLines(*state);

    // --- Frame output --------------------------------------------------------
    output->meshCount = 0;
    output->labelCount = 0;
    output->overlayCount = 0;
    output->clearColor[0] = 0.35f;
    output->clearColor[1] = 0.50f;
    output->clearColor[2] = 0.72f;
    output->clearColor[3] = 1.0f;
    output->skyTextureId = state->skyTexture;
    std::memcpy(output->viewProj, viewProj.data(), sizeof(output->viewProj));
    output->cameraPosition[0] = eye.x;
    output->cameraPosition[1] = eye.y;
    output->cameraPosition[2] = eye.z;
    output->time = state->sceneTime;

    output->lightPosition[0] = sun.x * 500000.0f;
    output->lightPosition[1] = sun.y * 500000.0f;
    output->lightPosition[2] = sun.z * 500000.0f;
    output->lightIntensity = 1.0f;
    output->lightColor[0] = 1.0f;
    output->lightColor[1] = 1.0f;
    output->lightColor[2] = 1.0f;
    output->exposure = state->exposure;
    output->ambientColor[0] = 0.02f;
    output->ambientColor[1] = 0.025f;
    output->ambientColor[2] = 0.035f;
    output->cloud.enabled = 0;
    for (int i = 0; i < 3; ++i) {
        output->pbrSkyAmbient[i] = state->skyAmbient[i];
        output->pbrGroundAmbient[i] = state->groundAmbient[i];
        output->skyTint[i] = state->skyTint[i];
    }

    const fw::Mat4 identity = fw::Mat4::identity();

    // --- Stone deck + raised coping (ordinary PBR) ---------------------------
    {
        fw::MeshDraw& mesh = output->meshes[output->meshCount++];
        mesh.vertices = state->stageVertices.data();
        mesh.vertexCount = static_cast<uint32_t>(state->stageVertices.size());
        mesh.indices = state->stageIndices.data();
        mesh.indexCount = static_cast<uint32_t>(state->stageIndices.size());
        std::memcpy(mesh.model, identity.m, sizeof(mesh.model));
        mesh.textureId = state->deckTexture;
        mesh.materialFlags = fw::MATERIAL_PBR;
        mesh.baseColor[0] = 1.0f;
        mesh.baseColor[1] = 1.0f;
        mesh.baseColor[2] = 1.0f;
        mesh.baseColor[3] = 1.0f;
        mesh.specular = 1.0f;
        mesh.emissive = 1.0f;
        mesh.roughness = 1.0f;
        mesh.metallic = 1.0f;
    }

    // --- Underwater tile basin (visible when the camera enters the water) -----
    {
        const bool bssrdfOn = state->mode == kModeFull;
        fw::MeshDraw& mesh = output->meshes[output->meshCount++];
        mesh.vertices = state->interiorVertices.data();
        mesh.vertexCount = static_cast<uint32_t>(state->interiorVertices.size());
        mesh.indices = state->interiorIndices.data();
        mesh.indexCount = static_cast<uint32_t>(state->interiorIndices.size());
        std::memcpy(mesh.model, identity.m, sizeof(mesh.model));
        mesh.textureId = 0;
        mesh.materialFlags = fw::MATERIAL_PBR | fw::MATERIAL_PBR_POOL_TILES;
        mesh.baseColor[0] = 0.36f;
        mesh.baseColor[1] = 0.72f;
        mesh.baseColor[2] = 0.82f;
        mesh.baseColor[3] = 1.0f;
        mesh.specular = 1.0f;
        mesh.emissive = 1.0f;
        mesh.roughness = 1.0f;
        mesh.metallic = 0.0f;
        mesh.transmission = bssrdfOn ? 1.0f : 0.0f;
        mesh.ior = 1.333f;
        mesh.thicknessScale = 1.0f;
        mesh.attenuationDistance = 1.80f;
        mesh.dispersion = 0.0f;
        mesh.transmissionRoughness = 0.0f;
    }

    // --- Water surface: BRDF / BTDF / BSSRDF water shader --------------------
    {
        const bool brdfOn = state->mode == kModeBrdf || state->mode == kModeCombined || state->mode == kModeFull;
        const bool btdfOn = state->mode == kModeBtdf || state->mode == kModeCombined || state->mode == kModeFull;
        const bool bssrdfOn = state->mode == kModeFull;
        fw::MeshDraw& mesh = output->meshes[output->meshCount++];
        mesh.vertices = state->waterVertices.data();
        mesh.vertexCount = static_cast<uint32_t>(state->waterVertices.size());
        mesh.indices = state->waterIndices.data();
        mesh.indexCount = static_cast<uint32_t>(state->waterIndices.size());
        std::memcpy(mesh.model, identity.m, sizeof(mesh.model));
        mesh.textureId = 0;
        mesh.materialFlags = fw::MATERIAL_PBR | fw::MATERIAL_PBR_WATER_POOL;
        // baseColor.rgb = water absorption/scattering tint (spectral Beer-Lambert).
        mesh.baseColor[0] = 0.36f;
        mesh.baseColor[1] = 0.72f;
        mesh.baseColor[2] = 0.82f;
        // Lobes: baseColor.a = BTDF weight, specular = BRDF weight,
        // transmission = BSSRDF weight.
        mesh.baseColor[3] = btdfOn ? 1.0f : 0.0f;
        mesh.specular = brdfOn ? 1.0f : 0.0f;
        mesh.emissive = 1.0f;
        mesh.roughness = 0.065f;
        mesh.metallic = 0.0f;
        mesh.transmission = bssrdfOn ? 1.0f : 0.0f;
        mesh.ior = 1.333f;
        mesh.thicknessScale = 1.0f;
        mesh.attenuationDistance = 1.80f;
        mesh.dispersion = 0.0f;
        mesh.transmissionRoughness = 0.0f;
    }

    // --- HUD -----------------------------------------------------------------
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
    const char* titleText = "泳池水体 PBR · BRDF 反射 / BTDF 折射 / BSSRDF 体积散射（GGX / 菲涅尔 / 焦散 / 吸收）";
    addOverlay(titleText, 0.0265f, 0.0300f, 24.0f, 0.01f, 0.02f, 0.03f, 0.82f);
    addOverlay(titleText, 0.0250f, 0.0280f, 24.0f, 1.0f, 0.92f, 0.70f, 1.0f);

    addOverlay(state->infoLine, 0.0265f, 0.0840f, 13.5f, 0.01f, 0.02f, 0.03f, 0.82f);
    addOverlay(state->infoLine, 0.0250f, 0.0820f, 13.5f, 1.0f, 1.0f, 1.0f, 1.0f);

    addOverlay(state->statusLine, 0.0265f, 0.1160f, 12.0f, 0.01f, 0.02f, 0.03f, 0.82f);
    addOverlay(state->statusLine, 0.0250f, 0.1140f, 12.0f, 0.86f, 0.93f, 1.0f, 0.95f);

    const char* controlsText =
        "1 BRDF · 2 BTDF · 3 BRDF+BTDF · S BSSRDF · U 自由视角（可穿越水面；WASD/视线 + QE 升降 + Shift 加速）· "
        "T 光照 · 方向键 太阳 · [ ] 曝光 · Space 暂停波浪 · O 自动环绕 · R 重置";
    addOverlay(controlsText, 0.0266f, 0.9270f, 11.5f, 0.01f, 0.02f, 0.03f, 0.82f);
    addOverlay(controlsText, 0.0250f, 0.9250f, 11.5f, 0.92f, 0.95f, 0.98f, 0.95f);

    const char* creditText =
        "水体：BRDF Cook-Torrance GGX 反射 + BTDF Snell 折射/Beer-Lambert 吸收/焦散 + BSSRDF 多重散射体积内散射 · "
        "泳池马赛克与波面/焦散程序化生成 · 石材甲板与天空为本项目程序化 CC0 资源";
    addOverlay(creditText, 0.0266f, 0.9570f, 10.5f, 0.01f, 0.02f, 0.03f, 0.82f);
    addOverlay(creditText, 0.0250f, 0.9550f, 10.5f, 0.80f, 0.87f, 0.93f, 0.95f);
}

FW_APP_EXPORT void fwAppShutdown(void* opaqueState) {
    auto* state = static_cast<AppState*>(opaqueState);
    if (state != nullptr) {
        if (state->api != nullptr && state->api->logMessage != nullptr) {
            state->api->logMessage(state->api->user, fw::LogLevel::Info, "Water pool shutting down.");
        }
        delete state;
    }
}
