#include "framework/AppApi.h"
#include "framework/Math.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

namespace {

// World placement of the WDAS Cloud volume (250 x 170 x 307 voxels, 32 m/voxel).
constexpr float kVolumeMinX = -4000.0f;
constexpr float kVolumeMaxX = 4000.0f;
constexpr float kVolumeBaseY = 700.0f;
constexpr float kVolumeTopY = 6140.0f;
constexpr float kVolumeMinZ = -4912.0f;
constexpr float kVolumeMaxZ = 4912.0f;

constexpr float kDefaultTargetY = 3380.0f;
constexpr float kDefaultYaw = 0.20f;
constexpr float kDefaultPitch = -0.08f;
constexpr float kDefaultDistance = 9400.0f;

constexpr float kTargetMinXZ = -3000.0f;
constexpr float kTargetMaxXZ = 3000.0f;
constexpr float kTargetMinY = 3000.0f;
constexpr float kTargetMaxY = 4200.0f;
constexpr float kPitchMin = -0.65f;
constexpr float kPitchMax = 0.55f;
constexpr float kDistanceMin = 7000.0f;
constexpr float kDistanceMax = 22000.0f;
constexpr float kMinEyeAltitude = 250.0f;
constexpr float kSunElevationMin = 0.02f;
constexpr float kSunElevationMax = 1.25f;

constexpr float kPi = 3.14159265358979323846f;

constexpr float kInScatterMin = 0.20f;
constexpr float kInScatterMax = 2.00f;
constexpr float kOutScatterMin = 0.20f;
constexpr float kOutScatterMax = 2.00f;
constexpr float kEmissionMin = 0.00f;
constexpr float kEmissionMax = 4.00f;
constexpr int kEmissionModeCount = 3;
const char* const kEmissionModeNames[kEmissionModeCount] = {"熔金琥珀", "青蓝等离子", "紫晶雷暴"};

struct Preset {
    const char* name;
    float density;
    float exposure;
    float sunElevation;
    float sunAzimuth;
    float inScatter;
    float outScatter;
    float emission;
    int emissionMode;
};

constexpr Preset kPresets[] = {
    {"晴日", 0.22f, 1.00f, 0.720f, -0.85f, 1.00f, 1.00f, 1.00f, 0},
    {"柔光", 0.22f, 0.98f, 0.450f, -0.15f, 1.05f, 1.00f, 1.60f, 1},
    {"逆光", 0.26f, 0.98f, 0.320f, 3.75f, 1.15f, 1.05f, 1.50f, 2},
    {"夕照", 0.24f, 1.00f, 0.180f, -0.65f, 1.00f, 1.05f, 1.20f, 0},
};
constexpr int kPresetCount = static_cast<int>(sizeof(kPresets) / sizeof(kPresets[0]));

struct Quality {
    const char* name;
    float steps;
    float lightSteps;
};

constexpr Quality kQualityLevels[] = {
    {"低", 160.0f, 10.0f},
    {"中", 320.0f, 20.0f},
    {"高", 448.0f, 28.0f},
};
constexpr int kQualityCount = static_cast<int>(sizeof(kQualityLevels) / sizeof(kQualityLevels[0]));
constexpr int kDefaultQuality = 1;

struct AppState {
    const fw::EngineApi* api = nullptr;
    uint32_t volumeTexture = 0;

    fw::Vec3 target = {0.0f, kDefaultTargetY, 0.0f};
    float yaw = kDefaultYaw;
    float pitch = kDefaultPitch;
    float distance = kDefaultDistance;

    float density = kPresets[0].density;
    float exposure = kPresets[0].exposure;
    float sunElevation = kPresets[0].sunElevation;
    float sunAzimuth = kPresets[0].sunAzimuth;
    float inScatter = kPresets[0].inScatter;
    float outScatter = kPresets[0].outScatter;
    float emission = kPresets[0].emission;
    int emissionMode = kPresets[0].emissionMode;
    int presetIndex = 0;
    int qualityIndex = kDefaultQuality;

    bool dragging = false;
    float lastMouseX = 0.0f;
    float lastMouseY = 0.0f;
    bool autoOrbit = false;
    bool showHud = true;
    float cloudTime = 0.0f;

