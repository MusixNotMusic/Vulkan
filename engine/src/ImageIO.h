#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace imageio {

// Decodes a PNG/JPEG/TGA/BMP (anything WIC supports) to tightly packed RGBA8.
// COM must be initialized on the calling thread (the engine does this).
bool loadRgba8(const std::filesystem::path& path, std::vector<uint8_t>& outPixels, uint32_t& outWidth,
               uint32_t& outHeight, std::string& error);

}  // namespace imageio
