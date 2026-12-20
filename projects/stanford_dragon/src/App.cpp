// Stanford Dragon PBR showcase: BRDF (GGX reflection) + BTDF (refractive
// transmission with Fresnel split, thickness-map Beer-Lambert attenuation,
// chromatic dispersion and roughness-blurred refraction).
//
// Geometry and thickness map are imported offline from the Khronos glTF
// Sample Assets DragonAttenuation model by tools/import_stanford_dragon.py.
// The dragon stands on a procedural checker PBR stage under a studio sky.
//
// Controls:
//   1 / 2 / 3   BRDF only / BTDF only / BRDF + BTDF (default)
//   4 - 7       Amber Glass / Clear Crystal / Frosted Jade / Ice material presets
//   T           cycle lighting preset (studio / backlit / cool rim)
//   arrows      sun elevation / azimuth
//   [ ]         exposure
//   drag/wheel  orbit / zoom, O auto orbit, R reset, Esc quit
// Debug env vars: DRG_MODE(0..2), DRG_PRESET(0..3), DRG_LIGHT(0..2),
// DRG_YAW, DRG_PITCH, DRG_DIST, DRG_EXPO.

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
constexpr float kDragonHeight = 1.55f;
constexpr float kDragonTargetHeight = kDragonHeight * 0.5f;
constexpr float kFloorHalfSize = 80.0f;
constexpr float kFloorPeriod = 1.2f;  // 2x2 texture cells of 0.6 m
constexpr float kFloorUvMax = (2.0f * kFloorHalfSize) / kFloorPeriod;
constexpr float kMinEyeHeight = 0.16f;
constexpr float kSunElevationMin = 0.03f;
constexpr float kSunElevationMax = 1.35f;

constexpr int kModeBrdf = 0;
constexpr int kModeBtdf = 1;
constexpr int kModeCombined = 2;
constexpr int kModeBssrdf = 3;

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
    {"柔光棚拍", 0.90f, 0.66f, -0.55f, {0.22f, 0.28f, 0.38f}, {0.12f, 0.115f, 0.11f}, {1.00f, 1.00f, 1.00f}},
    {"逆光透射", 1.00f, 0.30f, 3.62f, {0.19f, 0.23f, 0.32f}, {0.14f, 0.11f, 0.09f}, {1.08f, 0.98f, 0.88f}},
    {"冷调侧光", 0.86f, 0.48f, 1.95f, {0.18f, 0.25f, 0.40f}, {0.10f, 0.11f, 0.13f}, {0.92f, 0.98f, 1.08f}},
};
constexpr int kLightingCount = static_cast<int>(sizeof(kLightingPresets) / sizeof(kLightingPresets[0]));

struct MaterialPreset {
    const char* name;
    float attenuationColor[3];
    float attenuationDistance;
    float ior;
    float roughness;
    float thicknessScale;
    float transmission;
    float dispersion;
    float transmissionRoughness;
};

constexpr MaterialPreset kMaterialPresets[] = {
    {"琥珀玻璃", {0.921f, 0.640f, 0.064f}, 0.30f, 1.52f, 0.045f, 0.85f, 1.00f, 0.030f, 0.35f},
    {"澄澈水晶", {0.78f, 0.90f, 1.00f}, 1.20f, 1.66f, 0.025f, 0.80f, 1.00f, 0.060f, 0.15f},
    {"霜玉", {0.22f, 0.55f, 0.36f}, 0.35f, 1.50f, 0.26f, 0.85f, 1.00f, 0.012f, 0.85f},
    {"寒冰", {0.66f, 0.80f, 0.95f}, 0.60f, 1.31f, 0.09f, 0.90f, 1.00f, 0.018f, 0.55f},
};
constexpr int kMaterialCount = static_cast<int>(sizeof(kMaterialPresets) / sizeof(kMaterialPresets[0]));

struct ModelHeader {
    char magic[4];
    uint32_t version;
    uint32_t vertexCount;
    uint32_t indexCount;
};

struct AppState {
    const fw::EngineApi* api = nullptr;
    uint32_t dragonTexture = 0;
    uint32_t floorTexture = 0;
    uint32_t skyTexture = 0;
    uint32_t shadowTexture = 0;

