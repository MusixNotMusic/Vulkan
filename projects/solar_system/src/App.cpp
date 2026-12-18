#include "framework/AppApi.h"
#include "framework/Math.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {

constexpr double kTwoPi = 6.28318530717958647692;
constexpr int kSphereStacks = 64;
constexpr int kSphereSlices = 128;
constexpr int kOrbitSegments = 512;
constexpr float kOrbitHalfWidth = 0.045f;

struct Body {
    std::string name;
    std::string nameZh;
    std::string info;
    std::string orbitLabel;
    uint32_t textureId = 0;
    float radius = 0.1f;
    float semiMajorAxis = 0.0f;
    float eccentricity = 0.0f;
    float inclination = 0.0f;
    float node = 0.0f;
    float periodYears = 1.0f;
    float phase = 0.0f;
    float axialTilt = 0.0f;
    float spinSpeed = 0.0f;
    float specular = 0.1f;
    float roughness = 0.4f;
    fw::Vec3 tint = {1.0f, 1.0f, 1.0f};
    bool isSun = false;
    bool hasRings = false;
    fw::Vec3 position = {};
};

struct OrbitMesh {
    std::vector<fw::Vertex> vertices;
    std::vector<uint32_t> indices;
    fw::Vec3 labelPosition = {};
    std::string label;
};

struct AppState {
    const fw::EngineApi* api = nullptr;

    std::vector<Body> bodies;
    std::vector<OrbitMesh> orbits;
    std::string moonName;
    std::string moonInfo;
    uint32_t moonTexture = 0;
    uint32_t ringTexture = 0;
    uint32_t cloudTexture = 0;
    uint32_t skyTexture = 0;
    fw::Vec3 moonPosition = {};

    std::vector<fw::Vertex> sphereVertices;
    std::vector<uint32_t> sphereIndices;
    std::vector<fw::Vertex> ringVertices;
    std::vector<uint32_t> ringIndices;

    double simulationYears = 0.0;
    float visualTime = 0.0f;
    float totalTime = 0.0f;
    bool paused = false;

    int timeScaleIndex = 3;
    static constexpr std::array<float, 9> kTimeScales = {0.005f, 0.01f, 0.025f, 0.05f, 0.1f,
                                                         0.25f,  0.5f, 1.0f,  2.0f};

    int focusIndex = 0;
    fw::Vec3 cameraTarget = {};
    float cameraDistance = 56.0f;
    float targetDistance = 56.0f;
    float cameraYaw = 0.75f;
    float cameraPitch = 0.52f;
    bool dragging = false;
    float dragDistance = 0.0f;
    float lastMouseX = 0.0f;
    float lastMouseY = 0.0f;
    bool clicked = false;

    bool showLabels = true;
    bool showOrbits = true;
    bool showHud = true;

    std::string focusedLine;
    std::string statusLine;
};

struct BodyDefinition {
    const char* name;
    const char* nameZh;
    const char* info;
    const char* texture;
    float radius;
    float semiMajorAxis;
    float eccentricity;
    float inclinationDegrees;
    float node;
    float periodYears;
    float phase;
    float axialTilt;
    float spinSpeed;
    float tintR;
    float tintG;
    float tintB;
    float specular;
    float roughness;
    bool isSun;
    bool hasRings;
};

const BodyDefinition kBodyDefinitions[] = {
    {"太阳 Sun", "太阳", "太阳 SUN · 直径 1,392,700 km · 表面约 5,500 °C", "textures/2k_sun.jpg", 1.85f,
     0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.03f, 1.0f, 0.94f, 0.78f, 0.0f, 0.7f, true, false},
    {"水星 Mercury", "水星", "水星 MERCURY · 0.39 AU · 88 天 · 直径 4,879 km", "textures/2k_mercury.jpg", 0.13f,
     4.3f, 0.205f, 7.0f, 0.3f, 0.241f, 0.2f, 0.001f, 0.08f, 1.0f, 0.92f, 0.82f, 0.08f, 0.45f, false, false},
    {"金星 Venus", "金星", "金星 VENUS · 0.72 AU · 225 天 · 直径 12,104 km", "textures/2k_venus_surface.jpg", 0.24f,
     6.0f, 0.007f, 3.4f, 1.1f, 0.615f, 1.6f, 2.64f, -0.03f, 1.0f, 0.88f, 0.64f, 0.18f, 0.35f, false, false},
    {"地球 Earth", "地球", "地球 EARTH · 1.00 AU · 365.25 天 · 直径 12,742 km", "textures/2k_earth_daymap.jpg", 0.28f,
     8.0f, 0.017f, 0.0f, 2.4f, 1.0f, 3.0f, 0.409f, 0.45f, 1.0f, 1.0f, 1.0f, 0.35f, 0.25f, false, false},
    {"火星 Mars", "火星", "火星 MARS · 1.52 AU · 687 天 · 直径 6,779 km", "textures/2k_mars.jpg", 0.19f,
     10.2f, 0.093f, 1.85f, 3.9f, 1.881f, 4.4f, 0.44f, 0.4f, 1.0f, 0.72f, 0.5f, 0.08f, 0.5f, false, false},
    {"木星 Jupiter", "木星", "木星 JUPITER · 5.20 AU · 11.86 年 · 直径 139,820 km", "textures/2k_jupiter.jpg", 1.00f,
     14.5f, 0.049f, 1.3f, 5.0f, 11.86f, 5.4f, 0.05f, 0.7f, 1.0f, 0.86f, 0.68f, 0.12f, 0.3f, false, false},
    {"土星 Saturn", "土星", "土星 SATURN · 9.58 AU · 29.46 年 · 直径 116,460 km", "textures/2k_saturn.jpg", 0.82f,
     18.5f, 0.057f, 2.49f, 2.9f, 29.46f, 1.1f, 0.466f, 0.6f, 1.0f, 0.85f, 0.62f, 0.1f, 0.35f, false, true},
    {"天王星 Uranus", "天王星", "天王星 URANUS · 19.2 AU · 84 年 · 直径 50,724 km", "textures/2k_uranus.jpg", 0.50f,
     22.0f, 0.047f, 0.77f, 4.6f, 84.0f, 4.8f, 1.706f, 0.35f, 0.66f, 0.9f, 0.95f, 0.14f, 0.3f, false, false},
    {"海王星 Neptune", "海王星", "海王星 NEPTUNE · 30.1 AU · 164.8 年 · 直径 49,244 km", "textures/2k_neptune.jpg",
     0.48f, 25.5f, 0.009f, 1.77f, 1.8f, 164.8f, 2.2f, 0.494f, 0.3f, 0.55f, 0.72f, 1.0f, 0.14f, 0.3f, false,
     false},
};

