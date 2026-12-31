// PBRT Chapter 11.1 "Volume Scattering Processes" - Dragon Illuminated by a
// Spotlight through Fog.
//
// A Stanford dragon scan (124,943 vertices / 249,882 triangles, DRG1,
// converted from the supplied xyzrgb_dragon.obj by
// tools/import_xyzrgb_dragon.py) stands on a carved stone plinth in a dark
// gallery, shaded with procedural patina. A warm spotlight shines through a
// participating fog medium: absorption + out-scattering attenuate camera and
// light paths (Beer-Lambert beam transmittance), while single scattering with
// a two-lobe Henyey-Greenstein phase function makes the light cone and the
// dragon's volumetric soft shadow visible. A 128x68x96 signed-distance volume
// of the dragon (assets/dragon_fog/dragon_sdf.v3d, V3D1) provides volumetric
// shadow occlusion and SDF ambient occlusion in shaders/dragon_fog_scene.glsl.
//
// Camera: left-drag orbit, wheel zoom, Space toggles slow auto-rotation.
// Keys: 1 Final / 2 Single scattering only / 3 Fog off, V cycles views,
//       B toggles fog, M cycles material (bronze / porcelain / jade),
//       G cycles fog density, [ ] exposure, arrows move the spotlight,
//       R resets. F5 / F6 reload shaders / DLL.
// Env overrides: DRAGONFOG_YAW, DRAGONFOG_PITCH, DRAGONFOG_DISTANCE,
//   DRAGONFOG_AUTOROT, DRAGONFOG_VIEW (final|scatter|off), DRAGONFOG_FOG,
//   DRAGONFOG_MATERIAL (bronze|porcelain|jade), DRAGONFOG_DENSITY,
//   DRAGONFOG_EXPOSURE, DRAGONFOG_SPOT_AZ, DRAGONFOG_SPOT_EL,
//   DRAGONFOG_SPOT_INT, DRAGONFOG_PHASE_G, DRAGONFOG_STEPS.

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
constexpr float kFovYDeg = 40.0f;
constexpr float kTopBarFraction = 0.090f;
constexpr float kBottomBarFraction = 0.112f;

constexpr float kDaisHeight = 0.16f;
constexpr float kDaisRadius = 1.42f;
constexpr float kDaisTopRadius = 1.36f;
constexpr float kDaisBevel = 0.035f;
constexpr float kFloorHalfSize = 70.0f;

constexpr float kCameraTargetY = 0.72f;
constexpr float kDefaultYaw = 0.45f;
constexpr float kDefaultPitch = 0.15f;
constexpr float kDefaultDistance = 5.0f;
constexpr float kDefaultExposure = 1.15f;
constexpr float kDefaultSpotAz = 1.25f;
constexpr float kDefaultSpotEl = 0.92f;
constexpr float kSpotRadius = 6.0f;
constexpr float kDefaultSpotIntensity = 170.0f;
constexpr float kDefaultPhaseG = -0.28f;
constexpr int kDefaultFogSteps = 48;
constexpr float kPhasePresets[3] = {-0.28f, 0.0f, 0.45f};

constexpr int kViewFinal = 0;
constexpr int kViewScatter = 1;
constexpr int kViewNoFog = 2;

constexpr float kDensityValues[3] = {0.55f, 1.0f, 1.65f};
const char* const kDensityNames[3] = {"薄雾", "适中", "浓雾"};
const char* const kMaterialNames[3] = {"鎏金青铜", "象牙瓷", "青玉"};
const char* const kViewNames[3] = {"最终合成（透射 + 单次散射）", "仅单次体积散射", "关闭雾（清晰空气）"};

struct ModelHeader {
    char magic[4];
    uint32_t version;
    uint32_t vertexCount;
    uint32_t indexCount;
};

struct AppState {
    const fw::EngineApi* api = nullptr;
    uint32_t skyTexture = 0;
    uint32_t sdfVolume = 0;

    std::vector<fw::Vertex> dragonVertices;
    std::vector<uint32_t> dragonIndices;
    uint32_t dragonTriangleCount = 0;

