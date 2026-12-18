#pragma once

#include "framework/AppApi.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

class TextureCache;

// Rasterizes UTF-8 text with GDI and turns labels/overlays into screen-space
// quads. Text textures are cached by string + raster size.
class TextRenderer {
public:
    struct Vertex {
        float x;
        float y;
        float u;
        float v;
        float r;
        float g;
        float b;
        float a;
    };

    struct Draw {
        uint32_t textureId = 0;
        uint32_t firstVertex = 0;
        uint32_t vertexCount = 0;
    };

    bool init(TextureCache& textureCache);
    void shutdown();

    void build(const fw::FrameOutput& scene, uint32_t viewportWidth, uint32_t viewportHeight,
               std::vector<Vertex>& outVertices, std::vector<Draw>& outDraws);

private:
    struct Rect {
        float x = 0.0f;
        float y = 0.0f;
        float width = 0.0f;
        float height = 0.0f;
    };

    struct TextTexture {
        uint32_t textureId = 0;
        uint32_t textureWidth = 0;
        uint32_t textureHeight = 0;
        uint32_t advanceWidth = 0;
        uint32_t advanceHeight = 0;
    };

    struct TextCacheEntry {
        TextTexture texture;
        uint64_t lastUsedFrame = 0;
    };

    const TextTexture* getTextTexture(const std::string& text, float pixelSize, float pixelScale);
    void trimCache();
    bool rasterize(const std::string& text, int rasterSize, TextTexture& outTexture);
    void addWorldLabel(const fw::LabelDraw& label, uint32_t width, uint32_t height, const float* viewProj,
                       float pixelScale, std::vector<Rect>& occupied, std::vector<Vertex>& vertices,
                       std::vector<Draw>& draws);
    void addQuad(const TextTexture& texture, float x, float y, float quadWidth, float quadHeight, float r, float g,
                 float b, float a, uint32_t width, uint32_t height, std::vector<Vertex>& vertices,
                 std::vector<Draw>& draws);

    TextureCache* textureCache_ = nullptr;
    std::unordered_map<std::string, TextCacheEntry> cache_;
    uint64_t frameNumber_ = 0;
};
