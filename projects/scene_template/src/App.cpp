#include "framework/AppApi.h"
#include "framework/Math.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {

struct AppState {
    const fw::EngineApi* api = nullptr;
    std::vector<fw::Vertex> vertices;
    std::vector<uint32_t> indices;
    uint32_t earthTexture = 0;
    uint32_t skyTexture = 0;

    float time = 0.0f;
    bool paused = false;
    float yaw = 0.65f;
    float pitch = 0.32f;
    float distance = 4.6f;
    bool dragging = false;
    float lastMouseX = 0.0f;
    float lastMouseY = 0.0f;
};

void addFace(std::vector<fw::Vertex>& vertices, std::vector<uint32_t>& indices, const fw::Vec3& normal,
             const fw::Vec3& a, const fw::Vec3& b, const fw::Vec3& c, const fw::Vec3& d) {
    const uint32_t base = static_cast<uint32_t>(vertices.size());
    const fw::Vec3 corners[4] = {a, b, c, d};
    const float uv[4][2] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}};
    for (int i = 0; i < 4; ++i) {
        fw::Vertex vertex;
        vertex.position[0] = corners[i].x;
        vertex.position[1] = corners[i].y;
        vertex.position[2] = corners[i].z;
        vertex.normal[0] = normal.x;
        vertex.normal[1] = normal.y;
        vertex.normal[2] = normal.z;
        vertex.color[0] = 1.0f;
        vertex.color[1] = 1.0f;
        vertex.color[2] = 1.0f;
        vertex.uv[0] = uv[i][0];
        vertex.uv[1] = uv[i][1];
        vertices.push_back(vertex);
    }
    indices.insert(indices.end(), {base + 0, base + 1, base + 2, base + 0, base + 2, base + 3});
}

void buildCube(std::vector<fw::Vertex>& vertices, std::vector<uint32_t>& indices) {
    constexpr float s = 0.75f;
    addFace(vertices, indices, {1, 0, 0}, {s, -s, -s}, {s, s, -s}, {s, s, s}, {s, -s, s});
    addFace(vertices, indices, {-1, 0, 0}, {-s, -s, s}, {-s, s, s}, {-s, s, -s}, {-s, -s, -s});
    addFace(vertices, indices, {0, 1, 0}, {-s, s, -s}, {-s, s, s}, {s, s, s}, {s, s, -s});
    addFace(vertices, indices, {0, -1, 0}, {-s, -s, s}, {-s, -s, -s}, {s, -s, -s}, {s, -s, s});
    addFace(vertices, indices, {0, 0, 1}, {-s, -s, s}, {s, -s, s}, {s, s, s}, {-s, s, s});
    addFace(vertices, indices, {0, 0, -1}, {s, -s, -s}, {-s, -s, -s}, {-s, s, -s}, {s, s, -s});
}

void logInfo(const AppState& state, const char* message) {
    if (state.api != nullptr && state.api->logMessage != nullptr) {
        state.api->logMessage(state.api->user, fw::LogLevel::Info, message);
    }
}

}  // namespace

FW_APP_EXPORT const fw::AppInfo* fwAppInfo() {
    static const fw::AppInfo info = {"Scene Template", FW_APP_ABI_VERSION};
    return &info;
}

FW_APP_EXPORT bool fwAppInit(const fw::EngineApi* api, void** outState) {
    if (api == nullptr || outState == nullptr || api->abiVersion != FW_APP_ABI_VERSION) {
        return false;
    }

    auto state = std::make_unique<AppState>();
    state->api = api;
    buildCube(state->vertices, state->indices);
    if (api->loadTexture != nullptr) {
        state->earthTexture = api->loadTexture(api->user, "textures/2k_earth_daymap.jpg", fw::TEXTURE_SRGB);
        state->skyTexture = api->loadTexture(api->user, "textures/2k_stars_milky_way.jpg", fw::TEXTURE_SRGB);
    }
    if (api->setWindowTitle != nullptr) {
        api->setWindowTitle(api->user, "Scene Template - project switching demo");
    }
    logInfo(*state, "Scene Template initialized. This is a second hot-reloadable project.");
    *outState = state.release();
    return true;
}