    std::vector<fw::Vertex> floorVertices;
    std::vector<uint32_t> floorIndices;
    std::vector<fw::Vertex> daisVertices;
    std::vector<uint32_t> daisIndices;

    fw::Vertex quadVertices[4] = {};
    fw::Vertex topBarVertices[4] = {};
    fw::Vertex bottomBarVertices[4] = {};
    uint32_t quadIndices[6] = {0, 1, 2, 0, 2, 3};

    // Orbit camera.
    float yaw = kDefaultYaw;
    float pitch = kDefaultPitch;
    float distance = kDefaultDistance;
    bool autoOrbit = true;
    bool dragging = false;
    float lastMouseX = 0.0f;
    float lastMouseY = 0.0f;

    // Presentation state.
    int viewMode = kViewFinal;
    int materialIndex = 0;
    int densityPreset = 1;
    float densityScale = 1.0f;
    float exposure = kDefaultExposure;
    float spotAzimuth = kDefaultSpotAz;
    float spotElevation = kDefaultSpotEl;
    float spotIntensity = kDefaultSpotIntensity;
    float phaseG = kDefaultPhaseG;
    int phasePreset = 0;
    int fogSteps = kDefaultFogSteps;

    float sceneTime = 0.0f;
    char titleLine[256] = {};
    char sceneLine[768] = {};
    char infoLine[1024] = {};
};

fw::Vec3 spotlightPosition(float azimuth, float elevation) {
    const float ce = std::cos(elevation);
    return {kSpotRadius * ce * std::sin(azimuth), kCameraTargetY + kSpotRadius * std::sin(elevation),
            kSpotRadius * ce * std::cos(azimuth)};
}

const char* densityName(const AppState& state) {
    if (state.densityPreset >= 0 && state.densityPreset < 3) {
        return kDensityNames[state.densityPreset];
    }
    return "自定义";
}

void resetScene(AppState& state) {
    state.yaw = kDefaultYaw;
    state.pitch = kDefaultPitch;
    state.distance = kDefaultDistance;
    state.autoOrbit = true;
    state.dragging = false;
    state.viewMode = kViewFinal;
    state.materialIndex = 0;
    state.densityPreset = 1;
    state.densityScale = 1.0f;
    state.exposure = kDefaultExposure;
    state.spotAzimuth = kDefaultSpotAz;
    state.spotElevation = kDefaultSpotEl;
    state.spotIntensity = kDefaultSpotIntensity;
    state.phaseG = kDefaultPhaseG;
    state.phasePreset = 0;
    state.fogSteps = kDefaultFogSteps;
}

void updateHudText(AppState& state) {
    std::snprintf(state.titleLine, sizeof(state.titleLine),
                  "PBRT 第 11.1 节 体积散射过程 · 斯坦福龙 xyzrgb（聚光灯穿雾）");
    std::snprintf(state.sceneLine, sizeof(state.sceneLine),
                  "视图：%s · 材质：%s · 雾密度 ×%.2f（%s） · 聚光灯 %.0f cd · 双叶 HG g=%.2f/+0.55 · 自动旋转 %s",
                  kViewNames[std::clamp(state.viewMode, 0, 2)],
                  kMaterialNames[std::clamp(state.materialIndex, 0, 2)], state.densityScale, densityName(state),
                  state.spotIntensity, state.phaseG, state.autoOrbit ? "开" : "关");
    std::snprintf(state.infoLine, sizeof(state.infoLine),
                  "体积散射：Tr = exp(-∫σt ds) · Ls = ∫ Tr·σs·p(ω,ω′)·Li·V ds · 双叶 HG · σa 吸收 + σs 散射 + 聚光灯发射 · 3D SDF 软阴影 128×68×96");
}

// ---------------------------------------------------------------------------
// Asset loading & geometry
// ---------------------------------------------------------------------------

