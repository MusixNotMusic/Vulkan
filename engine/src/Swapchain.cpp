#include "Swapchain.h"

#include "Log.h"
#include "Window.h"

#include <algorithm>
#include <array>
#include <limits>

namespace {

const char* resultString(VkResult result) {
    switch (result) {
        case VK_SUCCESS:
            return "VK_SUCCESS";
        case VK_ERROR_OUT_OF_HOST_MEMORY:
            return "VK_ERROR_OUT_OF_HOST_MEMORY";
        case VK_ERROR_OUT_OF_DEVICE_MEMORY:
            return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
        case VK_ERROR_SURFACE_LOST_KHR:
            return "VK_ERROR_SURFACE_LOST_KHR";
        case VK_ERROR_OUT_OF_DATE_KHR:
            return "VK_ERROR_OUT_OF_DATE_KHR";
        case VK_SUBOPTIMAL_KHR:
            return "VK_SUBOPTIMAL_KHR";
        default:
            return "unknown VkResult";
    }
}

}  // namespace

bool Swapchain::init(VulkanContext& context, Window& window, bool vsync) {
    context_ = &context;
    return create(context, window, vsync, VK_NULL_HANDLE, VK_FORMAT_UNDEFINED);
}

bool Swapchain::recreate(VulkanContext& context, Window& window, bool vsync) {
    if (context.device == VK_NULL_HANDLE) {
        return false;
    }

    const VkFormat preferredFormat = format_;
    VkSwapchainKHR oldSwapchain = swapchain_;

    destroyDepthResources();
    for (VkImageView view : views_) {
        vkDestroyImageView(context.device, view, nullptr);
    }
    views_.clear();
    images_.clear();
    swapchain_ = VK_NULL_HANDLE;

    if (!create(context, window, vsync, oldSwapchain, preferredFormat)) {
        if (oldSwapchain != VK_NULL_HANDLE) {
            vkDestroySwapchainKHR(context.device, oldSwapchain, nullptr);
        }
        return false;
    }

    if (oldSwapchain != VK_NULL_HANDLE) {
        vkDestroySwapchainKHR(context.device, oldSwapchain, nullptr);
    }
    logging::info("Swapchain recreated (%ux%u, %u images).", extent_.width, extent_.height, imageCount());
    return true;
}

