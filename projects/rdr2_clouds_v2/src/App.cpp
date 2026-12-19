// RDR2-style procedural volumetric clouds v2 (SIGGRAPH 2019) with a runtime
// two-layer CPU weather simulation, physically based sky/atmosphere and a
// temporal reprojection / half-resolution accumulation pipeline.
//
// v2 adds:
//   * per-frame-indexed jitter in shaders/rdr2_clouds_v2.frag
//   * raw -> temporal resolve -> full-res depth-aware composite passes
//     (rdr2_clouds_v2_temporal.frag / rdr2_clouds_v2_composite.frag)
//   * linear HDR accumulation with exposure + ACES moved to the composite
//   * temporal toggle (B), blend weight presets (M) and debug views (G)
//   * lower primary/light step presets since temporal accumulation fills the
//     remaining sampling noise
//
// The atmosphere/cloud pass is selected through CloudSettings::variant == 2:
//   - dynamic 2D weather state (RGBA8, scene-set binding 4) produced every few
//     frames by WeatherSimulation: sparse local cloud coverage, cloud type,
//     wetness and wind shear; pressure / wind feedback creates local clusters
//     with large clear gaps instead of a continuous overcast layer
//   - curved cloud altitude shell with stratus / cumulus / cumulonimbus height
//     gradients; per-preset shell height, density and erosion scale
//   - tileable 3D Perlin-Worley shape noise (128^3 RGBA V4D1) + Worley erosion
//     detail noise (64^3 RGBA V4D1, sampled at 4x frequency)
//   - sea-level checkerboard planet ground (analytic box-filtered anti-
//     aliasing), cloud shadows, physical sky LUT lighting, physical LUT aerial
//     perspective, sun disk and multi-scattering cloud lighting
//
// This project only drives the camera and cloud / weather parameters:
//   * first-person free look + flight (WASD / Q E / Shift / mouse drag / wheel)
//   * altitude presets 1-5 (ground, cloud base, inside layer, cloud top, high)
//   * C cycles cloud-type presets (local cumulus / stratus / congestus / CB)
//   * time-of-day presets (clear, noon, dusk, storm) with T / arrows
// Debug environment overrides (for capture scripts): RC_ALT, RC_ALTM, RC_TIME,
// RC_CLOUD, RC_YAW, RC_PITCH, RC_FOV, RC_COVER, RC_EROSION, RC_QUAL, RC_EXPO,
// RC_SUNEL, RC_SUNAZ, RC_POSX, RC_POSZ, RC_PSTEPS, RC_LSTEPS, RC_TEMPORAL,
// RC_BLEND, RC_DEBUG.

#include "framework/AppApi.h"
#include "framework/Math.h"
#include "WeatherSimulation.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