    char infoLine[512] = {};
    char statusLine[512] = {};
};

void markCustom(AppState& state) {
    state.presetIndex = -1;
}

void applyPreset(AppState& state, int index) {
    if (index < 0 || index >= kPresetCount) {
        return;
    }
    const Preset& preset = kPresets[index];
    state.density = preset.density;
    state.exposure = preset.exposure;
    state.sunElevation = preset.sunElevation;
    state.sunAzimuth = preset.sunAzimuth;
    state.inScatter = preset.inScatter;
    state.outScatter = preset.outScatter;
    state.emission = preset.emission;
    state.emissionMode = preset.emissionMode;
    state.presetIndex = index;
}

void resetScene(AppState& state) {
    state.target = {0.0f, kDefaultTargetY, 0.0f};
    state.yaw = kDefaultYaw;
    state.pitch = kDefaultPitch;
    state.distance = kDefaultDistance;
    state.qualityIndex = kDefaultQuality;
    state.autoOrbit = false;
    applyPreset(state, 0);
}

void updateHudLines(AppState& state, float eyeAltitudeMeters) {
    const char* presetName = state.presetIndex >= 0 ? kPresets[state.presetIndex].name : "自定义";
    std::snprintf(state.infoLine, sizeof(state.infoLine),
                  "预设 %s · 密度 %.2f · 曝光 %.2f · 太阳仰角 %.1f° · 内散射 ×%.2f · 外散射 ×%.2f · 相机 %.2f km",
                  presetName, state.density, state.exposure, state.sunElevation * 180.0f / kPi,
                  state.inScatter, state.outScatter, eyeAltitudeMeters * 0.001f);

    const Quality& quality = kQualityLevels[state.qualityIndex];
    std::snprintf(state.statusLine, sizeof(state.statusLine),
                  "WDAS Cloud 250×170×307 · 画质 %s · 步进 %d × %d · 内部排放 Emission ×%.2f（%s） · 双叶 HG · 多次散射近似",
                  quality.name, static_cast<int>(quality.steps), static_cast<int>(quality.lightSteps),
                  state.emission, kEmissionModeNames[std::clamp(state.emissionMode, 0, kEmissionModeCount - 1)]);
}

fw::Vec3 sunDirection(float elevation, float azimuth) {
    const float cosElevation = std::cos(elevation);
    return {cosElevation * std::sin(azimuth), std::sin(elevation), cosElevation * std::cos(azimuth)};
}

}  // namespace

FW_APP_EXPORT const fw::AppInfo* fwAppInfo() {
    static const fw::AppInfo info = {"WDAS Cloud", FW_APP_ABI_VERSION};
    return &info;
}