constexpr float kMoonOrbitRadius = 0.58f;
constexpr float kMoonPeriodYears = 0.45f;
constexpr float kMoonPhase = 1.1f;

void logInfo(const AppState& state, const char* message) {
    if (state.api != nullptr && state.api->logMessage != nullptr) {
        state.api->logMessage(state.api->user, fw::LogLevel::Info, message);
    }
}

uint32_t loadTexture(AppState& state, const char* path, uint32_t flags) {
    if (state.api == nullptr || state.api->loadTexture == nullptr) {
        return 0;
    }
    return state.api->loadTexture(state.api->user, path, flags);
}

void buildSphereMesh(std::vector<fw::Vertex>& vertices, std::vector<uint32_t>& indices) {
    vertices.clear();
    indices.clear();
    vertices.reserve(static_cast<size_t>(kSphereStacks + 1) * (kSphereSlices + 1));

    for (int i = 0; i <= kSphereStacks; ++i) {
        const float v = static_cast<float>(i) / static_cast<float>(kSphereStacks);
        const double phi = static_cast<double>(fw::kPi) * static_cast<double>(i) / static_cast<double>(kSphereStacks);
        const float y = static_cast<float>(std::cos(phi));
        const float ringRadius = static_cast<float>(std::sin(phi));

        for (int j = 0; j <= kSphereSlices; ++j) {
            const float u = static_cast<float>(j) / static_cast<float>(kSphereSlices);
            const double theta = kTwoPi * static_cast<double>(j) / static_cast<double>(kSphereSlices);
            fw::Vertex vertex;
            vertex.position[0] = ringRadius * static_cast<float>(std::cos(theta));
            vertex.position[1] = y;
            vertex.position[2] = ringRadius * static_cast<float>(std::sin(theta));
            vertex.normal[0] = vertex.position[0];
            vertex.normal[1] = vertex.position[1];
            vertex.normal[2] = vertex.position[2];
            vertex.color[0] = 1.0f;
            vertex.color[1] = 1.0f;
            vertex.color[2] = 1.0f;
            vertex.uv[0] = u;
            vertex.uv[1] = v;
            vertices.push_back(vertex);
        }
    }

    for (int i = 0; i < kSphereStacks; ++i) {
        for (int j = 0; j < kSphereSlices; ++j) {
            const uint32_t a = static_cast<uint32_t>(i * (kSphereSlices + 1) + j);
            const uint32_t b = a + static_cast<uint32_t>(kSphereSlices + 1);
            indices.push_back(a);
            indices.push_back(b);
            indices.push_back(a + 1);
            indices.push_back(a + 1);
            indices.push_back(b);
            indices.push_back(b + 1);
        }
    }
}