bool Swapchain::create(VulkanContext& context, Window& window, bool vsync, VkSwapchainKHR oldSwapchain,
                       VkFormat preferredFormat) {
    VkSurfaceCapabilitiesKHR capabilities = {};
    VkResult result = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(context.physicalDevice, context.surface, &capabilities);
    if (result != VK_SUCCESS) {
        logging::error("vkGetPhysicalDeviceSurfaceCapabilitiesKHR failed: %s", resultString(result));
        return false;
    }

    VkColorSpaceKHR colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    const VkSurfaceFormatKHR surfaceFormat = chooseSurfaceFormat(context, preferredFormat, colorSpace);
    format_ = surfaceFormat.format;
    colorSpace_ = surfaceFormat.colorSpace;

    const VkPresentModeKHR presentMode = choosePresentMode(context, vsync);

    if (capabilities.currentExtent.width != std::numeric_limits<uint32_t>::max()) {
        extent_ = capabilities.currentExtent;
    } else {
        const uint32_t windowWidth = static_cast<uint32_t>(std::max(window.width(), 1));
        const uint32_t windowHeight = static_cast<uint32_t>(std::max(window.height(), 1));
        extent_.width = std::clamp(windowWidth, capabilities.minImageExtent.width, capabilities.maxImageExtent.width);
        extent_.height = std::clamp(windowHeight, capabilities.minImageExtent.height, capabilities.maxImageExtent.height);
    }

    uint32_t desiredImageCount = capabilities.minImageCount + 1;
    if (capabilities.maxImageCount > 0 && desiredImageCount > capabilities.maxImageCount) {
        desiredImageCount = capabilities.maxImageCount;
    }

    VkCompositeAlphaFlagBitsKHR compositeAlpha = chooseCompositeAlpha(capabilities.supportedCompositeAlpha);

    VkSwapchainCreateInfoKHR createInfo = {};
    createInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    createInfo.surface = context.surface;
    createInfo.minImageCount = desiredImageCount;
    createInfo.imageFormat = format_;
    createInfo.imageColorSpace = colorSpace_;
    createInfo.imageExtent = extent_;
    createInfo.imageArrayLayers = 1;
    createInfo.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    createInfo.preTransform = capabilities.currentTransform;
    createInfo.compositeAlpha = compositeAlpha;
    createInfo.presentMode = presentMode;
    createInfo.clipped = VK_TRUE;
    createInfo.oldSwapchain = oldSwapchain;

    std::array<uint32_t, 2> queueFamilies = {context.graphicsFamily, context.presentFamily};
    if (context.graphicsFamily != context.presentFamily) {
        createInfo.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
        createInfo.queueFamilyIndexCount = static_cast<uint32_t>(queueFamilies.size());
        createInfo.pQueueFamilyIndices = queueFamilies.data();
    } else {
        createInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    }

    result = vkCreateSwapchainKHR(context.device, &createInfo, nullptr, &swapchain_);
    if (result != VK_SUCCESS) {
        logging::error("vkCreateSwapchainKHR failed: %s", resultString(result));
        swapchain_ = VK_NULL_HANDLE;
        return false;
    }

    uint32_t imageCount = 0;
    vkGetSwapchainImagesKHR(context.device, swapchain_, &imageCount, nullptr);
    images_.resize(imageCount);
    vkGetSwapchainImagesKHR(context.device, swapchain_, &imageCount, images_.data());

    views_.resize(imageCount, VK_NULL_HANDLE);
    for (uint32_t i = 0; i < imageCount; ++i) {
        VkImageViewCreateInfo viewCreateInfo = {};
        viewCreateInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        viewCreateInfo.image = images_[i];
        viewCreateInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        viewCreateInfo.format = format_;
        viewCreateInfo.components = {
            VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY,
            VK_COMPONENT_SWIZZLE_IDENTITY};
        viewCreateInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};

        result = vkCreateImageView(context.device, &viewCreateInfo, nullptr, &views_[i]);
        if (result != VK_SUCCESS) {
            logging::error("vkCreateImageView (swapchain) failed: %s", resultString(result));
            for (VkImageView view : views_) {
                if (view != VK_NULL_HANDLE) {
                    vkDestroyImageView(context.device, view, nullptr);
                }
            }
            views_.clear();
            vkDestroySwapchainKHR(context.device, swapchain_, nullptr);
            swapchain_ = VK_NULL_HANDLE;
            return false;
        }
    }

    if (!createDepthResources(context)) {
        destroyImageResources();
        return false;
    }

    logging::info("Swapchain: %s, %s, %ux%u, %u images.", format_ == VK_FORMAT_B8G8R8A8_SRGB ? "B8G8R8A8_SRGB"
                                                               : format_ == VK_FORMAT_R8G8B8A8_SRGB ? "R8G8B8A8_SRGB"
                                                                                                    : "other format",
              presentMode == VK_PRESENT_MODE_MAILBOX_KHR  ? "mailbox"
              : presentMode == VK_PRESENT_MODE_IMMEDIATE_KHR ? "immediate"
              : presentMode == VK_PRESENT_MODE_FIFO_KHR      ? "fifo (vsync)"
                                                             : "other present mode",
              extent_.width, extent_.height, imageCount);
    logging::info("MSAA: %ux", static_cast<uint32_t>(sampleCount_));
    return true;
}

