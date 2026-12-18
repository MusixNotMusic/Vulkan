#pragma once

#include "VulkanContext.h"

#include <cstdint>
#include <vector>

class Window;

// Owns the swapchain, its image views and the depth buffer. The depth buffer is
// recreated together with the swapchain so the renderer never chases stale
// image handles.
class Swapchain {
public:
    bool init(VulkanContext& context, Window& window, bool vsync);
    bool recreate(VulkanContext& context, Window& window, bool vsync);
    void shutdown();

    VkResult acquire(VkSemaphore imageAvailable, uint32_t& imageIndex) const;
    VkResult present(VkSemaphore renderFinished, uint32_t imageIndex) const;

    VkExtent2D extent() const { return extent_; }
    VkFormat format() const { return format_; }
    VkFormat depthFormat() const { return depthFormat_; }
    VkImage depthImage() const { return depthImage_; }
    VkImageView depthView() const { return depthView_; }
    VkSampleCountFlagBits sampleCount() const { return sampleCount_; }
    bool usesMsaa() const { return sampleCount_ != VK_SAMPLE_COUNT_1_BIT; }
    VkImage msaaColorImage() const { return msaaColorImage_; }
    VkImageView msaaColorView() const { return msaaColorView_; }
    const std::vector<VkImage>& images() const { return images_; }
    const std::vector<VkImageView>& views() const { return views_; }
    uint32_t imageCount() const { return static_cast<uint32_t>(images_.size()); }
    VkSwapchainKHR handle() const { return swapchain_; }

private:
    bool create(VulkanContext& context, Window& window, bool vsync, VkSwapchainKHR oldSwapchain,
                VkFormat preferredFormat);
    bool createDepthResources(VulkanContext& context);
    void destroyImageResources();
    void destroyDepthResources();

    VkFormat chooseFormat(VulkanContext& context, VkFormat preferredFormat, VkColorSpaceKHR& outColorSpace) const;
    VkPresentModeKHR choosePresentMode(VulkanContext& context, bool vsync) const;
    VkSurfaceFormatKHR chooseSurfaceFormat(VulkanContext& context, VkFormat preferredFormat,
                                           VkColorSpaceKHR& outColorSpace) const;
    VkCompositeAlphaFlagBitsKHR chooseCompositeAlpha(VkCompositeAlphaFlagsKHR supported) const;
    VkSampleCountFlagBits chooseSampleCount(VulkanContext& context, VkFormat colorFormat, VkFormat depthFormat) const;

    VulkanContext* context_ = nullptr;
    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    VkFormat format_ = VK_FORMAT_UNDEFINED;
    VkColorSpaceKHR colorSpace_ = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    VkExtent2D extent_ = {0, 0};

    std::vector<VkImage> images_;
    std::vector<VkImageView> views_;

    VkFormat depthFormat_ = VK_FORMAT_D32_SFLOAT;
    VkImage depthImage_ = VK_NULL_HANDLE;
    VkDeviceMemory depthMemory_ = VK_NULL_HANDLE;
    VkImageView depthView_ = VK_NULL_HANDLE;

    VkSampleCountFlagBits sampleCount_ = VK_SAMPLE_COUNT_1_BIT;
    VkImage msaaColorImage_ = VK_NULL_HANDLE;
    VkDeviceMemory msaaColorMemory_ = VK_NULL_HANDLE;
    VkImageView msaaColorView_ = VK_NULL_HANDLE;
};