    std::vector<fw::Vertex> dragonVertices;
    std::vector<uint32_t> dragonIndices;
    uint32_t dragonTriangleCount = 0;

    std::vector<fw::Vertex> floorVertices;
    std::vector<uint32_t> floorIndices;
    std::vector<fw::Vertex> blobVertices;
    std::vector<uint32_t> blobIndices;

    // Camera orbit around the dragon.
    float yaw = 0.56f;
    float pitch = 0.20f;
    float distance = 3.95f;
    bool dragging = false;
    float lastMouseX = 0.0f;
    float lastMouseY = 0.0f;
    bool autoOrbit = false;

    // Presentation state.
    int mode = kModeCombined;
    int materialIndex = 0;
    int lightingIndex = 0;
    float exposure = kLightingPresets[0].exposure;
    float sunElevation = kLightingPresets[0].sunElevation;
    float sunAzimuth = kLightingPresets[0].sunAzimuth;
    float skyTint[3] = {1.0f, 1.0f, 1.0f};
    float skyAmbient[3] = {0.22f, 0.28f, 0.38f};
    float groundAmbient[3] = {0.12f, 0.115f, 0.11f};

    float sceneTime = 0.0f;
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

void resetScene(AppState& state) {
    state.yaw = 0.56f;
    state.pitch = 0.20f;
    state.distance = 3.95f;
    state.autoOrbit = false;
    state.mode = kModeCombined;
    state.materialIndex = 0;
    applyLightingPreset(state, 0);
}

fw::Vec3 sunDirection(float elevation, float azimuth) {
    const float cosElevation = std::cos(elevation);
    return {cosElevation * std::sin(azimuth), std::sin(elevation), cosElevation * std::cos(azimuth)};
}

const char* modeName(int mode) {
    switch (mode) {
        case kModeBrdf:
            return "BRDF 反射（不透明 GGX）";
        case kModeBtdf:
            return "BTDF 透射（仅折射项）";
        case kModeBssrdf:
            return "BSSRDF 次表面散射（漫射+前向透射）";
        default:
            return "BRDF + BTDF（介质反射+折射）";
    }
}

const MaterialPreset& currentMaterial(const AppState& state) {
    return kMaterialPresets[std::clamp(state.materialIndex, 0, kMaterialCount - 1)];
}

const LightingPreset& currentLighting(const AppState& state) {
    return kLightingPresets[std::clamp(state.lightingIndex, 0, kLightingCount - 1)];
}

void updateHudLines(AppState& state) {
    const MaterialPreset& material = currentMaterial(state);
    const LightingPreset& lighting = currentLighting(state);
    const float transmission = state.mode == kModeBrdf ? 0.0f : material.transmission;
    std::snprintf(state.infoLine, sizeof(state.infoLine),
                  "%u 三角形 × %zu 顶点 · %s · 材质 %s · IOR %.2f · 粗糙度 %.2f · 透射/散射 %.2f · 色散 %.3f",
                  state.dragonTriangleCount, state.dragonVertices.size(), modeName(state.mode), material.name,
                  material.ior, material.roughness, transmission, material.dispersion);
    std::snprintf(state.statusLine, sizeof(state.statusLine),
                  "光照 %s · 太阳 仰角 %.0f° / 方位 %.0f° · 曝光 %.2f · 衰减距离 %.2f m · 厚度倍率 %.2f m · "
                  "1/2/3 BRDF/BTDF/组合 · S BSSRDF · 4-7 材质 · T 光照",
                  lighting.name, state.sunElevation * 180.0f / kPi, state.sunAzimuth * 180.0f / kPi, state.exposure,
                  material.attenuationDistance, material.thicknessScale);
}

// ---------------------------------------------------------------------------
// Model / asset loading & stage geometry
// ---------------------------------------------------------------------------
bool loadDragonModel(const std::filesystem::path& path, AppState& state, std::string& error) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        error = "cannot open dragon.model";
        return false;
    }
    ModelHeader header = {};
    file.read(reinterpret_cast<char*>(&header), sizeof(header));
    if (!file || std::memcmp(header.magic, "DRG1", 4) != 0 || header.version != 1 ||
        header.vertexCount == 0 || header.indexCount == 0 || (header.indexCount % 3) != 0) {
        error = "invalid DRG1 header";
        return false;
    }
    state.dragonVertices.resize(header.vertexCount);
    for (uint32_t i = 0; i < header.vertexCount; ++i) {
        float v[8];
        file.read(reinterpret_cast<char*>(v), sizeof(v));
        if (!file) {
            error = "truncated vertex data";
            return false;
        }
        fw::Vertex& out = state.dragonVertices[i];
        out.position[0] = v[0];
        out.position[1] = v[1];
        out.position[2] = v[2];
        out.normal[0] = v[3];
        out.normal[1] = v[4];
        out.normal[2] = v[5];
        out.color[0] = 1.0f;
        out.color[1] = 1.0f;
        out.color[2] = 1.0f;
        out.uv[0] = v[6];
        out.uv[1] = v[7];
    }
    state.dragonIndices.resize(header.indexCount);
    file.read(reinterpret_cast<char*>(state.dragonIndices.data()),
              static_cast<std::streamsize>(header.indexCount * sizeof(uint32_t)));
    if (!file) {
        error = "truncated index data";
        return false;
    }
    state.dragonTriangleCount = header.indexCount / 3;
    return true;
}

