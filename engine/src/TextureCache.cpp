#include "TextureCache.h"

#include "ImageIO.h"
#include "Log.h"
#include "VulkanContext.h"
#include "framework/AppApi.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <system_error>
#include <utility>
#include <vector>

namespace {

constexpr uint32_t kMaxTextures = 512;

void transitionMips(VkCommandBuffer commandBuffer, VkImage image, VkImageLayout oldLayout, VkImageLayout newLayout,
                    uint32_t baseMipLevel, uint32_t mipLevelCount, VkAccessFlags srcAccess, VkAccessFlags dstAccess,
                    VkPipelineStageFlags srcStage, VkPipelineStageFlags dstStage) {
    VkImageMemoryBarrier barrier = {};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.srcAccessMask = srcAccess;
    barrier.dstAccessMask = dstAccess;
    barrier.oldLayout = oldLayout;
    barrier.newLayout = newLayout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, baseMipLevel, mipLevelCount, 0, 1};

    vkCmdPipelineBarrier(commandBuffer, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &barrier);
}

VkSampler createSampler(VkDevice device, bool clamp) {
    VkSamplerCreateInfo createInfo = {};
    createInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    createInfo.magFilter = VK_FILTER_LINEAR;
    createInfo.minFilter = VK_FILTER_LINEAR;
    createInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    const VkSamplerAddressMode addressMode = clamp ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT;
    createInfo.addressModeU = addressMode;
    createInfo.addressModeV = addressMode;
    createInfo.addressModeW = addressMode;
    createInfo.minLod = 0.0f;
    createInfo.maxLod = VK_LOD_CLAMP_NONE;
    createInfo.anisotropyEnable = VK_FALSE;
    createInfo.compareEnable = VK_FALSE;
    createInfo.borderColor = VK_BORDER_COLOR_INT_OPAQUE_BLACK;

    VkSampler sampler = VK_NULL_HANDLE;
    if (vkCreateSampler(device, &createInfo, nullptr, &sampler) != VK_SUCCESS) {
        return VK_NULL_HANDLE;
    }
    return sampler;
}

void downsampleVolume(const std::vector<uint8_t>& src, uint32_t srcWidth, uint32_t srcHeight, uint32_t srcDepth,
                      std::vector<uint8_t>& dst, uint32_t dstWidth, uint32_t dstHeight, uint32_t dstDepth,
                      uint32_t channels) {
    dst.resize(static_cast<size_t>(dstWidth) * dstHeight * dstDepth * channels);
    for (uint32_t z = 0; z < dstDepth; ++z) {
        for (uint32_t y = 0; y < dstHeight; ++y) {
            for (uint32_t x = 0; x < dstWidth; ++x) {
                uint32_t sums[4] = {0, 0, 0, 0};
                for (uint32_t dz = 0; dz < 2; ++dz) {
                    const uint32_t sz = std::min(z * 2 + dz, srcDepth - 1);
                    for (uint32_t dy = 0; dy < 2; ++dy) {
                        const uint32_t sy = std::min(y * 2 + dy, srcHeight - 1);
                        for (uint32_t dx = 0; dx < 2; ++dx) {
                            const uint32_t sx = std::min(x * 2 + dx, srcWidth - 1);
                            const size_t srcIndex =
                                ((static_cast<size_t>(sz) * srcHeight + sy) * srcWidth + sx) * channels;
                            for (uint32_t c = 0; c < channels; ++c) {
                                sums[c] += src[srcIndex + c];
                            }
                        }
                    }
                }
                const size_t dstIndex = ((static_cast<size_t>(z) * dstHeight + y) * dstWidth + x) * channels;
                for (uint32_t c = 0; c < channels; ++c) {
                    dst[dstIndex + c] = static_cast<uint8_t>((sums[c] + 4) / 8);
                }
            }
        }
    }
}

}  // namespace

