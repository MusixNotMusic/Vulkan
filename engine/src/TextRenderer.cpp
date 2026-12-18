#include "TextRenderer.h"

#include "Log.h"
#include "TextureCache.h"
#include "Window.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <windows.h>

namespace {

int quantizeRasterSize(float requestedPixels) {
    static const int buckets[] = {16, 20, 24, 28, 32, 40, 48, 64};
    const int requested = std::clamp(static_cast<int>(std::lround(requestedPixels)), 16, 64);
    for (int bucket : buckets) {
        if (bucket >= requested) {
            return bucket;
        }
    }
    return 64;
}

}  // namespace

bool TextRenderer::init(TextureCache& textureCache) {
    textureCache_ = &textureCache;
    return true;
}

void TextRenderer::shutdown() {
    cache_.clear();
    frameNumber_ = 0;
    textureCache_ = nullptr;
}

const TextRenderer::TextTexture* TextRenderer::getTextTexture(const std::string& text, float pixelSize,
                                                              float pixelScale) {
    if (text.empty()) {
        return nullptr;
    }

    const float scaledPixels = pixelSize * pixelScale;
    // The raster size follows the window scale so labels stay crisp on high-DPI
    // displays, but it is quantized to avoid a new texture for every resize tick.
    const int rasterSize = quantizeRasterSize(scaledPixels * 1.25f);
    const std::string cacheKey = "@text|" + std::to_string(rasterSize) + "|" + text;

    if (const auto it = cache_.find(cacheKey); it != cache_.end()) {
        it->second.lastUsedFrame = frameNumber_;
        return &it->second.texture;
    }

    TextTexture texture;
    if (!rasterize(text, rasterSize, texture)) {
        return nullptr;
    }
    TextCacheEntry entry;
    entry.texture = texture;
    entry.lastUsedFrame = frameNumber_;
    return &cache_.emplace(cacheKey, entry).first->second.texture;
}

void TextRenderer::trimCache() {
    // HUD lines contain live values (camera altitude, sun angle, density...),
    // so every mouse orbit step can mint new strings. Bound the cache and hand
    // the least-recently-used textures back to TextureCache (which defers GPU
    // destruction until in-flight frames finish). Without this, a long orbit
    // exhausts the 512-texture pool and spams upload failures every frame.
    constexpr size_t kCacheLimit = 128;
    constexpr size_t kCacheTarget = 96;
    if (cache_.size() <= kCacheLimit) {
        return;
    }

    struct Candidate {
        std::string key;
        uint64_t lastUsedFrame = 0;
    };
    std::vector<Candidate> candidates;
    candidates.reserve(cache_.size());
    for (const auto& item : cache_) {
        candidates.push_back({item.first, item.second.lastUsedFrame});
    }
    std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
        return a.lastUsedFrame < b.lastUsedFrame;
    });

    for (const Candidate& candidate : candidates) {
        if (cache_.size() <= kCacheTarget) {
            break;
        }
        if (candidate.lastUsedFrame == frameNumber_) {
            break;  // never evict a string still needed by this frame
        }
        const auto it = cache_.find(candidate.key);
        if (it == cache_.end()) {
            continue;
        }
        textureCache_->releaseTexture(it->second.texture.textureId);
        cache_.erase(it);
    }
}