void buildRingMesh(std::vector<fw::Vertex>& vertices, std::vector<uint32_t>& indices) {
    constexpr int segments = 384;
    constexpr float innerRadius = 1.25f;
    constexpr float outerRadius = 2.35f;

    vertices.clear();
    indices.clear();
    vertices.reserve(static_cast<size_t>(segments + 1) * 2);

    for (int i = 0; i <= segments; ++i) {
        const double angle = kTwoPi * static_cast<double>(i) / static_cast<double>(segments);
        const float cosAngle = static_cast<float>(std::cos(angle));
        const float sinAngle = static_cast<float>(std::sin(angle));

        fw::Vertex inner;
        inner.position[0] = cosAngle * innerRadius;
        inner.position[1] = 0.0f;
        inner.position[2] = sinAngle * innerRadius;
        inner.normal[0] = 0.0f;
        inner.normal[1] = 1.0f;
        inner.normal[2] = 0.0f;
        inner.color[0] = 1.0f;
        inner.color[1] = 1.0f;
        inner.color[2] = 1.0f;
        inner.uv[0] = 0.0f;
        inner.uv[1] = 0.5f;
        vertices.push_back(inner);

        fw::Vertex outer = inner;
        outer.position[0] = cosAngle * outerRadius;
        outer.position[2] = sinAngle * outerRadius;
        outer.uv[0] = 1.0f;
        vertices.push_back(outer);
    }

    for (int i = 0; i < segments; ++i) {
        const uint32_t a = static_cast<uint32_t>(i * 2);
        const uint32_t b = a + 1;
        const uint32_t c = a + 2;
        const uint32_t d = a + 3;
        indices.push_back(a);
        indices.push_back(b);
        indices.push_back(c);
        indices.push_back(b);
        indices.push_back(d);
        indices.push_back(c);
    }
}

fw::Vec3 orbitNormal(const Body& body) {
    const float inclination = body.inclination;
    const float node = body.node;
    return {static_cast<float>(std::sin(node) * std::sin(inclination)),
            static_cast<float>(std::cos(inclination)),
            static_cast<float>(std::cos(node) * std::sin(inclination))};
}

fw::Vec3 orbitPoint(const Body& body, double meanAnomaly) {
    double M = std::fmod(meanAnomaly, kTwoPi);
    if (M < 0.0) {
        M += kTwoPi;
    }

    const double e = static_cast<double>(body.eccentricity);
    double E = M;
    for (int iteration = 0; iteration < 8; ++iteration) {
        E -= (E - e * std::sin(E) - M) / (1.0 - e * std::cos(E));
    }

    const double x = static_cast<double>(body.semiMajorAxis) * (std::cos(E) - e);
    const double z = static_cast<double>(body.semiMajorAxis) * std::sqrt(std::max(1.0 - e * e, 0.0)) * std::sin(E);

    const double inclination = static_cast<double>(body.inclination);
    const double node = static_cast<double>(body.node);
    const double yRotated = z * std::sin(inclination);
    const double zRotated = z * std::cos(inclination);
    const double cosNode = std::cos(node);
    const double sinNode = std::sin(node);

    return {static_cast<float>(x * cosNode + zRotated * sinNode), static_cast<float>(yRotated),
            static_cast<float>(-x * sinNode + zRotated * cosNode)};
}

double meanAnomalyAt(const Body& body, double simulationYears) {
    if (body.periodYears <= 0.0f) {
        return 0.0;
    }
    return kTwoPi * simulationYears / static_cast<double>(body.periodYears) + static_cast<double>(body.phase);
}

void buildOrbitMesh(const Body& body, OrbitMesh& orbit) {
    orbit.vertices.clear();
    orbit.indices.clear();
    orbit.vertices.reserve(static_cast<size_t>(kOrbitSegments + 1) * 2);
    orbit.indices.reserve(static_cast<size_t>(kOrbitSegments) * 6);

    const fw::Vec3 up = orbitNormal(body);

    for (int i = 0; i <= kOrbitSegments; ++i) {
        const double meanAnomaly = kTwoPi * static_cast<double>(i) / static_cast<double>(kOrbitSegments);
        const fw::Vec3 point = orbitPoint(body, meanAnomaly);
        const fw::Vec3 previous = orbitPoint(body, meanAnomaly - 0.002);
        const fw::Vec3 next = orbitPoint(body, meanAnomaly + 0.002);
        const fw::Vec3 tangent = fw::normalize(next - previous);
        const fw::Vec3 side = fw::normalize(fw::cross(up, tangent)) * kOrbitHalfWidth;

        fw::Vertex left;
        left.position[0] = point.x + side.x;
        left.position[1] = point.y + side.y;
        left.position[2] = point.z + side.z;
        left.normal[0] = up.x;
        left.normal[1] = up.y;
        left.normal[2] = up.z;
        left.color[0] = 1.0f;
        left.color[1] = 1.0f;
        left.color[2] = 1.0f;
        orbit.vertices.push_back(left);

        fw::Vertex right = left;
        right.position[0] = point.x - side.x;
        right.position[1] = point.y - side.y;
        right.position[2] = point.z - side.z;
        orbit.vertices.push_back(right);
    }

    for (int i = 0; i < kOrbitSegments; ++i) {
        const uint32_t a = static_cast<uint32_t>(i * 2);
        const uint32_t b = a + 1;
        const uint32_t c = a + 2;
        const uint32_t d = a + 3;
        orbit.indices.push_back(a);
        orbit.indices.push_back(c);
        orbit.indices.push_back(b);
        orbit.indices.push_back(b);
        orbit.indices.push_back(c);
        orbit.indices.push_back(d);
    }

    const double labelAnomaly = 2.4 + static_cast<double>(orbit.label.size() % 7) * 0.31;
    orbit.labelPosition = orbitPoint(body, labelAnomaly) + up * 0.12f;
}

fw::Mat4 makePlanetModel(const fw::Vec3& position, float radius, float axialTilt, float spinAngle) {
    return fw::translation(position) * fw::rotationZ(axialTilt) * fw::rotationY(spinAngle) * fw::scaling(radius);
}