VkSurfaceFormatKHR Swapchain::chooseSurfaceFormat(VulkanContext& context, VkFormat preferredFormat,
                                                  VkColorSpaceKHR& outColorSpace) const {
    uint32_t formatCount = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(context.physicalDevice, context.surface, &formatCount, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(formatCount);
    if (formatCount > 0) {
        vkGetPhysicalDeviceSurfaceFormatsKHR(context.physicalDevice, context.surface, &formatCount, formats.data());
    }

    auto matches = [](const VkSurfaceFormatKHR& candidate, VkFormat format, VkColorSpaceKHR colorSpace) {
        return candidate.format == format && candidate.colorSpace == colorSpace;
    };

    if (preferredFormat != VK_FORMAT_UNDEFINED) {
        for (const auto& candidate : formats) {
            if (candidate.format == preferredFormat && candidate.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
                outColorSpace = candidate.colorSpace;
                return candidate;
            }
        }
    }

    const std::array<VkFormat, 2> preferredFormats = {VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_SRGB};
    for (VkFormat format : preferredFormats) {
        for (const auto& candidate : formats) {
            if (matches(candidate, format, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)) {
                outColorSpace = candidate.colorSpace;
                return candidate;
            }
        }
    }

    outColorSpace = formats.empty() ? VK_COLOR_SPACE_SRGB_NONLINEAR_KHR : formats.front().colorSpace;
    return formats.empty() ? VkSurfaceFormatKHR{VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR} : formats.front();
}

VkPresentModeKHR Swapchain::choosePresentMode(VulkanContext& context, bool vsync) const {
    uint32_t presentModeCount = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(context.physicalDevice, context.surface, &presentModeCount, nullptr);
    std::vector<VkPresentModeKHR> presentModes(presentModeCount);
    if (presentModeCount > 0) {
        vkGetPhysicalDeviceSurfacePresentModesKHR(context.physicalDevice, context.surface, &presentModeCount,
                                                  presentModes.data());
    }

    if (vsync) {
        return VK_PRESENT_MODE_FIFO_KHR;
    }
    for (VkPresentModeKHR mode : {VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR}) {
        if (std::find(presentModes.begin(), presentModes.end(), mode) != presentModes.end()) {
            return mode;
        }
    }
    return VK_PRESENT_MODE_FIFO_KHR;
}

VkCompositeAlphaFlagBitsKHR Swapchain::chooseCompositeAlpha(VkCompositeAlphaFlagsKHR supported) const {
    if ((supported & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) != 0) {
        return VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    }
    if ((supported & VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR) != 0) {
        return VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR;
    }
    if ((supported & VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR) != 0) {
        return VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR;
    }
    return VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
}

VkSampleCountFlagBits Swapchain::chooseSampleCount(VulkanContext& context, VkFormat colorFormat,
                                                   VkFormat depthFormat) const {
    const VkSampleCountFlagBits candidates[] = {VK_SAMPLE_COUNT_4_BIT, VK_SAMPLE_COUNT_2_BIT};
    for (VkSampleCountFlagBits candidate : candidates) {
        VkImageFormatProperties colorProperties = {};
        VkImageFormatProperties depthProperties = {};
        const VkResult colorResult =
            vkGetPhysicalDeviceImageFormatProperties(context.physicalDevice, colorFormat, VK_IMAGE_TYPE_2D,
                                                     VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, 0,
                                                     &colorProperties);
        const VkResult depthResult =
            vkGetPhysicalDeviceImageFormatProperties(context.physicalDevice, depthFormat, VK_IMAGE_TYPE_2D,
                                                     VK_IMAGE_TILING_OPTIMAL,
                                                     VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, 0,
                                                     &depthProperties);
        if (colorResult == VK_SUCCESS && depthResult == VK_SUCCESS &&
            (colorProperties.sampleCounts & candidate) != 0 && (depthProperties.sampleCounts & candidate) != 0) {
            return candidate;
        }
    }
    return VK_SAMPLE_COUNT_1_BIT;
}

bool Swapchain::createDepthResources(VulkanContext& context) {
    VkFormatProperties properties = {};
    vkGetPhysicalDeviceFormatProperties(context.physicalDevice, VK_FORMAT_D32_SFLOAT, &properties);
    if ((properties.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) == 0) {
        logging::error("VK_FORMAT_D32_SFLOAT cannot be used as a depth attachment.");
        return false;
    }
    depthFormat_ = VK_FORMAT_D32_SFLOAT;
    sampleCount_ = chooseSampleCount(context, format_, depthFormat_);

    if (sampleCount_ != VK_SAMPLE_COUNT_1_BIT) {
        if (!context.createImage2D(extent_.width, extent_.height, format_, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                                   msaaColorImage_, msaaColorMemory_, sampleCount_)) {
            return false;
        }

        VkImageViewCreateInfo colorViewCreateInfo = {};
        colorViewCreateInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        colorViewCreateInfo.image = msaaColorImage_;
        colorViewCreateInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        colorViewCreateInfo.format = format_;
        colorViewCreateInfo.components = {
            VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY,
            VK_COMPONENT_SWIZZLE_IDENTITY};
        colorViewCreateInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        if (vkCreateImageView(context.device, &colorViewCreateInfo, nullptr, &msaaColorView_) != VK_SUCCESS) {
            logging::error("vkCreateImageView (MSAA color) failed.");
            destroyDepthResources();
            return false;
        }
    }

    if (!context.createImage2D(extent_.width, extent_.height, depthFormat_,
                               VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, depthImage_, depthMemory_,
                               sampleCount_)) {
        destroyDepthResources();
        return false;
    }

    VkImageViewCreateInfo viewCreateInfo = {};
    viewCreateInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewCreateInfo.image = depthImage_;
    viewCreateInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewCreateInfo.format = depthFormat_;
    viewCreateInfo.components = {
        VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY,
        VK_COMPONENT_SWIZZLE_IDENTITY};
    viewCreateInfo.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};

    const VkResult result = vkCreateImageView(context.device, &viewCreateInfo, nullptr, &depthView_);
    if (result != VK_SUCCESS) {
        logging::error("vkCreateImageView (depth) failed: %s", resultString(result));
        destroyDepthResources();
        return false;
    }
    return true;
}

