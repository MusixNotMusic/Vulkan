#include "framework/AppApi.h"
#include "framework/Math.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace {

constexpr float kExtent = 80.0f;
constexpr int kGridCells = 200;
constexpr float kWaterLevel = -0.15f;

struct TreeInstance {
    fw::Vec3 position;
    float scale = 1.0f;
    float colorJitter = 0.0f;
    bool pine = true;
};

struct AppState {
    const fw::EngineApi* api = nullptr;

    std::vector<fw::Vertex> terrainVertices;
    std::vector<uint32_t> terrainIndices;
    std::vector<fw::Vertex> treeVertices;
    std::vector<uint32_t> treeIndices;
    std::vector<fw::Vertex> waterVertices;
    std::vector<uint32_t> waterIndices;
    std::vector<TreeInstance> trees;

    uint32_t terrainTexture = 0;
    uint32_t skyTexture = 0;

    fw::Vec3 peakPosition = {};
    float peakHeight = 0.0f;
    std::string peakLabel;
    std::string infoLine;

    fw::Vec3 target = {0.0f, 6.0f, 0.0f};
    float yaw = 0.82f;
    float pitch = 0.24f;
    float distance = 135.0f;
    bool dragging = false;
    float lastMouseX = 0.0f;
    float lastMouseY = 0.0f;
    bool autoOrbit = false;
    // Recreated on project hot reload; the camera returns to the framing below.
    float time = 0.0f;
};

float hash01(int x, int z) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(z) * 668265263u + 0x9e3779b9u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return static_cast<float>(h & 0x00ffffffu) / 16777215.0f;
}

float valueNoise(float x, float z) {
    const int ix = static_cast<int>(std::floor(x));
    const int iz = static_cast<int>(std::floor(z));
    const float fx = x - static_cast<float>(ix);
    const float fz = z - static_cast<float>(iz);
    const float u = fx * fx * (3.0f - 2.0f * fx);
    const float v = fz * fz * (3.0f - 2.0f * fz);

    const float a = hash01(ix, iz);
    const float b = hash01(ix + 1, iz);
    const float c = hash01(ix, iz + 1);
    const float d = hash01(ix + 1, iz + 1);
    const float top = a + (b - a) * u;
    const float bottom = c + (d - c) * u;
    return top + (bottom - top) * v;
}

float fbm(float x, float z, int octaves) {
    float sum = 0.0f;
    float amplitude = 0.5f;
    float frequency = 1.0f;
    for (int i = 0; i < octaves; ++i) {
        sum += valueNoise(x * frequency, z * frequency) * amplitude;
        frequency *= 2.03f;
        amplitude *= 0.5f;
    }
    return sum;
}

float terrainHeight(float x, float z) {
    const float radius = std::sqrt(x * x + z * z);
    const float edge = std::clamp(radius / 88.0f, 0.0f, 1.0f);
    const float edgeT = std::clamp((edge - 0.62f) / 0.38f, 0.0f, 1.0f);
    float falloff = 1.0f - edgeT * edgeT * (3.0f - 2.0f * edgeT);

    const float base = fbm(x * 0.028f + 5.0f, z * 0.028f - 3.0f, 5);
    const float ridgeNoise = fbm(x * 0.055f - 8.0f, z * 0.055f + 2.0f, 4);
    const float ridge = 1.0f - std::fabs(ridgeNoise * 2.0f - 1.0f);
    const float massifNoise = fbm(x * 0.018f - 2.0f, z * 0.018f + 7.0f, 3);
    const float massif = 1.0f - std::fabs(massifNoise * 2.0f - 1.0f);
    const float land = base * 20.0f + ridge * 14.0f + massif * 7.0f - 5.0f;
    float height = land * falloff - 9.0f * (1.0f - falloff);

    const float peakDx = x - 10.0f;
    const float peakDz = z + 12.0f;
    height += std::exp(-(peakDx * peakDx + peakDz * peakDz) / (2.0f * 15.0f * 15.0f)) * 10.0f * falloff;
    return height;
}

fw::Vec3 terrainNormal(float x, float z) {
    constexpr float e = 0.55f;
    const float left = terrainHeight(x - e, z);
    const float right = terrainHeight(x + e, z);
    const float down = terrainHeight(x, z - e);
    const float up = terrainHeight(x, z + e);
    return fw::normalize({left - right, 2.0f * e, down - up});
}