FW_APP_EXPORT void fwAppFrame(void* opaqueState, const fw::FrameInfo* info, fw::FrameOutput* output) {
    auto* state = static_cast<AppState*>(opaqueState);
    if (state == nullptr || info == nullptr || output == nullptr) {
        return;
    }

    if (info->input.keyPressed[VK_SPACE] != 0) {
        state->paused = !state->paused;
    }
    if (!state->paused) {
        state->time += info->deltaTime;
    }

    if (info->input.mouseButtons[0] != 0) {
        if (!state->dragging) {
            state->dragging = true;
            state->lastMouseX = info->input.mouseX;
            state->lastMouseY = info->input.mouseY;
        }
        state->yaw -= (info->input.mouseX - state->lastMouseX) * 0.007f;
        state->pitch = std::clamp(state->pitch + (info->input.mouseY - state->lastMouseY) * 0.007f, 0.05f, 1.4f);
        state->lastMouseX = info->input.mouseX;
        state->lastMouseY = info->input.mouseY;
    } else {
        state->dragging = false;
    }
    if (info->input.scrollDelta != 0.0f) {
        state->distance = std::clamp(state->distance * std::exp(-info->input.scrollDelta * 0.12f), 2.2f, 10.0f);
    }

    const float cosPitch = std::cos(state->pitch);
    const fw::Vec3 eye = {state->distance * cosPitch * std::sin(state->yaw),
                          state->distance * std::sin(state->pitch) + 0.2f,
                          state->distance * cosPitch * std::cos(state->yaw)};
    const fw::Mat4 view = fw::lookAt(eye, {0.0f, 0.2f, 0.0f}, {0.0f, 1.0f, 0.0f});
    const float aspect = info->height > 0 ? static_cast<float>(info->width) / static_cast<float>(info->height) : 1.0f;
    const fw::Mat4 projection = fw::perspective(fw::radians(45.0f), aspect, 0.03f, 100.0f);
    const fw::Mat4 viewProj = projection * view;

    const fw::Mat4 model = fw::translation({0.0f, 0.2f, 0.0f}) * fw::rotationY(state->time * 0.65f) *
                           fw::rotationX(std::sin(state->time * 0.4f) * 0.25f);

    output->meshCount = 0;
    output->labelCount = 0;
    output->overlayCount = 0;
    output->clearColor[0] = 0.004f;
    output->clearColor[1] = 0.006f;
    output->clearColor[2] = 0.012f;
    output->clearColor[3] = 1.0f;
    output->skyTextureId = state->skyTexture;
    output->lightPosition[0] = 3.0f;
    output->lightPosition[1] = 4.0f;
    output->lightPosition[2] = 4.0f;
    output->lightIntensity = 1.0f;
    output->lightColor[0] = 1.0f;
    output->lightColor[1] = 0.95f;
    output->lightColor[2] = 0.88f;
    output->exposure = 1.05f;
    output->ambientColor[0] = 0.012f;
    output->ambientColor[1] = 0.018f;
    output->ambientColor[2] = 0.032f;
    output->time = state->time;
    std::memcpy(output->viewProj, viewProj.data(), sizeof(output->viewProj));
    output->cameraPosition[0] = eye.x;
    output->cameraPosition[1] = eye.y;
    output->cameraPosition[2] = eye.z;

    fw::MeshDraw& mesh = output->meshes[output->meshCount++];
    mesh.vertices = state->vertices.data();
    mesh.vertexCount = static_cast<uint32_t>(state->vertices.size());
    mesh.indices = state->indices.data();
    mesh.indexCount = static_cast<uint32_t>(state->indices.size());
    mesh.textureId = state->earthTexture;
    mesh.materialFlags = 0;
    mesh.baseColor[0] = 1.0f;
    mesh.baseColor[1] = 1.0f;
    mesh.baseColor[2] = 1.0f;
    mesh.baseColor[3] = 1.0f;
    mesh.specular = 0.35f;
    mesh.emissive = 1.0f;
    mesh.roughness = 0.3f;
    std::memcpy(mesh.model, model.data(), sizeof(mesh.model));

    fw::LabelDraw& label = output->labels[output->labelCount++];
    label.text = "Scene Template";
    label.position[0] = 0.0f;
    label.position[1] = 1.55f;
    label.position[2] = 0.0f;
    label.sizePx = 22.0f;
    label.color[0] = 1.0f;
    label.color[1] = 0.82f;
    label.color[2] = 0.45f;
    label.color[3] = 1.0f;

    fw::OverlayText& title = output->overlays[output->overlayCount++];
    title.text = "Scene Template   ·   multi-project hot reload";
    title.x = 0.025f;
    title.y = 0.03f;
    title.sizePx = 24.0f;
    title.color[0] = 1.0f;
    title.color[1] = 0.86f;
    title.color[2] = 0.58f;
    title.color[3] = 1.0f;

    fw::OverlayText& status = output->overlays[output->overlayCount++];
    status.text = state->paused ? "已暂停   Space 继续" : "运行中   Space 暂停";
    status.x = 0.025f;
    status.y = 0.082f;
    status.sizePx = 15.0f;
    status.color[0] = 0.62f;
    status.color[1] = 0.85f;
    status.color[2] = 0.78f;
    status.color[3] = 0.9f;

    fw::OverlayText& controls = output->overlays[output->overlayCount++];
    controls.text = "鼠标拖拽 旋转   滚轮 缩放   Space 暂停";
    controls.x = 0.025f;
    controls.y = 0.92f;
    controls.sizePx = 14.0f;
    controls.color[0] = 0.58f;
    controls.color[1] = 0.66f;
    controls.color[2] = 0.78f;
    controls.color[3] = 0.9f;
}

FW_APP_EXPORT void fwAppShutdown(void* opaqueState) {
    auto* state = static_cast<AppState*>(opaqueState);
    if (state != nullptr) {
        logInfo(*state, "Scene Template shutting down.");
        delete state;
    }
}