fw::Mat4 makeRingModel(const fw::Vec3& position, float radius, float axialTilt) {
    return fw::translation(position) * fw::rotationZ(axialTilt) * fw::scaling(radius);
}

fw::MeshDraw* addMesh(fw::FrameOutput& output, const std::vector<fw::Vertex>& vertices,
                      const std::vector<uint32_t>& indices, uint32_t textureId, uint32_t materialFlags,
                      const fw::Vec3& tint, float alpha, const fw::Mat4& model, float specular, float emissive,
                      float roughness, const fw::Vec3& shadowCenter, float shadowRadius) {
    if (output.meshCount >= FW_MAX_MESHES_PER_FRAME || vertices.empty() || indices.empty()) {
        return nullptr;
    }

    fw::MeshDraw& mesh = output.meshes[output.meshCount++];
    mesh.vertices = vertices.data();
    mesh.vertexCount = static_cast<uint32_t>(vertices.size());
    mesh.indices = indices.data();
    mesh.indexCount = static_cast<uint32_t>(indices.size());
    mesh.textureId = textureId;
    mesh.materialFlags = materialFlags;
    mesh.baseColor[0] = tint.x;
    mesh.baseColor[1] = tint.y;
    mesh.baseColor[2] = tint.z;
    mesh.baseColor[3] = alpha;
    mesh.specular = specular;
    mesh.emissive = emissive;
    mesh.roughness = roughness;
    std::memcpy(mesh.model, model.data(), sizeof(mesh.model));
    mesh.shadowCenter[0] = shadowCenter.x;
    mesh.shadowCenter[1] = shadowCenter.y;
    mesh.shadowCenter[2] = shadowCenter.z;
    mesh.shadowRadius = shadowRadius;
    return &mesh;
}

void addLabel(fw::FrameOutput& output, const char* text, const fw::Vec3& position, float sizePx,
              const fw::Vec3& color, float alpha) {
    if (output.labelCount >= FW_MAX_LABELS_PER_FRAME || text == nullptr || text[0] == '\0') {
        return;
    }
    fw::LabelDraw& label = output.labels[output.labelCount++];
    label.text = text;
    label.position[0] = position.x;
    label.position[1] = position.y;
    label.position[2] = position.z;
    label.sizePx = sizePx;
    label.color[0] = color.x;
    label.color[1] = color.y;
    label.color[2] = color.z;
    label.color[3] = alpha;
}

void addLabel(fw::FrameOutput& output, const std::string& text, const fw::Vec3& position, float sizePx,
              const fw::Vec3& color, float alpha) {
    addLabel(output, text.c_str(), position, sizePx, color, alpha);
}

void addOverlay(fw::FrameOutput& output, const char* text, float x, float y, float sizePx,
                const fw::Vec3& color, float alpha) {
    if (output.overlayCount >= FW_MAX_OVERLAYS_PER_FRAME || text == nullptr || text[0] == '\0') {
        return;
    }
    fw::OverlayText& overlay = output.overlays[output.overlayCount++];
    overlay.text = text;
    overlay.x = x;
    overlay.y = y;
    overlay.sizePx = sizePx;
    overlay.color[0] = color.x;
    overlay.color[1] = color.y;
    overlay.color[2] = color.z;
    overlay.color[3] = alpha;
}

void addOverlay(fw::FrameOutput& output, const std::string& text, float x, float y, float sizePx,
                const fw::Vec3& color, float alpha) {
    addOverlay(output, text.c_str(), x, y, sizePx, color, alpha);
}

float focusDistanceFor(const Body& body) {
    if (body.isSun) {
        return 18.0f;
    }
    return std::clamp(body.radius * 7.5f, 1.0f, 12.0f);
}

bool projectToScreen(const fw::Mat4& viewProj, const fw::Vec3& point, uint32_t width, uint32_t height, float& outX,
                     float& outY) {
    const float* m = viewProj.m;
    const float clipX = m[0] * point.x + m[4] * point.y + m[8] * point.z + m[12];
    const float clipY = m[1] * point.x + m[5] * point.y + m[9] * point.z + m[13];
    const float clipW = m[3] * point.x + m[7] * point.y + m[11] * point.z + m[15];
    if (clipW <= 0.001f) {
        return false;
    }
    const float ndcX = clipX / clipW;
    const float ndcY = clipY / clipW;
    outX = (ndcX * 0.5f + 0.5f) * static_cast<float>(width);
    outY = (1.0f - (ndcY * 0.5f + 0.5f)) * static_cast<float>(height);
    return true;
}

int pickBody(const fw::Mat4& viewProj, const std::vector<Body>& bodies, float mouseX, float mouseY, uint32_t width,
             uint32_t height) {
    int bestIndex = -1;
    float bestDistanceSquared = 42.0f * 42.0f;
    for (size_t i = 0; i < bodies.size(); ++i) {
        float screenX = 0.0f;
        float screenY = 0.0f;
        if (!projectToScreen(viewProj, bodies[i].position, width, height, screenX, screenY)) {
            continue;
        }
        const float dx = screenX - mouseX;
        const float dy = screenY - mouseY;
        const float distanceSquared = dx * dx + dy * dy;
        if (distanceSquared < bestDistanceSquared) {
            bestDistanceSquared = distanceSquared;
            bestIndex = static_cast<int>(i);
        }
    }
    return bestIndex;
}