fw::Vec3 mixColor(const fw::Vec3& a, const fw::Vec3& b, float t) {
    return a + (b - a) * std::clamp(t, 0.0f, 1.0f);
}

void appendVertex(std::vector<fw::Vertex>& vertices, const fw::Vec3& position, const fw::Vec3& normal,
                  const fw::Vec3& color) {
    fw::Vertex vertex;
    vertex.position[0] = position.x;
    vertex.position[1] = position.y;
    vertex.position[2] = position.z;
    vertex.normal[0] = normal.x;
    vertex.normal[1] = normal.y;
    vertex.normal[2] = normal.z;
    vertex.color[0] = color.x;
    vertex.color[1] = color.y;
    vertex.color[2] = color.z;
    vertex.uv[0] = 0.0f;
    vertex.uv[1] = 0.0f;
    vertices.push_back(vertex);
}

void addCylinder(std::vector<fw::Vertex>& vertices, std::vector<uint32_t>& indices, const fw::Vec3& base,
                 float radius, float height, int segments, const fw::Vec3& color) {
    const uint32_t bottom = static_cast<uint32_t>(vertices.size());
    const float startAngle = hash01(static_cast<int>(base.x * 7.0f), static_cast<int>(base.z * 7.0f)) * 6.2831853f;
    for (int i = 0; i < segments; ++i) {
        const float angle = startAngle + 6.2831853f * static_cast<float>(i) / static_cast<float>(segments);
        const float c = std::cos(angle);
        const float s = std::sin(angle);
        appendVertex(vertices, {base.x + c * radius, base.y, base.z + s * radius}, {c, 0.0f, s}, color);
    }
    for (int i = 0; i < segments; ++i) {
        const float angle = startAngle + 6.2831853f * static_cast<float>(i) / static_cast<float>(segments);
        const float c = std::cos(angle);
        const float s = std::sin(angle);
        appendVertex(vertices, {base.x + c * radius, base.y + height, base.z + s * radius}, {c, 0.0f, s}, color);
    }

    for (int i = 0; i < segments; ++i) {
        const uint32_t a = bottom + static_cast<uint32_t>(i);
        const uint32_t b = bottom + static_cast<uint32_t>((i + 1) % segments);
        const uint32_t c = a + static_cast<uint32_t>(segments);
        const uint32_t d = b + static_cast<uint32_t>(segments);
        indices.insert(indices.end(), {a, b, c, b, d, c});
    }
}

void addCone(std::vector<fw::Vertex>& vertices, std::vector<uint32_t>& indices, const fw::Vec3& base,
             float radius, float height, int segments, const fw::Vec3& color) {
    const uint32_t ring = static_cast<uint32_t>(vertices.size());
    const float slopeLength = std::sqrt(radius * radius + height * height);
    for (int i = 0; i < segments; ++i) {
        const float angle = 6.2831853f * static_cast<float>(i) / static_cast<float>(segments);
        const float c = std::cos(angle);
        const float s = std::sin(angle);
        appendVertex(vertices, {base.x + c * radius, base.y, base.z + s * radius},
                     fw::normalize({c * height / slopeLength, radius / slopeLength, s * height / slopeLength}), color);
    }
    const uint32_t apex = static_cast<uint32_t>(vertices.size());
    appendVertex(vertices, {base.x, base.y + height, base.z}, {0.0f, 1.0f, 0.0f}, color);

    for (int i = 0; i < segments; ++i) {
        const uint32_t a = ring + static_cast<uint32_t>(i);
        const uint32_t b = ring + static_cast<uint32_t>((i + 1) % segments);
        indices.insert(indices.end(), {a, b, apex});
    }
}