namespace {

constexpr float kPi = 3.14159265358979323846f;

// Weather map world tile: 85 km per period, matching the 128^2 simulation grid
// (~664 m per weather texel).
constexpr float kWeatherScale = 1.0f / 85000.0f;
constexpr uint32_t kWeatherSeed = 1337u;
constexpr float kWeatherTickSeconds = 0.10f;  // 10 simulation steps per second

constexpr float kMinAltitude = 15.0f;
constexpr float kMaxAltitude = 11500.0f;
constexpr float kMinFov = 35.0f;
constexpr float kMaxFov = 85.0f;
constexpr float kNearPlane = 1.0f;
constexpr float kFarPlane = 600000.0f;

struct AltitudePreset {
    const char* name;
    float altitude;
    float pitch;
};

// 1-5: progressively higher viewpoints of the same cloud layer.
constexpr AltitudePreset kAltitudePresets[] = {
    {"地面", 40.0f, 0.16f},
    {"云底", 1120.0f, 0.09f},
    {"云中", 3100.0f, 0.02f},
    {"云顶", 5500.0f, -0.06f},
    {"高空", 9200.0f, -0.38f},
};
constexpr int kAltitudePresetCount = static_cast<int>(sizeof(kAltitudePresets) / sizeof(kAltitudePresets[0]));

struct TimePreset {
    const char* name;
    float sunElevation;
    float sunAzimuth;
    float exposure;
    float coverage;
    float density;
    float erosion;
    int cloudPreset;
};

// T cycles time-of-day / lighting states. Exposures are calibrated for the
// physically based atmosphere (Hillaire 2020 LUT sky) + ACES tone mapping.
// The storm preset also selects the localized cumulonimbus weather regime.
constexpr TimePreset kTimePresets[] = {
    {"晴日", 0.55f, -0.95f, 0.68f, 0.85f, 1.00f, 1.00f, 0},
    {"正午", 0.95f, -0.45f, 0.64f, 0.90f, 1.00f, 1.00f, 0},
    {"黄昏", 0.085f, -0.35f, 0.95f, 0.85f, 1.00f, 0.95f, 0},
    {"暴雨", 0.30f, 0.70f, 0.78f, 1.50f, 1.15f, 0.95f, 3},
};
constexpr int kTimePresetCount = static_cast<int>(sizeof(kTimePresets) / sizeof(kTimePresets[0]));

struct CloudTypePreset {
    const char* name;
    WeatherSimulation::Regime regime;
    float baseAltitude;
    float topAltitude;
    float densityScale;
    float erosionScale;
};

// C cycles sparse local cloud regimes. Stratus uses a low thin shell, cumulus
// a mid shell, congestus a taller shell and cumulonimbus a deep shell up to
// mid-troposphere; coverage remains localized by the weather simulation.
constexpr CloudTypePreset kCloudTypePresets[] = {
    {"局部积云", WeatherSimulation::Regime::Cumulus, 1200.0f, 5200.0f, 1.00f, 1.00f},
    {"层云/层积云", WeatherSimulation::Regime::Stratus, 800.0f, 3000.0f, 0.86f, 0.55f},
    {"浓积云", WeatherSimulation::Regime::Congestus, 1100.0f, 6800.0f, 1.00f, 1.05f},
    {"积雨云", WeatherSimulation::Regime::Cumulonimbus, 1000.0f, 9200.0f, 1.05f, 1.00f},
};
constexpr int kCloudTypeCount = static_cast<int>(sizeof(kCloudTypePresets) / sizeof(kCloudTypePresets[0]));

struct Quality {
    const char* name;
    float steps;
    float lightSteps;
};

// v2 lowers per-frame primary/light step budgets because temporal accumulation
// of the jittered half-resolution pass fills the remaining sampling noise.
constexpr Quality kQualityLevels[] = {
    {"低", 28.0f, 5.0f},
    {"中", 40.0f, 8.0f},
    {"高", 60.0f, 12.0f},
};
constexpr int kQualityCount = static_cast<int>(sizeof(kQualityLevels) / sizeof(kQualityLevels[0]));
constexpr int kDefaultQuality = 1;

constexpr float kTemporalBlends[] = {0.06f, 0.12f, 0.25f, 0.50f};
constexpr int kTemporalBlendCount = static_cast<int>(sizeof(kTemporalBlends) / sizeof(kTemporalBlends[0]));

struct AppState {
    const fw::EngineApi* api = nullptr;
    uint32_t shapeVolume = 0;
    uint32_t detailVolume = 0;
    uint32_t atmosphereLutTexture = 0;
    uint32_t weatherTextures[2] = {0, 0};
    uint32_t activeWeatherTexture = 0;
    int weatherSlot = 0;
    float weatherTickAccum = 0.0f;
    std::unique_ptr<WeatherSimulation> weather;
    std::vector<uint8_t> weatherPixels;

    // First-person flight camera (world XZ in metres, altitude above sea level).
    // Spawn point chosen in a clear gap right beside a large cumulus field:
    // blue sky at ground level, billowing walls inside the layer and a cloud
    // deck beneath the high-altitude viewpoint.
    float posX = -996.0f;
    float posZ = 7305.0f;
    float altitude = kAltitudePresets[0].altitude;
    float targetAltitude = kAltitudePresets[0].altitude;
    float yaw = 0.35f;
    float pitch = kAltitudePresets[0].pitch;
    float fovDeg = 62.0f;
    bool dragging = false;
    float lastMouseX = 0.0f;
    float lastMouseY = 0.0f;
    bool autoCruise = false;

    // Lighting / weather.
    int timePresetIndex = 0;
    int cloudPresetIndex = 0;
    float sunElevation = kTimePresets[0].sunElevation;
    float sunAzimuth = kTimePresets[0].sunAzimuth;
    float exposure = kTimePresets[0].exposure;
    float coverage = kTimePresets[0].coverage;
    float density = kTimePresets[0].density;
    float erosion = kTimePresets[0].erosion;
    int qualityIndex = kDefaultQuality;
    int altitudePresetIndex = 0;
    float primaryStepsOverride = -1.0f;
    float lightStepsOverride = -1.0f;
    int halfResOverride = -1;  // reserved for compatibility; v2 always renders half-res + temporal
    bool autoFullRes = true;

