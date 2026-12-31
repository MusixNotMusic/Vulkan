// PBRT Chapter 10 — Ray differentials for specular reflection & transmission.
//
// A single full-screen camera-facing quad runs the MATERIAL_PBR_RAYDIFF_SCENE
// branch in shaders/scene.frag (shaders/raydiff_scene.glsl):
//   * analytic room with a repeating 512x512 pattern texture (dynamic RGBA8,
//     engine-generated mip chain) on walls/floor/ceiling, plus a ceiling light
//     panel;
//   * chrome mirror sphere (delta specular reflection) and dielectric glass
//     sphere (Fresnel reflection + Snell refraction);
//   * ray differentials are carried through mirror reflection and glass
//     transmission and converted into UV gradients for textureGrad mip
//     filtering; mode 1 disables differentials (fixed LOD 0) for comparison;
//     mode 2 visualizes the differential footprint as a mip-LOD heat-map;
//     mode 3 uses the explicit anisotropic filtered lookup rdFilteredTexture()
//     (minor-axis LOD + Gaussian-weighted taps along the major footprint axis).
//
// Keys: 1 = ON, 2 = OFF (LOD 0), 3 = footprint heat-map, 4 = EWA filter,
//       Tab = cycle, R = reset.
// Debug override: RAYDIFF_MODE=on|off|debug|ewa (or 0/1/2/3).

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
#include <vector>

namespace {

constexpr float kFovYDeg = 42.0f;
constexpr float kBarFraction = 0.085f;
constexpr int kTextureSize = 512;

struct AppState {
    const fw::EngineApi* api = nullptr;
    uint32_t textureId = 0;

    fw::Vertex quadVertices[4] = {};
    uint32_t quadIndices[6] = {0, 1, 2, 0, 2, 3};
    fw::Vertex barVertices[4] = {};
    uint32_t barIndices[6] = {0, 1, 2, 0, 2, 3};
    fw::Vertex topBarVertices[4] = {};