void addSphere(std::vector<fw::Vertex>& vertices, std::vector<uint32_t>& indices, const fw::Vec3& center,
               const fw::Vec3& radius, const fw::Vec3& color, int segments = 8, int rings = 5) {
    const uint32_t start = static_cast<uint32_t>(vertices.size());
    for (int r = 0; r <= rings; ++r) {
        const float v = static_cast<float>(r) / static_cast<float>(rings);
        const float phi = 3.14159265f * v;
        const float y = std::cos(phi);
        const float ringRadius = std::sin(phi);
        for (int s = 0; s <= segments; ++s) {
            const float u = static_cast<float>(s) / static_cast<float>(segments);
            const float theta = 6.2831853f * u;
            const float x = ringRadius * std::cos(theta);
            const float z = ringRadius * std::sin(theta);
            const fw::Vec3 normal = fw::normalize({x / std::max(radius.x, 0.001f), y / std::max(radius.y, 0.001f),
                                                   z / std::max(radius.z, 0.001f)});
            appendVertex(vertices, {center.x + x * radius.x, center.y + y * radius.y, center.z + z * radius.z},
                         normal, color);
        }
    }

    for (int r = 0; r < rings; ++r) {
        for (int s = 0; s < segments; ++s) {
            const uint32_t a = start + static_cast<uint32_t>(r * (segments + 1) + s);
            const uint32_t b = a + static_cast<uint32_t>(segments + 1);
            indices.insert(indices.end(), {a, b, a + 1, a + 1, b, b + 1});
        }
    }
}

void addTreeGeometry(AppState& state) {
    for (const TreeInstance& tree : state.trees) {
        const float scale = tree.scale;
        const fw::Vec3 trunkColor = {0.12f, 0.07f, 0.04f};
        const float jitter = tree.colorJitter;
        fw::Vec3 foliage;
        if (tree.pine) {
            foliage = {0.035f + jitter * 0.030f, 0.11f + jitter * 0.09f, 0.040f + jitter * 0.025f};
        } else {
            foliage = {0.070f + jitter * 0.050f, 0.15f + jitter * 0.10f, 0.035f + jitter * 0.025f};
        }
        if (jitter > 0.94f) {
            foliage = {0.20f + jitter * 0.05f, 0.16f + jitter * 0.04f, 0.035f};
        }
        const float trunkHeight = (tree.pine ? 1.6f : 2.0f) * scale;

        addCylinder(state.treeVertices, state.treeIndices, {tree.position.x, tree.position.y - 0.15f, tree.position.z},
                    0.10f * scale, trunkHeight, 6, trunkColor);

        if (tree.pine) {
            const int tiers = tree.colorJitter > 0.72f ? 4 : 3;
            for (int tier = 0; tier < tiers; ++tier) {
                const float tierScale = 1.0f - static_cast<float>(tier) * 0.22f;
                const fw::Vec3 tierColor = foliage * (0.96f + static_cast<float>(tier) * 0.035f);
                addCone(state.treeVertices, state.treeIndices,
                        {tree.position.x, tree.position.y + trunkHeight * 0.55f + static_cast<float>(tier) * 1.25f * scale,
                         tree.position.z},
                        0.95f * tierScale * scale, 2.0f * scale, 7, tierColor);
            }
        } else {
            const fw::Vec3 center = {tree.position.x, tree.position.y + trunkHeight + 0.55f * scale, tree.position.z};
            addSphere(state.treeVertices, state.treeIndices, center,
                      {0.95f * scale, 0.82f * scale, 0.95f * scale}, foliage, 7, 4);
            addSphere(state.treeVertices, state.treeIndices,
                      {tree.position.x + 0.42f * scale, center.y - 0.28f * scale, tree.position.z + 0.18f * scale},
                      {0.58f * scale, 0.52f * scale, 0.58f * scale}, foliage * 0.90f, 6, 3);
            addSphere(state.treeVertices, state.treeIndices,
                      {tree.position.x - 0.38f * scale, center.y - 0.34f * scale, tree.position.z - 0.12f * scale},
                      {0.52f * scale, 0.46f * scale, 0.52f * scale}, foliage * 0.96f, 6, 3);
        }
    }

    // A few rocks add silhouette variety without another draw call.
    std::mt19937 rng(991);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    for (int i = 0; i < 46; ++i) {
        const float x = (unit(rng) * 2.0f - 1.0f) * 64.0f;
        const float z = (unit(rng) * 2.0f - 1.0f) * 64.0f;
        const float h = terrainHeight(x, z);
        if (h < 1.0f || h > 15.0f) {
            continue;
        }
        const float scale = 0.4f + unit(rng) * 0.7f;
        const fw::Vec3 color = {0.16f + unit(rng) * 0.06f, 0.15f + unit(rng) * 0.05f, 0.13f + unit(rng) * 0.04f};
        addSphere(state.treeVertices, state.treeIndices, {x, h + 0.1f * scale, z},
                  {1.0f * scale, 0.55f * scale, 0.8f * scale}, color, 6, 4);
    }
}

