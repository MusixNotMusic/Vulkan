#pragma once

#include "Swapchain.h"
#include "TextRenderer.h"
#include "TextureCache.h"
#include "framework/AppApi.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

class ShaderCompiler;
class Window;

// Matches the push constant block in shaders/scene.vert / scene.frag.
struct ScenePushConstants {
    float model[16];
    float baseColor[4];
    int32_t materialFlags;
    float specular;
    float emissive;
    float roughness;
    float metallic;
    float transmission;
    float ior;
    float thicknessScale;
    float attenuationDistance;
    float dispersion;
    float transmissionRoughness;
};
static_assert(sizeof(ScenePushConstants) == 124, "scene push constant layout changed");

// std140 scene uniform block shared by scene.vert/frag and sky.frag.
struct SceneUniforms {
    alignas(16) float viewProj[16];
    alignas(16) float inverseViewProj[16];
    alignas(16) float cameraPosition[4];
    alignas(16) float lightPosition[4];  // xyz = position, w = intensity
    alignas(16) float lightColor[4];
    alignas(16) float ambient[4];  // rgb = ambient, w = exposure
    alignas(16) int32_t flags[4];  // x = occluder count
    alignas(16) float skyParams[4];  // x = time
    alignas(16) float ringCenter[4];
    alignas(16) float ringNormal[4];
    alignas(16) float ringParams[4];  // x = inner radius, y = outer radius, z = shadow strength
    alignas(16) float occluders[FW_MAX_SHADOW_CASTERS][4];
    alignas(16) float cloudShape[4];    // coverage, density, base altitude, top altitude
    alignas(16) float cloudLook[4];     // wind, noise scale, detail, silver
    alignas(16) float cloudQuality[4];  // primary steps, light steps
    alignas(16) float pbrSkyAmbient[4];    // rgb = sky irradiance for PBR
    alignas(16) float pbrGroundAmbient[4]; // rgb = bounce irradiance for PBR
    alignas(16) float pbrFog[4];           // x = mist height, y = thickness, z = strength
    alignas(16) float skyTint[4];          // rgb = sky pass tint (default white)
    // --- ABI v6 / rdr2_clouds_v2 temporal state (appended, prefix unchanged) ---
    alignas(16) float prevViewProj[16];       // previous frame matrices for this slot
    alignas(16) float prevCameraPosition[4];  // previous camera position for this slot
    alignas(16) float cloudV2[4];             // x blend, y history valid, z frame index, w debug view
};

class Renderer {
public:
    bool init(VulkanContext& context, Window& window, ShaderCompiler& shaderCompiler, bool vsync);
    void shutdown();

    bool drawFrame(const fw::FrameOutput& scene);
    bool recreateSwapchain();
    bool reloadPipelines(std::string& error);
    uint32_t loadTexture(const std::filesystem::path& path, uint32_t flags);
    uint32_t attachAuxTexture(uint32_t baseTextureId, uint32_t auxTextureId);
    uint32_t createDynamicTexture2D(uint32_t width, uint32_t height, const void* initialRgbaPixels);
    void updateDynamicTexture2D(uint32_t textureId, const void* rgbaPixels);
    // Captures the next presented frame into a 32-bit TGA after submission.
    void requestScreenshot(const std::string& path);

    VkFormat colorFormat() const { return swapchain_.format(); }
    VkExtent2D extent() const { return swapchain_.extent(); }

private:
    static constexpr uint32_t kFramesInFlight = 2;

    struct Buffer {
        VkBuffer handle = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        void* mapped = nullptr;
        VkDeviceSize capacity = 0;
    };

    struct FrameData {
        VkCommandPool commandPool = VK_NULL_HANDLE;
        VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
        VkSemaphore imageAvailable = VK_NULL_HANDLE;
        VkFence inFlightFence = VK_NULL_HANDLE;
        Buffer vertexBuffer;
        Buffer indexBuffer;
        Buffer textVertexBuffer;
        Buffer sceneUniformBuffer;
        Buffer screenshotBuffer;
        VkDescriptorSet sceneSet = VK_NULL_HANDLE;
    };

    struct DrawRange {
        uint32_t firstVertex = 0;
        uint32_t vertexCount = 0;
        uint32_t firstIndex = 0;
        uint32_t indexCount = 0;
        uint32_t textureId = 0;
        ScenePushConstants pushConstants = {};
        bool transparent = false;
        bool additive = false;
        bool overlay = false;
        int bvhAccelVariant = 0;  // 0 default, 1 DDA, 2 octree, 3 VDB, 4 SDF
    };

    struct TextDrawRange {
        uint32_t textureId = 0;
        uint32_t firstVertex = 0;
        uint32_t vertexCount = 0;
    };

    bool createDescriptorResources();
    void destroyDescriptorResources();
    bool createFrameData();
    void destroyFrameData();
    bool createRenderFinishedSemaphores();
    void destroyRenderFinishedSemaphores();
    bool createPipelineLayout();
    bool createPipelines(std::string& error);
    void destroyPipelines();
    VkPipeline buildPipeline(const char* vertexShader, const char* fragmentShader, bool textInput, bool sky,
                             bool depthTest, bool depthWrite, bool blend, bool additive, std::string& error,
                             VkFormat targetFormat = VK_FORMAT_UNDEFINED,
                             VkSampleCountFlagBits targetSamples = VK_SAMPLE_COUNT_1_BIT,
                             bool targetHasDepth = true);
    bool createHalfCloudTarget();
    void destroyHalfCloudTarget();
    struct CloudTarget {
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
    };
    bool createV2CloudTargets();
    void destroyV2CloudTargets();
    void destroyCloudTarget(CloudTarget& target);
    bool createCloudTarget(uint32_t width, uint32_t height, VkFormat format, CloudTarget& target);
    void updateV2DescriptorSets();
    void updateV2DescriptorsForSlot(uint32_t slot);
    bool createSkyViewLutTarget();
    void destroySkyViewLutTarget();
    void updateCompositeDescriptor();
    void bindSceneLuts(FrameData& frame, uint32_t atmosphereLutTextureId, uint32_t weatherTextureId);