bool TextureCache::init(VulkanContext& context, uint32_t framesInFlight) {
    context_ = &context;
    retireDelayFrames_ = std::max(1u, framesInFlight);

    VkDescriptorSetLayoutBinding bindings[2] = {};
    bindings[0].binding = 0;
    bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[0].descriptorCount = 1;
    bindings[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    bindings[1].binding = 1;
    bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[1].descriptorCount = 1;
    bindings[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo layoutCreateInfo = {};
    layoutCreateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutCreateInfo.bindingCount = 2;
    layoutCreateInfo.pBindings = bindings;
    if (vkCreateDescriptorSetLayout(context.device, &layoutCreateInfo, nullptr, &setLayout_) != VK_SUCCESS) {
        logging::error("Could not create the texture descriptor set layout.");
        return false;
    }

    VkDescriptorPoolSize poolSize = {};
    poolSize.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    poolSize.descriptorCount = kMaxTextures * 2;

    VkDescriptorPoolCreateInfo poolCreateInfo = {};
    poolCreateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolCreateInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    poolCreateInfo.maxSets = kMaxTextures;
    poolCreateInfo.poolSizeCount = 1;
    poolCreateInfo.pPoolSizes = &poolSize;
    if (vkCreateDescriptorPool(context.device, &poolCreateInfo, nullptr, &descriptorPool_) != VK_SUCCESS) {
        logging::error("Could not create the texture descriptor pool.");
        return false;
    }

    samplerRepeat_ = createSampler(context.device, false);
    samplerClamp_ = createSampler(context.device, true);
    if (samplerRepeat_ == VK_NULL_HANDLE || samplerClamp_ == VK_NULL_HANDLE) {
        logging::error("Could not create texture samplers.");
        return false;
    }

    const uint8_t whitePixel[4] = {255, 255, 255, 255};
    const uint32_t whiteId = createTexture("@white", whitePixel, 1, 1, false, true);
    if (whiteId != 0) {
        logging::error("Could not create the default white texture.");
        return false;
    }
    // 1x1x1 zero volume bound to scene-set binding 1 when no cloud volume is active.
    const uint8_t zeroVoxel = 0;
    whiteVolumeId_ = createVolumeTexture("@white_volume", &zeroVoxel, 1, 1, 1, true);
    if (whiteVolumeId_ == 0) {
        logging::error("Could not create the default empty volume texture.");
        return false;
    }
    return true;
}

void TextureCache::shutdown() {
    if (context_ == nullptr || context_->device == VK_NULL_HANDLE) {
        return;
    }

    for (Texture& texture : textures_) {
        destroyTexture(texture);
    }
    for (PendingUpload& upload : pendingUploads_) {
        if (upload.stagingBuffer != VK_NULL_HANDLE) {
            vkDestroyBuffer(context_->device, upload.stagingBuffer, nullptr);
        }
        if (upload.stagingMemory != VK_NULL_HANDLE) {
            vkFreeMemory(context_->device, upload.stagingMemory, nullptr);
        }
    }
    for (PendingDynamicUpdate& update : pendingDynamicUpdates_) {
        if (update.stagingBuffer != VK_NULL_HANDLE) {
            vkDestroyBuffer(context_->device, update.stagingBuffer, nullptr);
        }
        if (update.stagingMemory != VK_NULL_HANDLE) {
            vkFreeMemory(context_->device, update.stagingMemory, nullptr);
        }
    }
    for (RetiredStaging& staging : retiredStaging_) {
        if (staging.buffer != VK_NULL_HANDLE) {
            vkDestroyBuffer(context_->device, staging.buffer, nullptr);
        }
        if (staging.memory != VK_NULL_HANDLE) {
            vkFreeMemory(context_->device, staging.memory, nullptr);
        }
    }
    textures_.clear();
    freeSlots_.clear();
    retired_.clear();
    pendingUploads_.clear();
    pendingDynamicUpdates_.clear();
    retiredStaging_.clear();
    cache_.clear();

    if (samplerRepeat_ != VK_NULL_HANDLE) {
        vkDestroySampler(context_->device, samplerRepeat_, nullptr);
        samplerRepeat_ = VK_NULL_HANDLE;
    }
    if (samplerClamp_ != VK_NULL_HANDLE) {
        vkDestroySampler(context_->device, samplerClamp_, nullptr);
        samplerClamp_ = VK_NULL_HANDLE;
    }
    if (descriptorPool_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(context_->device, descriptorPool_, nullptr);
        descriptorPool_ = VK_NULL_HANDLE;
    }
    if (setLayout_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(context_->device, setLayout_, nullptr);
        setLayout_ = VK_NULL_HANDLE;
    }
    context_ = nullptr;
}

void TextureCache::destroyTexture(Texture& texture) {
    if (context_ == nullptr || context_->device == VK_NULL_HANDLE) {
        return;
    }
    if (texture.descriptorSet != VK_NULL_HANDLE) {
        vkFreeDescriptorSets(context_->device, descriptorPool_, 1, &texture.descriptorSet);
        texture.descriptorSet = VK_NULL_HANDLE;
    }
    if (texture.view != VK_NULL_HANDLE) {
        vkDestroyImageView(context_->device, texture.view, nullptr);
        texture.view = VK_NULL_HANDLE;
    }
    if (texture.image != VK_NULL_HANDLE) {
        vkDestroyImage(context_->device, texture.image, nullptr);
        texture.image = VK_NULL_HANDLE;
    }
    if (texture.memory != VK_NULL_HANDLE) {
        vkFreeMemory(context_->device, texture.memory, nullptr);
        texture.memory = VK_NULL_HANDLE;
    }
    texture.alive = false;
}

bool TextureCache::hasTextureSlot() const {
    return !freeSlots_.empty() || textures_.size() < kMaxTextures;
}

uint32_t TextureCache::storeTexture(const std::string& cacheKey, Texture texture) {
    uint32_t id = 0;
    if (!freeSlots_.empty()) {
        id = freeSlots_.back();
        freeSlots_.pop_back();
        textures_[id] = std::move(texture);
    } else {
        id = static_cast<uint32_t>(textures_.size());
        textures_.push_back(std::move(texture));
    }
    if (!cacheKey.empty()) {
        cache_[cacheKey] = id;
    }
    return id;
}

void TextureCache::releaseTexture(uint32_t id) {
    if (id >= textures_.size() || !textures_[id].alive) {
        return;
    }
    textures_[id].alive = false;
    for (auto it = cache_.begin(); it != cache_.end();) {
        if (it->second == id) {
            it = cache_.erase(it);
        } else {
            ++it;
        }
    }
    retired_.push_back({id, retireDelayFrames_});
}

void TextureCache::collectReleased() {
    if (context_ == nullptr || context_->device == VK_NULL_HANDLE) {
        return;
    }
    for (size_t i = 0; i < retired_.size();) {
        RetiredTexture& entry = retired_[i];
        if (entry.remainingFrames > 0) {
            --entry.remainingFrames;
        }
        if (entry.remainingFrames == 0) {
            const uint32_t id = entry.id;
            destroyTexture(textures_[id]);
            freeSlots_.push_back(id);
            retired_[i] = retired_.back();
            retired_.pop_back();
        } else {
            ++i;
        }
    }
    for (size_t i = 0; i < retiredStaging_.size();) {
        RetiredStaging& entry = retiredStaging_[i];
        if (entry.remainingFrames > 0) {
            --entry.remainingFrames;
        }
        if (entry.remainingFrames == 0) {
            if (entry.buffer != VK_NULL_HANDLE) {
                vkDestroyBuffer(context_->device, entry.buffer, nullptr);
            }
            if (entry.memory != VK_NULL_HANDLE) {
                vkFreeMemory(context_->device, entry.memory, nullptr);
            }
            retiredStaging_[i] = retiredStaging_.back();
            retiredStaging_.pop_back();
        } else {
            ++i;
        }
    }
}

void TextureCache::recordTextureUpload(VkCommandBuffer commandBuffer, const Texture& texture, VkBuffer stagingBuffer,
                                       uint32_t width, uint32_t height, uint32_t mipLevels) {
    transitionMips(commandBuffer, texture.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
                   mipLevels, 0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                   VK_PIPELINE_STAGE_TRANSFER_BIT);

    VkBufferImageCopy copyRegion = {};
    copyRegion.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copyRegion.imageExtent = {width, height, 1};
    vkCmdCopyBufferToImage(commandBuffer, stagingBuffer, texture.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                           &copyRegion);

    for (uint32_t mip = 1; mip < mipLevels; ++mip) {
        transitionMips(commandBuffer, texture.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                       VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, mip - 1, 1, VK_ACCESS_TRANSFER_WRITE_BIT,
                       VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);

        VkImageBlit blit = {};
        blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, mip - 1, 0, 1};
        blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, mip, 0, 1};
        blit.srcOffsets[1] = {static_cast<int32_t>(std::max(width >> (mip - 1), 1u)),
                              static_cast<int32_t>(std::max(height >> (mip - 1), 1u)), 1};
        blit.dstOffsets[1] = {static_cast<int32_t>(std::max(width >> mip, 1u)),
                              static_cast<int32_t>(std::max(height >> mip, 1u)), 1};
        vkCmdBlitImage(commandBuffer, texture.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, texture.image,
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
    }

    std::vector<VkImageMemoryBarrier> finalBarriers(mipLevels);
    for (uint32_t mip = 0; mip < mipLevels; ++mip) {
        VkImageMemoryBarrier& barrier = finalBarriers[mip];
        barrier = {};
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.oldLayout = (mip + 1 == mipLevels) ? VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL
                                                   : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        barrier.srcAccessMask = (mip + 1 == mipLevels) ? VK_ACCESS_TRANSFER_WRITE_BIT : VK_ACCESS_TRANSFER_READ_BIT;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = texture.image;
        barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, mip, 1, 0, 1};
    }
    vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0,
                         nullptr, 0, nullptr, mipLevels, finalBarriers.data());
}

