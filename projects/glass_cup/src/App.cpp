// DSDF (Dirac-delta scattering distribution) glass cup with water on a wooden
// table inside a house room.
//
// The whole still-life is rendered procedurally by a camera-facing full-screen
// quad using MATERIAL_PBR_GLASS_DSDF in shaders/scene.frag:
//   * A glass tumbler (analytic SDF shell) filled with water (analytic SDF
//     cylinder) sits on a three-plank walnut side table.
//   * The surrounding room has white plaster walls with white paneled wainscot,
//     baseboards and chair rails, a classic black & white beveled checkerboard
//     tile floor with recessed grout, a white ceiling and a single large
//     white-framed window on the back wall. Parallel sunlight enters through
//     that window, projecting a window-shaped beam (with muntin shadows) onto
//     the tabletop and floor; outside is a procedural garden/sky.
//   * Every glass/water/air interface uses a DSDF made of two Dirac delta lobes
//     (specular reflection + Snell refraction) weighted by exact dielectric
//     Fresnel equations, including total internal reflection and chromatic
//     dispersion. The shader traces all interface events iteratively (path
//     sum, up to 5 boundaries) with Beer-Lambert absorption in glass and water
//     plus optional water volume scattering.
//
// Controls:
//   1 / 2 / 3   full DSDF / delta-BRDF reflection only / delta-BTDF refraction
//   T           lighting preset (warm afternoon / golden hour / cool daylight)
//   - / =       water fill level        I   cycle glass IOR
//   C           cycle dispersion        [ ] exposure
//   drag/wheel  orbit / zoom            WASD pan view target
//   O auto orbit, Space pause waves, R reset
// Debug env vars: GC_MODE(0..2), GC_LIGHT(0..2), GC_FILL, GC_IOR, GC_DISP,
// GC_SCATTER, GC_ATTEN, GC_YAW, GC_PITCH, GC_DIST, GC_EXPO, GC_PANX, GC_PANZ,
// GC_TIME, GC_PAUSE.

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

namespace {

constexpr float kPi = 3.14159265358979323846f;

// Must match the constants in shaders/scene.frag (gcSd*).
constexpr float kTableY = 0.75f;
constexpr float kCupH = 0.125f;
constexpr float kCupR = 0.043f;
constexpr float kTargetY = kTableY + kCupH * 0.48f;

constexpr float kFovYDeg = 36.0f;
constexpr float kMinDistance = 0.24f;
constexpr float kMaxDistance = 1.25f;
constexpr float kMaxPan = 0.38f;

struct LightingPreset {
    const char* name;
    float exposure;
    float sunElevation;
    float sunAzimuth;
    float lightColor[3];
    float skyTint[3];
    float skyAmbient[3];
    float groundAmbient[3];
};

constexpr LightingPreset kLightingPresets[] = {
    {"暖光午后", 0.80f, 0.52f, -2.885f, {1.00f, 0.93f, 0.82f}, {1.00f, 0.98f, 0.95f},
     {0.42f, 0.385f, 0.34f}, {0.22f, 0.185f, 0.15f}},
    {"金色黄昏", 0.90f, 0.30f, -2.78f, {1.00f, 0.72f, 0.45f}, {1.10f, 0.92f, 0.74f},
     {0.38f, 0.29f, 0.21f}, {0.21f, 0.13f, 0.08f}},
    {"冷调天光", 0.78f, 0.62f, -2.78f, {0.82f, 0.90f, 1.00f}, {0.88f, 0.96f, 1.08f},
     {0.32f, 0.36f, 0.43f}, {0.17f, 0.19f, 0.22f}},
};
constexpr int kLightingCount = static_cast<int>(sizeof(kLightingPresets) / sizeof(kLightingPresets[0]));

constexpr float kDispersionLevels[] = {0.0f, 0.014f, 0.028f, 0.045f};
constexpr int kDispersionCount = static_cast<int>(sizeof(kDispersionLevels) / sizeof(kDispersionLevels[0]));
constexpr float kIorLevels[] = {1.45f, 1.50f, 1.58f, 1.66f};
constexpr int kIorCount = static_cast<int>(sizeof(kIorLevels) / sizeof(kIorLevels[0]));

struct AppState {
    const fw::EngineApi* api = nullptr;
    uint32_t envTexture = 0;
    uint32_t woodTexture = 0;

    fw::Vertex quadVertices[4] = {};
    uint32_t quadIndices[6] = {0, 1, 2, 0, 2, 3};