bool loadDragonModel(const std::filesystem::path& path, AppState& state, std::string& error) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        error = "cannot open xyzrgb_dragon.model";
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
    // Gallery floor plane (the shader adds polished slate tiles + brass inlay).
    {
        const float h = kFloorHalfSize;
        auto floorVertex = [](float x, float z) {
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
            return v;
        };
        state.floorVertices = {floorVertex(-h, -h), floorVertex(-h, h), floorVertex(h, h), floorVertex(h, -h)};
        // Counter-clockwise when seen from above (+Y), though culling is off.
        state.floorIndices = {0, 1, 2, 0, 2, 3};
    }

    // Carved circular plinth: side wall, beveled shoulder and flat top disk.
    {
        const int seg = 128;
        auto addVertex = [&](float x, float y, float z, float nx, float ny, float nz) {
            fw::Vertex v = {};
            v.position[0] = x;
            v.position[1] = y;
            v.position[2] = z;
            v.normal[0] = nx;
            v.normal[1] = ny;
            v.normal[2] = nz;
            v.color[0] = 1.0f;
            v.color[1] = 1.0f;
            v.color[2] = 1.0f;
            return v;
        };
        const float yBevel = kDaisHeight - kDaisBevel;
        const float bevelRadial = kDaisRadius - kDaisTopRadius;
        const float bevelLen = std::sqrt(bevelRadial * bevelRadial + kDaisBevel * kDaisBevel);
        const float bevelNormR = kDaisBevel / bevelLen;
        const float bevelNormY = bevelRadial / bevelLen;

        std::vector<fw::Vertex>& verts = state.daisVertices;
        std::vector<uint32_t>& idx = state.daisIndices;
        verts.reserve(static_cast<size_t>(seg) * 5 + 1);

        // Ring 0: foot, side wall bottom.
        const uint32_t ring0 = static_cast<uint32_t>(verts.size());
        for (int i = 0; i < seg; ++i) {
            const float a = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(seg);
            verts.push_back(addVertex(std::cos(a) * kDaisRadius, 0.0f, std::sin(a) * kDaisRadius,
                                      std::cos(a), 0.0f, std::sin(a)));
        }
        // Ring 1: side wall top / start of the bevel.
        const uint32_t ring1 = static_cast<uint32_t>(verts.size());
        for (int i = 0; i < seg; ++i) {
            const float a = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(seg);
            verts.push_back(addVertex(std::cos(a) * kDaisRadius, yBevel, std::sin(a) * kDaisRadius,
                                      std::cos(a), 0.0f, std::sin(a)));
        }
        // Ring 2: bevel shoulder, radius shrinks to the top disk.
        const uint32_t ring2 = static_cast<uint32_t>(verts.size());
        for (int i = 0; i < seg; ++i) {
            const float a = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(seg);
            verts.push_back(addVertex(std::cos(a) * kDaisTopRadius, kDaisHeight, std::sin(a) * kDaisTopRadius,
                                      std::cos(a) * bevelNormR, bevelNormY, std::sin(a) * bevelNormR));
        }
        // Ring 3: top disk rim, flat up-facing normals.
        const uint32_t ring3 = static_cast<uint32_t>(verts.size());
        for (int i = 0; i < seg; ++i) {
            const float a = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(seg);
            verts.push_back(addVertex(std::cos(a) * kDaisTopRadius, kDaisHeight, std::sin(a) * kDaisTopRadius,
                                      0.0f, 1.0f, 0.0f));
        }
        const uint32_t center = static_cast<uint32_t>(verts.size());
        verts.push_back(addVertex(0.0f, kDaisHeight, 0.0f, 0.0f, 1.0f, 0.0f));

        auto quad = [&](uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
            idx.push_back(a);
            idx.push_back(b);
            idx.push_back(c);
            idx.push_back(a);
            idx.push_back(c);
            idx.push_back(d);
        };
        for (int i = 0; i < seg; ++i) {
            const uint32_t j = static_cast<uint32_t>((i + 1) % seg);
            quad(ring0 + i, ring1 + i, ring1 + j, ring0 + j);
            quad(ring1 + i, ring2 + i, ring2 + j, ring1 + j);
            idx.push_back(center);
            idx.push_back(ring3 + i);
            idx.push_back(ring3 + j);
        }
    }
}

// ---------------------------------------------------------------------------
// Camera-facing quads & HUD helpers
// ---------------------------------------------------------------------------