void buildTerrain(AppState& state) {
    constexpr float cell = (kExtent * 2.0f) / static_cast<float>(kGridCells);
    constexpr int verticesPerRow = kGridCells + 1;

    state.terrainVertices.reserve(verticesPerRow * verticesPerRow);
    state.terrainIndices.reserve(kGridCells * kGridCells * 6);

    float peakHeight = -1000.0f;
    fw::Vec3 peakPosition = {};

    for (int iz = 0; iz <= kGridCells; ++iz) {
        const float z = -kExtent + static_cast<float>(iz) * cell;
        for (int ix = 0; ix <= kGridCells; ++ix) {
            const float x = -kExtent + static_cast<float>(ix) * cell;
            const float h = terrainHeight(x, z);
            const fw::Vec3 normal = terrainNormal(x, z);
            const float slope = normal.y;

            float treeShade = 0.0f;
            for (const TreeInstance& tree : state.trees) {
                const float dx = x - (tree.position.x - 0.35f * tree.scale);
                const float dz = z - (tree.position.z - 0.35f * tree.scale);
                const float radius = 1.7f * tree.scale;
                const float distanceSq = dx * dx + dz * dz;
                if (distanceSq < radius * radius) {
                    treeShade = std::max(treeShade, 1.0f - std::sqrt(distanceSq) / radius);
                }
            }

            const fw::Vec3 grass = {0.56f, 0.72f, 0.46f};
            const fw::Vec3 rock = {0.52f, 0.47f, 0.40f};
            const fw::Vec3 sand = {0.84f, 0.72f, 0.50f};
            const float rockiness = std::max(std::clamp((0.78f - slope) * 3.2f, 0.0f, 1.0f),
                                             std::clamp((h - 24.0f) / 8.0f, 0.0f, 1.0f));
            fw::Vec3 color = mixColor(grass, rock, rockiness);
            color = mixColor(sand, color, std::clamp((h + 0.3f) / 1.2f, 0.0f, 1.0f));
            const float patch = fbm(x * 0.045f + 13.0f, z * 0.045f - 9.0f, 4);
            color = color * (0.78f + 0.42f * patch);
            color = color * (0.90f + 0.10f * fbm(x * 0.16f + 5.0f, z * 0.16f - 2.0f, 3));
            color = color * (1.0f - treeShade * 0.15f);

            fw::Vertex vertex;
            vertex.position[0] = x;
            vertex.position[1] = h;
            vertex.position[2] = z;
            vertex.normal[0] = normal.x;
            vertex.normal[1] = normal.y;
            vertex.normal[2] = normal.z;
            vertex.color[0] = color.x;
            vertex.color[1] = color.y;
            vertex.color[2] = color.z;
            vertex.uv[0] = x / 9.0f;
            vertex.uv[1] = z / 9.0f;
            state.terrainVertices.push_back(vertex);

            if (h > peakHeight) {
                peakHeight = h;
                peakPosition = {x, h, z};
            }
        }
    }

    for (int iz = 0; iz < kGridCells; ++iz) {
        for (int ix = 0; ix < kGridCells; ++ix) {
            const uint32_t a = static_cast<uint32_t>(iz * verticesPerRow + ix);
            const uint32_t b = a + static_cast<uint32_t>(verticesPerRow);
            state.terrainIndices.insert(state.terrainIndices.end(), {a, b, a + 1, a + 1, b, b + 1});
        }
    }

    state.peakHeight = peakHeight;
    state.peakPosition = peakPosition;
    char label[96];
    std::snprintf(label, sizeof(label), "主峰 %.1f m", peakHeight);
    state.peakLabel = label;
}