    // Orbit camera around the glass cup on the table.
    float yaw = 0.66f;
    float pitch = 0.16f;
    float distance = 0.82f;
    float panX = 0.0f;
    float panZ = 0.0f;
    bool dragging = false;
    float lastMouseX = 0.0f;
    float lastMouseY = 0.0f;
    bool autoOrbit = false;

    // DSDF / material state mapped onto MeshDraw fields.
    int dsdfMode = 0;        // 0 full, 1 delta-BRDF only, 2 delta-BTDF only
    float waterFill = 0.58f; // fraction of cavity height
    float glassIor = 1.50f;
    int iorIndex = 1;
    float dispersion = 0.014f;
    int dispersionIndex = 1;
    float waterScatter = 0.16f;
    float attenuationDistance = 0.15f;
    float waterTint[3] = {0.38f, 0.72f, 0.84f};

    int lightingIndex = 0;
    float exposure = kLightingPresets[0].exposure;
    float sunElevation = kLightingPresets[0].sunElevation;
    float sunAzimuth = kLightingPresets[0].sunAzimuth;
    float lightColor[3] = {1.0f, 0.93f, 0.82f};
    float skyTint[3] = {1.0f, 0.98f, 0.95f};
    float skyAmbient[3] = {0.42f, 0.385f, 0.34f};
    float groundAmbient[3] = {0.22f, 0.185f, 0.15f};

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
        state.lightColor[i] = preset.lightColor[i];
        state.skyTint[i] = preset.skyTint[i];
        state.skyAmbient[i] = preset.skyAmbient[i];
        state.groundAmbient[i] = preset.groundAmbient[i];
    }
}

void resetScene(AppState& state) {
    state.yaw = 0.66f;
    state.pitch = 0.16f;
    state.distance = 0.82f;
    state.panX = 0.0f;
    state.panZ = 0.0f;
    state.autoOrbit = false;
    state.dsdfMode = 0;
    state.waterFill = 0.58f;
    state.iorIndex = 1;
    state.glassIor = kIorLevels[state.iorIndex];
    state.dispersionIndex = 1;
    state.dispersion = kDispersionLevels[state.dispersionIndex];
    state.waterScatter = 0.16f;
    state.attenuationDistance = 0.15f;
    state.paused = false;
    applyLightingPreset(state, 0);
}

fw::Vec3 sunDirection(float elevation, float azimuth) {
    const float cosEl = std::cos(elevation);
    return {cosEl * std::sin(azimuth), std::sin(elevation), cosEl * std::cos(azimuth)};
}

const char* modeName(int mode) {
    switch (mode) {
        case 1:
            return "仅 δ-BRDF 反射";
        case 2:
            return "仅 δ-BTDF 折射";
        default:
            return "完整 DSDF（反射+折射多界面）";
    }
}

void updateHudLines(AppState& state) {
    std::snprintf(state.infoLine, sizeof(state.infoLine),
                  "DSDF δ 分布 · 模式 %s · 水位 %.0f%% · 玻璃 IOR %.2f · 水吸收 %.2f m · 色散 %.3f · 散射 %.2f",
                  modeName(state.dsdfMode), state.waterFill * 100.0f, state.glassIor,
                  state.attenuationDistance, state.dispersion, state.waterScatter);
    std::snprintf(state.statusLine, sizeof(state.statusLine),
                  "光照 %s · 太阳 仰角 %.0f° / 方位 %.0f° · 曝光 %.2f · 界面路径 ≤5 · 玻璃杯 + 水体 + 木桌 + 白墙/单窗 + 黑白棋盘格地面",
                  kLightingPresets[std::clamp(state.lightingIndex, 0, kLightingCount - 1)].name,
                  state.sunElevation * 180.0f / kPi, state.sunAzimuth * 180.0f / kPi, state.exposure);
}

}  // namespace

FW_APP_EXPORT const fw::AppInfo* fwAppInfo() {
    static const fw::AppInfo info = {"DSDF Glass Cup (Dirac Delta BRDF/BTDF)", FW_APP_ABI_VERSION};
    return &info;
}