    bool uploadScene(const fw::FrameOutput& scene, FrameData& frame, std::vector<DrawRange>& opaqueDraws,
                     std::vector<DrawRange>& transparentDraws, std::vector<DrawRange>& overlayDraws);
    void updateSceneUniforms(const fw::FrameOutput& scene, FrameData& frame);
    void bindSceneVolume(FrameData& frame, uint32_t volumeTextureId);
    bool buildText(const fw::FrameOutput& scene, FrameData& frame, std::vector<TextDrawRange>& outDraws);
    bool recordCommands(FrameData& frame, uint32_t imageIndex, const std::vector<DrawRange>& opaqueDraws,
                        const std::vector<DrawRange>& transparentDraws,
                        const std::vector<DrawRange>& overlayDraws,
                        const std::vector<TextDrawRange>& textDraws, const fw::FrameOutput& scene);
    bool ensureBuffer(Buffer& buffer, VkDeviceSize requiredSize, VkBufferUsageFlags usage);
    void destroyBuffer(Buffer& buffer);

    VulkanContext* context_ = nullptr;
    Window* window_ = nullptr;
    ShaderCompiler* shaderCompiler_ = nullptr;
    bool vsync_ = true;

    Swapchain swapchain_;
    TextureCache textureCache_;
    TextRenderer textRenderer_;

    VkDescriptorSetLayout sceneSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool sceneDescriptorPool_ = VK_NULL_HANDLE;
    VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;

    VkPipeline opaquePipeline_ = VK_NULL_HANDLE;
    VkPipeline bvhAccelPipelines_[4] = {};
    VkPipeline transparentPipeline_ = VK_NULL_HANDLE;
    VkPipeline additivePipeline_ = VK_NULL_HANDLE;
    VkPipeline overlayPipeline_ = VK_NULL_HANDLE;
    VkPipeline skyPipeline_ = VK_NULL_HANDLE;
    VkPipeline cloudSkyPipeline_ = VK_NULL_HANDLE;
    VkPipeline rdr2CloudSkyPipeline_ = VK_NULL_HANDLE;
    VkPipeline rdr2CloudHalfPipeline_ = VK_NULL_HANDLE;
    VkPipeline cloudCompositePipeline_ = VK_NULL_HANDLE;
    VkPipeline rdr2V2CloudPipeline_ = VK_NULL_HANDLE;
    VkPipeline rdr2V2TemporalPipeline_ = VK_NULL_HANDLE;
    VkPipeline rdr2V2CompositePipeline_ = VK_NULL_HANDLE;
    VkPipeline skyViewLutPipeline_ = VK_NULL_HANDLE;
    VkPipeline textPipeline_ = VK_NULL_HANDLE;
    VkFormat pipelineFormat_ = VK_FORMAT_UNDEFINED;

    // Half-resolution cloud target (RGBA16F) + bilateral composite resources.
    VkImage halfCloudImage_ = VK_NULL_HANDLE;
    VkDeviceMemory halfCloudMemory_ = VK_NULL_HANDLE;
    VkImageView halfCloudView_ = VK_NULL_HANDLE;
    VkExtent2D halfCloudExtent_ = {0, 0};
    VkSampler halfCloudSampler_ = VK_NULL_HANDLE;
    VkDescriptorSet compositeSet_ = VK_NULL_HANDLE;  // sceneSetLayout_: b0 UBO, b1 half-res 2D texture

    // RDR2 clouds v2 temporal resources, one set per frame-in-flight slot.
    // Slot i reads history written two frames earlier by slot i, so the
    // cross-slot history image is never read while another in-flight frame
    // is writing it. Each slot owns a raw half-res target and a ping-pong
    // pair of accumulated half-res targets.
    CloudTarget v2RawTargets_[kFramesInFlight];
    CloudTarget v2AccumTargets_[kFramesInFlight][2];
    uint32_t v2HistoryIndex_[kFramesInFlight] = {};
    bool v2HistoryValid_[kFramesInFlight] = {};
    float v2PrevViewProj_[kFramesInFlight][16] = {};
    float v2PrevCameraPosition_[kFramesInFlight][4] = {};
    uint32_t v2FrameCounter_ = 0;
    VkDescriptorSet v2TemporalSets_[kFramesInFlight] = {};   // b0 UBO, b1 raw, b2 history
    VkDescriptorSet v2CompositeSets_[kFramesInFlight] = {};  // b0 UBO, b1 resolved

    // Dynamic Sky-View LUT (RGBA16F, re-rendered each frame from the static
    // atmosphere LUT atlas; bound to scene-set binding 2).
    VkImage skyViewLutImage_ = VK_NULL_HANDLE;
    VkDeviceMemory skyViewLutMemory_ = VK_NULL_HANDLE;
    VkImageView skyViewLutView_ = VK_NULL_HANDLE;
    VkExtent2D skyViewLutExtent_ = {0, 0};
    VkSampler skyViewLutSampler_ = VK_NULL_HANDLE;

    std::vector<FrameData> frames_;
    std::vector<VkSemaphore> renderFinishedSemaphores_;
    uint32_t frameIndex_ = 0;
    bool warnedInvalidMesh_ = false;
    std::string screenshotPath_;
    bool screenshotPending_ = false;
};