    int mode = 0;  // 0 = ON (textureGrad), 1 = OFF (LOD 0), 2 = debug, 3 = anisotropic filter
    char titleLine[256] = {};
    char infoLine[512] = {};
};

float fractf(float v) {
    return v - std::floor(v);
}

void buildPatternTexture(std::vector<uint8_t>& pixels) {
    pixels.resize(static_cast<size_t>(kTextureSize) * kTextureSize * 4);
    // Art-deco tile test pattern (linear-ish RGBA8 values, ACES tone mapped by
    // scene.frag): 4x4 macro tiles with diamond centers containing a 4 px
    // checker that minifies strongly in mirror reflections / glass refraction.
    const float palette[4][3] = {
        {0.030f, 0.190f, 0.240f},  // deep teal
        {0.760f, 0.700f, 0.580f},  // warm cream
        {0.780f, 0.200f, 0.090f},  // coral accent
        {0.860f, 0.580f, 0.140f},  // metallic gold accent
    };
    for (int y = 0; y < kTextureSize; ++y) {
        for (int x = 0; x < kTextureSize; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / kTextureSize;
            const float v = (static_cast<float>(y) + 0.5f) / kTextureSize;
            const int cx = std::min(3, static_cast<int>(u * 4.0f));
            const int cy = std::min(3, static_cast<int>(v * 4.0f));
            const float lu = fractf(u * 4.0f);
            const float lv = fractf(v * 4.0f);

            int pi = ((cx + cy) & 1) != 0 ? 1 : 0;
            if (((cx * 3 + cy * 5) % 7) == 0) {
                pi = 2;
            } else if (((cx * 5 + cy * 2) % 11) == 0) {
                pi = 3;
            }
            float r = palette[pi][0];
            float g = palette[pi][1];
            float b = palette[pi][2];

            // Subtle inner 4x4 tone checker (32 px sub-cells).
            const int sx = std::min(3, static_cast<int>(lu * 4.0f));
            const int sy = std::min(3, static_cast<int>(lv * 4.0f));
            const float tone = (((sx + sy) & 1) != 0) ? 0.94f : 1.05f;
            r *= tone;
            g *= tone;
            b *= tone;

            // Diamond center with high-frequency 4 px checker (aliases at LOD 0).
            const float diamond = std::abs(lu - 0.5f) + std::abs(lv - 0.5f);
            if (diamond < 0.265f) {
                const int fx = std::min(31, static_cast<int>(lu * 32.0f));
                const int fy = std::min(31, static_cast<int>(lv * 32.0f));
                if (((fx + fy) & 1) == 0) {
                    r = 0.93f; g = 0.89f; b = 0.79f;
                } else {
                    r = 0.022f; g = 0.035f; b = 0.060f;
                }
            }
            if (std::abs(diamond - 0.295f) < 0.022f) {
                r = 0.90f; g = 0.67f; b = 0.24f;
            }
            if (std::abs(diamond - 0.350f) < 0.014f) {
                r = 0.020f; g = 0.032f; b = 0.055f;
            }
            // Small corner squares.
            const bool corner = (std::min(lu, 1.0f - lu) < 0.10f) && (std::min(lv, 1.0f - lv) < 0.10f);
            if (corner) {
                r = (pi == 0) ? 0.84f : 0.035f;
                g = (pi == 0) ? 0.61f : 0.22f;
                b = (pi == 0) ? 0.20f : 0.28f;
            }

            // Dark frame border around each macro tile (seamless at edges).
            const float edge = std::min(std::min(lu, 1.0f - lu), std::min(lv, 1.0f - lv));
            if (edge < 0.042f) {
                r = 0.018f; g = 0.027f; b = 0.046f;
            }

            uint8_t* dst = &pixels[(static_cast<size_t>(y) * kTextureSize + x) * 4];
            dst[0] = static_cast<uint8_t>(std::clamp(r, 0.0f, 1.0f) * 255.0f + 0.5f);
            dst[1] = static_cast<uint8_t>(std::clamp(g, 0.0f, 1.0f) * 255.0f + 0.5f);
            dst[2] = static_cast<uint8_t>(std::clamp(b, 0.0f, 1.0f) * 255.0f + 0.5f);
            dst[3] = 255;
        }
    }
}

void updateHudText(AppState& state) {
    std::snprintf(state.titleLine, sizeof(state.titleLine),
                  "PBRT 第10章 · 镜面反射与透射的射线微分（Ray Differentials）");
    if (state.mode == 0) {
        std::snprintf(state.infoLine, sizeof(state.infoLine),
                      "模式 ON：反射 R' + 透射 T' 微分传递 → textureGrad mip 过滤（硬件各向同性 LOD）");
    } else if (state.mode == 1) {
        std::snprintf(state.infoLine, sizeof(state.infoLine),
                      "模式 OFF：固定 LOD 0 采样 → 镜面反射/玻璃折射与远处墙面出现纹理锯齿与摩尔纹");
    } else if (state.mode == 2) {
        std::snprintf(state.infoLine, sizeof(state.infoLine),
                      "模式 Footprint Debug：按射线微分 × 512 纹理尺寸计算每像素 mip LOD 热力图（蓝 0 → 红 6+）");
    } else {
        std::snprintf(state.infoLine, sizeof(state.infoLine),
                      "模式 EWA 筛选纹理：rdFilteredTexture() 短轴定 LOD + 长轴 8-tap 高斯加权 → 各向异性清晰度提升");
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
    static const fw::AppInfo info = {"Ray Differentials (PBRT Ch.10)", FW_APP_ABI_VERSION};
    return &info;
}

FW_APP_EXPORT bool fwAppInit(const fw::EngineApi* api, void** outState) {
    if (api == nullptr || outState == nullptr || api->abiVersion != FW_APP_ABI_VERSION) {
        return false;
    }
    if (api->createDynamicTexture2D == nullptr) {
        if (api->logMessage != nullptr) {
            api->logMessage(api->user, fw::LogLevel::Error,
                            "Ray differentials: createDynamicTexture2D API unavailable.");
        }
        return false;
    }

    auto state = std::make_unique<AppState>();
    state->api = api;

    std::vector<uint8_t> pixels;
    buildPatternTexture(pixels);
    state->textureId =
        api->createDynamicTexture2D(api->user, static_cast<uint32_t>(kTextureSize),
                                    static_cast<uint32_t>(kTextureSize), pixels.data());
    if (state->textureId == 0 || state->textureId == FW_INVALID_TEXTURE) {
        if (api->logMessage != nullptr) {
            api->logMessage(api->user, fw::LogLevel::Error,
                            "Ray differentials: failed to create pattern texture.");
        }
        return false;
    }

    if (const char* v = std::getenv("RAYDIFF_MODE")) {
        if (std::strcmp(v, "on") == 0 || std::strcmp(v, "0") == 0) {
            state->mode = 0;
        } else if (std::strcmp(v, "off") == 0 || std::strcmp(v, "1") == 0) {
            state->mode = 1;
        } else if (std::strcmp(v, "debug") == 0 || std::strcmp(v, "2") == 0) {
            state->mode = 2;
        } else if (std::strcmp(v, "ewa") == 0 || std::strcmp(v, "aniso") == 0 || std::strcmp(v, "3") == 0) {
            state->mode = 3;
        }
    }
    updateHudText(*state);

    if (api->setWindowTitle != nullptr) {
        api->setWindowTitle(api->user, "PBRT Ch.10 Ray Differentials — Specular Reflection & Transmission");
    }
    if (api->logMessage != nullptr) {
        char message[320];
        std::snprintf(message, sizeof(message),
                      "Ray differentials initialized: mode %d, 512x512 pattern texture (mips) id %u.",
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

    const fw::Vec3 eye = {0.0f, 1.02f, 2.30f};
    const fw::Vec3 target = {0.0f, 0.88f, -0.65f};
    const fw::Vec3 forward = fw::normalize(target - eye);
    const fw::Vec3 right = fw::normalize(fw::cross(forward, {0.0f, 1.0f, 0.0f}));
    const fw::Vec3 up = fw::cross(right, forward);

    const fw::Mat4 view = fw::lookAt(eye, target, {0.0f, 1.0f, 0.0f});
    const fw::Mat4 projection = fw::perspective(fw::radians(kFovYDeg), aspect, 0.05f, 20.0f);
    const fw::Mat4 viewProj = projection * view;

    buildCameraQuad(state->quadVertices, eye, forward, right, up, 1.0f, aspect, -1.0f, 1.0f);
    buildCameraQuad(state->barVertices, eye, forward, right, up, 0.6f, aspect,
                    -1.0f, -1.0f + 2.0f * kBarFraction);
    buildCameraQuad(state->topBarVertices, eye, forward, right, up, 0.6f, aspect,
                    1.0f - 2.0f * 0.095f, 1.0f);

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
        quad.materialFlags = fw::MATERIAL_PBR | fw::MATERIAL_PBR_RAYDIFF_SCENE;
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
        topBar.baseColor[3] = 0.86f;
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

    addOverlay(state->titleLine, 0.018f, 0.018f, 19.0f, 1.0f, 0.92f, 0.72f, 1.0f);
    addOverlay("MIRROR dR + GLASS Fresnel dR/Snell dT  →  textureGrad / rdFilteredTexture anisotropic mip footprint",
               0.018f, 0.056f, 10.5f, 0.86f, 0.92f, 1.0f, 0.94f);

    addOverlay(state->infoLine, 0.012f, 0.9250f, 11.5f, 0.93f, 0.96f, 1.0f, 0.98f);
    addOverlay("1 textureGrad ON · 2 OFF（LOD 0）· 3 Footprint 热力图 · 4 EWA 筛选纹理 · Tab 切换 · R 重置",
               0.012f, 0.9570f, 10.5f, 0.74f, 0.84f, 0.96f, 0.96f);
}

FW_APP_EXPORT void fwAppShutdown(void* opaqueState) {
    auto* state = static_cast<AppState*>(opaqueState);
    if (state != nullptr) {
        if (state->api != nullptr && state->api->logMessage != nullptr) {
            state->api->logMessage(state->api->user, fw::LogLevel::Info, "Ray differentials scene shutting down.");
        }
        delete state;
    }
}