void Swapchain::destroyDepthResources() {
    if (context_ == nullptr || context_->device == VK_NULL_HANDLE) {
        return;
    }
    if (msaaColorView_ != VK_NULL_HANDLE) {
        vkDestroyImageView(context_->device, msaaColorView_, nullptr);
        msaaColorView_ = VK_NULL_HANDLE;
    }
    if (msaaColorImage_ != VK_NULL_HANDLE) {
        vkDestroyImage(context_->device, msaaColorImage_, nullptr);
        msaaColorImage_ = VK_NULL_HANDLE;
    }
    if (msaaColorMemory_ != VK_NULL_HANDLE) {
        vkFreeMemory(context_->device, msaaColorMemory_, nullptr);
        msaaColorMemory_ = VK_NULL_HANDLE;
    }
    if (depthView_ != VK_NULL_HANDLE) {
        vkDestroyImageView(context_->device, depthView_, nullptr);
        depthView_ = VK_NULL_HANDLE;
    }
    if (depthImage_ != VK_NULL_HANDLE) {
        vkDestroyImage(context_->device, depthImage_, nullptr);
        depthImage_ = VK_NULL_HANDLE;
    }
    if (depthMemory_ != VK_NULL_HANDLE) {
        vkFreeMemory(context_->device, depthMemory_, nullptr);
        depthMemory_ = VK_NULL_HANDLE;
    }
}

void Swapchain::destroyImageResources() {
    if (context_ == nullptr || context_->device == VK_NULL_HANDLE) {
        return;
    }
    for (VkImageView view : views_) {
        if (view != VK_NULL_HANDLE) {
            vkDestroyImageView(context_->device, view, nullptr);
        }
    }
    views_.clear();
    images_.clear();
    if (swapchain_ != VK_NULL_HANDLE) {
        vkDestroySwapchainKHR(context_->device, swapchain_, nullptr);
        swapchain_ = VK_NULL_HANDLE;
    }
}

void Swapchain::shutdown() {
    if (context_ == nullptr) {
        return;
    }
    destroyDepthResources();
    destroyImageResources();
}

VkResult Swapchain::acquire(VkSemaphore imageAvailable, uint32_t& imageIndex) const {
    return vkAcquireNextImageKHR(context_->device, swapchain_, UINT64_MAX, imageAvailable, VK_NULL_HANDLE, &imageIndex);
}

VkResult Swapchain::present(VkSemaphore renderFinished, uint32_t imageIndex) const {
    VkPresentInfoKHR presentInfo = {};
    presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    presentInfo.waitSemaphoreCount = 1;
    presentInfo.pWaitSemaphores = &renderFinished;
    presentInfo.swapchainCount = 1;
    presentInfo.pSwapchains = &swapchain_;
    presentInfo.pImageIndices = &imageIndex;
    return vkQueuePresentKHR(context_->presentQueue, &presentInfo);
}