FW_APP_EXPORT bool fwAppInit(const fw::EngineApi* api, void** outState) {
    if (api == nullptr || outState == nullptr || api->abiVersion != FW_APP_ABI_VERSION) {
        return false;
    }

    auto state = std::make_unique<AppState>();
    state->api = api;

    if (api->loadTexture != nullptr) {
        // V3D1 header + 8-bit sqrt-encoded density, 250 x 170 x 307 voxels.
        state->volumeTexture =
            api->loadTexture(api->user, "disney_cloud/wdas_cloud_eighth_density.r8v",
                             fw::TEXTURE_CLAMP | fw::TEXTURE_VOLUME);
    }
    resetScene(*state);

    // Optional debug / capture overrides.
    if (const char* v = std::getenv("CLOUD_PRESET")) {
        applyPreset(*state, std::clamp(std::atoi(v), 0, kPresetCount - 1));
    }
    if (const char* v = std::getenv("CLOUD_YAW")) state->yaw = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("CLOUD_PITCH")) {
        state->pitch = std::clamp(static_cast<float>(std::atof(v)), kPitchMin, kPitchMax);
    }
    if (const char* v = std::getenv("CLOUD_DIST")) {
        state->distance = std::clamp(static_cast<float>(std::atof(v)), kDistanceMin, kDistanceMax);
    }
    if (const char* v = std::getenv("CLOUD_AUTOROT")) {
        state->autoOrbit = !(std::strcmp(v, "0") == 0 || std::strcmp(v, "false") == 0);
    }
    if (const char* v = std::getenv("CLOUD_HUD")) {
        state->showHud = !(std::strcmp(v, "0") == 0 || std::strcmp(v, "false") == 0 || std::strcmp(v, "off") == 0);
    }
    if (const char* v = std::getenv("CLOUD_QUALITY")) {
        state->qualityIndex = std::clamp(std::atoi(v), 0, kQualityCount - 1);
    }
    if (const char* v = std::getenv("CLOUD_DENSITY")) {
        state->density = std::clamp(static_cast<float>(std::atof(v)), 0.05f, 2.50f);
    }
    if (const char* v = std::getenv("CLOUD_EXPOSURE")) {
        state->exposure = std::clamp(static_cast<float>(std::atof(v)), 0.50f, 2.00f);
    }
    if (const char* v = std::getenv("CLOUD_SUN_EL")) {
        state->sunElevation = std::clamp(static_cast<float>(std::atof(v)), kSunElevationMin, kSunElevationMax);
    }
    if (const char* v = std::getenv("CLOUD_SUN_AZ")) state->sunAzimuth = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("CLOUD_INSCATTER")) {
        state->inScatter = std::clamp(static_cast<float>(std::atof(v)), kInScatterMin, kInScatterMax);
    }
    if (const char* v = std::getenv("CLOUD_OUTSCATTER")) {
        state->outScatter = std::clamp(static_cast<float>(std::atof(v)), kOutScatterMin, kOutScatterMax);
    }
    if (const char* v = std::getenv("CLOUD_EMISSION")) {
        state->emission = std::clamp(static_cast<float>(std::atof(v)), kEmissionMin, kEmissionMax);
    }
    if (const char* v = std::getenv("CLOUD_EMISSION_MODE")) {
        if (std::strcmp(v, "gold") == 0 || std::strcmp(v, "amber") == 0) {
            state->emissionMode = 0;
        } else if (std::strcmp(v, "cyan") == 0 || std::strcmp(v, "plasma") == 0) {
            state->emissionMode = 1;
        } else if (std::strcmp(v, "violet") == 0 || std::strcmp(v, "storm") == 0) {
            state->emissionMode = 2;
        } else {
            state->emissionMode = std::clamp(std::atoi(v), 0, kEmissionModeCount - 1);
        }
    }
    updateHudLines(*state, state->target.y + state->distance * std::sin(state->pitch));

    if (api->setWindowTitle != nullptr) {
        api->setWindowTitle(api->user, "WDAS 体积云 · PBR Volumetric Cloud");
    }
    if (api->logMessage != nullptr) {
        char message[360];
        std::snprintf(message, sizeof(message),
                      "WDAS Cloud initialized: volume texture %u (250x170x307, 32 m/voxel); in-scatter %.2f, "
                      "out-scatter %.2f, emission %.2f, palette %d.",
                      state->volumeTexture, state->inScatter, state->outScatter, state->emission,
                      state->emissionMode);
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
    state->cloudTime += dt;
    const fw::Input& input = info->input;

    // Presets and toggles.
    for (int i = 0; i < kPresetCount; ++i) {
        if (input.keyPressed['1' + i] != 0) {
            applyPreset(*state, i);
        }
    }
    if (input.keyPressed[VK_SPACE] != 0) {
        state->autoOrbit = !state->autoOrbit;
    }
    if (input.keyPressed['R'] != 0) {
        resetScene(*state);
    }
    if (input.keyPressed['H'] != 0) {
        state->showHud = !state->showHud;
    }
    if (input.keyPressed['V'] != 0) {
        state->qualityIndex = (state->qualityIndex + 1) % kQualityCount;
    }
    if (input.keyPressed[VK_OEM_4] != 0) {
        state->exposure = std::clamp(state->exposure - 0.10f, 0.50f, 2.00f);
        markCustom(*state);
    }
    if (input.keyPressed[VK_OEM_6] != 0) {
        state->exposure = std::clamp(state->exposure + 0.10f, 0.50f, 2.00f);
        markCustom(*state);
    }
    if (input.keyPressed[VK_OEM_MINUS] != 0) {
        state->density = std::clamp(state->density - 0.05f, 0.05f, 2.50f);
        markCustom(*state);
    }
    if (input.keyPressed[VK_OEM_PLUS] != 0) {
        state->density = std::clamp(state->density + 0.05f, 0.05f, 2.50f);
        markCustom(*state);
    }
    // In-scattering coefficient σs, out-scattering/extinction σt, and the
    // internal volumetric emission core inside the cloud body.
    if (input.keyPressed['Z'] != 0) {
        state->inScatter = std::clamp(state->inScatter - 0.10f, kInScatterMin, kInScatterMax);
        markCustom(*state);
    }
    if (input.keyPressed['X'] != 0) {
        state->inScatter = std::clamp(state->inScatter + 0.10f, kInScatterMin, kInScatterMax);
        markCustom(*state);
    }
    if (input.keyPressed['F'] != 0) {
        state->outScatter = std::clamp(state->outScatter - 0.10f, kOutScatterMin, kOutScatterMax);
        markCustom(*state);
    }
    if (input.keyPressed['G'] != 0) {
        state->outScatter = std::clamp(state->outScatter + 0.10f, kOutScatterMin, kOutScatterMax);
        markCustom(*state);
    }
    if (input.keyPressed['O'] != 0) {
        state->emission = std::clamp(state->emission - 0.15f, kEmissionMin, kEmissionMax);
        markCustom(*state);
    }
    if (input.keyPressed['P'] != 0) {
        state->emission = std::clamp(state->emission + 0.15f, kEmissionMin, kEmissionMax);
        markCustom(*state);
    }
    if (input.keyPressed['M'] != 0) {
        state->emissionMode = (state->emissionMode + 1) % kEmissionModeCount;
        markCustom(*state);
    }

    // Arrow keys steer the sun direction.
    const int sunDelta = (input.keys[VK_UP] != 0 ? 1 : 0) - (input.keys[VK_DOWN] != 0 ? 1 : 0);
    const int azimuthDelta = (input.keys[VK_RIGHT] != 0 ? 1 : 0) - (input.keys[VK_LEFT] != 0 ? 1 : 0);
    if (sunDelta != 0) {
        state->sunElevation = std::clamp(state->sunElevation + static_cast<float>(sunDelta) * dt * 0.35f,
                                         kSunElevationMin, kSunElevationMax);
        markCustom(*state);
    }
    if (azimuthDelta != 0) {
        state->sunAzimuth += static_cast<float>(azimuthDelta) * dt * 0.35f;
        markCustom(*state);
    }

    // Camera orbit / zoom.
    if (input.mouseButtons[0] != 0) {
        if (!state->dragging) {
            state->dragging = true;
            state->lastMouseX = input.mouseX;
            state->lastMouseY = input.mouseY;
        }
        state->yaw -= (input.mouseX - state->lastMouseX) * 0.005f;
        state->pitch = std::clamp(state->pitch + (input.mouseY - state->lastMouseY) * 0.004f, kPitchMin, kPitchMax);
        state->lastMouseX = input.mouseX;
        state->lastMouseY = input.mouseY;
    } else {
        state->dragging = false;
    }
    if (input.scrollDelta != 0.0f) {
        state->distance = std::clamp(state->distance * std::exp(-input.scrollDelta * 0.12f),
                                     kDistanceMin, kDistanceMax);
    }
    if (state->autoOrbit && !state->dragging) {
        state->yaw += dt * 0.045f;
    }

    // WASD pans the look target; Q/E lowers or raises it.
    const float moveSpeed = (input.keys[VK_SHIFT] != 0 ? 7000.0f : 2800.0f) * dt;
    float moveX = 0.0f;
    float moveZ = 0.0f;
    if (input.keys['W'] != 0) {
        moveX -= std::sin(state->yaw) * moveSpeed;
        moveZ -= std::cos(state->yaw) * moveSpeed;
    }
    if (input.keys['S'] != 0) {
        moveX += std::sin(state->yaw) * moveSpeed;
        moveZ += std::cos(state->yaw) * moveSpeed;
    }
    if (input.keys['A'] != 0) {
        moveX -= std::cos(state->yaw) * moveSpeed;
        moveZ += std::sin(state->yaw) * moveSpeed;
    }
    if (input.keys['D'] != 0) {
        moveX += std::cos(state->yaw) * moveSpeed;
        moveZ -= std::sin(state->yaw) * moveSpeed;
    }
    if (moveX != 0.0f || moveZ != 0.0f) {
        state->target.x = std::clamp(state->target.x + moveX, kTargetMinXZ, kTargetMaxXZ);
        state->target.z = std::clamp(state->target.z + moveZ, kTargetMinXZ, kTargetMaxXZ);
    }
    const float heightSpeed = (input.keys[VK_SHIFT] != 0 ? 2200.0f : 1000.0f) * dt;
    if (input.keys['Q'] != 0) {
        state->target.y = std::clamp(state->target.y - heightSpeed, kTargetMinY, kTargetMaxY);
    }
    if (input.keys['E'] != 0) {
        state->target.y = std::clamp(state->target.y + heightSpeed, kTargetMinY, kTargetMaxY);
    }

    // Keep the camera above a minimum altitude so orbiting never dips below
    // the cloud deck into the empty lower hemisphere.
    const float minEyePitch = std::asin(std::clamp((kMinEyeAltitude - state->target.y) / state->distance, -1.0f, 1.0f));
    state->pitch = std::clamp(state->pitch, std::max(kPitchMin, minEyePitch), kPitchMax);

    const float cosPitch = std::cos(state->pitch);
    const fw::Vec3 eye = {
        state->target.x + state->distance * cosPitch * std::sin(state->yaw),
        state->target.y + state->distance * std::sin(state->pitch),
        state->target.z + state->distance * cosPitch * std::cos(state->yaw),
    };

    const fw::Mat4 view = fw::lookAt(eye, state->target, {0.0f, 1.0f, 0.0f});
    const float aspect = info->height > 0 ? static_cast<float>(info->width) / static_cast<float>(info->height) : 1.0f;
    const fw::Mat4 projection = fw::perspective(fw::radians(50.0f), aspect, 1.0f, 60000.0f);
    const fw::Mat4 viewProj = projection * view;

    const fw::Vec3 sun = sunDirection(state->sunElevation, state->sunAzimuth);
    const Quality& quality = kQualityLevels[state->qualityIndex];
    updateHudLines(*state, eye.y);

    output->meshCount = 0;
    output->labelCount = 0;
    output->overlayCount = 0;
    output->clearColor[0] = 0.09f;
    output->clearColor[1] = 0.28f;
    output->clearColor[2] = 0.85f;
    output->clearColor[3] = 1.0f;
    output->skyTextureId = state->volumeTexture;
    std::memcpy(output->viewProj, viewProj.data(), sizeof(output->viewProj));
    output->cameraPosition[0] = eye.x;
    output->cameraPosition[1] = eye.y;
    output->cameraPosition[2] = eye.z;
    output->time = state->cloudTime;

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

    output->cloud.enabled = state->volumeTexture != 0 ? 1u : 0u;
    // Variant-0 (cloud.frag) field reuse, see CloudSettings in AppApi.h:
    //   coverage -> in-scatter coefficient multiplier
    //   baseAltitude/topAltitude -> internal emission intensity / palette
    //   wind -> out-scattering (extinction) coefficient multiplier
    output->cloud.coverage = state->inScatter;
    output->cloud.density = state->density;
    output->cloud.baseAltitude = state->emission;
    output->cloud.topAltitude = static_cast<float>(state->emissionMode);
    output->cloud.wind = state->outScatter;
    output->cloud.noiseScale = 1.0f;
    output->cloud.detail = 1.0f;
    output->cloud.silver = 1.0f;
    output->cloud.steps = quality.steps;
    output->cloud.lightSteps = quality.lightSteps;

    // H hides the complete text overlay panel for an unobstructed view / clean
    // captures; press H again to restore it. CLOUD_HUD=0 starts hidden.
    if (!state->showHud) {
        return;
    }

    fw::OverlayText& titleShadow = output->overlays[output->overlayCount++];
    titleShadow.text = "WDAS 体积云   PBR VOLUMETRIC CLOUD";
    titleShadow.x = 0.0265f;
    titleShadow.y = 0.0300f;
    titleShadow.sizePx = 26.0f;
    titleShadow.color[0] = 0.01f;
    titleShadow.color[1] = 0.02f;
    titleShadow.color[2] = 0.03f;
    titleShadow.color[3] = 0.80f;

    fw::OverlayText& title = output->overlays[output->overlayCount++];
    title.text = "WDAS 体积云   PBR VOLUMETRIC CLOUD";
    title.x = 0.025f;
    title.y = 0.028f;
    title.sizePx = 26.0f;
    title.color[0] = 1.0f;
    title.color[1] = 0.90f;
    title.color[2] = 0.68f;
    title.color[3] = 1.0f;

    fw::OverlayText& infoShadow = output->overlays[output->overlayCount++];
    infoShadow.text = state->infoLine;
    infoShadow.x = 0.0265f;
    infoShadow.y = 0.0840f;
    infoShadow.sizePx = 17.0f;
    infoShadow.color[0] = 0.01f;
    infoShadow.color[1] = 0.02f;
    infoShadow.color[2] = 0.03f;
    infoShadow.color[3] = 0.80f;

    fw::OverlayText& infoText = output->overlays[output->overlayCount++];
    infoText.text = state->infoLine;
    infoText.x = 0.025f;
    infoText.y = 0.082f;
    infoText.sizePx = 17.0f;
    infoText.color[0] = 1.0f;
    infoText.color[1] = 1.0f;
    infoText.color[2] = 1.0f;
    infoText.color[3] = 1.0f;

    fw::OverlayText& statusShadow = output->overlays[output->overlayCount++];
    statusShadow.text = state->statusLine;
    statusShadow.x = 0.0265f;
    statusShadow.y = 0.1180f;
    statusShadow.sizePx = 13.5f;
    statusShadow.color[0] = 0.01f;
    statusShadow.color[1] = 0.02f;
    statusShadow.color[2] = 0.03f;
    statusShadow.color[3] = 0.80f;

    fw::OverlayText& status = output->overlays[output->overlayCount++];
    status.text = state->statusLine;
    status.x = 0.025f;
    status.y = 0.116f;
    status.sizePx = 13.5f;
    status.color[0] = 0.80f;
    status.color[1] = 0.90f;
    status.color[2] = 1.0f;
    status.color[3] = 0.95f;

    fw::OverlayText& controlsShadow = output->overlays[output->overlayCount++];
    controlsShadow.text =
        "拖拽 环绕 · 滚轮 缩放 · WASD 平移 · Q/E 升降 · 方向键 太阳 · [ ] 曝光 · -/= 密度 · Z/X 内散射 · "
        "F/G 外散射 · O/P 排放 · M 排放色 · 1-4 预设 · V 画质 · H 隐藏文字 · Space 自动环绕 · R 重置";
    controlsShadow.x = 0.0266f;
    controlsShadow.y = 0.9220f;
    controlsShadow.sizePx = 11.5f;
    controlsShadow.color[0] = 0.01f;
    controlsShadow.color[1] = 0.02f;
    controlsShadow.color[2] = 0.03f;
    controlsShadow.color[3] = 0.82f;

    fw::OverlayText& controls = output->overlays[output->overlayCount++];
    controls.text = controlsShadow.text;
    controls.x = 0.025f;
    controls.y = 0.920f;
    controls.sizePx = 11.5f;
    controls.color[0] = 0.90f;
    controls.color[1] = 0.94f;
    controls.color[2] = 0.96f;
    controls.color[3] = 0.95f;

    fw::OverlayText& creditShadow = output->overlays[output->overlayCount++];
    creditShadow.text =
        "WDAS Cloud Data Set © 2017 Disney Enterprises, Inc. · CC BY-SA 3.0 · ref. photo Kevin Udy (CC BY-SA 3.0)";
    creditShadow.x = 0.0266f;
    creditShadow.y = 0.9570f;
    creditShadow.sizePx = 11.0f;
    creditShadow.color[0] = 0.01f;
    creditShadow.color[1] = 0.02f;
    creditShadow.color[2] = 0.03f;
    creditShadow.color[3] = 0.82f;

    fw::OverlayText& credit = output->overlays[output->overlayCount++];
    credit.text = creditShadow.text;
    credit.x = 0.025f;
    credit.y = 0.955f;
    credit.sizePx = 11.0f;
    credit.color[0] = 0.78f;
    credit.color[1] = 0.85f;
    credit.color[2] = 0.90f;
    credit.color[3] = 0.95f;
}

FW_APP_EXPORT void fwAppShutdown(void* opaqueState) {
    auto* state = static_cast<AppState*>(opaqueState);
    if (state != nullptr) {
        if (state->api != nullptr && state->api->logMessage != nullptr) {
            state->api->logMessage(state->api->user, fw::LogLevel::Info, "WDAS Cloud shutting down.");
        }
        delete state;
    }
}