void TextureCache::recordPendingUploads(VkCommandBuffer commandBuffer) {
    if (commandBuffer == VK_NULL_HANDLE || context_ == nullptr) {
        return;
    }
    for (PendingUpload& upload : pendingUploads_) {
        if (upload.textureId < textures_.size()) {
            recordTextureUpload(commandBuffer, textures_[upload.textureId], upload.stagingBuffer, upload.width,
                                upload.height, upload.mipLevels);
        }
        retiredStaging_.push_back({upload.stagingBuffer, upload.stagingMemory, retireDelayFrames_});
    }
    pendingUploads_.clear();

    // Dynamic weather textures: full-surface replace into the existing base
    // mip, then regenerate the full mip chain on the GPU. The previous layout
    // is tracked so the barrier orders against earlier frame reads when the
    // texture is updated again.
    for (PendingDynamicUpdate& update : pendingDynamicUpdates_) {
        if (update.textureId < textures_.size() && textures_[update.textureId].alive &&
            textures_[update.textureId].width == update.width && textures_[update.textureId].height == update.height) {
            Texture& texture = textures_[update.textureId];
            const uint32_t mipLevels = std::max(texture.mipLevels, 1u);
            const bool wasUndefined = texture.layout == VK_IMAGE_LAYOUT_UNDEFINED;
            VkImageMemoryBarrier toTransfer = {};
            toTransfer.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            toTransfer.srcAccessMask = wasUndefined ? 0 : VK_ACCESS_SHADER_READ_BIT;
            toTransfer.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            toTransfer.oldLayout = texture.layout;
            toTransfer.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            toTransfer.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            toTransfer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            toTransfer.image = texture.image;
            toTransfer.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, mipLevels, 0, 1};
            vkCmdPipelineBarrier(commandBuffer, wasUndefined ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT
                                                             : VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                 VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toTransfer);

            VkBufferImageCopy copyRegion = {};
            copyRegion.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            copyRegion.imageExtent = {update.width, update.height, 1};
            vkCmdCopyBufferToImage(commandBuffer, update.stagingBuffer, texture.image,
                                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copyRegion);

            for (uint32_t mip = 1; mip < mipLevels; ++mip) {
                transitionMips(commandBuffer, texture.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                               VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, mip - 1, 1, VK_ACCESS_TRANSFER_WRITE_BIT,
                               VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                               VK_PIPELINE_STAGE_TRANSFER_BIT);
                VkImageBlit blit = {};
                blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, mip - 1, 0, 1};
                blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, mip, 0, 1};
                blit.srcOffsets[1] = {static_cast<int32_t>(std::max(update.width >> (mip - 1), 1u)),
                                      static_cast<int32_t>(std::max(update.height >> (mip - 1), 1u)), 1};
                blit.dstOffsets[1] = {static_cast<int32_t>(std::max(update.width >> mip, 1u)),
                                      static_cast<int32_t>(std::max(update.height >> mip, 1u)), 1};
                vkCmdBlitImage(commandBuffer, texture.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, texture.image,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
            }

            std::vector<VkImageMemoryBarrier> finalBarriers(mipLevels);
            for (uint32_t mip = 0; mip < mipLevels; ++mip) {
                VkImageMemoryBarrier& barrier = finalBarriers[mip];
                barrier = {};
                barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
                const bool last = (mip + 1 == mipLevels);
                barrier.oldLayout = last ? VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
                barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                barrier.srcAccessMask = last ? VK_ACCESS_TRANSFER_WRITE_BIT : VK_ACCESS_TRANSFER_READ_BIT;
                barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
                barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                barrier.image = texture.image;
                barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, mip, 1, 0, 1};
            }
            vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                 0, 0, nullptr, 0, nullptr, mipLevels, finalBarriers.data());
            texture.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        }
        retiredStaging_.push_back({update.stagingBuffer, update.stagingMemory, retireDelayFrames_});
    }
    pendingDynamicUpdates_.clear();
}

uint32_t TextureCache::loadFromFile(const std::filesystem::path& path, uint32_t flags) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) {
        logging::error("[texture] File not found: %s", path.string().c_str());
        return 0;
    }

    const std::filesystem::path absolutePath = std::filesystem::absolute(path, ec);
    const std::string cacheKey =
        absolutePath.string() + "|" + std::to_string(flags);
    if (const auto it = cache_.find(cacheKey); it != cache_.end()) {
        return it->second;
    }

    if ((flags & fw::TEXTURE_VOLUME) != 0) {
        return loadVolumeFromFile(absolutePath, cacheKey, flags);
    }

    // Raw RGBA16F 2D textures ("H2D1" header, used for atmosphere LUTs) are
    // detected by magic before falling back to the 8-bit image loader.
    {
        std::ifstream probe(absolutePath, std::ios::binary);
        char magic[4] = {};
        if (probe.read(magic, 4) && std::memcmp(magic, "H2D1", 4) == 0) {
            return loadRgba16fFromFile(absolutePath, cacheKey, flags);
        }
    }

    std::vector<uint8_t> pixels;
    uint32_t width = 0;
    uint32_t height = 0;
    std::string error;
    if (!imageio::loadRgba8(absolutePath, pixels, width, height, error)) {
        logging::error("[texture] Could not load '%s': %s", absolutePath.string().c_str(), error.c_str());
        return 0;
    }

    const bool srgb = (flags & fw::TEXTURE_SRGB) != 0;
    const bool clamp = (flags & fw::TEXTURE_CLAMP) != 0;
    const uint32_t id = createTexture(cacheKey, pixels.data(), width, height, srgb, clamp);
    if (id == 0 && cacheKey != "@white") {
        logging::error("[texture] Upload failed for '%s'.", absolutePath.string().c_str());
        return 0;
    }

    logging::info("[texture] %s (%ux%u, %s%s)", absolutePath.filename().string().c_str(), width, height,
              srgb ? "sRGB" : "linear", clamp ? ", clamp" : "");
    return id;
}

uint32_t TextureCache::loadVolumeFromFile(const std::filesystem::path& absolutePath, const std::string& cacheKey,
                                          uint32_t flags) {
    std::ifstream file(absolutePath, std::ios::binary | std::ios::ate);
    if (!file) {
        logging::error("[texture] Could not open volume: %s", absolutePath.string().c_str());
        return 0;
    }
    const std::streamoff fileSize = file.tellg();
    if (fileSize < 16) {
        logging::error("[texture] Volume file too small: %s", absolutePath.string().c_str());
        return 0;
    }
    file.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<size_t>(fileSize));
    if (!file.read(reinterpret_cast<char*>(bytes.data()), fileSize)) {
        logging::error("[texture] Could not read volume: %s", absolutePath.string().c_str());
        return 0;
    }
    uint32_t channels = 0;
    if (std::memcmp(bytes.data(), "V3D1", 4) == 0) {
        channels = 1;
    } else if (std::memcmp(bytes.data(), "V4D1", 4) == 0) {
        channels = 4;
    } else {
        logging::error("[texture] Invalid volume header: %s", absolutePath.string().c_str());
        return 0;
    }
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t depth = 0;
    std::memcpy(&width, bytes.data() + 4, sizeof(width));
    std::memcpy(&height, bytes.data() + 8, sizeof(height));
    std::memcpy(&depth, bytes.data() + 12, sizeof(depth));
    if (width == 0 || height == 0 || depth == 0) {
        logging::error("[texture] Invalid volume dimensions: %s", absolutePath.string().c_str());
        return 0;
    }
    const uint64_t expectedPayload = static_cast<uint64_t>(width) * height * depth * channels;
    if (bytes.size() - 16 != expectedPayload) {
        logging::error("[texture] Volume size mismatch for %s: %llu bytes, expected %llu.",
                       absolutePath.string().c_str(), static_cast<unsigned long long>(bytes.size() - 16),
                       static_cast<unsigned long long>(expectedPayload));
        return 0;
    }
    const bool clamp = (flags & fw::TEXTURE_CLAMP) != 0;
    const uint32_t id = createVolumeTexture(cacheKey, bytes.data() + 16, width, height, depth, clamp, channels);
    if (id == 0) {
        logging::error("[texture] Volume upload failed for '%s'.", absolutePath.string().c_str());
        return 0;
    }
    logging::info("[texture] %s (%ux%ux%u, %s volume, mipmapped, %s)", absolutePath.filename().string().c_str(),
                  width, height, depth, channels == 4 ? "rgba8" : "r8", clamp ? "clamp" : "repeat");
    return id;
}