    // v2 temporal / debug controls.
    bool temporalEnabled = true;
    int temporalBlendIndex = 1;
    float temporalBlend = kTemporalBlends[1];
    int debugView = 0;
    bool historyReset = true;

    float sceneTime = 0.0f;
    char infoLine[320] = {};
    char statusLine[320] = {};
};

void applyTimePreset(AppState& state, int index) {
    if (index < 0 || index >= kTimePresetCount) {
        return;
    }
    const TimePreset& preset = kTimePresets[index];
    state.sunElevation = preset.sunElevation;
    state.sunAzimuth = preset.sunAzimuth;
    state.exposure = preset.exposure;
    state.coverage = preset.coverage;
    state.density = preset.density;
    state.erosion = preset.erosion;
    state.cloudPresetIndex = std::clamp(preset.cloudPreset, 0, kCloudTypeCount - 1);
    state.timePresetIndex = index;
}

void applyAltitudePreset(AppState& state, int index, bool instant) {
    if (index < 0 || index >= kAltitudePresetCount) {
        return;
    }
    const AltitudePreset& preset = kAltitudePresets[index];
    state.targetAltitude = preset.altitude;
    state.pitch = preset.pitch;
    state.altitudePresetIndex = index;
    if (instant) {
        state.altitude = preset.altitude;
    }
}

void resetScene(AppState& state) {
    state.posX = -996.0f;
    state.posZ = 7305.0f;
    state.yaw = 0.35f;
    state.fovDeg = 62.0f;
    state.autoCruise = false;
    state.qualityIndex = kDefaultQuality;
    state.autoFullRes = true;
    state.historyReset = true;
    applyAltitudePreset(state, 0, true);
    applyTimePreset(state, 0);
}

fw::Vec3 sunDirection(float elevation, float azimuth) {
    const float cosElevation = std::cos(elevation);
    return {cosElevation * std::sin(azimuth), std::sin(elevation), cosElevation * std::cos(azimuth)};
}

const char* timePresetName(const AppState& state) {
    return state.timePresetIndex >= 0 ? kTimePresets[state.timePresetIndex].name : "自定义";
}

const CloudTypePreset& currentCloudPreset(const AppState& state) {
    return kCloudTypePresets[std::clamp(state.cloudPresetIndex, 0, kCloudTypeCount - 1)];
}

void resetWeatherSimulation(AppState& state) {
    if (!state.weather) {
        return;
    }
    state.weather->reset(currentCloudPreset(state).regime, kWeatherSeed);
    state.weather->writeRgba(state.weatherPixels.data());
    state.weatherTickAccum = 0.0f;
}

void uploadWeatherTexture(AppState& state) {
    if (state.activeWeatherTexture != 0 && state.api != nullptr && state.api->updateDynamicTexture2D != nullptr) {
        state.api->updateDynamicTexture2D(state.api->user, state.activeWeatherTexture, state.weatherPixels.data());
    }
}

const char* debugViewName(int debugView) {
    switch (debugView) {
        case 1:
            return "历史接受掩码";
        case 2:
            return "距离键";
        default:
            return "关闭";
    }
}

void updateHudLines(AppState& state, uint32_t halfRes) {
    (void)halfRes;
    const Quality& quality = kQualityLevels[state.qualityIndex];
    const CloudTypePreset& cloud = currentCloudPreset(state);
    const float simCoverage = state.weather ? state.weather->stats().cloudFraction * 100.0f : 0.0f;
    std::snprintf(state.infoLine, sizeof(state.infoLine),
                  "海拔 %.0f m · 云层 %.1f–%.1f km · 云量倍率 %.2f · 曝光 %.2f · 画质 %s（%d×%d 步）· 视野 %.0f°",
                  state.altitude, cloud.baseAltitude * 0.001f, cloud.topAltitude * 0.001f, state.coverage,
                  state.exposure, quality.name, static_cast<int>(quality.steps), static_cast<int>(quality.lightSteps),
                  state.fovDeg);
    char temporalText[96];
    if (state.temporalEnabled) {
        std::snprintf(temporalText, sizeof(temporalText), "时域 开（新样本权重 %.2f）", state.temporalBlend);
    } else {
        std::snprintf(temporalText, sizeof(temporalText), "时域 关");
    }
    std::snprintf(state.statusLine, sizeof(state.statusLine),
                  "天气 %s · 太阳 仰角 %.0f° / 方位 %.0f° · 云型 %s（模拟覆盖 %.0f%%）· "
                  "v2 半分辨率时间累积 · %s · 调试 %s",
                  timePresetName(state), state.sunElevation * 180.0f / kPi, state.sunAzimuth * 180.0f / kPi,
                  cloud.name, simCoverage, temporalText, debugViewName(state.debugView));
}

}  // namespace