bool TextRenderer::rasterize(const std::string& text, int rasterSize, TextTexture& outTexture) {
    const std::wstring wideText = utf8ToWide(text);
    if (wideText.empty()) {
        return false;
    }

    HDC screenDc = GetDC(nullptr);
    HDC memoryDc = CreateCompatibleDC(screenDc);
    if (memoryDc == nullptr) {
        ReleaseDC(nullptr, screenDc);
        return false;
    }

    HFONT font = CreateFontW(-rasterSize, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                             DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
    if (font == nullptr) {
        DeleteDC(memoryDc);
        ReleaseDC(nullptr, screenDc);
        return false;
    }
    HGDIOBJ oldFont = SelectObject(memoryDc, font);

    SIZE extent = {};
    if (!GetTextExtentPoint32W(memoryDc, wideText.c_str(), static_cast<int>(wideText.size()), &extent) ||
        extent.cx <= 0 || extent.cy <= 0) {
        SelectObject(memoryDc, oldFont);
        DeleteObject(font);
        DeleteDC(memoryDc);
        ReleaseDC(nullptr, screenDc);
        return false;
    }

    const int padding = std::max(2, rasterSize / 8);
    const int textureWidth = extent.cx + padding * 2;
    const int textureHeight = extent.cy + padding * 2;

    BITMAPINFO bitmapInfo = {};
    bitmapInfo.bmiHeader.biSize = sizeof(bitmapInfo.bmiHeader);
    bitmapInfo.bmiHeader.biWidth = textureWidth;
    bitmapInfo.bmiHeader.biHeight = -textureHeight;
    bitmapInfo.bmiHeader.biPlanes = 1;
    bitmapInfo.bmiHeader.biBitCount = 32;
    bitmapInfo.bmiHeader.biCompression = BI_RGB;

    void* bitmapBits = nullptr;
    HBITMAP bitmap = CreateDIBSection(memoryDc, &bitmapInfo, DIB_RGB_COLORS, &bitmapBits, nullptr, 0);
    if (bitmap == nullptr || bitmapBits == nullptr) {
        if (bitmap != nullptr) {
            DeleteObject(bitmap);
        }
        SelectObject(memoryDc, oldFont);
        DeleteObject(font);
        DeleteDC(memoryDc);
        ReleaseDC(nullptr, screenDc);
        return false;
    }

    HGDIOBJ oldBitmap = SelectObject(memoryDc, bitmap);
    std::memset(bitmapBits, 0, static_cast<size_t>(textureWidth) * textureHeight * 4);

    SetBkMode(memoryDc, TRANSPARENT);
    SetBkColor(memoryDc, RGB(0, 0, 0));
    SetTextColor(memoryDc, RGB(255, 255, 255));
    SetTextAlign(memoryDc, TA_LEFT | TA_TOP);
    TextOutW(memoryDc, padding, padding, wideText.c_str(), static_cast<int>(wideText.size()));
    GdiFlush();

    std::vector<uint8_t> rgba(static_cast<size_t>(textureWidth) * textureHeight * 4);
    const auto* source = static_cast<const uint8_t*>(bitmapBits);
    for (size_t i = 0; i < static_cast<size_t>(textureWidth) * textureHeight; ++i) {
        const uint8_t blue = source[i * 4 + 0];
        const uint8_t green = source[i * 4 + 1];
        const uint8_t red = source[i * 4 + 2];
        const uint8_t alpha = std::max({blue, green, red});
        rgba[i * 4 + 0] = 255;
        rgba[i * 4 + 1] = 255;
        rgba[i * 4 + 2] = 255;
        rgba[i * 4 + 3] = alpha;
    }

    SelectObject(memoryDc, oldBitmap);
    DeleteObject(bitmap);
    SelectObject(memoryDc, oldFont);
    DeleteObject(font);
    DeleteDC(memoryDc);
    ReleaseDC(nullptr, screenDc);

    const std::string textureKey = "@texture|text|" + std::to_string(rasterSize) + "|" + text;
    const uint32_t textureId =
        textureCache_->createFromPixels(textureKey, rgba.data(), static_cast<uint32_t>(textureWidth),
                                        static_cast<uint32_t>(textureHeight), false, true);    if (textureId == 0 && textureKey != "@white") {
        logging::warn("[text] Could not upload a text texture for '%s'.", text.c_str());
        return false;
    }

    outTexture.textureId = textureId;
    outTexture.textureWidth = static_cast<uint32_t>(textureWidth);
    outTexture.textureHeight = static_cast<uint32_t>(textureHeight);
    outTexture.advanceWidth = static_cast<uint32_t>(extent.cx);
    outTexture.advanceHeight = static_cast<uint32_t>(extent.cy);
    return true;
}

void TextRenderer::build(const fw::FrameOutput& scene, uint32_t viewportWidth, uint32_t viewportHeight,
                         std::vector<Vertex>& outVertices, std::vector<Draw>& outDraws) {
    outVertices.clear();
    outDraws.clear();
    ++frameNumber_;
    if (viewportWidth == 0 || viewportHeight == 0 || textureCache_ == nullptr) {
        return;
    }

    const float pixelScale = static_cast<float>(viewportHeight) / 800.0f;
    std::vector<Rect> occupied;

    struct OverlayPlacement {
        const TextTexture* text = nullptr;
        const fw::OverlayText* overlay = nullptr;
        float x = 0.0f;
        float y = 0.0f;
        float width = 0.0f;
        float height = 0.0f;
    };

    // Lay out and reserve HUD text first so world labels avoid it, but draw the
    // HUD last (on top).
    std::vector<OverlayPlacement> overlays;
    const uint32_t overlayCount = std::min(scene.overlayCount, FW_MAX_OVERLAYS_PER_FRAME);
    overlays.reserve(overlayCount);
    for (uint32_t i = 0; i < overlayCount; ++i) {
        const fw::OverlayText& overlay = scene.overlays[i];
        if (overlay.text == nullptr || overlay.text[0] == '\0') {
            continue;
        }
        const TextTexture* text = getTextTexture(overlay.text, overlay.sizePx, pixelScale);
        if (text == nullptr) {
            continue;
        }
        const float quadHeight = overlay.sizePx * pixelScale * (static_cast<float>(text->textureHeight) /
                                                                static_cast<float>(text->advanceHeight));
        const float quadWidth = quadHeight * (static_cast<float>(text->textureWidth) /
                                              static_cast<float>(text->textureHeight));
        const float x = overlay.x * static_cast<float>(viewportWidth);
        const float y = overlay.y * static_cast<float>(viewportHeight);

        OverlayPlacement placement;
        placement.text = text;
        placement.overlay = &overlay;
        placement.x = x;
        placement.y = y;
        placement.width = quadWidth;
        placement.height = quadHeight;
        overlays.push_back(placement);

        occupied.push_back({x - 2.0f, y - 2.0f, quadWidth + 4.0f, quadHeight + 4.0f});
    }

    const uint32_t labelCount = std::min(scene.labelCount, FW_MAX_LABELS_PER_FRAME);
    std::array<uint32_t, FW_MAX_LABELS_PER_FRAME> labelOrder = {};
    for (uint32_t i = 0; i < labelCount; ++i) {
        labelOrder[i] = i;
    }
    std::sort(labelOrder.begin(), labelOrder.begin() + labelCount, [&](uint32_t a, uint32_t b) {
        return scene.labels[a].sizePx > scene.labels[b].sizePx;
    });

    for (uint32_t i = 0; i < labelCount; ++i) {
        const fw::LabelDraw& label = scene.labels[labelOrder[i]];
        if (label.text == nullptr || label.text[0] == '\0') {
            continue;
        }
        addWorldLabel(label, viewportWidth, viewportHeight, scene.viewProj, pixelScale, occupied, outVertices,
                      outDraws);
    }

    for (const OverlayPlacement& placement : overlays) {
        const float shadowOffset = std::max(1.0f, 2.0f * pixelScale);
        addQuad(*placement.text, placement.x + shadowOffset, placement.y + shadowOffset, placement.width,
                placement.height, 0.0f, 0.0f, 0.0f, placement.overlay->color[3] * 0.8f, viewportWidth,
                viewportHeight, outVertices, outDraws);
        addQuad(*placement.text, placement.x, placement.y, placement.width, placement.height,
                placement.overlay->color[0], placement.overlay->color[1], placement.overlay->color[2],
                placement.overlay->color[3], viewportWidth, viewportHeight, outVertices, outDraws);
    }

    trimCache();
}

void TextRenderer::addWorldLabel(const fw::LabelDraw& label, uint32_t width, uint32_t height,
                                 const float* viewProj, float pixelScale, std::vector<Rect>& occupied,
                                 std::vector<Vertex>& vertices, std::vector<Draw>& draws) {
    const float* m = viewProj;
    const float clipX = m[0] * label.position[0] + m[4] * label.position[1] + m[8] * label.position[2] + m[12];
    const float clipY = m[1] * label.position[0] + m[5] * label.position[1] + m[9] * label.position[2] + m[13];
    const float clipZ = m[2] * label.position[0] + m[6] * label.position[1] + m[10] * label.position[2] + m[14];
    const float clipW = m[3] * label.position[0] + m[7] * label.position[1] + m[11] * label.position[2] + m[15];
    if (clipW <= 0.001f || clipZ < -clipW) {
        return;
    }

    const float ndcX = clipX / clipW;
    const float ndcY = clipY / clipW;
    const float screenX = (ndcX * 0.5f + 0.5f) * static_cast<float>(width);
    const float screenY = (1.0f - (ndcY * 0.5f + 0.5f)) * static_cast<float>(height);

    const TextTexture* text = getTextTexture(label.text, label.sizePx, pixelScale);
    if (text == nullptr) {
        return;
    }

    const float quadHeight = label.sizePx * pixelScale * (static_cast<float>(text->textureHeight) /
                                                         static_cast<float>(text->advanceHeight));
    const float quadWidth = quadHeight * (static_cast<float>(text->textureWidth) /
                                          static_cast<float>(text->textureHeight));
    const float baseX = screenX - quadWidth * 0.5f;
    const float baseY = screenY - quadHeight;

    if (baseX > static_cast<float>(width) || baseY > static_cast<float>(height) || baseX + quadWidth < 0.0f ||
        baseY + quadHeight < 0.0f) {
        return;
    }

    float placedX = baseX;
    float placedY = baseY;
    bool placed = false;
    const float step = quadHeight + 3.0f * pixelScale;
    const float attempts[5] = {0.0f, -step, step, -2.0f * step, 2.0f * step};
    for (float offset : attempts) {
        placedY = baseY + offset;
        if (placedY < 2.0f * pixelScale || placedY + quadHeight > static_cast<float>(height) - 2.0f * pixelScale) {
            continue;
        }
        const Rect candidate = {placedX - 2.0f, placedY - 2.0f, quadWidth + 4.0f, quadHeight + 4.0f};
        bool overlaps = false;
        for (const Rect& other : occupied) {
            if (candidate.x < other.x + other.width && candidate.x + candidate.width > other.x &&
                candidate.y < other.y + other.height && candidate.y + candidate.height > other.y) {
                overlaps = true;
                break;
            }
        }
        if (!overlaps) {
            placed = true;
            occupied.push_back(candidate);
            break;
        }
    }
    if (!placed) {
        return;
    }

    const float shadowOffset = std::max(1.0f, 1.5f * pixelScale);
    addQuad(*text, placedX + shadowOffset, placedY + shadowOffset, quadWidth, quadHeight, 0.0f, 0.0f, 0.0f,
            label.color[3] * 0.75f, width, height, vertices, draws);
    addQuad(*text, placedX, placedY, quadWidth, quadHeight, label.color[0], label.color[1], label.color[2],
            label.color[3], width, height, vertices, draws);
}

void TextRenderer::addQuad(const TextTexture& texture, float x, float y, float quadWidth, float quadHeight, float r,
                           float g, float b, float a, uint32_t width, uint32_t height,
                           std::vector<Vertex>& vertices, std::vector<Draw>& draws) {
    const float ndcLeft = x / static_cast<float>(width) * 2.0f - 1.0f;
    const float ndcRight = (x + quadWidth) / static_cast<float>(width) * 2.0f - 1.0f;
    const float ndcTop = 1.0f - y / static_cast<float>(height) * 2.0f;
    const float ndcBottom = 1.0f - (y + quadHeight) / static_cast<float>(height) * 2.0f;

    const uint32_t firstVertex = static_cast<uint32_t>(vertices.size());
    auto push = [&](float px, float py, float u, float v) {
        vertices.push_back({px, py, u, v, r, g, b, a});
    };

    // Two triangles, top-left origin.
    push(ndcLeft, ndcTop, 0.0f, 0.0f);
    push(ndcRight, ndcTop, 1.0f, 0.0f);
    push(ndcRight, ndcBottom, 1.0f, 1.0f);
    push(ndcLeft, ndcTop, 0.0f, 0.0f);
    push(ndcRight, ndcBottom, 1.0f, 1.0f);
    push(ndcLeft, ndcBottom, 0.0f, 1.0f);

    if (!draws.empty() && draws.back().textureId == texture.textureId) {
        draws.back().vertexCount += 6;
    } else {
        draws.push_back({texture.textureId, firstVertex, 6});
    }
}