void buildCameraQuad(fw::Vertex* vertices, const fw::Vec3& eye, const fw::Vec3& forward, const fw::Vec3& right,
                     const fw::Vec3& up, float planeD, float aspect, float ndcY0, float ndcY1) {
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

void buildScreenRect(fw::Vertex* vertices, const fw::Vec3& eye, const fw::Vec3& forward, const fw::Vec3& right,
                     const fw::Vec3& up, float planeD, float aspect, float sx0, float sy0, float sx1, float sy1) {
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

void addOverlay(fw::FrameOutput* output, const char* text, float x, float y, float sizePx, float r, float g,
                float b, float a) {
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

void addOverlayMesh(fw::FrameOutput* output, const fw::Vertex* vertices, const uint32_t* indices, float r, float g,
                    float b, float a) {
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

void setStageMesh(fw::MeshDraw& mesh, const fw::Vertex* vertices, uint32_t vertexCount, const uint32_t* indices,
                  uint32_t indexCount, uint32_t textureId, int meshKind, int materialIndex, int view,
                  float densityScale, const fw::Mat4& model) {
    mesh.vertices = vertices;
    mesh.vertexCount = vertexCount;
    mesh.indices = indices;
    mesh.indexCount = indexCount;
    std::memcpy(mesh.model, model.data(), sizeof(mesh.model));
    mesh.textureId = textureId;
    mesh.materialFlags = fw::MATERIAL_PBR | fw::MATERIAL_PBR_DRAGONFOG_SCENE;
    mesh.baseColor[0] = 1.0f;
    mesh.baseColor[1] = 1.0f;
    mesh.baseColor[2] = 1.0f;
    mesh.baseColor[3] = 1.0f;
    mesh.specular = static_cast<float>(meshKind);
    mesh.roughness = static_cast<float>(materialIndex);
    mesh.metallic = static_cast<float>(view);
    mesh.transmission = densityScale;
    mesh.emissive = 1.0f;
}

}  // namespace

FW_APP_EXPORT const fw::AppInfo* fwAppInfo() {
    static const fw::AppInfo info = {"Dragon Fog (PBRT Ch.11 Volumetric)", FW_APP_ABI_VERSION};
    return &info;
}

FW_APP_EXPORT bool fwAppInit(const fw::EngineApi* api, void** outState) {
    if (api == nullptr || outState == nullptr || api->abiVersion != FW_APP_ABI_VERSION) {
        return false;
    }
    if (api->loadTexture == nullptr) {
        if (api->logMessage != nullptr) {
            api->logMessage(api->user, fw::LogLevel::Error, "Dragon fog: loadTexture API unavailable.");
        }
        return false;
    }
    auto state = std::make_unique<AppState>();
    state->api = api;
    resetScene(*state);

    const char* assetDir = api->getAssetDirectory != nullptr ? api->getAssetDirectory(api->user) : nullptr;
    if (assetDir == nullptr) {
        return false;
    }
    const std::filesystem::path assetRoot(assetDir);

    std::string error;
    if (!loadDragonModel(assetRoot / "xyzrgb_dragon" / "xyzrgb_dragon.model", *state, error)) {
        if (api->logMessage != nullptr) {
            const std::string message = "Dragon fog: failed to load model: " + error;
            api->logMessage(api->user, fw::LogLevel::Error, message.c_str());
        }
        return false;
    }
    buildStageGeometry(*state);

    state->sdfVolume = api->loadTexture(api->user, "dragon_fog/dragon_sdf.v3d",
                                       fw::TEXTURE_VOLUME | fw::TEXTURE_CLAMP);
    if (state->sdfVolume == 0 || state->sdfVolume == FW_INVALID_TEXTURE) {
        if (api->logMessage != nullptr) {
            api->logMessage(api->user, fw::LogLevel::Error,
                            "Dragon fog: failed to load dragon SDF volume.");
        }
        return false;
    }

    // Optional debug / capture overrides.
    if (const char* v = std::getenv("DRAGONFOG_YAW")) state->yaw = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("DRAGONFOG_PITCH")) {
        state->pitch = std::clamp(static_cast<float>(std::atof(v)), -0.10f, 1.15f);
    }
    if (const char* v = std::getenv("DRAGONFOG_DISTANCE")) {
        state->distance = std::clamp(static_cast<float>(std::atof(v)), 3.4f, 9.5f);
    }
    if (const char* v = std::getenv("DRAGONFOG_AUTOROT")) {
        state->autoOrbit = !(std::strcmp(v, "0") == 0 || std::strcmp(v, "false") == 0);
    }
    if (const char* v = std::getenv("DRAGONFOG_VIEW")) {
        if (std::strcmp(v, "scatter") == 0 || std::strcmp(v, "only") == 0 || std::strcmp(v, "1") == 0) {
            state->viewMode = kViewScatter;
        } else if (std::strcmp(v, "off") == 0 || std::strcmp(v, "nofog") == 0 || std::strcmp(v, "2") == 0) {
            state->viewMode = kViewNoFog;
        } else {
            state->viewMode = kViewFinal;
        }
    }
    if (const char* v = std::getenv("DRAGONFOG_FOG")) {
        if (std::strcmp(v, "0") == 0 || std::strcmp(v, "false") == 0) {
            state->viewMode = kViewNoFog;
        } else if (state->viewMode == kViewNoFog) {
            state->viewMode = kViewFinal;
        }
    }
    if (const char* v = std::getenv("DRAGONFOG_MATERIAL")) {
        if (std::strcmp(v, "porcelain") == 0 || std::strcmp(v, "ivory") == 0 || std::strcmp(v, "1") == 0) {
            state->materialIndex = 1;
        } else if (std::strcmp(v, "jade") == 0 || std::strcmp(v, "2") == 0) {
            state->materialIndex = 2;
        } else {
            state->materialIndex = 0;
        }
    }
    if (const char* v = std::getenv("DRAGONFOG_DENSITY")) {
        state->densityScale = std::clamp(static_cast<float>(std::atof(v)), 0.15f, 3.0f);
        state->densityPreset = -1;
        for (int i = 0; i < 3; ++i) {
            if (std::fabs(state->densityScale - kDensityValues[i]) < 0.01f) {
                state->densityPreset = i;
            }
        }
    }
    if (const char* v = std::getenv("DRAGONFOG_EXPOSURE")) {
        state->exposure = std::clamp(static_cast<float>(std::atof(v)), 0.3f, 2.5f);
    }
    if (const char* v = std::getenv("DRAGONFOG_SPOT_AZ")) state->spotAzimuth = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("DRAGONFOG_SPOT_EL")) {
        state->spotElevation = std::clamp(static_cast<float>(std::atof(v)), 0.35f, 1.0f);
    }
    if (const char* v = std::getenv("DRAGONFOG_SPOT_INT")) {
        state->spotIntensity = std::clamp(static_cast<float>(std::atof(v)), 10.0f, 600.0f);
    }
    if (const char* v = std::getenv("DRAGONFOG_PHASE_G")) {
        state->phaseG = std::clamp(static_cast<float>(std::atof(v)), -0.85f, 0.85f);
        state->phasePreset = -1;
        for (int i = 0; i < 3; ++i) {
            if (std::fabs(state->phaseG - kPhasePresets[i]) < 0.01f) {
                state->phasePreset = i;
            }
        }
    }
    if (const char* v = std::getenv("DRAGONFOG_STEPS")) {
        state->fogSteps = std::clamp(std::atoi(v), 24, 96);
    }

    state->skyTexture =
        api->loadTexture(api->user, "dragon_fog/gallery_sky.png", fw::TEXTURE_SRGB | fw::TEXTURE_CLAMP);
    if (state->skyTexture == 0 || state->skyTexture == FW_INVALID_TEXTURE) {
        if (api->logMessage != nullptr) {
            api->logMessage(api->user, fw::LogLevel::Error, "Dragon fog: failed to load gallery sky texture.");
        }
        return false;
    }

    updateHudText(*state);
    if (api->setWindowTitle != nullptr) {
        api->setWindowTitle(api->user, "PBRT Ch.11.1 Volume Scattering - Stanford Dragon in Spotlight Fog (Orbit)");
    }
    if (api->logMessage != nullptr) {
        char message[420];
        std::snprintf(message, sizeof(message),
                      "Dragon fog initialized: %u tris, %zu verts (xyzrgb_dragon), SDF volume %u, sky %u; "
                      "fog sigma 0.075, albedo 0.94, dual-lobe HG %.2f/+0.55, spotlight %.0f cd, steps %d.",
                      state->dragonTriangleCount, state->dragonVertices.size(), state->sdfVolume, state->skyTexture,
                      state->phaseG, state->spotIntensity, state->fogSteps);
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
    bool hudDirty = false;

    // --- Orbit camera --------------------------------------------------------
    if (input.mouseButtons[0] != 0) {
        if (!state->dragging) {
            state->dragging = true;
            state->lastMouseX = input.mouseX;
            state->lastMouseY = input.mouseY;
        }
        state->yaw -= (input.mouseX - state->lastMouseX) * 0.005f;
        state->pitch = std::clamp(state->pitch + (input.mouseY - state->lastMouseY) * 0.004f, -0.10f, 1.15f);
        state->lastMouseX = input.mouseX;
        state->lastMouseY = input.mouseY;
    } else {
        state->dragging = false;
    }
    if (input.scrollDelta != 0.0f) {
        state->distance = std::clamp(state->distance * std::exp(-input.scrollDelta * 0.12f), 3.4f, 9.5f);
    }
    if (state->autoOrbit && !state->dragging) {
        state->yaw += dt * 0.10f;
    }

    // --- Keyboard ------------------------------------------------------------
    if (input.keyPressed['1'] != 0) {
        state->viewMode = kViewFinal;
        hudDirty = true;
    }
    if (input.keyPressed['2'] != 0) {
        state->viewMode = kViewScatter;
        hudDirty = true;
    }
    if (input.keyPressed['3'] != 0) {
        state->viewMode = kViewNoFog;
        hudDirty = true;
    }
    if (input.keyPressed['V'] != 0) {
        state->viewMode = (state->viewMode + 1) % 3;
        hudDirty = true;
    }
    if (input.keyPressed['B'] != 0) {
        state->viewMode = (state->viewMode == kViewNoFog) ? kViewFinal : kViewNoFog;
        hudDirty = true;
    }
    if (input.keyPressed['M'] != 0) {
        state->materialIndex = (state->materialIndex + 1) % 3;
        hudDirty = true;
    }
    if (input.keyPressed['G'] != 0) {
        state->densityPreset = (state->densityPreset >= 0) ? (state->densityPreset + 1) % 3 : 0;
        state->densityScale = kDensityValues[state->densityPreset];
        hudDirty = true;
    }
    if (input.keyPressed['P'] != 0) {
        state->phasePreset = (state->phasePreset >= 0) ? (state->phasePreset + 1) % 3 : 0;
        state->phaseG = kPhasePresets[state->phasePreset];
        hudDirty = true;
    }
    if (input.keyPressed[VK_OEM_4] != 0) {  // [
        state->exposure = std::clamp(state->exposure - 0.07f, 0.3f, 2.5f);
        hudDirty = true;
    }
    if (input.keyPressed[VK_OEM_6] != 0) {  // ]
        state->exposure = std::clamp(state->exposure + 0.07f, 0.3f, 2.5f);
        hudDirty = true;
    }
    if (input.keyPressed[VK_SPACE] != 0) {
        state->autoOrbit = !state->autoOrbit;
        hudDirty = true;
    }
    if (input.keyPressed['R'] != 0) {
        resetScene(*state);
        hudDirty = true;
    }

    // Arrow keys steer the spotlight around its fixed aim point.
    const int elDelta = (input.keys[VK_UP] != 0 ? 1 : 0) - (input.keys[VK_DOWN] != 0 ? 1 : 0);
    const int azDelta = (input.keys[VK_RIGHT] != 0 ? 1 : 0) - (input.keys[VK_LEFT] != 0 ? 1 : 0);
    if (elDelta != 0) {
        state->spotElevation = std::clamp(state->spotElevation + static_cast<float>(elDelta) * dt * 0.26f, 0.35f, 1.0f);
        hudDirty = true;
    }
    if (azDelta != 0) {
        state->spotAzimuth += static_cast<float>(azDelta) * dt * 0.42f;
        hudDirty = true;
    }
    if (hudDirty) {
        updateHudText(*state);
    }

    const int width = static_cast<int>(info->width);
    const int height = static_cast<int>(info->height);
    const float aspect = width > 0 && height > 0 ? static_cast<float>(width) / static_cast<float>(height) : 1.6f;

    const fw::Vec3 target = {0.0f, kCameraTargetY, 0.0f};
    const float cosPitch = std::cos(state->pitch);
    fw::Vec3 eye = {state->distance * cosPitch * std::sin(state->yaw),
                    kCameraTargetY + state->distance * std::sin(state->pitch),
                    state->distance * cosPitch * std::cos(state->yaw)};
    eye.y = std::max(eye.y, 0.38f);
    const fw::Vec3 forward = fw::normalize(target - eye);
    const fw::Vec3 right = fw::normalize(fw::cross(forward, {0.0f, 1.0f, 0.0f}));
    const fw::Vec3 up = fw::cross(right, forward);

    const fw::Mat4 view = fw::lookAt(eye, target, {0.0f, 1.0f, 0.0f});
    const fw::Mat4 projection = fw::perspective(fw::radians(kFovYDeg), aspect, 0.05f, 200.0f);
    const fw::Mat4 viewProj = projection * view;

    buildCameraQuad(state->quadVertices, eye, forward, right, up, 0.55f, aspect, -1.0f, 1.0f);
    buildScreenRect(state->topBarVertices, eye, forward, right, up, 0.42f, aspect, 0.0f, 0.0f, 1.0f,
                    kTopBarFraction);
    buildScreenRect(state->bottomBarVertices, eye, forward, right, up, 0.42f, aspect, 0.0f,
                    1.0f - kBottomBarFraction, 1.0f, 1.0f);

    const int effectiveView = state->viewMode;
    const fw::Vec3 spotPos = spotlightPosition(state->spotAzimuth, state->spotElevation);

    output->meshCount = 0;
    output->labelCount = 0;
    output->overlayCount = 0;
    output->clearColor[0] = 0.004f;
    output->clearColor[1] = 0.006f;
    output->clearColor[2] = 0.011f;
    output->clearColor[3] = 1.0f;
    output->skyTextureId = state->skyTexture;
    output->volumeAuxTextureId = state->sdfVolume;
    std::memcpy(output->viewProj, viewProj.data(), sizeof(output->viewProj));
    output->cameraPosition[0] = eye.x;
    output->cameraPosition[1] = eye.y;
    output->cameraPosition[2] = eye.z;
    output->time = state->sceneTime;
    output->lightPosition[0] = spotPos.x;
    output->lightPosition[1] = spotPos.y;
    output->lightPosition[2] = spotPos.z;
    output->lightIntensity = 0.0f;  // keep the sky pass free of an extra sun glow
    output->lightColor[0] = 1.00f;
    output->lightColor[1] = 0.76f;
    output->lightColor[2] = 0.50f;
    output->exposure = state->exposure;
    output->ambientColor[0] = 0.0f;
    output->ambientColor[1] = 0.0f;
    output->ambientColor[2] = 0.0f;
    output->cloud.enabled = 0;
    output->cloudMistStrength = state->spotIntensity;  // scene.pbrFog.z = spotlight intensity
    output->pbrSkyAmbient[0] = 0.034f;
    output->pbrSkyAmbient[1] = 0.048f;
    output->pbrSkyAmbient[2] = 0.074f;
    output->pbrGroundAmbient[0] = 0.020f;
    output->pbrGroundAmbient[1] = 0.016f;
    output->pbrGroundAmbient[2] = 0.014f;
    const bool scatterOnly = (effectiveView == kViewScatter);
    output->skyTint[0] = scatterOnly ? 0.0f : 1.0f;
    output->skyTint[1] = scatterOnly ? 0.0f : 1.0f;
    output->skyTint[2] = scatterOnly ? 0.0f : 1.0f;

    const fw::Mat4 identity = fw::Mat4::identity();
    const fw::Mat4 dragonModel = fw::translation({0.0f, kDaisHeight, 0.0f});

    // Opaque stage: gallery floor, carved plinth, then the dragon.
    {
        fw::MeshDraw& floor = output->meshes[output->meshCount++];
        setStageMesh(floor, state->floorVertices.data(), static_cast<uint32_t>(state->floorVertices.size()),
                     state->floorIndices.data(), static_cast<uint32_t>(state->floorIndices.size()), 0, 1,
                     state->materialIndex, effectiveView, state->densityScale, identity);
    }
    {
        fw::MeshDraw& dais = output->meshes[output->meshCount++];
        setStageMesh(dais, state->daisVertices.data(), static_cast<uint32_t>(state->daisVertices.size()),
                     state->daisIndices.data(), static_cast<uint32_t>(state->daisIndices.size()), 0, 2,
                     state->materialIndex, effectiveView, state->densityScale, identity);
    }
    {
        fw::MeshDraw& dragon = output->meshes[output->meshCount++];
        setStageMesh(dragon, state->dragonVertices.data(), static_cast<uint32_t>(state->dragonVertices.size()),
                     state->dragonIndices.data(), static_cast<uint32_t>(state->dragonIndices.size()),
                     0, 0, state->materialIndex, effectiveView, state->densityScale, dragonModel);
    }

    // Additive full-screen volumetric fog pass (drawn after all opaque stage).
    {
        fw::MeshDraw& fog = output->meshes[output->meshCount++];
        fog.vertices = state->quadVertices;
        fog.vertexCount = 4;
        fog.indices = state->quadIndices;
        fog.indexCount = 6;
        std::memcpy(fog.model, identity.data(), sizeof(fog.model));
        fog.textureId = 0;
        fog.materialFlags = fw::MATERIAL_TRANSPARENT | fw::MATERIAL_ADDITIVE | fw::MATERIAL_PBR_DRAGONFOG_FOG;
        fog.baseColor[0] = 1.0f;
        fog.baseColor[1] = 1.0f;
        fog.baseColor[2] = 1.0f;
        fog.baseColor[3] = 1.0f;
        fog.specular = static_cast<float>(effectiveView);
        fog.roughness = state->densityScale;
        fog.emissive = state->phaseG;
        fog.metallic = 0.0f;
        fog.transmission = static_cast<float>(state->fogSteps);
    }

    // HUD.
    addOverlayMesh(output, state->topBarVertices, state->quadIndices, 0.004f, 0.007f, 0.013f, 0.86f);
    addOverlayMesh(output, state->bottomBarVertices, state->quadIndices, 0.004f, 0.007f, 0.013f, 0.92f);
    addOverlay(output, state->titleLine, 0.018f, 0.014f, 19.0f, 1.0f, 0.90f, 0.70f, 1.0f);
    addOverlay(output, state->sceneLine, 0.018f, 0.051f, 11.5f, 0.86f, 0.93f, 1.0f, 0.96f);
    addOverlay(output, state->infoLine, 0.012f, 0.906f, 10.5f, 0.92f, 0.95f, 1.0f, 0.97f);
    addOverlay(output,
               "鼠标拖拽 旋转 · 滚轮 缩放 · Space 自动旋转 · B 雾开/关 · 1/2/3 或 V 视图 · M 材质 · G 密度 · P 相位 · 方向键 移动聚光灯 · [ ] 曝光 · R 重置",
               0.012f, 0.946f, 10.0f, 0.74f, 0.84f, 0.96f, 0.94f);
}

FW_APP_EXPORT void fwAppShutdown(void* opaqueState) {
    auto* state = static_cast<AppState*>(opaqueState);
    if (state != nullptr) {
        if (state->api != nullptr && state->api->logMessage != nullptr) {
            state->api->logMessage(state->api->user, fw::LogLevel::Info, "Dragon fog scene shutting down.");
        }
        delete state;
    }
}
