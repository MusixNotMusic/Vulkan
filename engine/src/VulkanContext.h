#pragma once

#include "Window.h"

#include <cstdint>
#include <string>
#include <vector>
#include <vulkan/vulkan.h>

// Owns the Vulkan instance, surface, physical device, logical device and
// queues. Everything is created once for the lifetime of the process.
class VulkanContext {
public:
    bool init(Window& window, bool enableValidation);
    void shutdown();

    bool deviceWaitIdle() const;

    uint32_t findMemoryType(uint32_t typeBits, VkMemoryPropertyFlags properties) const;

    bool createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags requiredProperties,
                      VkBuffer& outBuffer, VkDeviceMemory& outMemory) const;

    bool createImage2D(uint32_t width, uint32_t height, VkFormat format, VkImageUsageFlags usage,
                       VkImage& outImage, VkDeviceMemory& outMemory,
                       VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT) const;

    // One-shot command buffer for uploads / layout transitions. The caller must
    // always finish with endImmediateCommands(), which submits and waits.
    VkCommandBuffer beginImmediateCommands() const;
    bool endImmediateCommands(VkCommandBuffer commandBuffer) const;

    VkInstance instance = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT debugMessenger = VK_NULL_HANDLE;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;

    VkQueue graphicsQueue = VK_NULL_HANDLE;
    VkQueue presentQueue = VK_NULL_HANDLE;
    uint32_t graphicsFamily = 0;
    uint32_t presentFamily = 0;

    VkPhysicalDeviceMemoryProperties memoryProperties = {};
    std::string gpuName;
    uint32_t gpuApiVersion = 0;
    bool validationEnabled = false;

private:
    PFN_vkDestroyDebugUtilsMessengerEXT destroyDebugMessenger_ = nullptr;
    VkCommandPool immediateCommandPool_ = VK_NULL_HANDLE;
    bool shaderDemoteSupported_ = false;
    bool createDebugMessenger();
    bool pickPhysicalDevice();
    bool createLogicalDevice();
};