void buildStageGeometry(AppState& state) {
    const float h = kFloorHalfSize;
    const float u = kFloorUvMax;
    auto floorVertex = [](float x, float z, float tu, float tv) {
        fw::Vertex v = {};
        v.position[0] = x;
        v.position[1] = 0.0f;
        v.position[2] = z;
        v.normal[0] = 0.0f;
        v.normal[1] = 1.0f;
        v.normal[2] = 0.0f;
        v.color[0] = 1.0f;
        v.color[1] = 1.0f;
        v.color[2] = 1.0f;
        v.uv[0] = tu;
        v.uv[1] = tv;
        return v;
    };
    state.floorVertices = {
        floorVertex(-h, -h, 0.0f, 0.0f),
        floorVertex(-h, h, 0.0f, u),
        floorVertex(h, h, u, u),
        floorVertex(h, -h, u, 0.0f),
    };
    state.floorIndices = {0, 1, 2, 0, 2, 3};

    state.blobVertices.resize(4);
    for (fw::Vertex& v : state.blobVertices) {
        v.normal[0] = 0.0f;
        v.normal[1] = 1.0f;
        v.normal[2] = 0.0f;
        v.color[0] = 1.0f;
        v.color[1] = 1.0f;
        v.color[2] = 1.0f;
    }
    state.blobVertices[0].uv[0] = 0.0f;
    state.blobVertices[0].uv[1] = 0.0f;
    state.blobVertices[1].uv[0] = 0.0f;
    state.blobVertices[1].uv[1] = 1.0f;
    state.blobVertices[2].uv[0] = 1.0f;
    state.blobVertices[2].uv[1] = 1.0f;
    state.blobVertices[3].uv[0] = 1.0f;
    state.blobVertices[3].uv[1] = 0.0f;
    state.blobIndices = {0, 1, 2, 0, 2, 3};
}

void updateBlobShadow(AppState& state, const fw::Vec3& sun) {
    float sx = -sun.x;
    float sz = -sun.z;
    const float horizontal = std::sqrt(sx * sx + sz * sz);
    if (horizontal < 1.0e-3f) {
        sx = 0.0f;
        sz = 1.0f;
    } else {
        sx /= horizontal;
        sz /= horizontal;
    }
    const float elevation = std::max(sun.y, 0.05f);
    const float stretch = std::clamp(1.0f / elevation, 1.0f, 2.1f);
    const float offset = std::clamp(0.28f * horizontal / elevation, 0.04f, 0.70f);
    const float halfLength = 1.20f * stretch;
    const float halfWidth = 0.70f;
    const float cx = sx * offset;
    const float cz = sz * offset;
    const float px = -sz;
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

}  // namespace

