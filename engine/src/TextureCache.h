#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>
#include <vulkan/vulkan.h>

class VulkanContext;

// Owns sampled 2D textures and their descriptor sets. Texture ids are stable
// for the lifetime of the engine, so hot-reloaded app modules can just reload
// the same image (it is cached by path).
class TextureCache {
public:
    bool init(VulkanContext& context, uint32_t framesInFlight = 1);
    void shutdown();

    uint32_t loadFromFile(const std::filesystem::path& path, uint32_t flags);
    uint32_t createFromPixels(const std::string& cacheKey, const uint8_t* rgbaPixels, uint32_t width, uint32_t height,
                              bool srgb, bool clamp);
    // Dynamically updatable RGBA8 2D texture (repeat sampler, single mip).
    // createDynamicTexture2D returns a stable texture id; updateDynamicTexture2D
    // queues a full-surface upload for the next frame command buffer.
    uint32_t createDynamicTexture2D(uint32_t width, uint32_t height);
    void queueDynamicTextureUpdate(uint32_t textureId, const uint8_t* rgbaPixels);

    // Evicts a cached texture and defers GPU destruction until in-flight
    // frames referencing it have completed (collected in collectReleased()).
    void releaseTexture(uint32_t id);
    void collectReleased();
    // Records uploads for textures created with createFromPixels() into the
    // current frame's command buffer (no CPU/GPU wait during text updates).
    void recordPendingUploads(VkCommandBuffer commandBuffer);

    VkDescriptorSet descriptorSet(uint32_t id) const;
    VkDescriptorSetLayout setLayout() const { return setLayout_; }
    uint32_t whiteTexture() const { return 0; }
    uint32_t whiteVolumeTexture() const { return whiteVolumeId_; }
    size_t textureCount() const { return textures_.size(); }

    // Set 1 has two sampler bindings: binding 0 = the texture itself, binding 1
    // = an optional auxiliary texture (white by default). setAuxTexture()
    // rebinds binding 1 of baseId's descriptor set to auxId's image.
    void setAuxTexture(uint32_t baseId, uint32_t auxId);
    VkImageView imageView(uint32_t id) const;
    VkSampler sampler(uint32_t id) const;

private:
    struct Texture {
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        VkSampler sampler = VK_NULL_HANDLE;
        VkDescriptorSet descriptorSet = VK_NULL_HANDLE;
        uint32_t width = 0;
        uint32_t height = 0;
        uint32_t mipLevels = 1;
        bool srgb = false;
        bool alive = true;
        VkImageLayout layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    };

    struct RetiredTexture {
        uint32_t id = 0;
        uint32_t remainingFrames = 0;
    };

    struct PendingUpload {
        uint32_t textureId = 0;
        VkBuffer stagingBuffer = VK_NULL_HANDLE;
        VkDeviceMemory stagingMemory = VK_NULL_HANDLE;
        uint32_t width = 0;
        uint32_t height = 0;
        uint32_t mipLevels = 0;
    };

    struct RetiredStaging {
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        uint32_t remainingFrames = 0;
    };

    struct PendingDynamicUpdate {
        uint32_t textureId = 0;
        VkBuffer stagingBuffer = VK_NULL_HANDLE;
        VkDeviceMemory stagingMemory = VK_NULL_HANDLE;
        uint32_t width = 0;
        uint32_t height = 0;
    };

    bool hasTextureSlot() const;
    uint32_t storeTexture(const std::string& cacheKey, Texture texture);
    uint32_t loadVolumeFromFile(const std::filesystem::path& absolutePath, const std::string& cacheKey, uint32_t flags);
    uint32_t loadRgba16fFromFile(const std::filesystem::path& absolutePath, const std::string& cacheKey, uint32_t flags);
    uint32_t createTexture(const std::string& cacheKey, const uint8_t* rgbaPixels, uint32_t width, uint32_t height,
                           bool srgb, bool clamp, bool deferUpload = false);
    uint32_t createVolumeTexture(const std::string& cacheKey, const uint8_t* voxelData, uint32_t width, uint32_t height,
                                 uint32_t depth, bool clamp, uint32_t channels = 1);
    void destroyTexture(Texture& texture);
    void recordTextureUpload(VkCommandBuffer commandBuffer, const Texture& texture, VkBuffer stagingBuffer,
                             uint32_t width, uint32_t height, uint32_t mipLevels);

    VulkanContext* context_ = nullptr;
    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool_ = VK_NULL_HANDLE;
    VkSampler samplerRepeat_ = VK_NULL_HANDLE;
    VkSampler samplerClamp_ = VK_NULL_HANDLE;
    uint32_t whiteVolumeId_ = 0;
    uint32_t retireDelayFrames_ = 1;

    std::vector<Texture> textures_;
    std::vector<uint32_t> freeSlots_;
    std::vector<RetiredTexture> retired_;
    std::vector<PendingUpload> pendingUploads_;
    std::vector<PendingDynamicUpdate> pendingDynamicUpdates_;
    std::vector<RetiredStaging> retiredStaging_;
    std::unordered_map<std::string, uint32_t> cache_;
};