FW_APP_EXPORT bool fwAppInit(const fw::EngineApi* api, void** outState) {
    if (api == nullptr || outState == nullptr || api->abiVersion != FW_APP_ABI_VERSION) {
        return false;
    }
    auto state = std::make_unique<AppState>();
    state->api = api;
    if (api->loadTexture == nullptr || api->attachAuxTexture == nullptr) {
        return false;
    }
    state->envTexture = api->loadTexture(api->user, "glass_cup/studio_env.png", fw::TEXTURE_SRGB);
    state->woodTexture = api->loadTexture(api->user, "glass_cup/table_wood.png", fw::TEXTURE_SRGB);
    if (state->envTexture == 0 || state->envTexture == FW_INVALID_TEXTURE || state->woodTexture == 0 ||
        state->woodTexture == FW_INVALID_TEXTURE) {
        if (api->logMessage != nullptr) {
            api->logMessage(api->user, fw::LogLevel::Error,
                            "glass_cup: failed to load studio environment / table wood assets.");
        }
        return false;
    }
    // Set 1 binding 1 of the environment texture = table wood albedo + roughness.
    api->attachAuxTexture(api->user, state->envTexture, state->woodTexture);

    resetScene(*state);

    if (const char* v = std::getenv("GC_MODE")) {
        state->dsdfMode = std::clamp(std::atoi(v), 0, 2);
    }
    if (const char* v = std::getenv("GC_LIGHT")) {
        applyLightingPreset(*state, std::clamp(std::atoi(v), 0, kLightingCount - 1));
    }
    if (const char* v = std::getenv("GC_FILL")) {
        state->waterFill = std::clamp(static_cast<float>(std::atof(v)), 0.05f, 0.92f);
    }
    if (const char* v = std::getenv("GC_IOR")) {
        state->glassIor = std::clamp(static_cast<float>(std::atof(v)), 1.05f, 2.20f);
    }
    if (const char* v = std::getenv("GC_DISP")) {
        state->dispersion = std::clamp(static_cast<float>(std::atof(v)), 0.0f, 0.08f);
    }
    if (const char* v = std::getenv("GC_SCATTER")) {
        state->waterScatter = std::clamp(static_cast<float>(std::atof(v)), 0.0f, 1.0f);
    }
    if (const char* v = std::getenv("GC_ATTEN")) {
        state->attenuationDistance = std::clamp(static_cast<float>(std::atof(v)), 0.04f, 5.0f);
    }
    if (const char* v = std::getenv("GC_YAW")) state->yaw = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("GC_PITCH")) state->pitch = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("GC_DIST")) state->distance = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("GC_EXPO")) state->exposure = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("GC_PANX")) state->panX = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("GC_PANZ")) state->panZ = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("GC_TIME")) state->sceneTime = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("GC_PAUSE")) state->paused = std::atoi(v) != 0;

    state->pitch = std::clamp(state->pitch, 0.04f, 1.18f);
    state->distance = std::clamp(state->distance, kMinDistance, kMaxDistance);
    state->panX = std::clamp(state->panX, -kMaxPan, kMaxPan);
    state->panZ = std::clamp(state->panZ, -kMaxPan, kMaxPan);
    updateHudLines(*state);

    if (api->setWindowTitle != nullptr) {
        api->setWindowTitle(api->user, "DSDF 狄拉克δ玻璃杯 · 木桌 · 白墙与单窗 · 平行阳光（多界面反射/折射）");
    }
    if (api->logMessage != nullptr) {
        char message[320];
        std::snprintf(message, sizeof(message),
                      "DSDF glass cup initialized: mode '%s', water fill %.2f, IOR %.2f, dispersion %.3f, "
                      "attenuation %.2f m.",
                      modeName(state->dsdfMode), state->waterFill, state->glassIor, state->dispersion,
                      state->attenuationDistance);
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
    if (input.keyPressed['1'] != 0) state->dsdfMode = 0;
    if (input.keyPressed['2'] != 0) state->dsdfMode = 1;
    if (input.keyPressed['3'] != 0) state->dsdfMode = 2;
    if (input.keyPressed['T'] != 0) {
        applyLightingPreset(*state, (state->lightingIndex + 1) % kLightingCount);
    }
    if (input.keyPressed['O'] != 0) state->autoOrbit = !state->autoOrbit;
    if (input.keyPressed[VK_SPACE] != 0) state->paused = !state->paused;
    if (input.keyPressed['R'] != 0) resetScene(*state);
    if (input.keyPressed['C'] != 0) {
        state->dispersionIndex = (state->dispersionIndex + 1) % kDispersionCount;
        state->dispersion = kDispersionLevels[state->dispersionIndex];
    }
    if (input.keyPressed['I'] != 0) {
        state->iorIndex = (state->iorIndex + 1) % kIorCount;
        state->glassIor = kIorLevels[state->iorIndex];
    }
    if (input.keyPressed[VK_OEM_MINUS] != 0) {
        state->waterFill = std::clamp(state->waterFill - 0.06f, 0.05f, 0.92f);
    }
    if (input.keyPressed[VK_OEM_PLUS] != 0) {
        state->waterFill = std::clamp(state->waterFill + 0.06f, 0.05f, 0.92f);
    }
    if (input.keyPressed[VK_OEM_4] != 0) {
        state->exposure = std::clamp(state->exposure - 0.08f, 0.35f, 2.20f);
    }
    if (input.keyPressed[VK_OEM_6] != 0) {
        state->exposure = std::clamp(state->exposure + 0.08f, 0.35f, 2.20f);
    }
    const int sunDelta = (input.keys[VK_UP] != 0 ? 1 : 0) - (input.keys[VK_DOWN] != 0 ? 1 : 0);
    const int azimuthDelta = (input.keys[VK_RIGHT] != 0 ? 1 : 0) - (input.keys[VK_LEFT] != 0 ? 1 : 0);
    if (sunDelta != 0) {
        state->sunElevation = std::clamp(state->sunElevation + static_cast<float>(sunDelta) * dt * 0.35f,
                                         0.06f, 1.35f);
    }
    if (azimuthDelta != 0) {
        state->sunAzimuth += static_cast<float>(azimuthDelta) * dt * 0.45f;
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
        state->pitch = std::clamp(state->pitch + dy * 0.0045f, 0.04f, 1.18f);
        state->lastMouseX = input.mouseX;
        state->lastMouseY = input.mouseY;
    } else {
        state->dragging = false;
    }
    if (input.scrollDelta != 0.0f) {
        state->distance = std::clamp(state->distance * std::exp(-input.scrollDelta * 0.12f), kMinDistance,
                                     kMaxDistance);
    }
    if (state->autoOrbit && !state->dragging) {
        state->yaw += dt * 0.22f;
    }
    const float panSpeed = (input.keys[VK_SHIFT] != 0 ? 0.90f : 0.35f) * dt;
    // Screen-relative horizontal pan: forward along the camera's viewing
    // azimuth, right perpendicular to it.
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

    const fw::Vec3 target = {state->panX, kTargetY, state->panZ};
    const float cp = std::cos(state->pitch);
    const float sp = std::sin(state->pitch);
    const fw::Vec3 eye = {
        target.x + state->distance * cp * std::sin(state->yaw),
        target.y + state->distance * sp,
        target.z + state->distance * cp * std::cos(state->yaw),
    };
    const fw::Vec3 forward = fw::normalize(target - eye);
    const fw::Vec3 right = fw::normalize(fw::cross(forward, {0.0f, 1.0f, 0.0f}));
    const fw::Vec3 up = fw::cross(right, forward);

    const float aspect = info->height > 0 ? static_cast<float>(info->width) / static_cast<float>(info->height) : 1.0f;
    const fw::Mat4 view = fw::lookAt(eye, target, {0.0f, 1.0f, 0.0f});
    const fw::Mat4 projection = fw::perspective(fw::radians(kFovYDeg), aspect, 0.02f, 50.0f);
    const fw::Mat4 viewProj = projection * view;

    // Camera-facing quad at 1 m; every fragment traces its own camera ray.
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

    const fw::Vec3 sun = sunDirection(state->sunElevation, state->sunAzimuth);
    updateHudLines(*state);

    // --- Frame output --------------------------------------------------------
    output->meshCount = 0;
    output->labelCount = 0;
    output->overlayCount = 0;
    output->clearColor[0] = 0.10f;
    output->clearColor[1] = 0.09f;
    output->clearColor[2] = 0.08f;
    output->clearColor[3] = 1.0f;
    output->skyTextureId = 0;
    std::memcpy(output->viewProj, viewProj.data(), sizeof(output->viewProj));
    output->cameraPosition[0] = eye.x;
    output->cameraPosition[1] = eye.y;
    output->cameraPosition[2] = eye.z;
    output->time = state->sceneTime;

    // DSDF scene treats lightPosition.xyz as the directional sun vector.
    output->lightPosition[0] = sun.x * 10000.0f;
    output->lightPosition[1] = sun.y * 10000.0f;
    output->lightPosition[2] = sun.z * 10000.0f;
    output->lightIntensity = 1.0f;
    for (int i = 0; i < 3; ++i) {
        output->lightColor[i] = state->lightColor[i];
        output->skyTint[i] = state->skyTint[i];
        output->pbrSkyAmbient[i] = state->skyAmbient[i];
        output->pbrGroundAmbient[i] = state->groundAmbient[i];
    }
    output->exposure = state->exposure;
    output->ambientColor[0] = 0.02f;
    output->ambientColor[1] = 0.03f;
    output->ambientColor[2] = 0.04f;
    output->cloud.enabled = 0;

    fw::MeshDraw& quad = output->meshes[output->meshCount++];
    quad.vertices = state->quadVertices;
    quad.vertexCount = 4;
    quad.indices = state->quadIndices;
    quad.indexCount = 6;
    const fw::Mat4 identity = fw::Mat4::identity();
    std::memcpy(quad.model, identity.data(), sizeof(quad.model));
    quad.textureId = state->envTexture;
    quad.materialFlags = fw::MATERIAL_PBR | fw::MATERIAL_PBR_GLASS_DSDF;
    quad.baseColor[0] = state->waterTint[0];
    quad.baseColor[1] = state->waterTint[1];
    quad.baseColor[2] = state->waterTint[2];
    quad.baseColor[3] = state->waterFill;
    quad.specular = static_cast<float>(state->dsdfMode);
    quad.emissive = 1.0f;
    quad.roughness = 0.0f;
    quad.metallic = 0.0f;
    quad.transmission = state->waterScatter;
    quad.ior = state->glassIor;
    quad.thicknessScale = 1.0f;
    quad.attenuationDistance = state->attenuationDistance;
    quad.dispersion = state->dispersion;
    quad.transmissionRoughness = 0.0f;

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
    const char* titleText = "DSDF 狄拉克δ分布 · 玻璃杯水体（胡桃木桌 · 白墙单窗平行阳光 · 黑白棋盘地面 · 多界面折射/反射）";
    // Top-left HUD sits on the white plaster wall: use dark text. Bottom HUD
    // sits on the walnut tabletop: white text with a dark outline.
    addOverlay(titleText, 0.0250f, 0.0280f, 24.0f, 0.13f, 0.075f, 0.035f, 1.0f);

    addOverlay(state->infoLine, 0.0250f, 0.0820f, 13.5f, 0.11f, 0.09f, 0.075f, 1.0f);

    addOverlay(state->statusLine, 0.0250f, 0.1140f, 12.0f, 0.18f, 0.15f, 0.12f, 1.0f);

    const char* controlsText =
        "1 完整 DSDF · 2 仅 δ-BRDF · 3 仅 δ-BTDF · 拖拽 旋转 · 滚轮 缩放 · WASD 平移 · T 光照 · -/= 水位 · "
        "I 玻璃 IOR · C 色散 · [ ] 曝光 · Space 暂停 · O 自动环绕 · R 重置";
    addOverlay(controlsText, 0.0258f, 0.9258f, 11.5f, 0.02f, 0.015f, 0.01f, 0.95f);
    addOverlay(controlsText, 0.0242f, 0.9258f, 11.5f, 0.02f, 0.015f, 0.01f, 0.95f);
    addOverlay(controlsText, 0.0250f, 0.9266f, 11.5f, 0.02f, 0.015f, 0.01f, 0.95f);
    addOverlay(controlsText, 0.0250f, 0.9242f, 11.5f, 0.02f, 0.015f, 0.01f, 0.95f);
    addOverlay(controlsText, 0.0250f, 0.9250f, 11.5f, 0.96f, 0.97f, 0.98f, 1.0f);

    const char* creditText =
        "DSDF：Dirac δ 反射/折射（精确 Fresnel、Snell、全反射、吸收、色散、多界面路径和）· "
        "程序化玻璃杯/水体/胡桃木桌/白墙与木框单窗/黑白棋盘瓷砖地面（CC0）";
    addOverlay(creditText, 0.0258f, 0.9558f, 10.5f, 0.02f, 0.015f, 0.01f, 0.95f);
    addOverlay(creditText, 0.0242f, 0.9558f, 10.5f, 0.02f, 0.015f, 0.01f, 0.95f);
    addOverlay(creditText, 0.0250f, 0.9566f, 10.5f, 0.02f, 0.015f, 0.01f, 0.95f);
    addOverlay(creditText, 0.0250f, 0.9542f, 10.5f, 0.02f, 0.015f, 0.01f, 0.95f);
    addOverlay(creditText, 0.0250f, 0.9550f, 10.5f, 0.88f, 0.92f, 0.95f, 1.0f);
}

FW_APP_EXPORT void fwAppShutdown(void* opaqueState) {
    auto* state = static_cast<AppState*>(opaqueState);
    if (state != nullptr) {
        if (state->api != nullptr && state->api->logMessage != nullptr) {
            state->api->logMessage(state->api->user, fw::LogLevel::Info, "DSDF glass cup shutting down.");
        }
        delete state;
    }
}