void buildWater(AppState& state) {
    constexpr int segments = 128;
    constexpr int ringCount = 6;
    constexpr float radii[ringCount] = {0.0f, 140.0f, 400.0f, 1000.0f, 2400.0f, 5000.0f};
    const fw::Vec3 ringColors[ringCount] = {
        {0.060f, 0.220f, 0.230f}, {0.060f, 0.220f, 0.230f}, {0.040f, 0.160f, 0.200f},
        {0.030f, 0.120f, 0.180f}, {0.120f, 0.240f, 0.320f}, {0.280f, 0.420f, 0.520f},
    };
    const fw::Vec3 normal = {0.0f, 1.0f, 0.0f};

    appendVertex(state.waterVertices, {0.0f, kWaterLevel, 0.0f}, normal, ringColors[0]);

    for (int ring = 0; ring < ringCount; ++ring) {
        for (int i = 0; i <= segments; ++i) {
            const float angle = 6.2831853f * static_cast<float>(i) / static_cast<float>(segments);
            appendVertex(state.waterVertices,
                         {std::cos(angle) * radii[ring], kWaterLevel, std::sin(angle) * radii[ring]},
                         normal, ringColors[ring]);
        }
    }

    for (int i = 1; i <= segments; ++i) {
        state.waterIndices.insert(state.waterIndices.end(), {0, static_cast<uint32_t>(i),
                                                             static_cast<uint32_t>(i + 1)});
    }

    for (int ring = 0; ring < ringCount - 1; ++ring) {
        const uint32_t inner = 1 + static_cast<uint32_t>(ring * (segments + 1));
        const uint32_t outer = inner + static_cast<uint32_t>(segments + 1);
        for (int i = 0; i < segments; ++i) {
            const uint32_t a = inner + static_cast<uint32_t>(i);
            const uint32_t b = a + 1;
            const uint32_t c = outer + static_cast<uint32_t>(i);
            const uint32_t d = c + 1;
            state.waterIndices.insert(state.waterIndices.end(), {a, c, b, b, c, d});
        }
    }
}

void logInfo(AppState& state, const char* message) {
    if (state.api != nullptr && state.api->logMessage != nullptr) {
        state.api->logMessage(state.api->user, fw::LogLevel::Info, message);
    }
}

}  // namespace

FW_APP_EXPORT const fw::AppInfo* fwAppInfo() {
    static const fw::AppInfo info = {"Terrain Forest", FW_APP_ABI_VERSION};
    return &info;
}