FW_APP_EXPORT const fw::AppInfo* fwAppInfo() {
    static const fw::AppInfo info = {"RDR2-Style Volumetric Clouds v2", FW_APP_ABI_VERSION};
    return &info;
}

FW_APP_EXPORT bool fwAppInit(const fw::EngineApi* api, void** outState) {
    if (api == nullptr || outState == nullptr || api->abiVersion != FW_APP_ABI_VERSION) {
        return false;
    }
    auto state = std::make_unique<AppState>();
    state->api = api;

    // Volumes are loaded with the repeat sampler (no CLAMP flag) so the
    // tileable 3D noise wraps seamlessly.
    state->shapeVolume = api->loadTexture(api->user, "rdr2_clouds/shape_noise.v4d", fw::TEXTURE_VOLUME);
    state->detailVolume = api->loadTexture(api->user, "rdr2_clouds/detail_noise.v4d", fw::TEXTURE_VOLUME);
    state->atmosphereLutTexture =
        api->loadTexture(api->user, "rdr2_clouds/atmosphere_lut.h2d", fw::TEXTURE_CLAMP);
    if (state->shapeVolume == 0 || state->shapeVolume == FW_INVALID_TEXTURE ||
        state->detailVolume == 0 || state->detailVolume == FW_INVALID_TEXTURE ||
        state->atmosphereLutTexture == 0 || state->atmosphereLutTexture == FW_INVALID_TEXTURE ||
        api->createDynamicTexture2D == nullptr || api->updateDynamicTexture2D == nullptr) {
        if (api->logMessage != nullptr) {
            api->logMessage(api->user, fw::LogLevel::Error, "rdr2_clouds_v2: failed to load cloud noise assets or dynamic texture API.");
        }
        return false;
    }

    resetScene(*state);

    // Optional debug overrides for capture scripts / smoke tests.
    if (const char* v = std::getenv("RC_ALT")) {
        applyAltitudePreset(*state, std::clamp(std::atoi(v), 0, kAltitudePresetCount - 1), true);
    }
    if (const char* v = std::getenv("RC_ALTM")) {
        state->altitude = static_cast<float>(std::atof(v));
        state->targetAltitude = state->altitude;
    }
    if (const char* v = std::getenv("RC_TIME")) {
        applyTimePreset(*state, std::clamp(std::atoi(v), 0, kTimePresetCount - 1));
    }
    if (const char* v = std::getenv("RC_CLOUD")) {
        state->cloudPresetIndex = std::clamp(std::atoi(v), 0, kCloudTypeCount - 1);
    }
    if (const char* v = std::getenv("RC_YAW")) state->yaw = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("RC_PITCH")) state->pitch = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("RC_FOV")) state->fovDeg = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("RC_COVER")) state->coverage = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("RC_EROSION")) state->erosion = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("RC_QUAL")) state->qualityIndex = std::clamp(std::atoi(v), 0, kQualityCount - 1);
    if (const char* v = std::getenv("RC_EXPO")) state->exposure = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("RC_SUNEL")) {
        state->sunElevation = static_cast<float>(std::atof(v));
        state->timePresetIndex = -1;
    }
    if (const char* v = std::getenv("RC_SUNAZ")) {
        state->sunAzimuth = static_cast<float>(std::atof(v));
        state->timePresetIndex = -1;
    }
    if (const char* v = std::getenv("RC_POSX")) state->posX = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("RC_POSZ")) state->posZ = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("RC_PSTEPS")) state->primaryStepsOverride = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("RC_LSTEPS")) state->lightStepsOverride = static_cast<float>(std::atof(v));
    if (const char* v = std::getenv("RC_HALF")) {
        state->halfResOverride = static_cast<int>(std::atoi(v)) != 0 ? 1 : 0;
    }
    if (const char* v = std::getenv("RC_TEMPORAL")) {
        state->temporalEnabled = std::atoi(v) != 0;
        state->historyReset = true;
    }
    if (const char* v = std::getenv("RC_BLEND")) {
        state->temporalBlend = std::clamp(static_cast<float>(std::atof(v)), 0.01f, 1.0f);
    }
    if (const char* v = std::getenv("RC_DEBUG")) {
        state->debugView = std::clamp(std::atoi(v), 0, 2);
    }

    // Build the initial simulated weather map and create two ping-pong
    // dynamic RGBA8 2D textures (scene-set binding 4) so CPU simulation updates
    // can alternate targets without read/write hazards.
    state->weather = std::make_unique<WeatherSimulation>();
    state->weatherPixels.resize(WeatherSimulation::kBufferBytes);
    resetWeatherSimulation(*state);
    const uint32_t grid = static_cast<uint32_t>(WeatherSimulation::kGridSize);
    state->weatherTextures[0] =
        api->createDynamicTexture2D(api->user, grid, grid, state->weatherPixels.data());
    state->weatherTextures[1] =
        api->createDynamicTexture2D(api->user, grid, grid, state->weatherPixels.data());
    if (state->weatherTextures[0] == 0 || state->weatherTextures[0] == FW_INVALID_TEXTURE ||
        state->weatherTextures[1] == 0 || state->weatherTextures[1] == FW_INVALID_TEXTURE) {
        if (api->logMessage != nullptr) {
            api->logMessage(api->user, fw::LogLevel::Error, "rdr2_clouds_v2: failed to create dynamic weather textures.");
        }
        return false;
    }
    state->weatherSlot = 0;
    state->activeWeatherTexture = state->weatherTextures[0];

    const uint32_t initialHalfRes =
        state->halfResOverride >= 0 ? static_cast<uint32_t>(state->halfResOverride)
                                    : (state->altitude > 6500.0f ? 1u : 0u);
    updateHudLines(*state, initialHalfRes);

    if (api->setWindowTitle != nullptr) {
        api->setWindowTitle(api->user, "RDR2 风格体积云 v2 · 时域重投影/半分辨率累积 · 物理大气（EGSR 2020 / SIGGRAPH 2019）");
    }
    if (api->logMessage != nullptr) {
        const CloudTypePreset& cloud = currentCloudPreset(*state);
        char message[480];
        std::snprintf(message, sizeof(message),
                      "RDR2-style clouds v2 initialized: shape volume %u, detail volume %u, dynamic weather %u/%u (%ux%u), "
                      "atmosphere LUT %u; preset '%s' layer %.0f-%.0f m, sim coverage %.1f%%, temporal %s blend %.2f.",
                      state->shapeVolume, state->detailVolume, state->weatherTextures[0], state->weatherTextures[1],
                      grid, grid, state->atmosphereLutTexture, cloud.name, cloud.baseAltitude, cloud.topAltitude,
                      state->weather->stats().cloudFraction * 100.0f, state->temporalEnabled ? "on" : "off",
                      state->temporalBlend);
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
    state->sceneTime += dt;
    const fw::Input& input = info->input;

    // --- Altitude presets (1-5), time presets (T), cloud types (C) ----------
    bool weatherDirty = false;
    for (int i = 0; i < kAltitudePresetCount; ++i) {
        if (input.keyPressed['1' + i] != 0) {
            applyAltitudePreset(*state, i, false);
            state->historyReset = true;  // camera cut: drop temporal history
        }
    }
    if (input.keyPressed['T'] != 0) {
        applyTimePreset(*state, (state->timePresetIndex + 1 + kTimePresetCount) % kTimePresetCount);
        resetWeatherSimulation(*state);
        uploadWeatherTexture(*state);
        weatherDirty = true;
        state->historyReset = true;
    }
    if (input.keyPressed['C'] != 0) {
        state->cloudPresetIndex = (state->cloudPresetIndex + 1) % kCloudTypeCount;
        resetWeatherSimulation(*state);
        uploadWeatherTexture(*state);
        weatherDirty = true;
        state->historyReset = true;
    }
    if (input.keyPressed['V'] != 0) {
        state->qualityIndex = (state->qualityIndex + 1) % kQualityCount;
        state->historyReset = true;
    }
    if (input.keyPressed['B'] != 0) {  // toggle temporal accumulation
        state->temporalEnabled = !state->temporalEnabled;
        state->historyReset = true;
    }
    if (input.keyPressed['M'] != 0) {  // cycle new-sample blend weight
        state->temporalBlendIndex = (state->temporalBlendIndex + 1) % kTemporalBlendCount;
        state->temporalBlend = kTemporalBlends[state->temporalBlendIndex];
    }
    if (input.keyPressed['G'] != 0) {  // cycle debug view: off / history mask / distance key
        state->debugView = (state->debugView + 1) % 3;
    }
    if (input.keyPressed['O'] != 0) {
        state->autoCruise = !state->autoCruise;
    }
    if (input.keyPressed['R'] != 0) {
        resetScene(*state);
        resetWeatherSimulation(*state);
        uploadWeatherTexture(*state);
        weatherDirty = true;
    }
    if (input.keyPressed[VK_OEM_4] != 0) {  // [
        state->exposure = std::clamp(state->exposure - 0.10f, 0.40f, 2.20f);
    }
    if (input.keyPressed[VK_OEM_6] != 0) {  // ]
        state->exposure = std::clamp(state->exposure + 0.10f, 0.40f, 2.20f);
    }
    if (input.keyPressed[VK_OEM_MINUS] != 0) {  // -
        state->coverage = std::clamp(state->coverage - 0.10f, 0.20f, 2.20f);
    }
    if (input.keyPressed[VK_OEM_PLUS] != 0) {  // =
        state->coverage = std::clamp(state->coverage + 0.10f, 0.20f, 2.20f);
    }

    // Arrow keys steer the sun.
    const int sunDelta = (input.keys[VK_UP] != 0 ? 1 : 0) - (input.keys[VK_DOWN] != 0 ? 1 : 0);
    const int azimuthDelta = (input.keys[VK_RIGHT] != 0 ? 1 : 0) - (input.keys[VK_LEFT] != 0 ? 1 : 0);
    if (sunDelta != 0) {
        state->sunElevation = std::clamp(state->sunElevation + static_cast<float>(sunDelta) * dt * 0.30f, 0.03f, 1.35f);
        state->timePresetIndex = -1;
    }
    if (azimuthDelta != 0) {
        state->sunAzimuth += static_cast<float>(azimuthDelta) * dt * 0.35f;
        state->timePresetIndex = -1;
    }

    // --- Look / zoom ----------------------------------------------------------
    if (input.mouseButtons[0] != 0) {
        if (!state->dragging) {
            state->dragging = true;
            state->lastMouseX = input.mouseX;
            state->lastMouseY = input.mouseY;
        }
        state->yaw -= (input.mouseX - state->lastMouseX) * 0.0022f;
        state->pitch = std::clamp(state->pitch - (input.mouseY - state->lastMouseY) * 0.0022f, -1.25f, 1.35f);
        state->lastMouseX = input.mouseX;
        state->lastMouseY = input.mouseY;
    } else {
        state->dragging = false;
    }
    if (input.scrollDelta != 0.0f) {
        state->fovDeg = std::clamp(state->fovDeg - input.scrollDelta * 2.5f, kMinFov, kMaxFov);
    }

    // --- Flight: WASD horizontal, Q/E altitude, Shift boost, auto cruise ----
    const float forwardX = std::sin(state->yaw);
    const float forwardZ = std::cos(state->yaw);
    const float rightX = -std::cos(state->yaw);
    const float rightZ = std::sin(state->yaw);
    const bool boost = input.keys[VK_SHIFT] != 0;
    const float moveSpeed = (boost ? 900.0f : 220.0f) * dt;
    float moveX = 0.0f;
    float moveZ = 0.0f;
    if (input.keys['W'] != 0) {
        moveX += forwardX * moveSpeed;
        moveZ += forwardZ * moveSpeed;
    }
    if (input.keys['S'] != 0) {
        moveX -= forwardX * moveSpeed;
        moveZ -= forwardZ * moveSpeed;
    }
    if (input.keys['D'] != 0) {
        moveX += rightX * moveSpeed;
        moveZ += rightZ * moveSpeed;
    }
    if (input.keys['A'] != 0) {
        moveX -= rightX * moveSpeed;
        moveZ -= rightZ * moveSpeed;
    }
    state->posX += moveX;
    state->posZ += moveZ;

    const float altitudeSpeed = (boost ? 2600.0f : 750.0f) * dt;
    if (input.keys['Q'] != 0) {
        state->targetAltitude = std::clamp(state->targetAltitude - altitudeSpeed, kMinAltitude, kMaxAltitude);
        state->altitudePresetIndex = -1;
    }
    if (input.keys['E'] != 0) {
        state->targetAltitude = std::clamp(state->targetAltitude + altitudeSpeed, kMinAltitude, kMaxAltitude);
        state->altitudePresetIndex = -1;
    }
    if (state->autoCruise && !state->dragging) {
        state->posX += forwardX * 36.0f * dt;
        state->posZ += forwardZ * 36.0f * dt;
        state->yaw += std::sin(state->sceneTime * 0.06f) * 0.03f * dt;
    }
    // Smooth cinematic altitude transitions after presets / Q,E input.
    state->altitude += (state->targetAltitude - state->altitude) * std::min(1.0f, dt * 3.2f);

    // --- CPU two-layer weather simulation tick --------------------------------
    // Advances at 10 Hz with the pressure-gradient / convergence / condensation
    // feedback and alternates between the two dynamic weather textures.
    if (!weatherDirty && state->weather) {
        state->weatherTickAccum += dt;
        if (state->weatherTickAccum >= kWeatherTickSeconds) {
            state->weatherTickAccum = std::max(state->weatherTickAccum - kWeatherTickSeconds, 0.0f);
            state->weather->step();
            state->weather->writeRgba(state->weatherPixels.data());
            state->weatherSlot ^= 1;
            state->activeWeatherTexture = state->weatherTextures[state->weatherSlot];
            uploadWeatherTexture(*state);
        }
    }

    // v2 always renders the raw cloud target at half resolution into the
    // temporal accumulation path, then composites full resolution with the
    // depth-aware Catmull-Rom filter.
    const uint32_t activeHalfRes = 1u;

    // --- Camera matrices -------------------------------------------------------
    const fw::Vec3 camPos = {state->posX, state->altitude, state->posZ};
    const float cosPitch = std::cos(state->pitch);
    const fw::Vec3 forward = {std::sin(state->yaw) * cosPitch, std::sin(state->pitch), std::cos(state->yaw) * cosPitch};
    const fw::Vec3 center = camPos + forward;
    const fw::Mat4 view = fw::lookAt(camPos, center, {0.0f, 1.0f, 0.0f});
    const float aspect = info->height > 0 ? static_cast<float>(info->width) / static_cast<float>(info->height) : 1.0f;
    const fw::Mat4 projection = fw::perspective(fw::radians(state->fovDeg), aspect, kNearPlane, kFarPlane);
    const fw::Mat4 viewProj = projection * view;

    const fw::Vec3 sun = sunDirection(state->sunElevation, state->sunAzimuth);
    const Quality& quality = kQualityLevels[state->qualityIndex];
    updateHudLines(*state, activeHalfRes);

    // --- Frame output: single RDR2-style cloud + atmosphere pass --------------
    output->meshCount = 0;
    output->labelCount = 0;
    output->overlayCount = 0;
    output->clearColor[0] = 0.10f;
    output->clearColor[1] = 0.22f;
    output->clearColor[2] = 0.48f;
    output->clearColor[3] = 1.0f;
    output->skyTextureId = state->shapeVolume;
    output->volumeAuxTextureId = state->detailVolume;
    std::memcpy(output->viewProj, viewProj.data(), sizeof(output->viewProj));
    output->cameraPosition[0] = camPos.x;
    output->cameraPosition[1] = camPos.y;
    output->cameraPosition[2] = camPos.z;
    output->time = state->sceneTime;

    output->lightPosition[0] = camPos.x + sun.x * 500000.0f;
    output->lightPosition[1] = camPos.y + sun.y * 500000.0f;
    output->lightPosition[2] = camPos.z + sun.z * 500000.0f;
    output->lightIntensity = 1.0f;
    output->lightColor[0] = 1.0f;
    output->lightColor[1] = 1.0f;
    output->lightColor[2] = 1.0f;
    output->exposure = state->exposure;

    const CloudTypePreset& cloud = currentCloudPreset(*state);
    output->weatherTextureId = state->activeWeatherTexture;
    output->cloud.enabled = 1u;
    output->cloud.variant = 2u;  // rdr2_clouds_v2.frag + temporal + composite
    output->cloud.halfRes = activeHalfRes;
    output->cloud.atmosphereLutTextureId = state->atmosphereLutTexture;
    output->cloud.coverage = state->coverage;
    output->cloud.density = state->density * cloud.densityScale;
    output->cloud.baseAltitude = cloud.baseAltitude;
    output->cloud.topAltitude = cloud.topAltitude;
    output->cloud.wind = 1.0f;
    output->cloud.noiseScale = kWeatherScale;
    output->cloud.detail = state->erosion * cloud.erosionScale;
    output->cloud.silver = 1.0f;
    output->cloud.steps = state->primaryStepsOverride > 0.0f ? state->primaryStepsOverride : quality.steps;
    output->cloud.lightSteps = state->lightStepsOverride > 0.0f ? state->lightStepsOverride : quality.lightSteps;
    output->cloud.temporalEnabled = state->temporalEnabled ? 1u : 0u;
    output->cloud.historyReset = state->historyReset ? 1u : 0u;
    output->cloud.temporalBlend = state->temporalBlend;
    output->cloud.debugView = static_cast<uint32_t>(state->debugView);
    state->historyReset = false;

    // --- HUD -------------------------------------------------------------------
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

    const char* titleText = "RDR2 体积云 v2 · 时域重投影/半分辨率累积 · 物理大气（EGSR 2020 / SIGGRAPH 2019）";
    addOverlay(titleText, 0.0265f, 0.0300f, 25.0f, 0.01f, 0.02f, 0.03f, 0.82f);
    addOverlay(titleText, 0.0250f, 0.0280f, 25.0f, 1.0f, 0.92f, 0.70f, 1.0f);

    addOverlay(state->infoLine, 0.0265f, 0.0840f, 15.0f, 0.01f, 0.02f, 0.03f, 0.82f);
    addOverlay(state->infoLine, 0.0250f, 0.0820f, 15.0f, 1.0f, 1.0f, 1.0f, 1.0f);

    addOverlay(state->statusLine, 0.0265f, 0.1180f, 12.5f, 0.01f, 0.02f, 0.03f, 0.82f);
    addOverlay(state->statusLine, 0.0250f, 0.1160f, 12.5f, 0.86f, 0.93f, 1.0f, 0.95f);

    const char* controlsText =
        "1-5 海拔 地面/云底/云中/云顶/高空 · Q/E 升降 · WASD 平移 · Shift 加速 · 拖拽 视角 · 滚轮 视野 · "
        "C 云型 · T 时间/天气 · 方向键 太阳 · [ ] 曝光 · -/= 云量 · V 画质 · B 时域 · M 时域权重 · G 调试视图 · "
        "O 自动巡航 · R 重置";
    addOverlay(controlsText, 0.0266f, 0.9270f, 11.5f, 0.01f, 0.02f, 0.03f, 0.82f);
    addOverlay(controlsText, 0.0250f, 0.9250f, 11.5f, 0.92f, 0.95f, 0.98f, 0.95f);

    const char* creditText =
        "Sky/Atmosphere: A Scalable and Production Ready Sky and Atmosphere Rendering Technique (S. Hillaire, EGSR 2020) · "
        "Clouds: SIGGRAPH 2019 (F. Bauer) · v2 时域重投影 + 半分辨率历史累积 + 深度感知 Catmull-Rom 合成";
    addOverlay(creditText, 0.0266f, 0.9570f, 10.5f, 0.01f, 0.02f, 0.03f, 0.82f);
    addOverlay(creditText, 0.0250f, 0.9550f, 10.5f, 0.80f, 0.87f, 0.93f, 0.95f);
}

FW_APP_EXPORT void fwAppShutdown(void* opaqueState) {
    auto* state = static_cast<AppState*>(opaqueState);
    if (state != nullptr) {
        if (state->api != nullptr && state->api->logMessage != nullptr) {
            state->api->logMessage(state->api->user, fw::LogLevel::Info, "RDR2-style clouds v2 shutting down.");
        }
        delete state;
    }
}