uint32_t TextureCache::loadRgba16fFromFile(const std::filesystem::path& absolutePath, const std::string& cacheKey,
                                           uint32_t flags) {
    std::ifstream file(absolutePath, std::ios::binary | std::ios::ate);
    if (!file) {
        logging::error("[texture] Could not open RGBA16F texture: %s", absolutePath.string().c_str());
        return 0;
    }
    const std::streamoff fileSize = file.tellg();
    if (fileSize < 12) {
        logging::error("[texture] RGBA16F texture too small: %s", absolutePath.string().c_str());
        return 0;
    }
    file.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<size_t>(fileSize));
    if (!file.read(reinterpret_cast<char*>(bytes.data()), fileSize)) {
        logging::error("[texture] Could not read RGBA16F texture: %s", absolutePath.string().c_str());
        return 0;
    }
    if (std::memcmp(bytes.data(), "H2D1", 4) != 0) {
        logging::error("[texture] Invalid RGBA16F texture header: %s", absolutePath.string().c_str());
        return 0;
    }
    uint32_t width = 0;
    uint32_t height = 0;
    std::memcpy(&width, bytes.data() + 4, sizeof(width));
    std::memcpy(&height, bytes.data() + 8, sizeof(height));
    if (width == 0 || height == 0 || width > 16384 || height > 16384) {
        logging::error("[texture] Invalid RGBA16F texture dimensions: %s", absolutePath.string().c_str());
        return 0;
    }
    const uint64_t expectedPayload = static_cast<uint64_t>(width) * height * 4 * 2;
    if (static_cast<uint64_t>(bytes.size() - 12) != expectedPayload) {
        logging::error("[texture] RGBA16F texture size mismatch for %s: %llu bytes, expected %llu.",
                       absolutePath.string().c_str(), static_cast<unsigned long long>(bytes.size() - 12),
                       static_cast<unsigned long long>(expectedPayload));
        return 0;
    }
    if (!hasTextureSlot()) {
        logging::error("[texture] Texture limit (%u) reached.", kMaxTextures);
        return 0;
    }

    const VkFormat format = VK_FORMAT_R16G16B16A16_SFLOAT;
    VkImageCreateInfo imageCreateInfo = {};
    imageCreateInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageCreateInfo.imageType = VK_IMAGE_TYPE_2D;
    imageCreateInfo.format = format;
    imageCreateInfo.extent = {width, height, 1};
    imageCreateInfo.mipLevels = 1;
    imageCreateInfo.arrayLayers = 1;
    imageCreateInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageCreateInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageCreateInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    imageCreateInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageCreateInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    VkImage image = VK_NULL_HANDLE;
    if (vkCreateImage(context_->device, &imageCreateInfo, nullptr, &image) != VK_SUCCESS) {
        return 0;
    }
    VkMemoryRequirements imageRequirements = {};
    vkGetImageMemoryRequirements(context_->device, image, &imageRequirements);
    const uint32_t imageMemoryType =
        context_->findMemoryType(imageRequirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (imageMemoryType == UINT32_MAX) {
        vkDestroyImage(context_->device, image, nullptr);
        return 0;
    }
    VkMemoryAllocateInfo imageAllocateInfo = {};
    imageAllocateInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    imageAllocateInfo.allocationSize = imageRequirements.size;
    imageAllocateInfo.memoryTypeIndex = imageMemoryType;
    VkDeviceMemory imageMemory = VK_NULL_HANDLE;
    if (vkAllocateMemory(context_->device, &imageAllocateInfo, nullptr, &imageMemory) != VK_SUCCESS) {
        vkDestroyImage(context_->device, image, nullptr);
        return 0;
    }
    if (vkBindImageMemory(context_->device, image, imageMemory, 0) != VK_SUCCESS) {
        vkFreeMemory(context_->device, imageMemory, nullptr);
        vkDestroyImage(context_->device, image, nullptr);
        return 0;
    }

    VkBuffer stagingBuffer = VK_NULL_HANDLE;
    VkDeviceMemory stagingMemory = VK_NULL_HANDLE;
    if (!context_->createBuffer(expectedPayload, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                stagingBuffer, stagingMemory)) {
        vkFreeMemory(context_->device, imageMemory, nullptr);
        vkDestroyImage(context_->device, image, nullptr);
        return 0;
    }
    void* mapped = nullptr;
    if (vkMapMemory(context_->device, stagingMemory, 0, expectedPayload, 0, &mapped) != VK_SUCCESS) {
        vkDestroyBuffer(context_->device, stagingBuffer, nullptr);
        vkFreeMemory(context_->device, stagingMemory, nullptr);
        vkFreeMemory(context_->device, imageMemory, nullptr);
        vkDestroyImage(context_->device, image, nullptr);
        return 0;
    }
    std::memcpy(mapped, bytes.data() + 12, static_cast<size_t>(expectedPayload));
    vkUnmapMemory(context_->device, stagingMemory);

    VkCommandBuffer commandBuffer = context_->beginImmediateCommands();
    bool uploadSucceeded = commandBuffer != VK_NULL_HANDLE;
    if (uploadSucceeded) {
        transitionMips(commandBuffer, image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, 1, 0,
                       VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                       VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkBufferImageCopy region = {};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {width, height, 1};
        vkCmdCopyBufferToImage(commandBuffer, stagingBuffer, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        transitionMips(commandBuffer, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                       VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 0, 1, VK_ACCESS_TRANSFER_WRITE_BIT,
                       VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                       VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        uploadSucceeded = context_->endImmediateCommands(commandBuffer);
    }
    vkDestroyBuffer(context_->device, stagingBuffer, nullptr);
    vkFreeMemory(context_->device, stagingMemory, nullptr);
    if (!uploadSucceeded) {
        vkFreeMemory(context_->device, imageMemory, nullptr);
        vkDestroyImage(context_->device, image, nullptr);
        logging::error("[texture] RGBA16F texture upload failed for %s.", absolutePath.string().c_str());
        return 0;
    }

    VkImageViewCreateInfo viewCreateInfo = {};
    viewCreateInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewCreateInfo.image = image;
    viewCreateInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewCreateInfo.format = format;
    viewCreateInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkImageView view = VK_NULL_HANDLE;
    if (vkCreateImageView(context_->device, &viewCreateInfo, nullptr, &view) != VK_SUCCESS) {
        vkFreeMemory(context_->device, imageMemory, nullptr);
        vkDestroyImage(context_->device, image, nullptr);
        return 0;
    }

    const bool clamp = (flags & fw::TEXTURE_CLAMP) != 0;
    const VkSampler chosenSampler = clamp ? samplerClamp_ : samplerRepeat_;
    VkDescriptorSet descriptorSet = VK_NULL_HANDLE;
    VkDescriptorSetAllocateInfo descriptorAllocateInfo = {};
    descriptorAllocateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    descriptorAllocateInfo.descriptorPool = descriptorPool_;
    descriptorAllocateInfo.descriptorSetCount = 1;
    descriptorAllocateInfo.pSetLayouts = &setLayout_;
    if (vkAllocateDescriptorSets(context_->device, &descriptorAllocateInfo, &descriptorSet) != VK_SUCCESS) {
        vkDestroyImageView(context_->device, view, nullptr);
        vkFreeMemory(context_->device, imageMemory, nullptr);
        vkDestroyImage(context_->device, image, nullptr);
        logging::error("[texture] RGBA16F descriptor set allocation failed.");
        return 0;
    }
    const VkImageView defaultAuxView = textures_.empty() ? view : textures_[0].view;
    const VkSampler defaultAuxSampler = textures_.empty() ? chosenSampler : textures_[0].sampler;
    VkDescriptorImageInfo descriptorImageInfos[2] = {};
    descriptorImageInfos[0].sampler = chosenSampler;
    descriptorImageInfos[0].imageView = view;
    descriptorImageInfos[0].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    descriptorImageInfos[1].sampler = defaultAuxSampler;
    descriptorImageInfos[1].imageView = defaultAuxView;
    descriptorImageInfos[1].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet writes[2] = {};
    for (uint32_t b = 0; b < 2; ++b) {
        writes[b].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[b].dstSet = descriptorSet;
        writes[b].dstBinding = b;
        writes[b].descriptorCount = 1;
        writes[b].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[b].pImageInfo = &descriptorImageInfos[b];
    }
    vkUpdateDescriptorSets(context_->device, 2, writes, 0, nullptr);

    Texture texture;
    texture.image = image;
    texture.memory = imageMemory;
    texture.view = view;
    texture.sampler = chosenSampler;
    texture.descriptorSet = descriptorSet;
    texture.width = width;
    texture.height = height;
    texture.srgb = false;
    logging::info("[texture] %s (%ux%u, rgba16f, %s)", absolutePath.filename().string().c_str(), width, height,
                  clamp ? "clamp" : "repeat");
    return storeTexture(cacheKey, std::move(texture));
}

uint32_t TextureCache::createVolumeTexture(const std::string& cacheKey, const uint8_t* voxelData, uint32_t width,
                                           uint32_t height, uint32_t depth, bool clamp, uint32_t channels) {
    if (!hasTextureSlot()) {
        logging::error("[texture] Texture limit (%u) reached.", kMaxTextures);
        return 0;
    }
    if (voxelData == nullptr || width == 0 || height == 0 || depth == 0 || (channels != 1 && channels != 4)) {
        return 0;
    }
    const VkFormat format = channels == 4 ? VK_FORMAT_R8G8B8A8_UNORM : VK_FORMAT_R8_UNORM;

    // CPU-built box-filtered mip chain: raw density/noise stays on mip 0 for
    // crisp silhouettes, while the cloud shader samples coarser levels for
    // smooth sun-shadow optical depths and mild prefiltering.
    std::vector<std::vector<uint8_t>> mipData;
    std::vector<VkExtent3D> mipExtents;
    const size_t baseBytes = static_cast<size_t>(width) * height * depth * channels;
    mipData.emplace_back(voxelData, voxelData + baseBytes);
    mipExtents.push_back({width, height, depth});
    while (mipData.size() < 16) {
        const VkExtent3D prev = mipExtents.back();
        if (prev.width == 1 && prev.height == 1 && prev.depth == 1) {
            break;
        }
        const VkExtent3D next = {std::max(1u, prev.width / 2), std::max(1u, prev.height / 2),
                                 std::max(1u, prev.depth / 2)};
        std::vector<uint8_t> level;
        downsampleVolume(mipData.back(), prev.width, prev.height, prev.depth, level, next.width, next.height,
                         next.depth, channels);
        mipData.push_back(std::move(level));
        mipExtents.push_back(next);
    }
    const uint32_t mipLevels = static_cast<uint32_t>(mipData.size());
    VkDeviceSize totalBytes = 0;
    for (const auto& level : mipData) {
        totalBytes += level.size();
    }

    VkImageCreateInfo imageCreateInfo = {};
    imageCreateInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageCreateInfo.imageType = VK_IMAGE_TYPE_3D;
    imageCreateInfo.format = format;
    imageCreateInfo.extent = {width, height, depth};
    imageCreateInfo.mipLevels = mipLevels;
    imageCreateInfo.arrayLayers = 1;
    imageCreateInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageCreateInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageCreateInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    imageCreateInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageCreateInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    VkImage image = VK_NULL_HANDLE;
    if (vkCreateImage(context_->device, &imageCreateInfo, nullptr, &image) != VK_SUCCESS) {
        return 0;
    }

    VkMemoryRequirements imageRequirements = {};
    vkGetImageMemoryRequirements(context_->device, image, &imageRequirements);
    const uint32_t imageMemoryType =
        context_->findMemoryType(imageRequirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (imageMemoryType == UINT32_MAX) {
        vkDestroyImage(context_->device, image, nullptr);
        return 0;
    }

    VkMemoryAllocateInfo imageAllocateInfo = {};
    imageAllocateInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    imageAllocateInfo.allocationSize = imageRequirements.size;
    imageAllocateInfo.memoryTypeIndex = imageMemoryType;
    VkDeviceMemory imageMemory = VK_NULL_HANDLE;
    if (vkAllocateMemory(context_->device, &imageAllocateInfo, nullptr, &imageMemory) != VK_SUCCESS) {
        vkDestroyImage(context_->device, image, nullptr);
        return 0;
    }
    if (vkBindImageMemory(context_->device, image, imageMemory, 0) != VK_SUCCESS) {
        vkFreeMemory(context_->device, imageMemory, nullptr);
        vkDestroyImage(context_->device, image, nullptr);
        return 0;
    }

    VkBuffer stagingBuffer = VK_NULL_HANDLE;
    VkDeviceMemory stagingMemory = VK_NULL_HANDLE;
    if (!context_->createBuffer(totalBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                stagingBuffer, stagingMemory)) {
        vkFreeMemory(context_->device, imageMemory, nullptr);
        vkDestroyImage(context_->device, image, nullptr);
        return 0;
    }
    void* mapped = nullptr;
    if (vkMapMemory(context_->device, stagingMemory, 0, totalBytes, 0, &mapped) != VK_SUCCESS) {
        vkDestroyBuffer(context_->device, stagingBuffer, nullptr);
        vkFreeMemory(context_->device, stagingMemory, nullptr);
        vkFreeMemory(context_->device, imageMemory, nullptr);
        vkDestroyImage(context_->device, image, nullptr);
        return 0;
    }
    uint8_t* destination = static_cast<uint8_t*>(mapped);
    for (const auto& level : mipData) {
        std::memcpy(destination, level.data(), level.size());
        destination += level.size();
    }
    vkUnmapMemory(context_->device, stagingMemory);

    VkCommandBuffer commandBuffer = context_->beginImmediateCommands();
    bool uploadSucceeded = commandBuffer != VK_NULL_HANDLE;
    if (uploadSucceeded) {
        transitionMips(commandBuffer, image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
                       mipLevels, 0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                       VK_PIPELINE_STAGE_TRANSFER_BIT);
        std::vector<VkBufferImageCopy> copyRegions(mipLevels);
        VkDeviceSize offset = 0;
        for (uint32_t level = 0; level < mipLevels; ++level) {
            VkBufferImageCopy& copyRegion = copyRegions[level];
            copyRegion.bufferOffset = offset;
            copyRegion.bufferRowLength = 0;
            copyRegion.bufferImageHeight = 0;
            copyRegion.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1};
            copyRegion.imageOffset = {0, 0, 0};
            copyRegion.imageExtent = mipExtents[level];
            offset += mipData[level].size();
        }
        vkCmdCopyBufferToImage(commandBuffer, stagingBuffer, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, mipLevels,
                               copyRegions.data());
        transitionMips(commandBuffer, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                       VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 0, mipLevels, VK_ACCESS_TRANSFER_WRITE_BIT,
                       VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        uploadSucceeded = context_->endImmediateCommands(commandBuffer);
        commandBuffer = VK_NULL_HANDLE;
    }
    vkDestroyBuffer(context_->device, stagingBuffer, nullptr);
    vkFreeMemory(context_->device, stagingMemory, nullptr);
    if (!uploadSucceeded) {
        vkFreeMemory(context_->device, imageMemory, nullptr);
        vkDestroyImage(context_->device, image, nullptr);
        logging::error("[texture] Volume upload command buffer failed.");
        return 0;
    }

    VkImageViewCreateInfo viewCreateInfo = {};
    viewCreateInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewCreateInfo.image = image;
    viewCreateInfo.viewType = VK_IMAGE_VIEW_TYPE_3D;
    viewCreateInfo.format = format;
    viewCreateInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, mipLevels, 0, 1};
    VkImageView view = VK_NULL_HANDLE;
    if (vkCreateImageView(context_->device, &viewCreateInfo, nullptr, &view) != VK_SUCCESS) {
        vkFreeMemory(context_->device, imageMemory, nullptr);
        vkDestroyImage(context_->device, image, nullptr);
        return 0;
    }

    VkDescriptorSet descriptorSet = VK_NULL_HANDLE;
    VkDescriptorSetAllocateInfo descriptorAllocateInfo = {};
    descriptorAllocateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    descriptorAllocateInfo.descriptorPool = descriptorPool_;
    descriptorAllocateInfo.descriptorSetCount = 1;
    descriptorAllocateInfo.pSetLayouts = &setLayout_;
    if (vkAllocateDescriptorSets(context_->device, &descriptorAllocateInfo, &descriptorSet) != VK_SUCCESS) {
        vkDestroyImageView(context_->device, view, nullptr);
        vkFreeMemory(context_->device, imageMemory, nullptr);
        vkDestroyImage(context_->device, image, nullptr);
        logging::error("[texture] Volume descriptor set allocation failed.");
        return 0;
    }

    const VkSampler chosenSampler = clamp ? samplerClamp_ : samplerRepeat_;
    // Binding 1 defaults to the white texture until setAuxTexture() pairs one.
    const VkImageView defaultAuxView = textures_.empty() ? view : textures_[0].view;
    const VkSampler defaultAuxSampler = textures_.empty() ? chosenSampler : textures_[0].sampler;
    VkDescriptorImageInfo descriptorImageInfos[2] = {};
    descriptorImageInfos[0].sampler = chosenSampler;
    descriptorImageInfos[0].imageView = view;
    descriptorImageInfos[0].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    descriptorImageInfos[1].sampler = defaultAuxSampler;
    descriptorImageInfos[1].imageView = defaultAuxView;
    descriptorImageInfos[1].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet writes[2] = {};
    for (uint32_t b = 0; b < 2; ++b) {
        writes[b].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[b].dstSet = descriptorSet;
        writes[b].dstBinding = b;
        writes[b].descriptorCount = 1;
        writes[b].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[b].pImageInfo = &descriptorImageInfos[b];
    }
    vkUpdateDescriptorSets(context_->device, 2, writes, 0, nullptr);

    Texture texture;
    texture.image = image;
    texture.memory = imageMemory;
    texture.view = view;
    texture.sampler = chosenSampler;
    texture.descriptorSet = descriptorSet;
    texture.width = width;
    texture.height = height;
    texture.srgb = false;
    return storeTexture(cacheKey, std::move(texture));
}

uint32_t TextureCache::createDynamicTexture2D(uint32_t width, uint32_t height) {
    if (!hasTextureSlot() || width == 0 || height == 0) {
        return 0;
    }
    const VkFormat format = VK_FORMAT_R8G8B8A8_UNORM;
    uint32_t mipLevels = 1;
    for (uint32_t s = std::max(width, height); s > 1; s >>= 1) {
        ++mipLevels;
    }

    VkImageCreateInfo imageCreateInfo = {};
    imageCreateInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageCreateInfo.imageType = VK_IMAGE_TYPE_2D;
    imageCreateInfo.format = format;
    imageCreateInfo.extent = {width, height, 1};
    imageCreateInfo.mipLevels = mipLevels;
    imageCreateInfo.arrayLayers = 1;
    imageCreateInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageCreateInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageCreateInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    imageCreateInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageCreateInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    VkImage image = VK_NULL_HANDLE;
    if (vkCreateImage(context_->device, &imageCreateInfo, nullptr, &image) != VK_SUCCESS) {
        return 0;
    }
    VkMemoryRequirements requirements = {};
    vkGetImageMemoryRequirements(context_->device, image, &requirements);
    const uint32_t memoryType =
        context_->findMemoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (memoryType == UINT32_MAX) {
        vkDestroyImage(context_->device, image, nullptr);
        return 0;
    }
    VkMemoryAllocateInfo allocateInfo = {};
    allocateInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocateInfo.allocationSize = requirements.size;
    allocateInfo.memoryTypeIndex = memoryType;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    if (vkAllocateMemory(context_->device, &allocateInfo, nullptr, &memory) != VK_SUCCESS) {
        vkDestroyImage(context_->device, image, nullptr);
        return 0;
    }
    if (vkBindImageMemory(context_->device, image, memory, 0) != VK_SUCCESS) {
        vkFreeMemory(context_->device, memory, nullptr);
        vkDestroyImage(context_->device, image, nullptr);
        return 0;
    }

    VkImageViewCreateInfo viewInfo = {};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = image;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = format;
    viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, mipLevels, 0, 1};
    VkImageView view = VK_NULL_HANDLE;
    if (vkCreateImageView(context_->device, &viewInfo, nullptr, &view) != VK_SUCCESS) {
        vkFreeMemory(context_->device, memory, nullptr);
        vkDestroyImage(context_->device, image, nullptr);
        return 0;
    }

    VkDescriptorSet descriptorSet = VK_NULL_HANDLE;
    VkDescriptorSetAllocateInfo descriptorAllocateInfo = {};
    descriptorAllocateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    descriptorAllocateInfo.descriptorPool = descriptorPool_;
    descriptorAllocateInfo.descriptorSetCount = 1;
    descriptorAllocateInfo.pSetLayouts = &setLayout_;
    if (vkAllocateDescriptorSets(context_->device, &descriptorAllocateInfo, &descriptorSet) != VK_SUCCESS) {
        vkDestroyImageView(context_->device, view, nullptr);
        vkFreeMemory(context_->device, memory, nullptr);
        vkDestroyImage(context_->device, image, nullptr);
        return 0;
    }

    const VkSampler chosenSampler = samplerRepeat_;
    const VkImageView defaultAuxView = textures_.empty() ? view : textures_[0].view;
    const VkSampler defaultAuxSampler = textures_.empty() ? chosenSampler : textures_[0].sampler;
    VkDescriptorImageInfo infos[2] = {};
    infos[0].sampler = chosenSampler;
    infos[0].imageView = view;
    infos[0].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    infos[1].sampler = defaultAuxSampler;
    infos[1].imageView = defaultAuxView;
    infos[1].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet writes[2] = {};
    for (uint32_t b = 0; b < 2; ++b) {
        writes[b].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[b].dstSet = descriptorSet;
        writes[b].dstBinding = b;
        writes[b].descriptorCount = 1;
        writes[b].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[b].pImageInfo = &infos[b];
    }
    vkUpdateDescriptorSets(context_->device, 2, writes, 0, nullptr);

    Texture texture;
    texture.image = image;
    texture.memory = memory;
    texture.view = view;
    texture.sampler = chosenSampler;
    texture.descriptorSet = descriptorSet;
    texture.width = width;
    texture.height = height;
    texture.mipLevels = mipLevels;
    texture.srgb = false;
    texture.alive = true;
    texture.layout = VK_IMAGE_LAYOUT_UNDEFINED;
    const uint32_t id = storeTexture(std::string(), std::move(texture));
    logging::info("[texture] dynamic 2D %ux%u RGBA8 (%u mips, repeat) id %u", width, height, mipLevels, id);
    return id;
}

void TextureCache::queueDynamicTextureUpdate(uint32_t textureId, const uint8_t* rgbaPixels) {
    if (context_ == nullptr || context_->device == VK_NULL_HANDLE || rgbaPixels == nullptr || textureId >= textures_.size()) {
        return;
    }
    const Texture& texture = textures_[textureId];
    if (!texture.alive || texture.width == 0 || texture.height == 0) {
        return;
    }
    const VkDeviceSize byteCount = static_cast<VkDeviceSize>(texture.width) * texture.height * 4;
    VkBuffer stagingBuffer = VK_NULL_HANDLE;
    VkDeviceMemory stagingMemory = VK_NULL_HANDLE;
    if (!context_->createBuffer(byteCount, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                stagingBuffer, stagingMemory)) {
        logging::error("[texture] Could not allocate dynamic texture staging buffer (%llu bytes).",
                       static_cast<unsigned long long>(byteCount));
        return;
    }
    void* mapped = nullptr;
    if (vkMapMemory(context_->device, stagingMemory, 0, byteCount, 0, &mapped) != VK_SUCCESS) {
        vkDestroyBuffer(context_->device, stagingBuffer, nullptr);
        vkFreeMemory(context_->device, stagingMemory, nullptr);
        return;
    }
    std::memcpy(mapped, rgbaPixels, static_cast<size_t>(byteCount));
    vkUnmapMemory(context_->device, stagingMemory);
    pendingDynamicUpdates_.push_back({textureId, stagingBuffer, stagingMemory, texture.width, texture.height});
}

uint32_t TextureCache::createFromPixels(const std::string& cacheKey, const uint8_t* rgbaPixels, uint32_t width,
                                        uint32_t height, bool srgb, bool clamp) {
    if (cacheKey.empty() || rgbaPixels == nullptr || width == 0 || height == 0) {
        return 0;
    }
    if (const auto it = cache_.find(cacheKey); it != cache_.end()) {
        return it->second;
    }
    return createTexture(cacheKey, rgbaPixels, width, height, srgb, clamp, true);
}

uint32_t TextureCache::createTexture(const std::string& cacheKey, const uint8_t* rgbaPixels, uint32_t width,
                                     uint32_t height, bool srgb, bool clamp, bool deferUpload) {
    if (!hasTextureSlot()) {
        logging::error("[texture] Texture limit (%u) reached.", kMaxTextures);
        return 0;
    }
    if (rgbaPixels == nullptr || width == 0 || height == 0) {
        return 0;
    }

    const VkFormat format = srgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;

    VkFormatProperties formatProperties = {};
    vkGetPhysicalDeviceFormatProperties(context_->physicalDevice, format, &formatProperties);
    const VkFormatFeatureFlags blitFeatures = VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT |
                                              VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    const bool canGenerateMips = (formatProperties.optimalTilingFeatures & blitFeatures) == blitFeatures;

    uint32_t mipLevels = 1;
    if (canGenerateMips) {
        uint32_t size = std::max(width, height);
        while (size > 1) {
            size >>= 1;
            ++mipLevels;
        }
    }

    VkImageCreateInfo imageCreateInfo = {};
    imageCreateInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageCreateInfo.imageType = VK_IMAGE_TYPE_2D;
    imageCreateInfo.format = format;
    imageCreateInfo.extent = {width, height, 1};
    imageCreateInfo.mipLevels = mipLevels;
    imageCreateInfo.arrayLayers = 1;
    imageCreateInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageCreateInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageCreateInfo.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    imageCreateInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageCreateInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory imageMemory = VK_NULL_HANDLE;
    if (vkCreateImage(context_->device, &imageCreateInfo, nullptr, &image) != VK_SUCCESS) {
        return 0;
    }

    VkMemoryRequirements imageRequirements = {};
    vkGetImageMemoryRequirements(context_->device, image, &imageRequirements);
    const uint32_t imageMemoryType =
        context_->findMemoryType(imageRequirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (imageMemoryType == UINT32_MAX) {
        vkDestroyImage(context_->device, image, nullptr);
        return 0;
    }

    VkMemoryAllocateInfo imageAllocateInfo = {};
    imageAllocateInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    imageAllocateInfo.allocationSize = imageRequirements.size;
    imageAllocateInfo.memoryTypeIndex = imageMemoryType;
    if (vkAllocateMemory(context_->device, &imageAllocateInfo, nullptr, &imageMemory) != VK_SUCCESS) {
        vkDestroyImage(context_->device, image, nullptr);
        return 0;
    }
    if (vkBindImageMemory(context_->device, image, imageMemory, 0) != VK_SUCCESS) {
        vkFreeMemory(context_->device, imageMemory, nullptr);
        vkDestroyImage(context_->device, image, nullptr);
        return 0;
    }

    const VkDeviceSize byteCount = static_cast<VkDeviceSize>(width) * height * 4;
    VkBuffer stagingBuffer = VK_NULL_HANDLE;
    VkDeviceMemory stagingMemory = VK_NULL_HANDLE;
    if (!context_->createBuffer(byteCount, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                stagingBuffer, stagingMemory)) {
        vkFreeMemory(context_->device, imageMemory, nullptr);
        vkDestroyImage(context_->device, image, nullptr);
        return 0;
    }

    void* mapped = nullptr;
    if (vkMapMemory(context_->device, stagingMemory, 0, byteCount, 0, &mapped) != VK_SUCCESS) {
        vkDestroyBuffer(context_->device, stagingBuffer, nullptr);
        vkFreeMemory(context_->device, stagingMemory, nullptr);
        vkFreeMemory(context_->device, imageMemory, nullptr);
        vkDestroyImage(context_->device, image, nullptr);
        return 0;
    }
    std::memcpy(mapped, rgbaPixels, static_cast<size_t>(byteCount));
    vkUnmapMemory(context_->device, stagingMemory);

    auto releaseStaging = [&]() {
        if (stagingBuffer != VK_NULL_HANDLE) {
            vkDestroyBuffer(context_->device, stagingBuffer, nullptr);
            stagingBuffer = VK_NULL_HANDLE;
        }
        if (stagingMemory != VK_NULL_HANDLE) {
            vkFreeMemory(context_->device, stagingMemory, nullptr);
            stagingMemory = VK_NULL_HANDLE;
        }
    };

    if (!deferUpload) {
        VkCommandBuffer commandBuffer = context_->beginImmediateCommands();
        bool uploadSucceeded = commandBuffer != VK_NULL_HANDLE;
        if (uploadSucceeded) {
            Texture uploadTarget;
            uploadTarget.image = image;
            recordTextureUpload(commandBuffer, uploadTarget, stagingBuffer, width, height, mipLevels);
            uploadSucceeded = context_->endImmediateCommands(commandBuffer);
            commandBuffer = VK_NULL_HANDLE;
        }
        releaseStaging();
        if (!uploadSucceeded) {
            vkFreeMemory(context_->device, imageMemory, nullptr);
            vkDestroyImage(context_->device, image, nullptr);
            logging::error("[texture] Image upload command buffer failed.");
            return 0;
        }
    }

    VkImageViewCreateInfo viewCreateInfo = {};
    viewCreateInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewCreateInfo.image = image;
    viewCreateInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewCreateInfo.format = format;
    viewCreateInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, mipLevels, 0, 1};

    VkImageView view = VK_NULL_HANDLE;
    if (vkCreateImageView(context_->device, &viewCreateInfo, nullptr, &view) != VK_SUCCESS) {
        releaseStaging();
        vkFreeMemory(context_->device, imageMemory, nullptr);
        vkDestroyImage(context_->device, image, nullptr);
        return 0;
    }

    VkDescriptorSet descriptorSet = VK_NULL_HANDLE;
    VkDescriptorSetAllocateInfo descriptorAllocateInfo = {};
    descriptorAllocateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    descriptorAllocateInfo.descriptorPool = descriptorPool_;
    descriptorAllocateInfo.descriptorSetCount = 1;
    descriptorAllocateInfo.pSetLayouts = &setLayout_;
    if (vkAllocateDescriptorSets(context_->device, &descriptorAllocateInfo, &descriptorSet) != VK_SUCCESS) {
        releaseStaging();
        vkDestroyImageView(context_->device, view, nullptr);
        vkFreeMemory(context_->device, imageMemory, nullptr);
        vkDestroyImage(context_->device, image, nullptr);
        logging::error("[texture] Descriptor set allocation failed.");
        return 0;
    }

    const VkSampler chosenSampler = clamp ? samplerClamp_ : samplerRepeat_;
    // Binding 1 defaults to the white texture until setAuxTexture() pairs one.
    const VkImageView defaultAuxView = textures_.empty() ? view : textures_[0].view;
    const VkSampler defaultAuxSampler = textures_.empty() ? chosenSampler : textures_[0].sampler;
    VkDescriptorImageInfo descriptorImageInfos[2] = {};
    descriptorImageInfos[0].sampler = chosenSampler;
    descriptorImageInfos[0].imageView = view;
    descriptorImageInfos[0].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    descriptorImageInfos[1].sampler = defaultAuxSampler;
    descriptorImageInfos[1].imageView = defaultAuxView;
    descriptorImageInfos[1].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkWriteDescriptorSet writes[2] = {};
    for (uint32_t b = 0; b < 2; ++b) {
        writes[b].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[b].dstSet = descriptorSet;
        writes[b].dstBinding = b;
        writes[b].descriptorCount = 1;
        writes[b].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[b].pImageInfo = &descriptorImageInfos[b];
    }
    vkUpdateDescriptorSets(context_->device, 2, writes, 0, nullptr);

    Texture texture;
    texture.image = image;
    texture.memory = imageMemory;
    texture.view = view;
    texture.sampler = chosenSampler;
    texture.descriptorSet = descriptorSet;
    texture.width = width;
    texture.height = height;
    texture.srgb = srgb;

    const uint32_t id = storeTexture(cacheKey, std::move(texture));
    if (deferUpload) {
        pendingUploads_.push_back({id, stagingBuffer, stagingMemory, width, height, mipLevels});
    }
    return id;
}

VkDescriptorSet TextureCache::descriptorSet(uint32_t id) const {
    if (id >= textures_.size()) {
        return textures_.empty() ? VK_NULL_HANDLE : textures_[0].descriptorSet;
    }
    return textures_[id].descriptorSet;
}

void TextureCache::setAuxTexture(uint32_t baseId, uint32_t auxId) {
    if (context_ == nullptr || baseId >= textures_.size() || !textures_[baseId].alive) {
        return;
    }
    const Texture& base = textures_[baseId];
    uint32_t resolvedAux = 0;
    if (auxId < textures_.size() && textures_[auxId].alive) {
        resolvedAux = auxId;
    }
    VkDescriptorImageInfo info = {};
    info.sampler = textures_[resolvedAux].sampler;
    info.imageView = textures_[resolvedAux].view;
    info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet write = {};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = base.descriptorSet;
    write.dstBinding = 1;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &info;
    vkUpdateDescriptorSets(context_->device, 1, &write, 0, nullptr);
}

VkImageView TextureCache::imageView(uint32_t id) const {
    if (id >= textures_.size() || !textures_[id].alive) {
        return textures_.empty() ? VK_NULL_HANDLE : textures_[0].view;
    }
    return textures_[id].view;
}

VkSampler TextureCache::sampler(uint32_t id) const {
    if (id >= textures_.size() || !textures_[id].alive) {
        return textures_.empty() ? VK_NULL_HANDLE : textures_[0].sampler;
    }
    return textures_[id].sampler;
}