FW_APP_EXPORT bool fwAppInit(const fw::EngineApi* api, void** outState) {
    if (api == nullptr || outState == nullptr || api->abiVersion != FW_APP_ABI_VERSION) {
        return false;
    }

    auto state = std::make_unique<AppState>();
    state->api = api;
    if (api->loadTexture != nullptr) {
        state->terrainTexture = api->loadTexture(api->user, "textures/terrain_grass.jpg", fw::TEXTURE_SRGB);
        state->skyTexture = api->loadTexture(api->user, "textures/day_sky.png", fw::TEXTURE_SRGB);
    }

    // Plant the forest before building the terrain so the terrain vertex colors
    // can contain soft baked tree shadows.
    std::mt19937 rng(20261201u);
    std::uniform_real_distribution<float> jitter(-1.8f, 1.8f);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    for (int gx = -19; gx <= 19; ++gx) {
        for (int gz = -19; gz <= 19; ++gz) {
            const float x = static_cast<float>(gx) * 3.6f + jitter(rng);
            const float z = static_cast<float>(gz) * 3.6f + jitter(rng);
            const float radiusSq = x * x + z * z;
            if (radiusSq > 68.0f * 68.0f || radiusSq < 8.0f * 8.0f) {
                continue;
            }
            const float h = terrainHeight(x, z);
            const float slope = terrainNormal(x, z).y;
            if (h < 1.4f || h > 26.0f || slope < 0.55f) {
                continue;
            }
            if (fbm(x * 0.06f + 40.0f, z * 0.06f - 12.0f, 3) < 0.30f) {
                continue;
            }
            if (unit(rng) > 0.96f) {
                continue;
            }

            TreeInstance tree;
            tree.position = {x, h, z};
            tree.scale = 0.9f + unit(rng) * 1.0f;
            tree.colorJitter = unit(rng);
            tree.pine = unit(rng) < 0.74f;
            state->trees.push_back(tree);
        }
    }

    buildTerrain(*state);
    addTreeGeometry(*state);
    buildWater(*state);

    const float centerHeight = std::max(terrainHeight(0.0f, 0.0f), 0.0f);
    state->target = {0.0f, centerHeight + 5.0f, 0.0f};

    char info[192];
    std::snprintf(info, sizeof(info), "程序化地形 160 m × 160 m · 树木 %zu · 最高峰 %.1f m", state->trees.size(),
                  state->peakHeight);
    state->infoLine = info;

    if (api->setWindowTitle != nullptr) {
        api->setWindowTitle(api->user, "森林高地 · Terrain & Forest");
    }
    if (api->logMessage != nullptr) {
        char message[256];
        std::snprintf(message, sizeof(message),
                      "Terrain Forest initialized: %zu trees, terrain peak %.1f m (grass texture %u, sky texture %u).",
                      state->trees.size(), state->peakHeight, state->terrainTexture, state->skyTexture);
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

    state->time += info->deltaTime;
    const fw::Input& input = info->input;

    if (input.keyPressed[VK_SPACE] != 0) {
        state->autoOrbit = !state->autoOrbit;
    }
    if (input.keyPressed['R'] != 0) {
        const float centerHeight = std::max(terrainHeight(0.0f, 0.0f), 0.0f);
        state->target = {0.0f, centerHeight + 5.0f, 0.0f};
        state->yaw = 0.82f;
        state->pitch = 0.24f;
        state->distance = 135.0f;
        state->autoOrbit = false;
    }

    if (input.mouseButtons[0] != 0) {
        if (!state->dragging) {
            state->dragging = true;
            state->lastMouseX = input.mouseX;
            state->lastMouseY = input.mouseY;
        }
        state->yaw -= (input.mouseX - state->lastMouseX) * 0.006f;
        state->pitch = std::clamp(state->pitch + (input.mouseY - state->lastMouseY) * 0.006f, 0.08f, 1.35f);
        state->lastMouseX = input.mouseX;
        state->lastMouseY = input.mouseY;
    } else {
        state->dragging = false;
    }
    if (input.scrollDelta != 0.0f) {
        state->distance = std::clamp(state->distance * std::exp(-input.scrollDelta * 0.12f), 14.0f, 180.0f);
    }
    if (state->autoOrbit && !state->dragging) {
        state->yaw += info->deltaTime * 0.045f;
    }

    const float moveSpeed = (input.keys[VK_SHIFT] != 0 ? 38.0f : 15.0f) * info->deltaTime;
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
        state->target.x = std::clamp(state->target.x + moveX, -72.0f, 72.0f);
        state->target.z = std::clamp(state->target.z + moveZ, -72.0f, 72.0f);
        state->target.y = std::max(terrainHeight(state->target.x, state->target.z), 0.0f) + 5.0f;
    }

    const float cosPitch = std::cos(state->pitch);
    const fw::Vec3 eye = {
        state->target.x + state->distance * cosPitch * std::sin(state->yaw),
        state->target.y + state->distance * std::sin(state->pitch),
        state->target.z + state->distance * cosPitch * std::cos(state->yaw),
    };
    const fw::Mat4 view = fw::lookAt(eye, state->target, {0.0f, 1.0f, 0.0f});
    const float aspect = info->height > 0 ? static_cast<float>(info->width) / static_cast<float>(info->height) : 1.0f;
    const fw::Mat4 projection = fw::perspective(fw::radians(48.0f), aspect, 0.1f, 8000.0f);
    const fw::Mat4 viewProj = projection * view;

    output->meshCount = 0;
    output->labelCount = 0;
    output->overlayCount = 0;
    output->clearColor[0] = 0.12f;
    output->clearColor[1] = 0.22f;
    output->clearColor[2] = 0.36f;
    output->clearColor[3] = 1.0f;
    output->skyTextureId = state->skyTexture;
    output->lightPosition[0] = 450.0f;
    output->lightPosition[1] = 750.0f;
    output->lightPosition[2] = 650.0f;
    output->lightIntensity = 1.0f;
    output->lightColor[0] = 1.0f;
    output->lightColor[1] = 0.95f;
    output->lightColor[2] = 0.84f;
    output->exposure = 1.0f;
    output->ambientColor[0] = 0.020f;
    output->ambientColor[1] = 0.030f;
    output->ambientColor[2] = 0.045f;
    output->time = state->time;
    std::memcpy(output->viewProj, viewProj.data(), sizeof(output->viewProj));
    output->cameraPosition[0] = eye.x;
    output->cameraPosition[1] = eye.y;
    output->cameraPosition[2] = eye.z;

    fw::MeshDraw& terrain = output->meshes[output->meshCount++];
    terrain.vertices = state->terrainVertices.data();
    terrain.vertexCount = static_cast<uint32_t>(state->terrainVertices.size());
    terrain.indices = state->terrainIndices.data();
    terrain.indexCount = static_cast<uint32_t>(state->terrainIndices.size());
    terrain.textureId = state->terrainTexture;
    terrain.materialFlags = 0;
    terrain.baseColor[0] = 1.0f;
    terrain.baseColor[1] = 1.0f;
    terrain.baseColor[2] = 1.0f;
    terrain.baseColor[3] = 1.0f;
    terrain.specular = 0.04f;
    terrain.emissive = 1.0f;
    terrain.roughness = 0.88f;
    const fw::Mat4 identity = fw::Mat4::identity();
    std::memcpy(terrain.model, identity.data(), sizeof(terrain.model));

    fw::MeshDraw& forest = output->meshes[output->meshCount++];
    forest.vertices = state->treeVertices.data();
    forest.vertexCount = static_cast<uint32_t>(state->treeVertices.size());
    forest.indices = state->treeIndices.data();
    forest.indexCount = static_cast<uint32_t>(state->treeIndices.size());
    forest.textureId = 0;
    forest.materialFlags = 0;
    forest.baseColor[0] = 1.0f;
    forest.baseColor[1] = 1.0f;
    forest.baseColor[2] = 1.0f;
    forest.baseColor[3] = 1.0f;
    forest.specular = 0.06f;
    forest.emissive = 1.0f;
    forest.roughness = 0.8f;
    std::memcpy(forest.model, identity.data(), sizeof(forest.model));

    fw::MeshDraw& water = output->meshes[output->meshCount++];
    water.vertices = state->waterVertices.data();
    water.vertexCount = static_cast<uint32_t>(state->waterVertices.size());
    water.indices = state->waterIndices.data();
    water.indexCount = static_cast<uint32_t>(state->waterIndices.size());
    water.textureId = 0;
    water.materialFlags = fw::MATERIAL_UNLIT;
    water.baseColor[0] = 1.0f;
    water.baseColor[1] = 1.0f;
    water.baseColor[2] = 1.0f;
    water.baseColor[3] = 1.0f;
    water.specular = 0.0f;
    water.emissive = 1.0f;
    water.roughness = 1.0f;
    std::memcpy(water.model, identity.data(), sizeof(water.model));

    fw::LabelDraw& peak = output->labels[output->labelCount++];
    peak.text = state->peakLabel.c_str();
    peak.position[0] = state->peakPosition.x;
    peak.position[1] = state->peakPosition.y + 2.2f;
    peak.position[2] = state->peakPosition.z;
    peak.sizePx = 18.0f;
    peak.color[0] = 1.0f;
    peak.color[1] = 0.90f;
    peak.color[2] = 0.68f;
    peak.color[3] = 1.0f;

    fw::OverlayText& titleShadow = output->overlays[output->overlayCount++];
    titleShadow.text = "森林高地   TERRAIN & FOREST";
    titleShadow.x = 0.0262f;
    titleShadow.y = 0.0298f;
    titleShadow.sizePx = 26.0f;
    titleShadow.color[0] = 0.02f;
    titleShadow.color[1] = 0.04f;
    titleShadow.color[2] = 0.05f;
    titleShadow.color[3] = 0.6f;

    fw::OverlayText& title = output->overlays[output->overlayCount++];
    title.text = "森林高地   TERRAIN & FOREST";
    title.x = 0.025f;
    title.y = 0.028f;
    title.sizePx = 26.0f;
    title.color[0] = 1.0f;
    title.color[1] = 0.90f;
    title.color[2] = 0.68f;
    title.color[3] = 1.0f;

    fw::OverlayText& infoShadow = output->overlays[output->overlayCount++];
    infoShadow.text = state->infoLine.c_str();
    infoShadow.x = 0.0262f;
    infoShadow.y = 0.0832f;
    infoShadow.sizePx = 17.0f;
    infoShadow.color[0] = 0.02f;
    infoShadow.color[1] = 0.04f;
    infoShadow.color[2] = 0.05f;
    infoShadow.color[3] = 0.6f;

    fw::OverlayText& infoText = output->overlays[output->overlayCount++];
    infoText.text = state->infoLine.c_str();
    infoText.x = 0.025f;
    infoText.y = 0.082f;
    infoText.sizePx = 17.0f;
    infoText.color[0] = 1.0f;
    infoText.color[1] = 1.0f;
    infoText.color[2] = 1.0f;
    infoText.color[3] = 1.0f;

    fw::OverlayText& statusShadow = output->overlays[output->overlayCount++];
    statusShadow.text = state->autoOrbit ? "自动环绕中   Space 停止" : "鼠标拖拽 旋转   滚轮 缩放   WASD 平移";
    statusShadow.x = 0.0262f;
    statusShadow.y = 0.1162f;
    statusShadow.sizePx = 14.0f;
    statusShadow.color[0] = 0.02f;
    statusShadow.color[1] = 0.04f;
    statusShadow.color[2] = 0.05f;
    statusShadow.color[3] = 0.6f;

    fw::OverlayText& status = output->overlays[output->overlayCount++];
    status.text = state->autoOrbit ? "自动环绕中   Space 停止" : "鼠标拖拽 旋转   滚轮 缩放   WASD 平移";
    status.x = 0.025f;
    status.y = 0.115f;
    status.sizePx = 14.0f;
    status.color[0] = 0.72f;
    status.color[1] = 0.90f;
    status.color[2] = 0.72f;
    status.color[3] = 0.9f;

    fw::OverlayText& controlsShadow = output->overlays[output->overlayCount++];
    controlsShadow.text = "Shift 加速   Space 自动环绕   R 重置   F5 重编译 Shader";
    controlsShadow.x = 0.0262f;
    controlsShadow.y = 0.9262f;
    controlsShadow.sizePx = 13.0f;
    controlsShadow.color[0] = 0.02f;
    controlsShadow.color[1] = 0.04f;
    controlsShadow.color[2] = 0.03f;
    controlsShadow.color[3] = 0.7f;

    fw::OverlayText& controls = output->overlays[output->overlayCount++];
    controls.text = "Shift 加速   Space 自动环绕   R 重置   F5 重编译 Shader";
    controls.x = 0.025f;
    controls.y = 0.925f;
    controls.sizePx = 13.0f;
    controls.color[0] = 0.88f;
    controls.color[1] = 0.94f;
    controls.color[2] = 0.88f;
    controls.color[3] = 0.95f;

    fw::OverlayText& creditShadow = output->overlays[output->overlayCount++];
    creditShadow.text = "Terrain: ambientCG Grass004 (CC0)  |  Sky: procedural";
    creditShadow.x = 0.0262f;
    creditShadow.y = 0.9562f;
    creditShadow.sizePx = 11.0f;
    creditShadow.color[0] = 0.02f;
    creditShadow.color[1] = 0.04f;
    creditShadow.color[2] = 0.03f;
    creditShadow.color[3] = 0.7f;

    fw::OverlayText& credit = output->overlays[output->overlayCount++];
    credit.text = "Terrain: ambientCG Grass004 (CC0)  |  Sky: procedural";
    credit.x = 0.025f;
    credit.y = 0.955f;
    credit.sizePx = 11.0f;
    credit.color[0] = 0.75f;
    credit.color[1] = 0.82f;
    credit.color[2] = 0.78f;
    credit.color[3] = 0.95f;
}

FW_APP_EXPORT void fwAppShutdown(void* opaqueState) {
    auto* state = static_cast<AppState*>(opaqueState);
    if (state != nullptr) {
        logInfo(*state, "Terrain Forest shutting down.");
        delete state;
    }
}