FW_APP_EXPORT const fw::AppInfo* fwAppInfo() {
    static const fw::AppInfo info = {"Stanford Dragon BRDF/BTDF PBR", FW_APP_ABI_VERSION};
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

    std::string error;
    if (!loadDragonModel(assetRoot / "stanford_dragon" / "dragon.model", *state, error)) {
        if (api->logMessage != nullptr) {
            const std::string message = "Stanford dragon: failed to load model: " + error;
            api->logMessage(api->user, fw::LogLevel::Error, message.c_str());
        }
        return false;
    }

    const uint32_t dragonBase =
        api->loadTexture(api->user, "stanford_dragon/dragon_base.png", fw::TEXTURE_SRGB | fw::TEXTURE_CLAMP);
    const uint32_t dragonAux =
        api->loadTexture(api->user, "stanford_dragon/dragon_aux.png", fw::TEXTURE_CLAMP);
    const uint32_t floorBase =
        api->loadTexture(api->user, "stanford_dragon/stage_checker_base.png", fw::TEXTURE_SRGB);
    const uint32_t floorAux =
        api->loadTexture(api->user, "stanford_dragon/stage_checker_aux.png", 0);
    state->skyTexture =
        api->loadTexture(api->user, "stanford_dragon/stage_sky.png", fw::TEXTURE_SRGB | fw::TEXTURE_CLAMP);
    state->shadowTexture =
        api->loadTexture(api->user, "stanford_dragon/shadow_blob.png", fw::TEXTURE_CLAMP);
    if (dragonBase == 0 || dragonBase == FW_INVALID_TEXTURE || dragonAux == 0 || dragonAux == FW_INVALID_TEXTURE ||
        floorBase == 0 || floorBase == FW_INVALID_TEXTURE || floorAux == 0 || floorAux == FW_INVALID_TEXTURE ||
        state->skyTexture == 0 || state->skyTexture == FW_INVALID_TEXTURE || state->shadowTexture == 0 ||
        state->shadowTexture == FW_INVALID_TEXTURE) {
        if (api->logMessage != nullptr) {
            api->logMessage(api->user, fw::LogLevel::Error, "Stanford dragon: failed to load PBR textures.");
        }
        return false;
    }
    state->dragonTexture = api->attachAuxTexture(api->user, dragonBase, dragonAux);
    state->floorTexture = api->attachAuxTexture(api->user, floorBase, floorAux);
    if (state->dragonTexture == 0 || state->floorTexture == 0) {
        return false;
    }

    buildStageGeometry(*state);
    resetScene(*state);

    // Optional debug overrides for capture scripts / smoke tests.
    if (const char* v = std::getenv("DRG_MODE")) {
        state->mode = std::clamp(std::atoi(v), kModeBrdf, kModeBssrdf);
    }
    if (const char* v = std::getenv("DRG_PRESET")) {
        state->materialIndex = std::clamp(std::atoi(v), 0, kMaterialCount - 1);
    }
    if (const char* v = std::getenv("DRG_LIGHT")) {
        applyLightingPreset(*state, std::clamp(std::atoi(v), 0, kLightingCount - 1));
    }
    if (const char* v = std::getenv("DRG_YAW")) state->yaw = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("DRG_PITCH")) state->pitch = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("DRG_DIST")) state->distance = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("DRG_EXPO")) state->exposure = static_cast<float>(std::atof(v));
    updateHudLines(*state);

    if (api->setWindowTitle != nullptr) {
        api->setWindowTitle(api->user, "斯坦福龙 PBR · BRDF 反射 + BTDF 透射（GGX / 折射 / 体积衰减）");
    }
    if (api->logMessage != nullptr) {
        char message[360];
        std::snprintf(message, sizeof(message),
                      "Stanford Dragon PBR initialized: %u tris, %zu verts, material '%s', mode '%s', textures %u/%u.",
                      state->dragonTriangleCount, state->dragonVertices.size(), currentMaterial(*state).name,
                      modeName(state->mode), state->dragonTexture, state->floorTexture);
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
    const float dt = std::min(info->deltaTime, 1.0f / 20.0f);
    state->sceneTime += dt;
    const fw::Input& input = info->input;

    // --- Input ---------------------------------------------------------------
    if (input.keyPressed['1'] != 0) state->mode = kModeBrdf;
    if (input.keyPressed['2'] != 0) state->mode = kModeBtdf;
    if (input.keyPressed['3'] != 0) state->mode = kModeCombined;
    if (input.keyPressed['S'] != 0) state->mode = kModeBssrdf;
    for (int i = 0; i < kMaterialCount; ++i) {
        if (input.keyPressed['4' + i] != 0) {
            state->materialIndex = i;
        }
    }
    if (input.keyPressed['T'] != 0) {
        applyLightingPreset(*state, (state->lightingIndex + 1) % kLightingCount);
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

    // --- Orbit camera --------------------------------------------------------
    if (input.mouseButtons[0] != 0) {
        if (!state->dragging) {
            state->dragging = true;
            state->lastMouseX = input.mouseX;
            state->lastMouseY = input.mouseY;
        }
        state->yaw -= (input.mouseX - state->lastMouseX) * 0.005f;
        state->pitch = std::clamp(state->pitch + (input.mouseY - state->lastMouseY) * 0.004f, -0.18f, 1.15f);
        state->lastMouseX = input.mouseX;
        state->lastMouseY = input.mouseY;
    } else {
        state->dragging = false;
    }
    if (input.scrollDelta != 0.0f) {
        state->distance = std::clamp(state->distance * std::exp(-input.scrollDelta * 0.12f), 1.9f, 9.5f);
    }
    if (state->autoOrbit && !state->dragging) {
        state->yaw += dt * 0.22f;
    }

    // --- Camera matrices -----------------------------------------------------
    const fw::Vec3 target = {0.0f, kDragonTargetHeight, 0.0f};
    const float cosPitch = std::cos(state->pitch);
    const fw::Vec3 eye = {
        target.x + state->distance * cosPitch * std::sin(state->yaw),
        std::max(target.y + state->distance * std::sin(state->pitch), kMinEyeHeight),
        target.z + state->distance * cosPitch * std::cos(state->yaw),
    };
    const fw::Mat4 view = fw::lookAt(eye, target, {0.0f, 1.0f, 0.0f});
    const float aspect = info->height > 0 ? static_cast<float>(info->width) / static_cast<float>(info->height) : 1.0f;
    const fw::Mat4 projection = fw::perspective(fw::radians(45.0f), aspect, 0.05f, 600.0f);
    const fw::Mat4 viewProj = projection * view;

    const fw::Vec3 sun = sunDirection(state->sunElevation, state->sunAzimuth);
    updateBlobShadow(*state, sun);
    updateHudLines(*state);

    // --- Frame output --------------------------------------------------------
    output->meshCount = 0;
    output->labelCount = 0;
    output->overlayCount = 0;
    output->clearColor[0] = 0.16f;
    output->clearColor[1] = 0.20f;
    output->clearColor[2] = 0.26f;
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

    // --- Studio checker floor (PBR) ------------------------------------------
    {
        fw::MeshDraw& mesh = output->meshes[output->meshCount++];
        mesh.vertices = state->floorVertices.data();
        mesh.vertexCount = static_cast<uint32_t>(state->floorVertices.size());
        mesh.indices = state->floorIndices.data();
        mesh.indexCount = static_cast<uint32_t>(state->floorIndices.size());
        std::memcpy(mesh.model, identity.m, sizeof(mesh.model));
        mesh.textureId = state->floorTexture;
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

    // --- Stanford Dragon (BRDF / BTDF PBR material) --------------------------
    {
        const MaterialPreset& material = currentMaterial(*state);
        const bool brdfOnly = state->mode == kModeBrdf;
        const bool btdfOnly = state->mode == kModeBtdf;
        const bool bssrdf = state->mode == kModeBssrdf;
        fw::MeshDraw& mesh = output->meshes[output->meshCount++];
        mesh.vertices = state->dragonVertices.data();
        mesh.vertexCount = static_cast<uint32_t>(state->dragonVertices.size());
        mesh.indices = state->dragonIndices.data();
        mesh.indexCount = static_cast<uint32_t>(state->dragonIndices.size());
        std::memcpy(mesh.model, identity.m, sizeof(mesh.model));
        mesh.textureId = state->dragonTexture;
        mesh.materialFlags = fw::MATERIAL_PBR |
                             (bssrdf ? fw::MATERIAL_PBR_BSSRDF
                                     : (fw::MATERIAL_PBR_TRANSMISSIVE |
                                        (btdfOnly ? fw::MATERIAL_PBR_BTDF_ONLY : 0u)));
        // Attenuation colour for the BTDF volume lobe.
        mesh.baseColor[0] = material.attenuationColor[0];
        mesh.baseColor[1] = material.attenuationColor[1];
        mesh.baseColor[2] = material.attenuationColor[2];
        mesh.baseColor[3] = 1.0f;
        mesh.specular = 1.0f;
        mesh.emissive = 1.0f;
        mesh.roughness = material.roughness;
        mesh.metallic = 0.0f;
        mesh.transmission = brdfOnly ? 0.0f : material.transmission;
        mesh.ior = material.ior;
        mesh.thicknessScale = material.thicknessScale;
        mesh.attenuationDistance = material.attenuationDistance;
        mesh.dispersion = material.dispersion;
        mesh.transmissionRoughness = material.transmissionRoughness;
    }

    // --- Soft contact shadow on the floor ------------------------------------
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
        mesh.baseColor[3] = 0.42f + 0.22f * std::clamp(sun.y * 1.6f, 0.0f, 1.0f);
        mesh.emissive = 1.0f;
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
    const char* titleText = "斯坦福龙 PBR · BRDF 反射 / BTDF 透射 / BSSRDF 次表面散射（GGX / 折射 / 色散）";
    addOverlay(titleText, 0.0265f, 0.0300f, 25.0f, 0.01f, 0.02f, 0.03f, 0.82f);
    addOverlay(titleText, 0.0250f, 0.0280f, 25.0f, 1.0f, 0.92f, 0.70f, 1.0f);

    addOverlay(state->infoLine, 0.0265f, 0.0840f, 14.5f, 0.01f, 0.02f, 0.03f, 0.82f);
    addOverlay(state->infoLine, 0.0250f, 0.0820f, 14.5f, 1.0f, 1.0f, 1.0f, 1.0f);

    addOverlay(state->statusLine, 0.0265f, 0.1160f, 12.0f, 0.01f, 0.02f, 0.03f, 0.82f);
    addOverlay(state->statusLine, 0.0250f, 0.1140f, 12.0f, 0.86f, 0.93f, 1.0f, 0.95f);

    const char* controlsText =
        "1 BRDF · 2 BTDF · 3 BRDF+BTDF · S BSSRDF 次表面散射 · 4-7 琥珀/水晶/霜玉/寒冰 · T 光照 · "
        "方向键 太阳 · [ ] 曝光 · 拖拽 旋转 · 滚轮 缩放 · O 自动环绕 · R 重置";
    addOverlay(controlsText, 0.0266f, 0.9270f, 11.5f, 0.01f, 0.02f, 0.03f, 0.82f);
    addOverlay(controlsText, 0.0250f, 0.9250f, 11.5f, 0.92f, 0.95f, 0.98f, 0.95f);

    const char* creditText =
        "Stanford Dragon 模型来源 Khronos glTF Sample Assets DragonAttenuation · 原创导入与 PBR 场景实现 · "
        "BRDF: Cook-Torrance GGX · BTDF: Fresnel 折射 + Beer-Lambert 色散 · BSSRDF: Wrap 漫射 + 厚度衰减前向透射";
    addOverlay(creditText, 0.0266f, 0.9570f, 10.5f, 0.01f, 0.02f, 0.03f, 0.82f);
    addOverlay(creditText, 0.0250f, 0.9550f, 10.5f, 0.80f, 0.87f, 0.93f, 0.95f);
}

FW_APP_EXPORT void fwAppShutdown(void* opaqueState) {
    auto* state = static_cast<AppState*>(opaqueState);
    if (state != nullptr) {
        if (state->api != nullptr && state->api->logMessage != nullptr) {
            state->api->logMessage(state->api->user, fw::LogLevel::Info, "Stanford Dragon PBR shutting down.");
        }
        delete state;
    }
}