void setFocus(AppState& state, int index) {
    state.focusIndex = std::clamp(index, 0, static_cast<int>(state.bodies.size()) - 1);
    state.targetDistance = focusDistanceFor(state.bodies[state.focusIndex]);

    // Frame planets from their sun-facing side: the surface is fully lit and
    // the sun ends up behind the camera instead of blowing out the close-up.
    if (state.focusIndex != 0) {
        const Body& body = state.bodies[state.focusIndex];
        const fw::Vec3 sunward = fw::normalize({-body.position.x, 0.0f, -body.position.z});
        state.cameraYaw = std::atan2(sunward.x, sunward.z) + 0.42f;
        state.cameraPitch = body.hasRings ? 0.55f : 0.30f;
    }
}

}  // namespace

FW_APP_EXPORT const fw::AppInfo* fwAppInfo() {
    static const fw::AppInfo info = {"Solar System Simulation", FW_APP_ABI_VERSION};
    return &info;
}

FW_APP_EXPORT bool fwAppInit(const fw::EngineApi* api, void** outState) {
    if (api == nullptr || outState == nullptr || api->abiVersion != FW_APP_ABI_VERSION) {
        return false;
    }

    auto state = std::make_unique<AppState>();
    state->api = api;

    buildSphereMesh(state->sphereVertices, state->sphereIndices);
    buildRingMesh(state->ringVertices, state->ringIndices);

    for (const BodyDefinition& definition : kBodyDefinitions) {
        Body body;
        body.name = definition.name;
        body.nameZh = definition.nameZh;
        body.info = definition.info;
        body.orbitLabel = body.nameZh + "轨道";
        body.textureId = loadTexture(*state, definition.texture, fw::TEXTURE_SRGB);
        body.radius = definition.radius;
        body.semiMajorAxis = definition.semiMajorAxis;
        body.eccentricity = definition.eccentricity;
        body.inclination = fw::radians(definition.inclinationDegrees);
        body.node = definition.node;
        body.periodYears = definition.periodYears;
        body.phase = definition.phase;
        body.axialTilt = definition.axialTilt;
        body.spinSpeed = definition.spinSpeed;
        body.specular = definition.specular;
        body.roughness = definition.roughness;
        body.tint = {definition.tintR, definition.tintG, definition.tintB};
        body.isSun = definition.isSun;
        body.hasRings = definition.hasRings;
        state->bodies.push_back(body);
    }

    state->moonName = "月球 Moon";
    state->moonInfo = "月球 MOON · 直径 3,474 km · 平均距地球 384,400 km";
    state->moonTexture = loadTexture(*state, "textures/2k_moon.jpg", fw::TEXTURE_SRGB);
    state->ringTexture =
        loadTexture(*state, "textures/2k_saturn_ring_alpha.png", fw::TEXTURE_SRGB | fw::TEXTURE_CLAMP);
    state->cloudTexture = loadTexture(*state, "textures/2k_earth_clouds.jpg", fw::TEXTURE_SRGB);
    state->skyTexture = loadTexture(*state, "textures/2k_stars_milky_way.jpg", fw::TEXTURE_SRGB);

    state->orbits.resize(state->bodies.size());
    for (size_t i = 1; i < state->bodies.size(); ++i) {
        state->orbits[i].label = state->bodies[i].orbitLabel;
        buildOrbitMesh(state->bodies[i], state->orbits[i]);
    }

    state->cameraTarget = state->bodies[0].position;
    state->targetDistance = 56.0f;
    state->cameraDistance = 56.0f;
    state->focusedLine = "当前聚焦   " + state->bodies[0].info;

    if (api->setWindowTitle != nullptr) {
        api->setWindowTitle(api->user, "太阳系 · Solar System");
    }
    if (api->logMessage != nullptr) {
        char message[512];
        std::snprintf(message, sizeof(message),
                      "Solar system initialized: %zu planets + moon. Textures: Solar System Scope (CC BY 4.0).",
                      state->bodies.size() - 1);
        api->logMessage(api->user, fw::LogLevel::Info, message);
        if (api->getGpuName != nullptr) {
            std::snprintf(message, sizeof(message),
                          "Rendering on %s. Drag to orbit, scroll to zoom, 1-8 to focus a planet.",
                          api->getGpuName(api->user));
            api->logMessage(api->user, fw::LogLevel::Info, message);
        }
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
    const uint32_t width = info->width;
    const uint32_t height = info->height;

    output->meshCount = 0;
    output->labelCount = 0;
    output->overlayCount = 0;
    output->clearColor[0] = 0.003f;
    output->clearColor[1] = 0.004f;
    output->clearColor[2] = 0.008f;
    output->clearColor[3] = 1.0f;
    output->skyTextureId = state->skyTexture;
    output->lightPosition[0] = 0.0f;
    output->lightPosition[1] = 0.0f;
    output->lightPosition[2] = 0.0f;
    output->lightIntensity = 1.0f;
    output->lightColor[0] = 1.0f;
    output->lightColor[1] = 0.95f;
    output->lightColor[2] = 0.87f;
    output->exposure = 1.05f;
    output->ambientColor[0] = 0.015f;
    output->ambientColor[1] = 0.020f;
    output->ambientColor[2] = 0.035f;
    output->time = state->totalTime;

    state->totalTime += info->deltaTime;

    if (input.keyPressed[' '] != 0) {
        state->paused = !state->paused;
    }
    if (input.keyPressed['1'] != 0) setFocus(*state, 1);
    if (input.keyPressed['2'] != 0) setFocus(*state, 2);
    if (input.keyPressed['3'] != 0) setFocus(*state, 3);
    if (input.keyPressed['4'] != 0) setFocus(*state, 4);
    if (input.keyPressed['5'] != 0) setFocus(*state, 5);
    if (input.keyPressed['6'] != 0) setFocus(*state, 6);
    if (input.keyPressed['7'] != 0) setFocus(*state, 7);
    if (input.keyPressed['8'] != 0) setFocus(*state, 8);
    if (input.keyPressed['0'] != 0) setFocus(*state, 0);
    if (input.keyPressed[VK_TAB] != 0) {
        setFocus(*state, (state->focusIndex + 1) % static_cast<int>(state->bodies.size()));
    }
    if (input.keyPressed[VK_LEFT] != 0) {
        state->timeScaleIndex = std::max(state->timeScaleIndex - 1, 0);
    }
    if (input.keyPressed[VK_RIGHT] != 0) {
        state->timeScaleIndex =
            std::min(state->timeScaleIndex + 1, static_cast<int>(AppState::kTimeScales.size()) - 1);
    }
    if (input.keyPressed['L'] != 0) {
        state->showLabels = !state->showLabels;
    }
    if (input.keyPressed['O'] != 0) {
        state->showOrbits = !state->showOrbits;
    }
    if (input.keyPressed['H'] != 0) {
        state->showHud = !state->showHud;
    }
    if (input.keyPressed['R'] != 0) {
        state->simulationYears = 0.0;
        state->visualTime = 0.0f;
        state->timeScaleIndex = 3;
        state->paused = false;
        state->focusIndex = 0;
        state->cameraTarget = {0.0f, 0.0f, 0.0f};
        state->cameraDistance = 56.0f;
        state->targetDistance = 56.0f;
        state->cameraYaw = 0.75f;
        state->cameraPitch = 0.52f;
        state->showLabels = true;
        state->showOrbits = true;
        state->showHud = true;
        state->dragging = false;
    }

    const float timeScale = AppState::kTimeScales[static_cast<size_t>(state->timeScaleIndex)];
    if (!state->paused) {
        state->simulationYears += static_cast<double>(info->deltaTime) * static_cast<double>(timeScale);
        state->visualTime += info->deltaTime;
    }

    if (input.mouseButtons[0] != 0) {
        if (!state->dragging) {
            state->dragging = true;
            state->dragDistance = 0.0f;
            state->lastMouseX = input.mouseX;
            state->lastMouseY = input.mouseY;
        }
        const float deltaX = input.mouseX - state->lastMouseX;
        const float deltaY = input.mouseY - state->lastMouseY;
        state->dragDistance += std::fabs(deltaX) + std::fabs(deltaY);
        state->cameraYaw -= deltaX * 0.006f;
        state->cameraPitch = std::clamp(state->cameraPitch + deltaY * 0.006f, 0.04f, 1.48f);
        state->lastMouseX = input.mouseX;
        state->lastMouseY = input.mouseY;
    } else if (state->dragging) {
        state->dragging = false;
        if (state->dragDistance < 5.0f) {
            state->clicked = true;
        }
    }

    if (input.scrollDelta != 0.0f) {
        state->targetDistance *= std::exp(-input.scrollDelta * 0.13f);
        state->targetDistance = std::clamp(state->targetDistance, 0.35f, 90.0f);
    }

    for (size_t i = 1; i < state->bodies.size(); ++i) {
        Body& body = state->bodies[i];
        body.position = orbitPoint(body, meanAnomalyAt(body, state->simulationYears));
    }
    state->bodies[0].position = {0.0f, 0.0f, 0.0f};

    const Body& earth = state->bodies[3];
    const double moonAngle = kTwoPi * state->simulationYears / kMoonPeriodYears + kMoonPhase;
    const fw::Vec3 moonLocal = {static_cast<float>(std::cos(moonAngle) * kMoonOrbitRadius),
                                static_cast<float>(std::sin(moonAngle) * kMoonOrbitRadius * 0.18),
                                static_cast<float>(std::sin(moonAngle) * kMoonOrbitRadius)};
    state->moonPosition = earth.position + moonLocal;

    const Body& saturn = state->bodies[6];
    output->ringCenter[0] = saturn.position.x;
    output->ringCenter[1] = saturn.position.y;
    output->ringCenter[2] = saturn.position.z;
    output->ringInnerRadius = saturn.radius * 1.25f;
    output->ringOuterRadius = saturn.radius * 2.35f;
    output->ringNormal[0] = -std::sin(saturn.axialTilt);
    output->ringNormal[1] = std::cos(saturn.axialTilt);
    output->ringNormal[2] = 0.0f;
    output->ringShadowStrength = 0.65f;

    const float minimumDistance = std::max(state->bodies[state->focusIndex].radius * 2.2f, 0.30f);
    state->targetDistance = std::clamp(state->targetDistance, minimumDistance, 90.0f);

    const fw::Vec3 desiredTarget = state->bodies[state->focusIndex].position;
    if (state->focusIndex != 0 && state->cameraDistance < 10.0f) {
        // Close-ups need exact tracking; orbital motion otherwise shows as lag.
        state->cameraTarget = desiredTarget;
    } else {
        const float targetBlend = 1.0f - std::exp(-info->deltaTime * 10.0f);
        state->cameraTarget = state->cameraTarget + (desiredTarget - state->cameraTarget) * targetBlend;
    }

    const float distanceBlend = 1.0f - std::exp(-info->deltaTime * 6.0f);
    state->cameraDistance += (state->targetDistance - state->cameraDistance) * distanceBlend;

    const float cosPitch = std::cos(state->cameraPitch);
    const fw::Vec3 cameraPosition = {
        state->cameraTarget.x + state->cameraDistance * cosPitch * std::sin(state->cameraYaw),
        state->cameraTarget.y + state->cameraDistance * std::sin(state->cameraPitch),
        state->cameraTarget.z + state->cameraDistance * cosPitch * std::cos(state->cameraYaw),
    };

    const fw::Mat4 view = fw::lookAt(cameraPosition, state->cameraTarget, {0.0f, 1.0f, 0.0f});
    const float aspect = height > 0 ? static_cast<float>(width) / static_cast<float>(height) : 1.0f;
    const fw::Mat4 projection = fw::perspective(fw::radians(45.0f), aspect, 0.02f, 500.0f);
    const fw::Mat4 viewProj = projection * view;

    std::memcpy(output->viewProj, viewProj.data(), sizeof(output->viewProj));
    output->cameraPosition[0] = cameraPosition.x;
    output->cameraPosition[1] = cameraPosition.y;
    output->cameraPosition[2] = cameraPosition.z;

    // Screen-space-friendly label anchors: lift text above a body by roughly
    // its on-screen radius, so close-ups keep labels near the surface instead of
    // projecting a large world offset.
    const float tanHalfFov = std::tan(fw::radians(45.0f) * 0.5f);
    const fw::Vec3 cameraUp = fw::normalize({view.m[1], view.m[5], view.m[9]});
    auto labelAnchor = [&](const fw::Vec3& position, float worldRadius) {
        const fw::Vec3 offset = position - cameraPosition;
        const float distance = std::max(std::sqrt(fw::dot(offset, offset)), 0.01f);
        const float screenRadius = worldRadius / distance * (static_cast<float>(height) * 0.5f) / tanHalfFov;
        const float pixelLift = std::clamp(screenRadius + 18.0f, 24.0f, static_cast<float>(height) * 0.22f);
        const float worldLift = pixelLift * (2.0f * distance * tanHalfFov / static_cast<float>(height));
        return position + cameraUp * worldLift;
    };

    const float orbitFade = std::clamp((state->cameraDistance - 8.0f) / 14.0f, 0.0f, 1.0f);
    const bool showOrbitsNow = state->showOrbits && orbitFade > 0.02f;

    if (state->clicked) {
        state->clicked = false;
        const int picked = pickBody(viewProj, state->bodies, input.mouseX, input.mouseY, width, height);
        if (picked >= 0) {
            setFocus(*state, picked);
        }
    }

    for (size_t i = 0; i < state->bodies.size(); ++i) {
        const Body& body = state->bodies[i];
        const float spinAngle = state->visualTime * body.spinSpeed + static_cast<float>(body.phase);
        const fw::Mat4 model = makePlanetModel(body.position, body.radius, body.axialTilt, spinAngle);

        uint32_t flags = 0;
        float emissive = 1.0f;
        if (body.isSun) {
            flags |= fw::MATERIAL_UNLIT;
            emissive = 1.65f;
        }
        if (body.hasRings) {
            flags |= fw::MATERIAL_RECEIVES_RING_SHADOW;
        }
        addMesh(*output, state->sphereVertices, state->sphereIndices, body.textureId, flags, body.tint, 1.0f, model,
                body.specular, emissive, body.roughness, body.isSun ? fw::Vec3{} : body.position,
                body.isSun ? 0.0f : body.radius * 1.01f);
    }

    {
        const float spinAngle = state->visualTime * 0.12f + 1.7f;
        const fw::Mat4 moonModel = makePlanetModel(state->moonPosition, 0.065f, 0.1f, spinAngle);
        addMesh(*output, state->sphereVertices, state->sphereIndices, state->moonTexture, 0, {0.78f, 0.78f, 0.8f},
                1.0f, moonModel, 0.04f, 1.0f, 0.55f, state->moonPosition, 0.065f);
    }

    if (state->cloudTexture != 0) {
        const Body& body = state->bodies[3];
        const fw::Mat4 cloudModel = fw::translation(body.position) * fw::rotationZ(body.axialTilt) *
                                    fw::rotationY(state->visualTime * 0.52f + 0.8f) * fw::scaling(body.radius * 1.012f);
        addMesh(*output, state->sphereVertices, state->sphereIndices, state->cloudTexture, fw::MATERIAL_ADDITIVE,
                {0.42f, 0.48f, 0.58f}, 1.0f, cloudModel, 0.0f, 1.0f, 0.8f, {}, 0.0f);
    }

    if (state->ringTexture != 0) {
        const Body& body = state->bodies[6];
        const fw::Mat4 ringModel = makeRingModel(body.position, body.radius, body.axialTilt);
        addMesh(*output, state->ringVertices, state->ringIndices, state->ringTexture,
                fw::MATERIAL_TRANSPARENT | fw::MATERIAL_RING, {0.92f, 0.84f, 0.66f}, 1.0f, ringModel, 0.0f, 1.0f,
                1.0f, {}, 0.0f);
    }

    if (showOrbitsNow) {
        for (size_t i = 1; i < state->orbits.size(); ++i) {
            const bool selected = static_cast<int>(i) == state->focusIndex;
            const fw::Vec3 color = selected ? fw::Vec3{1.0f, 0.72f, 0.32f} : fw::Vec3{0.35f, 0.62f, 0.92f};
            const float alpha = (selected ? 0.85f : 0.30f) * orbitFade;
            addMesh(*output, state->orbits[i].vertices, state->orbits[i].indices, 0,
                    fw::MATERIAL_UNLIT | fw::MATERIAL_TRANSPARENT, color, alpha, fw::Mat4::identity(), 0.0f, 1.0f,
                    1.0f, {}, 0.0f);
        }
    }

    if (state->showLabels) {
        if (showOrbitsNow) {
            for (size_t i = 1; i < state->orbits.size(); ++i) {
                const bool selected = static_cast<int>(i) == state->focusIndex;
                addLabel(*output, state->orbits[i].label, state->orbits[i].labelPosition, selected ? 16.0f : 14.0f,
                         selected ? fw::Vec3{1.0f, 0.76f, 0.38f} : fw::Vec3{0.60f, 0.75f, 0.95f},
                         (selected ? 0.95f : 0.82f) * orbitFade);
            }
        }

        for (size_t i = 0; i < state->bodies.size(); ++i) {
            const Body& body = state->bodies[i];
            const bool selected = static_cast<int>(i) == state->focusIndex;
            const float worldRadius = body.radius * (body.hasRings ? 2.5f : 1.0f);
            const fw::Vec3 anchor = labelAnchor(body.position, worldRadius);
            addLabel(*output, body.name, anchor, selected ? 22.0f : 17.0f,
                     selected ? fw::Vec3{1.0f, 0.81f, 0.46f} : fw::Vec3{0.82f, 0.9f, 1.0f},
                     selected ? 1.0f : 0.86f);
        }

        if (state->focusIndex == 3 || state->cameraDistance < 4.0f) {
            const fw::Vec3 anchor = labelAnchor(state->moonPosition, 0.065f);
            addLabel(*output, state->moonName, anchor, 12.0f, {0.72f, 0.78f, 0.86f}, 0.75f);
        }
    }

    if (state->showHud) {
        state->focusedLine = "当前聚焦   " + state->bodies[state->focusIndex].info;
        char status[160];
        std::snprintf(status, sizeof(status), "时间流速 %.3g 年/秒   ·   %s", timeScale,
                      state->paused ? "已暂停" : "运行中");
        state->statusLine = status;

        addOverlay(*output, "太阳系模拟   SOLAR SYSTEM", 0.025f, 0.026f, 28.0f, {1.0f, 0.86f, 0.58f}, 1.0f);
        addOverlay(*output, state->focusedLine, 0.025f, 0.078f, 19.0f, {0.86f, 0.92f, 1.0f}, 0.95f);
        addOverlay(*output, state->statusLine, 0.025f, 0.115f, 15.0f, {0.62f, 0.85f, 0.78f}, 0.9f);
        addOverlay(*output, "1-8 聚焦行星   0 太阳   Tab 下一颗   鼠标拖拽 旋转   滚轮 缩放", 0.025f, 0.862f, 16.0f,
                   {0.58f, 0.66f, 0.78f}, 0.9f);
        addOverlay(*output, "空格 暂停   左右键 调速   L 标签   O 轨道   H 界面   R 重置", 0.025f, 0.898f, 16.0f,
                   {0.58f, 0.66f, 0.78f}, 0.9f);
        addOverlay(*output, "Textures: Solar System Scope · CC BY 4.0", 0.025f, 0.948f, 12.0f,
                   {0.42f, 0.48f, 0.58f}, 0.8f);
    }
}

FW_APP_EXPORT void fwAppShutdown(void* opaqueState) {
    auto* state = static_cast<AppState*>(opaqueState);
    if (state == nullptr) {
        return;
    }
    logInfo(*state, "Solar system app shutting down (state resets on hot reload).");
    delete state;
}
