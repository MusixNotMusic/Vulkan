#include "VulkanContext.h"

#include "Log.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace {

constexpr const char* kValidationLayer = "VK_LAYER_KHRONOS_validation";

VKAPI_ATTR VkBool32 VKAPI_CALL debugCallback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                             VkDebugUtilsMessageTypeFlagsEXT,
                                             const VkDebugUtilsMessengerCallbackDataEXT* callbackData, void*) {
    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        logging::error("[vulkan] %s", callbackData->pMessage);
    } else if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) {
        logging::warn("[vulkan] %s", callbackData->pMessage);
    } else {
        logging::info("[vulkan] %s", callbackData->pMessage);
    }
    return VK_FALSE;
}

bool hasExtension(const std::vector<VkExtensionProperties>& extensions, const char* name) {
    for (const auto& extension : extensions) {
        if (std::strcmp(extension.extensionName, name) == 0) {
            return true;
        }
    }
    return false;
}

bool hasLayer(const std::vector<VkLayerProperties>& layers, const char* name) {
    for (const auto& layer : layers) {
        if (std::strcmp(layer.layerName, name) == 0) {
            return true;
        }
    }
    return false;
}

const char* resultString(VkResult result) {
    switch (result) {
        case VK_SUCCESS:
            return "VK_SUCCESS";
        case VK_NOT_READY:
            return "VK_NOT_READY";
        case VK_TIMEOUT:
            return "VK_TIMEOUT";
        case VK_ERROR_OUT_OF_HOST_MEMORY:
            return "VK_ERROR_OUT_OF_HOST_MEMORY";
        case VK_ERROR_OUT_OF_DEVICE_MEMORY:
            return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
        case VK_ERROR_INITIALIZATION_FAILED:
            return "VK_ERROR_INITIALIZATION_FAILED";
        case VK_ERROR_DEVICE_LOST:
            return "VK_ERROR_DEVICE_LOST";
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

bool VulkanContext::init(Window& window, bool enableValidation) {
    // ------------------------------------------------------------------
    // Instance
    // ------------------------------------------------------------------
    uint32_t extensionCount = 0;
    vkEnumerateInstanceExtensionProperties(nullptr, &extensionCount, nullptr);
    std::vector<VkExtensionProperties> availableExtensions(extensionCount);
    if (extensionCount > 0) {
        vkEnumerateInstanceExtensionProperties(nullptr, &extensionCount, availableExtensions.data());
    }

    if (!hasExtension(availableExtensions, VK_KHR_SURFACE_EXTENSION_NAME) ||
        !hasExtension(availableExtensions, VK_KHR_WIN32_SURFACE_EXTENSION_NAME)) {
        logging::error("Required Vulkan instance extensions (surface / win32_surface) are not available.");
        return false;
    }

    std::vector<const char*> instanceExtensions = {
        VK_KHR_SURFACE_EXTENSION_NAME,
        VK_KHR_WIN32_SURFACE_EXTENSION_NAME,
    };

    uint32_t layerCount = 0;
    vkEnumerateInstanceLayerProperties(&layerCount, nullptr);
    std::vector<VkLayerProperties> availableLayers(layerCount);
    if (layerCount > 0) {
        vkEnumerateInstanceLayerProperties(&layerCount, availableLayers.data());
    }

    const bool validationLayerAvailable = hasLayer(availableLayers, kValidationLayer);
    validationEnabled = enableValidation && validationLayerAvailable &&
                        hasExtension(availableExtensions, VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    if (enableValidation && !validationLayerAvailable) {
        logging::warn("Validation layer not found; running without it.");
    }
    if (validationEnabled) {
        instanceExtensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    }

    VkApplicationInfo applicationInfo = {};
    applicationInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    applicationInfo.pApplicationName = "Vulkan Hot Framework";
    applicationInfo.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
    applicationInfo.pEngineName = "HotFramework";
    applicationInfo.engineVersion = VK_MAKE_VERSION(1, 0, 0);
    applicationInfo.apiVersion = VK_API_VERSION_1_3;

    VkDebugUtilsMessengerCreateInfoEXT debugCreateInfo = {};
    debugCreateInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
    debugCreateInfo.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                                      VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    debugCreateInfo.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                                  VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                                  VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    debugCreateInfo.pfnUserCallback = &debugCallback;

    VkInstanceCreateInfo instanceCreateInfo = {};
    instanceCreateInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    instanceCreateInfo.pApplicationInfo = &applicationInfo;
    instanceCreateInfo.enabledExtensionCount = static_cast<uint32_t>(instanceExtensions.size());
    instanceCreateInfo.ppEnabledExtensionNames = instanceExtensions.data();
    if (validationEnabled) {
        const char* layerName = kValidationLayer;
        instanceCreateInfo.enabledLayerCount = 1;
        instanceCreateInfo.ppEnabledLayerNames = &layerName;
        instanceCreateInfo.pNext = &debugCreateInfo;
    }

    VkResult result = vkCreateInstance(&instanceCreateInfo, nullptr, &instance);
    if (result != VK_SUCCESS && validationEnabled) {
        logging::warn("Instance creation with validation failed (%s); retrying without layers.", resultString(result));
        validationEnabled = false;
        instanceCreateInfo.enabledLayerCount = 0;
        instanceCreateInfo.ppEnabledLayerNames = nullptr;
        instanceCreateInfo.pNext = nullptr;
        result = vkCreateInstance(&instanceCreateInfo, nullptr, &instance);
    }
    if (result != VK_SUCCESS) {
        logging::error("vkCreateInstance failed: %s", resultString(result));
        return false;
    }

    if (validationEnabled) {
        if (!createDebugMessenger()) {
            logging::warn("Could not create the debug messenger; validation messages may be missing.");
        }
        logging::info("Validation layer enabled.");
    }

    // ------------------------------------------------------------------
    // Surface
    // ------------------------------------------------------------------
    VkWin32SurfaceCreateInfoKHR surfaceCreateInfo = {};
    surfaceCreateInfo.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
    surfaceCreateInfo.hinstance = GetModuleHandleW(nullptr);
    surfaceCreateInfo.hwnd = window.handle();
    result = vkCreateWin32SurfaceKHR(instance, &surfaceCreateInfo, nullptr, &surface);
    if (result != VK_SUCCESS) {
        logging::error("vkCreateWin32SurfaceKHR failed: %s", resultString(result));
        return false;
    }

    if (!pickPhysicalDevice()) {
        return false;
    }
    if (!createLogicalDevice()) {
        return false;
    }

    VkCommandPoolCreateInfo poolCreateInfo = {};
    poolCreateInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolCreateInfo.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    poolCreateInfo.queueFamilyIndex = graphicsFamily;
    if (vkCreateCommandPool(device, &poolCreateInfo, nullptr, &immediateCommandPool_) != VK_SUCCESS) {
        logging::error("Could not create the immediate command pool.");
        return false;
    }

    logging::info("Vulkan device: %s (API %u.%u.%u)", gpuName.c_str(), VK_API_VERSION_MAJOR(gpuApiVersion),
              VK_API_VERSION_MINOR(gpuApiVersion), VK_API_VERSION_PATCH(gpuApiVersion));
    return true;
}

bool VulkanContext::createDebugMessenger() {
    const auto createFn =
        reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT"));
    destroyDebugMessenger_ =
        reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"));
    if (createFn == nullptr || destroyDebugMessenger_ == nullptr) {
        return false;
    }

    VkDebugUtilsMessengerCreateInfoEXT createInfo = {};
    createInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
    createInfo.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                                 VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    createInfo.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                             VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                             VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    createInfo.pfnUserCallback = &debugCallback;
    return createFn(instance, &createInfo, nullptr, &debugMessenger) == VK_SUCCESS;
}

bool VulkanContext::pickPhysicalDevice() {
    uint32_t deviceCount = 0;
    VkResult result = vkEnumeratePhysicalDevices(instance, &deviceCount, nullptr);
    if (result != VK_SUCCESS || deviceCount == 0) {
        logging::error("No Vulkan physical devices found (%s).", resultString(result));
        return false;
    }

    std::vector<VkPhysicalDevice> devices(deviceCount);
    vkEnumeratePhysicalDevices(instance, &deviceCount, devices.data());

    VkPhysicalDevice bestDevice = VK_NULL_HANDLE;
    int bestScore = -1;
    uint32_t bestGraphicsFamily = 0;
    uint32_t bestPresentFamily = 0;
    VkPhysicalDeviceProperties bestProperties = {};

    for (VkPhysicalDevice candidate : devices) {
        VkPhysicalDeviceProperties properties = {};
        vkGetPhysicalDeviceProperties(candidate, &properties);

        if (properties.apiVersion < VK_API_VERSION_1_3) {
            logging::info("Skipping '%s': Vulkan %u.%u is older than 1.3.", properties.deviceName,
                      VK_API_VERSION_MAJOR(properties.apiVersion), VK_API_VERSION_MINOR(properties.apiVersion));
            continue;
        }

        uint32_t deviceExtensionCount = 0;
        vkEnumerateDeviceExtensionProperties(candidate, nullptr, &deviceExtensionCount, nullptr);
        std::vector<VkExtensionProperties> deviceExtensions(deviceExtensionCount);
        if (deviceExtensionCount > 0) {
            vkEnumerateDeviceExtensionProperties(candidate, nullptr, &deviceExtensionCount, deviceExtensions.data());
        }
        if (!hasExtension(deviceExtensions, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) {
            logging::info("Skipping '%s': VK_KHR_swapchain is not supported.", properties.deviceName);
            continue;
        }

        VkPhysicalDeviceVulkan13Features features13 = {};
        features13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
        VkPhysicalDeviceFeatures2 features2 = {};
        features2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        features2.pNext = &features13;
        vkGetPhysicalDeviceFeatures2(candidate, &features2);
        if (!features13.dynamicRendering) {
            logging::info("Skipping '%s': dynamic rendering is not supported.", properties.deviceName);
            continue;
        }

        uint32_t queueFamilyCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(candidate, &queueFamilyCount, nullptr);
        std::vector<VkQueueFamilyProperties> queueFamilies(queueFamilyCount);
        vkGetPhysicalDeviceQueueFamilyProperties(candidate, &queueFamilyCount, queueFamilies.data());

        uint32_t candidateGraphicsFamily = UINT32_MAX;
        uint32_t candidatePresentFamily = UINT32_MAX;
        for (uint32_t i = 0; i < queueFamilyCount; ++i) {
            const bool supportsGraphics = (queueFamilies[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0;
            if (!supportsGraphics) {
                continue;
            }
            VkBool32 supportsPresent = VK_FALSE;
            vkGetPhysicalDeviceSurfaceSupportKHR(candidate, i, surface, &supportsPresent);
            if (supportsPresent) {
                candidateGraphicsFamily = i;
                candidatePresentFamily = i;
                break;
            }
            if (candidateGraphicsFamily == UINT32_MAX) {
                candidateGraphicsFamily = i;
            }
        }
        if (candidateGraphicsFamily == UINT32_MAX || candidatePresentFamily == UINT32_MAX) {
            if (candidateGraphicsFamily == UINT32_MAX) {
                continue;
            }
            for (uint32_t i = 0; i < queueFamilyCount; ++i) {
                VkBool32 supportsPresent = VK_FALSE;
                vkGetPhysicalDeviceSurfaceSupportKHR(candidate, i, surface, &supportsPresent);
                if (supportsPresent) {
                    candidatePresentFamily = i;
                    break;
                }
            }
        }
        if (candidateGraphicsFamily == UINT32_MAX || candidatePresentFamily == UINT32_MAX) {
            logging::info("Skipping '%s': no graphics/present queue family.", properties.deviceName);
            continue;
        }

        uint32_t formatCount = 0;
        uint32_t presentModeCount = 0;
        vkGetPhysicalDeviceSurfaceFormatsKHR(candidate, surface, &formatCount, nullptr);
        vkGetPhysicalDeviceSurfacePresentModesKHR(candidate, surface, &presentModeCount, nullptr);
        if (formatCount == 0 || presentModeCount == 0) {
            logging::info("Skipping '%s': incomplete swapchain support.", properties.deviceName);
            continue;
        }

        int score = 0;
        switch (properties.deviceType) {
            case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
                score = 1000;
                break;
            case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
                score = 500;
                break;
            case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:
                score = 300;
                break;
            case VK_PHYSICAL_DEVICE_TYPE_CPU:
                score = 100;
                break;
            default:
                score = 50;
                break;
        }

        logging::info("Found GPU: %s (score %d)", properties.deviceName, score);
        if (score > bestScore) {
            bestScore = score;
            bestDevice = candidate;
            bestGraphicsFamily = candidateGraphicsFamily;
            bestPresentFamily = candidatePresentFamily;
            bestProperties = properties;
        }
    }

    if (bestDevice == VK_NULL_HANDLE) {
        logging::error("No suitable Vulkan 1.3 GPU with dynamic rendering was found.");
        return false;
    }

    physicalDevice = bestDevice;
    graphicsFamily = bestGraphicsFamily;
    presentFamily = bestPresentFamily;
    gpuName = bestProperties.deviceName;
    gpuApiVersion = bestProperties.apiVersion;

    VkPhysicalDeviceVulkan13Features supportedFeatures = {};
    supportedFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    VkPhysicalDeviceFeatures2 supportedFeatures2 = {};
    supportedFeatures2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    supportedFeatures2.pNext = &supportedFeatures;
    vkGetPhysicalDeviceFeatures2(physicalDevice, &supportedFeatures2);
    shaderDemoteSupported_ = supportedFeatures.shaderDemoteToHelperInvocation == VK_TRUE;
    vkGetPhysicalDeviceMemoryProperties(physicalDevice, &memoryProperties);
    return true;
}

bool VulkanContext::createLogicalDevice() {
    const float queuePriority = 1.0f;

    std::array<VkDeviceQueueCreateInfo, 2> queueCreateInfos = {};
    queueCreateInfos[0].sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    queueCreateInfos[0].queueFamilyIndex = graphicsFamily;
    queueCreateInfos[0].queueCount = 1;
    queueCreateInfos[0].pQueuePriorities = &queuePriority;

    uint32_t queueCreateInfoCount = 1;
    if (presentFamily != graphicsFamily) {
        queueCreateInfos[1].sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        queueCreateInfos[1].queueFamilyIndex = presentFamily;
        queueCreateInfos[1].queueCount = 1;
        queueCreateInfos[1].pQueuePriorities = &queuePriority;
        queueCreateInfoCount = 2;
    }

    VkPhysicalDeviceVulkan13Features enabledFeatures = {};
    enabledFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    enabledFeatures.dynamicRendering = VK_TRUE;
    enabledFeatures.shaderDemoteToHelperInvocation = shaderDemoteSupported_ ? VK_TRUE : VK_FALSE;

    VkDeviceCreateInfo createInfo = {};
    createInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    createInfo.pNext = &enabledFeatures;
    createInfo.queueCreateInfoCount = queueCreateInfoCount;
    createInfo.pQueueCreateInfos = queueCreateInfos.data();
    createInfo.pEnabledFeatures = nullptr;
    const char* deviceExtensions[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    createInfo.enabledExtensionCount = 1;
    createInfo.ppEnabledExtensionNames = deviceExtensions;

    const VkResult result = vkCreateDevice(physicalDevice, &createInfo, nullptr, &device);
    if (result != VK_SUCCESS) {
        logging::error("vkCreateDevice failed: %s", resultString(result));
        return false;
    }

    vkGetDeviceQueue(device, graphicsFamily, 0, &graphicsQueue);
    vkGetDeviceQueue(device, presentFamily, 0, &presentQueue);
    return true;
}

bool VulkanContext::deviceWaitIdle() const {
    if (device == VK_NULL_HANDLE) {
        return true;
    }
    const VkResult result = vkDeviceWaitIdle(device);
    if (result != VK_SUCCESS) {
        logging::error("vkDeviceWaitIdle failed: %s", resultString(result));
        return false;
    }
    return true;
}

VkCommandBuffer VulkanContext::beginImmediateCommands() const {
    if (device == VK_NULL_HANDLE || immediateCommandPool_ == VK_NULL_HANDLE) {
        return VK_NULL_HANDLE;
    }

    VkCommandBufferAllocateInfo allocateInfo = {};
    allocateInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocateInfo.commandPool = immediateCommandPool_;
    allocateInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocateInfo.commandBufferCount = 1;

    VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
    if (vkAllocateCommandBuffers(device, &allocateInfo, &commandBuffer) != VK_SUCCESS) {
        return VK_NULL_HANDLE;
    }

    VkCommandBufferBeginInfo beginInfo = {};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (vkBeginCommandBuffer(commandBuffer, &beginInfo) != VK_SUCCESS) {
        vkFreeCommandBuffers(device, immediateCommandPool_, 1, &commandBuffer);
        return VK_NULL_HANDLE;
    }
    return commandBuffer;
}

bool VulkanContext::endImmediateCommands(VkCommandBuffer commandBuffer) const {
    if (commandBuffer == VK_NULL_HANDLE) {
        return false;
    }

    bool succeeded = true;
    if (vkEndCommandBuffer(commandBuffer) != VK_SUCCESS) {
        succeeded = false;
    }

    VkFenceCreateInfo fenceCreateInfo = {};
    fenceCreateInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    VkFence fence = VK_NULL_HANDLE;
    if (succeeded && vkCreateFence(device, &fenceCreateInfo, nullptr, &fence) != VK_SUCCESS) {
        succeeded = false;
    }

    if (succeeded) {
        VkSubmitInfo submitInfo = {};
        submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submitInfo.commandBufferCount = 1;
        submitInfo.pCommandBuffers = &commandBuffer;
        if (vkQueueSubmit(graphicsQueue, 1, &submitInfo, fence) != VK_SUCCESS) {
            succeeded = false;
        } else if (vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX) != VK_SUCCESS) {
            succeeded = false;
        }
    }

    if (fence != VK_NULL_HANDLE) {
        vkDestroyFence(device, fence, nullptr);
    }
    vkFreeCommandBuffers(device, immediateCommandPool_, 1, &commandBuffer);
    return succeeded;
}

uint32_t VulkanContext::findMemoryType(uint32_t typeBits, VkMemoryPropertyFlags properties) const {
    for (uint32_t i = 0; i < memoryProperties.memoryTypeCount; ++i) {
        if ((typeBits & (1u << i)) != 0 &&
            (memoryProperties.memoryTypes[i].propertyFlags & properties) == properties) {
            return i;
        }
    }
    return UINT32_MAX;
}

bool VulkanContext::createBuffer(VkDeviceSize size, VkBufferUsageFlags usage,
                                 VkMemoryPropertyFlags requiredProperties, VkBuffer& outBuffer,
                                 VkDeviceMemory& outMemory) const {
    outBuffer = VK_NULL_HANDLE;
    outMemory = VK_NULL_HANDLE;
    if (size == 0) {
        return false;
    }

    VkBufferCreateInfo bufferCreateInfo = {};
    bufferCreateInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufferCreateInfo.size = size;
    bufferCreateInfo.usage = usage;
    bufferCreateInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    if (vkCreateBuffer(device, &bufferCreateInfo, nullptr, &outBuffer) != VK_SUCCESS) {
        logging::error("vkCreateBuffer failed (%llu bytes).", static_cast<unsigned long long>(size));
        return false;
    }

    VkMemoryRequirements requirements = {};
    vkGetBufferMemoryRequirements(device, outBuffer, &requirements);

    const uint32_t memoryType = findMemoryType(requirements.memoryTypeBits, requiredProperties);
    if (memoryType == UINT32_MAX) {
        logging::error("No suitable memory type for buffer (%llu bytes).", static_cast<unsigned long long>(size));
        vkDestroyBuffer(device, outBuffer, nullptr);
        outBuffer = VK_NULL_HANDLE;
        return false;
    }

    VkMemoryAllocateInfo allocateInfo = {};
    allocateInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocateInfo.allocationSize = requirements.size;
    allocateInfo.memoryTypeIndex = memoryType;

    if (vkAllocateMemory(device, &allocateInfo, nullptr, &outMemory) != VK_SUCCESS) {
        logging::error("vkAllocateMemory failed for buffer.");
        vkDestroyBuffer(device, outBuffer, nullptr);
        outBuffer = VK_NULL_HANDLE;
        return false;
    }

    if (vkBindBufferMemory(device, outBuffer, outMemory, 0) != VK_SUCCESS) {
        logging::error("vkBindBufferMemory failed.");
        vkFreeMemory(device, outMemory, nullptr);
        vkDestroyBuffer(device, outBuffer, nullptr);
        outBuffer = VK_NULL_HANDLE;
        outMemory = VK_NULL_HANDLE;
        return false;
    }

    return true;
}

bool VulkanContext::createImage2D(uint32_t width, uint32_t height, VkFormat format, VkImageUsageFlags usage,
                                  VkImage& outImage, VkDeviceMemory& outMemory, VkSampleCountFlagBits samples) const {
    outImage = VK_NULL_HANDLE;
    outMemory = VK_NULL_HANDLE;
    if (width == 0 || height == 0) {
        return false;
    }

    VkImageCreateInfo imageCreateInfo = {};
    imageCreateInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageCreateInfo.imageType = VK_IMAGE_TYPE_2D;
    imageCreateInfo.format = format;
    imageCreateInfo.extent = {width, height, 1};
    imageCreateInfo.mipLevels = 1;
    imageCreateInfo.arrayLayers = 1;
    imageCreateInfo.samples = samples;
    imageCreateInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageCreateInfo.usage = usage;
    imageCreateInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageCreateInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    if (vkCreateImage(device, &imageCreateInfo, nullptr, &outImage) != VK_SUCCESS) {
        logging::error("vkCreateImage failed (%ux%u).", width, height);
        return false;
    }

    VkMemoryRequirements requirements = {};
    vkGetImageMemoryRequirements(device, outImage, &requirements);

    const uint32_t memoryType = findMemoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (memoryType == UINT32_MAX) {
        logging::error("No device-local memory type for image.");
        vkDestroyImage(device, outImage, nullptr);
        outImage = VK_NULL_HANDLE;
        return false;
    }

    VkMemoryAllocateInfo allocateInfo = {};
    allocateInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocateInfo.allocationSize = requirements.size;
    allocateInfo.memoryTypeIndex = memoryType;

    if (vkAllocateMemory(device, &allocateInfo, nullptr, &outMemory) != VK_SUCCESS) {
        logging::error("vkAllocateMemory failed for image.");
        vkDestroyImage(device, outImage, nullptr);
        outImage = VK_NULL_HANDLE;
        return false;
    }

    if (vkBindImageMemory(device, outImage, outMemory, 0) != VK_SUCCESS) {
        logging::error("vkBindImageMemory failed.");
        vkFreeMemory(device, outMemory, nullptr);
        vkDestroyImage(device, outImage, nullptr);
        outImage = VK_NULL_HANDLE;
        outMemory = VK_NULL_HANDLE;
        return false;
    }

    return true;
}

void VulkanContext::shutdown() {
    if (device != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device);
        if (immediateCommandPool_ != VK_NULL_HANDLE) {
            vkDestroyCommandPool(device, immediateCommandPool_, nullptr);
            immediateCommandPool_ = VK_NULL_HANDLE;
        }
        vkDestroyDevice(device, nullptr);
        device = VK_NULL_HANDLE;
    }
    if (debugMessenger != VK_NULL_HANDLE && destroyDebugMessenger_ != nullptr) {
        destroyDebugMessenger_(instance, debugMessenger, nullptr);
        debugMessenger = VK_NULL_HANDLE;
    }
    if (surface != VK_NULL_HANDLE && instance != VK_NULL_HANDLE) {
        vkDestroySurfaceKHR(instance, surface, nullptr);
        surface = VK_NULL_HANDLE;
    }
    if (instance != VK_NULL_HANDLE) {
        vkDestroyInstance(instance, nullptr);
        instance = VK_NULL_HANDLE;
    }
}
