#include "Renderer.h"

#include "Log.h"
#include "ShaderCompiler.h"
#include "Window.h"
#include "framework/Math.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <limits>

namespace {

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

bool isTransparent(uint32_t materialFlags) {
    return (materialFlags & (fw::MATERIAL_TRANSPARENT | fw::MATERIAL_ADDITIVE)) != 0;
}

bool isAdditive(uint32_t materialFlags) {
    return (materialFlags & fw::MATERIAL_ADDITIVE) != 0;
}

}  // namespace

bool Renderer::init(VulkanContext& context, Window& window, ShaderCompiler& shaderCompiler, bool vsync) {
    context_ = &context;
    window_ = &window;
    shaderCompiler_ = &shaderCompiler;
    vsync_ = vsync;

    if (!swapchain_.init(context, window, vsync)) {
        return false;
    }
    if (!textureCache_.init(context, kFramesInFlight)) {
        return false;
    }
    if (!textRenderer_.init(textureCache_)) {
        return false;
    }
    if (!createDescriptorResources()) {
        return false;
    }
    if (!createHalfCloudTarget()) {
        logging::warn("Half-resolution cloud target unavailable; RDR2 clouds will render at full resolution.");
    }
    if (!createV2CloudTargets()) {
        logging::warn("RDR2 clouds v2 temporal targets unavailable; v2 will fall back to the v1 pipeline.");
    }
    if (!createSkyViewLutTarget()) {
        logging::warn("Sky-view LUT target unavailable; RDR2 clouds cannot use the physical sky-view LUT.");
    }
    if (!createFrameData()) {
        return false;
    }
    if (!createRenderFinishedSemaphores()) {
        return false;
    }
    if (!createPipelineLayout()) {
        return false;
    }

    pipelineFormat_ = swapchain_.format();
    std::string error;
    if (!createPipelines(error)) {
        logging::error("Could not create the graphics pipelines: %s", error.c_str());
        return false;
    }

    logging::info("Renderer ready: %u frames in flight, %zu textures, depth %s, dynamic rendering.",
              kFramesInFlight, textureCache_.textureCount(),
              swapchain_.depthFormat() == VK_FORMAT_D32_SFLOAT ? "D32_SFLOAT" : "other");
    return true;
}

void Renderer::shutdown() {
    if (context_ != nullptr && context_->device != VK_NULL_HANDLE) {
        context_->deviceWaitIdle();
    }

    destroyPipelines();

    if (context_ != nullptr && context_->device != VK_NULL_HANDLE && pipelineLayout_ != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(context_->device, pipelineLayout_, nullptr);
        pipelineLayout_ = VK_NULL_HANDLE;
    }

    destroyRenderFinishedSemaphores();
    destroyFrameData();
    destroySkyViewLutTarget();
    destroyV2CloudTargets();
    destroyHalfCloudTarget();
    destroyDescriptorResources();
    textRenderer_.shutdown();
    textureCache_.shutdown();
    swapchain_.shutdown();

    frames_.clear();
    renderFinishedSemaphores_.clear();
    frameIndex_ = 0;
    pipelineFormat_ = VK_FORMAT_UNDEFINED;
    context_ = nullptr;
    window_ = nullptr;
    shaderCompiler_ = nullptr;
}

bool Renderer::createDescriptorResources() {
    VkDescriptorSetLayoutBinding bindings[5] = {};
    bindings[0].binding = 0;
    bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    bindings[0].descriptorCount = 1;
    bindings[0].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    // Binding 1: optional 3D cloud density volume sampled by scene.frag for
    // MATERIAL_PBR cloud integration (bound to an empty 1x1x1 volume when the
    // cloud pass is disabled).
    bindings[1].binding = 1;
    bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[1].descriptorCount = 1;
    bindings[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    // Binding 2: dynamic physical sky-view LUT (192x108 RGBA16F, rendered each
    // frame by sky_view_lut.frag; white fallback).
    bindings[2].binding = 2;
    bindings[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[2].descriptorCount = 1;
    bindings[2].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    // Binding 3: app-supplied static atmosphere LUT atlas (transmittance +
    // multiple scattering RGBA16F; white fallback).
    bindings[3].binding = 3;
    bindings[3].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[3].descriptorCount = 1;
    bindings[3].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    // Binding 4: dynamic 2D weather map supplied per frame by the app
    // (rdr2_clouds.frag; RGBA8 coverage / cloud type / wetness / shear).
    bindings[4].binding = 4;
    bindings[4].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[4].descriptorCount = 1;
    bindings[4].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo layoutCreateInfo = {};
    layoutCreateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutCreateInfo.bindingCount = 5;
    layoutCreateInfo.pBindings = bindings;
    if (vkCreateDescriptorSetLayout(context_->device, &layoutCreateInfo, nullptr, &sceneSetLayout_) != VK_SUCCESS) {
        logging::error("Could not create the scene descriptor set layout.");
        return false;
    }

    // Per frame slot: main scene set, temporal resolve set (b1 raw, b2 history)
    // and composite set (b1 resolved). Plus the shared v1 composite set.
    const uint32_t totalSets = kFramesInFlight + 1 + kFramesInFlight * 2;
    VkDescriptorPoolSize poolSizes[2] = {};
    poolSizes[0].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    poolSizes[0].descriptorCount = totalSets;
    poolSizes[1].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    poolSizes[1].descriptorCount = totalSets * 4;

    VkDescriptorPoolCreateInfo poolCreateInfo = {};
    poolCreateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolCreateInfo.maxSets = totalSets;
    poolCreateInfo.poolSizeCount = 2;
    poolCreateInfo.pPoolSizes = poolSizes;
    if (vkCreateDescriptorPool(context_->device, &poolCreateInfo, nullptr, &sceneDescriptorPool_) != VK_SUCCESS) {
        logging::error("Could not create the scene descriptor pool.");
        return false;
    }
    return true;
}

void Renderer::destroyDescriptorResources() {
    if (context_ == nullptr || context_->device == VK_NULL_HANDLE) {
        return;
    }
    if (sceneDescriptorPool_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(context_->device, sceneDescriptorPool_, nullptr);
        sceneDescriptorPool_ = VK_NULL_HANDLE;
    }
    if (sceneSetLayout_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(context_->device, sceneSetLayout_, nullptr);
        sceneSetLayout_ = VK_NULL_HANDLE;
    }
}

bool Renderer::createFrameData() {
    frames_.resize(kFramesInFlight);

    VkSemaphoreCreateInfo semaphoreCreateInfo = {};
    semaphoreCreateInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

    VkFenceCreateInfo fenceCreateInfo = {};
    fenceCreateInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fenceCreateInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;

    for (FrameData& frame : frames_) {
        VkCommandPoolCreateInfo poolCreateInfo = {};
        poolCreateInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        poolCreateInfo.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        poolCreateInfo.queueFamilyIndex = context_->graphicsFamily;
        if (vkCreateCommandPool(context_->device, &poolCreateInfo, nullptr, &frame.commandPool) != VK_SUCCESS) {
            logging::error("vkCreateCommandPool failed.");
            return false;
        }

        VkCommandBufferAllocateInfo allocateInfo = {};
        allocateInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        allocateInfo.commandPool = frame.commandPool;
        allocateInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocateInfo.commandBufferCount = 1;
        if (vkAllocateCommandBuffers(context_->device, &allocateInfo, &frame.commandBuffer) != VK_SUCCESS) {
            logging::error("vkAllocateCommandBuffers failed.");
            return false;
        }

        if (vkCreateSemaphore(context_->device, &semaphoreCreateInfo, nullptr, &frame.imageAvailable) != VK_SUCCESS) {
            logging::error("vkCreateSemaphore (image available) failed.");
            return false;
        }
        if (vkCreateFence(context_->device, &fenceCreateInfo, nullptr, &frame.inFlightFence) != VK_SUCCESS) {
            logging::error("vkCreateFence failed.");
            return false;
        }

        if (!context_->createBuffer(sizeof(SceneUniforms), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                    frame.sceneUniformBuffer.handle, frame.sceneUniformBuffer.memory)) {
            logging::error("Could not create the scene uniform buffer.");
            return false;
        }
        frame.sceneUniformBuffer.capacity = sizeof(SceneUniforms);
        if (vkMapMemory(context_->device, frame.sceneUniformBuffer.memory, 0, sizeof(SceneUniforms), 0,
                        &frame.sceneUniformBuffer.mapped) != VK_SUCCESS) {
            logging::error("Could not map the scene uniform buffer.");
            return false;
        }

        VkDescriptorSetAllocateInfo descriptorAllocateInfo = {};
        descriptorAllocateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        descriptorAllocateInfo.descriptorPool = sceneDescriptorPool_;
        descriptorAllocateInfo.descriptorSetCount = 1;
        descriptorAllocateInfo.pSetLayouts = &sceneSetLayout_;
        if (vkAllocateDescriptorSets(context_->device, &descriptorAllocateInfo, &frame.sceneSet) != VK_SUCCESS) {
            logging::error("Could not allocate a scene descriptor set.");
            return false;
        }

        VkDescriptorBufferInfo bufferInfo = {};
        bufferInfo.buffer = frame.sceneUniformBuffer.handle;
        bufferInfo.offset = 0;
        bufferInfo.range = sizeof(SceneUniforms);

        const uint32_t defaultVolume = textureCache_.whiteVolumeTexture();
        VkDescriptorImageInfo volumeInfo = {};
        volumeInfo.sampler = textureCache_.sampler(defaultVolume);
        volumeInfo.imageView = textureCache_.imageView(defaultVolume);
        volumeInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

        // Dynamic sky-view LUT when available, otherwise the 1x1 white texture.
        VkDescriptorImageInfo skyViewInfo = {};
        if (skyViewLutView_ != VK_NULL_HANDLE && skyViewLutSampler_ != VK_NULL_HANDLE) {
            skyViewInfo.sampler = skyViewLutSampler_;
            skyViewInfo.imageView = skyViewLutView_;
        } else {
            skyViewInfo.sampler = textureCache_.sampler(textureCache_.whiteTexture());
            skyViewInfo.imageView = textureCache_.imageView(textureCache_.whiteTexture());
        }
        skyViewInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

        // Static atmosphere LUT defaults to white until bindSceneLuts() binds
        // the app-supplied H2D1 texture per frame.
        VkDescriptorImageInfo atmoLutInfo = {};
        atmoLutInfo.sampler = textureCache_.sampler(textureCache_.whiteTexture());
        atmoLutInfo.imageView = textureCache_.imageView(textureCache_.whiteTexture());
        atmoLutInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

        // Dynamic weather map defaults to white until bindSceneLuts() binds the
        // app-supplied dynamic RGBA8 texture per frame.
        VkDescriptorImageInfo weatherInfo = atmoLutInfo;

        VkWriteDescriptorSet writes[5] = {};
        writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[0].dstSet = frame.sceneSet;
        writes[0].dstBinding = 0;
        writes[0].descriptorCount = 1;
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        writes[0].pBufferInfo = &bufferInfo;
        writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[1].dstSet = frame.sceneSet;
        writes[1].dstBinding = 1;
        writes[1].descriptorCount = 1;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[1].pImageInfo = &volumeInfo;
        writes[2] = writes[1];
        writes[2].dstBinding = 2;
        writes[2].pImageInfo = &skyViewInfo;
        writes[3] = writes[1];
        writes[3].dstBinding = 3;
        writes[3].pImageInfo = &atmoLutInfo;
        writes[4] = writes[1];
        writes[4].dstBinding = 4;
        writes[4].pImageInfo = &weatherInfo;
        vkUpdateDescriptorSets(context_->device, 5, writes, 0, nullptr);
    }

    // Composite descriptor: binding 0 = frame 0 scene UBO (valid buffer),
    // binding 1 = half-resolution cloud texture (updated by updateCompositeDescriptor).
    VkDescriptorSetAllocateInfo compositeAllocateInfo = {};
    compositeAllocateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    compositeAllocateInfo.descriptorPool = sceneDescriptorPool_;
    compositeAllocateInfo.descriptorSetCount = 1;
    compositeAllocateInfo.pSetLayouts = &sceneSetLayout_;
    if (vkAllocateDescriptorSets(context_->device, &compositeAllocateInfo, &compositeSet_) != VK_SUCCESS) {
        logging::warn("Could not allocate the cloud composite descriptor set.");
        compositeSet_ = VK_NULL_HANDLE;
    } else {
        VkDescriptorBufferInfo dummyBufferInfo = {};
        dummyBufferInfo.buffer = frames_[0].sceneUniformBuffer.handle;
        dummyBufferInfo.offset = 0;
        dummyBufferInfo.range = sizeof(SceneUniforms);
        VkWriteDescriptorSet dummyWrite = {};
        dummyWrite.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        dummyWrite.dstSet = compositeSet_;
        dummyWrite.dstBinding = 0;
        dummyWrite.descriptorCount = 1;
        dummyWrite.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        dummyWrite.pBufferInfo = &dummyBufferInfo;
        // Bindings 2, 3 and 4 are unused by cloud_composite.frag; bind the white
        // fallback so every descriptor in the set is initialized.
        VkDescriptorImageInfo whiteInfo = {};
        whiteInfo.sampler = textureCache_.sampler(textureCache_.whiteTexture());
        whiteInfo.imageView = textureCache_.imageView(textureCache_.whiteTexture());
        whiteInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkWriteDescriptorSet compositeWrites[4] = {};
        compositeWrites[0] = dummyWrite;
        compositeWrites[1] = dummyWrite;
        compositeWrites[1].dstBinding = 2;
        compositeWrites[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        compositeWrites[1].pImageInfo = &whiteInfo;
        compositeWrites[2] = compositeWrites[1];
        compositeWrites[2].dstBinding = 3;
        compositeWrites[3] = compositeWrites[1];
        compositeWrites[3].dstBinding = 4;
        vkUpdateDescriptorSets(context_->device, 4, compositeWrites, 0, nullptr);
        updateCompositeDescriptor();
    }

    // v2 temporal/composite descriptor sets (one pair per frame slot).
    // Binding 0 is this slot's scene UBO; bindings 1..4 default to the white
    // texture and are repointed at the v2 half-res targets by
    // updateV2DescriptorSets() / updateV2DescriptorsForSlot().
    for (uint32_t slot = 0; slot < kFramesInFlight; ++slot) {
        VkDescriptorSetAllocateInfo v2Allocate = {};
        v2Allocate.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        v2Allocate.descriptorPool = sceneDescriptorPool_;
        v2Allocate.descriptorSetCount = 1;
        v2Allocate.pSetLayouts = &sceneSetLayout_;
        VkDescriptorSet sets[2] = {};
        if (vkAllocateDescriptorSets(context_->device, &v2Allocate, sets) != VK_SUCCESS ||
            vkAllocateDescriptorSets(context_->device, &v2Allocate, &sets[1]) != VK_SUCCESS) {
            logging::warn("Could not allocate RDR2 clouds v2 descriptor sets; v2 will fall back to v1.");
            v2TemporalSets_[slot] = VK_NULL_HANDLE;
            v2CompositeSets_[slot] = VK_NULL_HANDLE;
            continue;
        }
        v2TemporalSets_[slot] = sets[0];
        v2CompositeSets_[slot] = sets[1];

        VkDescriptorBufferInfo v2BufferInfo = {};
        v2BufferInfo.buffer = frames_[slot].sceneUniformBuffer.handle;
        v2BufferInfo.offset = 0;
        v2BufferInfo.range = sizeof(SceneUniforms);
        VkDescriptorImageInfo whiteInfo = {};
        whiteInfo.sampler = textureCache_.sampler(textureCache_.whiteTexture());
        whiteInfo.imageView = textureCache_.imageView(textureCache_.whiteTexture());
        whiteInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkWriteDescriptorSet v2Writes[5] = {};
        v2Writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        v2Writes[0].dstSet = sets[0];
        v2Writes[0].dstBinding = 0;
        v2Writes[0].descriptorCount = 1;
        v2Writes[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        v2Writes[0].pBufferInfo = &v2BufferInfo;
        // The same writes initialise both sets' binding 0 first, then samplers.
        VkDescriptorBufferInfo secondBufferInfo = v2BufferInfo;
        VkWriteDescriptorSet secondUbo = v2Writes[0];
        secondUbo.dstSet = sets[1];
        secondUbo.pBufferInfo = &secondBufferInfo;
        vkUpdateDescriptorSets(context_->device, 1, &v2Writes[0], 0, nullptr);
        vkUpdateDescriptorSets(context_->device, 1, &secondUbo, 0, nullptr);
        for (VkDescriptorSet set : sets) {
            for (uint32_t binding = 1; binding < 5; ++binding) {
                VkWriteDescriptorSet write = {};
                write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                write.dstSet = set;
                write.dstBinding = binding;
                write.descriptorCount = 1;
                write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                write.pImageInfo = &whiteInfo;
                vkUpdateDescriptorSets(context_->device, 1, &write, 0, nullptr);
            }
        }
    }
    updateV2DescriptorSets();
    return true;
}

void Renderer::destroyFrameData() {
    if (context_ == nullptr || context_->device == VK_NULL_HANDLE) {
        return;
    }
    for (FrameData& frame : frames_) {
        destroyBuffer(frame.vertexBuffer);
        destroyBuffer(frame.indexBuffer);
        destroyBuffer(frame.textVertexBuffer);
        destroyBuffer(frame.sceneUniformBuffer);
        destroyBuffer(frame.screenshotBuffer);
        if (frame.imageAvailable != VK_NULL_HANDLE) {
            vkDestroySemaphore(context_->device, frame.imageAvailable, nullptr);
            frame.imageAvailable = VK_NULL_HANDLE;
        }
        if (frame.inFlightFence != VK_NULL_HANDLE) {
            vkDestroyFence(context_->device, frame.inFlightFence, nullptr);
            frame.inFlightFence = VK_NULL_HANDLE;
        }
        if (frame.commandPool != VK_NULL_HANDLE) {
            vkDestroyCommandPool(context_->device, frame.commandPool, nullptr);
            frame.commandPool = VK_NULL_HANDLE;
            frame.commandBuffer = VK_NULL_HANDLE;
        }
        frame.sceneSet = VK_NULL_HANDLE;
    }
    compositeSet_ = VK_NULL_HANDLE;
    for (uint32_t slot = 0; slot < kFramesInFlight; ++slot) {
        v2TemporalSets_[slot] = VK_NULL_HANDLE;
        v2CompositeSets_[slot] = VK_NULL_HANDLE;
    }
}

bool Renderer::createRenderFinishedSemaphores() {
    renderFinishedSemaphores_.resize(swapchain_.imageCount(), VK_NULL_HANDLE);

    VkSemaphoreCreateInfo semaphoreCreateInfo = {};
    semaphoreCreateInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    for (VkSemaphore& semaphore : renderFinishedSemaphores_) {
        if (vkCreateSemaphore(context_->device, &semaphoreCreateInfo, nullptr, &semaphore) != VK_SUCCESS) {
            logging::error("vkCreateSemaphore (render finished) failed.");
            return false;
        }
    }
    return true;
}

void Renderer::destroyRenderFinishedSemaphores() {
    if (context_ == nullptr || context_->device == VK_NULL_HANDLE) {
        return;
    }
    for (VkSemaphore semaphore : renderFinishedSemaphores_) {
        if (semaphore != VK_NULL_HANDLE) {
            vkDestroySemaphore(context_->device, semaphore, nullptr);
        }
    }
    renderFinishedSemaphores_.clear();
}

bool Renderer::createPipelineLayout() {
    VkPushConstantRange pushConstantRange = {};
    pushConstantRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pushConstantRange.offset = 0;
    pushConstantRange.size = sizeof(ScenePushConstants);

    const std::array<VkDescriptorSetLayout, 2> setLayouts = {sceneSetLayout_, textureCache_.setLayout()};

    VkPipelineLayoutCreateInfo createInfo = {};
    createInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    createInfo.setLayoutCount = static_cast<uint32_t>(setLayouts.size());
    createInfo.pSetLayouts = setLayouts.data();
    createInfo.pushConstantRangeCount = 1;
    createInfo.pPushConstantRanges = &pushConstantRange;

    if (vkCreatePipelineLayout(context_->device, &createInfo, nullptr, &pipelineLayout_) != VK_SUCCESS) {
        logging::error("vkCreatePipelineLayout failed.");
        return false;
    }
    return true;
}

VkPipeline Renderer::buildPipeline(const char* vertexShader, const char* fragmentShader, bool textInput, bool sky,
                                   bool depthTest, bool depthWrite, bool blend, bool additive, std::string& error,
                                   VkFormat targetFormat, VkSampleCountFlagBits targetSamples, bool targetHasDepth) {
    const bool customTarget = targetFormat != VK_FORMAT_UNDEFINED;
    const VkFormat pipelineColorFormat = customTarget ? targetFormat : swapchain_.format();
    const VkSampleCountFlagBits pipelineSamples = customTarget ? targetSamples : swapchain_.sampleCount();
    const std::vector<uint32_t>* vertexSpirv = shaderCompiler_->spirv(vertexShader);
    const std::vector<uint32_t>* fragmentSpirv = shaderCompiler_->spirv(fragmentShader);
    if (vertexSpirv == nullptr || fragmentSpirv == nullptr) {
        error = std::string("Missing compiled shader: ") + vertexShader + " / " + fragmentShader;
        return VK_NULL_HANDLE;
    }

    VkShaderModule vertexModule = VK_NULL_HANDLE;
    VkShaderModule fragmentModule = VK_NULL_HANDLE;

    VkShaderModuleCreateInfo moduleCreateInfo = {};
    moduleCreateInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    moduleCreateInfo.codeSize = vertexSpirv->size() * sizeof(uint32_t);
    moduleCreateInfo.pCode = vertexSpirv->data();
    VkResult result = vkCreateShaderModule(context_->device, &moduleCreateInfo, nullptr, &vertexModule);
    if (result != VK_SUCCESS) {
        error = std::string("vkCreateShaderModule(vertex) failed: ") + resultString(result);
        return VK_NULL_HANDLE;
    }

    moduleCreateInfo.codeSize = fragmentSpirv->size() * sizeof(uint32_t);
    moduleCreateInfo.pCode = fragmentSpirv->data();
    result = vkCreateShaderModule(context_->device, &moduleCreateInfo, nullptr, &fragmentModule);
    if (result != VK_SUCCESS) {
        error = std::string("vkCreateShaderModule(fragment) failed: ") + resultString(result);
        vkDestroyShaderModule(context_->device, vertexModule, nullptr);
        return VK_NULL_HANDLE;
    }

    std::array<VkPipelineShaderStageCreateInfo, 2> stages = {};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertexModule;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragmentModule;
    stages[1].pName = "main";

    VkVertexInputBindingDescription binding = {};
    binding.binding = 0;
    std::array<VkVertexInputAttributeDescription, 4> attributes = {};
    uint32_t attributeCount = 0;

    if (textInput) {
        binding.stride = sizeof(TextRenderer::Vertex);
        binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

        attributes[0] = {0, 0, VK_FORMAT_R32G32_SFLOAT, static_cast<uint32_t>(offsetof(TextRenderer::Vertex, x))};
        attributes[1] = {1, 0, VK_FORMAT_R32G32_SFLOAT, static_cast<uint32_t>(offsetof(TextRenderer::Vertex, u))};
        attributes[2] = {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT,
                         static_cast<uint32_t>(offsetof(TextRenderer::Vertex, r))};
        attributeCount = 3;
    } else if (!sky) {
        binding.stride = sizeof(fw::Vertex);
        binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

        attributes[0] = {0, 0, VK_FORMAT_R32G32B32_SFLOAT, static_cast<uint32_t>(offsetof(fw::Vertex, position))};
        attributes[1] = {1, 0, VK_FORMAT_R32G32B32_SFLOAT, static_cast<uint32_t>(offsetof(fw::Vertex, normal))};
        attributes[2] = {2, 0, VK_FORMAT_R32G32B32_SFLOAT, static_cast<uint32_t>(offsetof(fw::Vertex, color))};
        attributes[3] = {3, 0, VK_FORMAT_R32G32_SFLOAT, static_cast<uint32_t>(offsetof(fw::Vertex, uv))};
        attributeCount = 4;
    }

    VkPipelineVertexInputStateCreateInfo vertexInput = {};
    vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    if (attributeCount > 0) {
        vertexInput.vertexBindingDescriptionCount = 1;
        vertexInput.pVertexBindingDescriptions = &binding;
        vertexInput.vertexAttributeDescriptionCount = attributeCount;
        vertexInput.pVertexAttributeDescriptions = attributes.data();
    }

    VkPipelineInputAssemblyStateCreateInfo inputAssembly = {};
    inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    inputAssembly.primitiveRestartEnable = VK_FALSE;

    VkPipelineViewportStateCreateInfo viewportState = {};
    viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewportState.viewportCount = 1;
    viewportState.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rasterization = {};
    rasterization.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterization.depthClampEnable = VK_FALSE;
    rasterization.rasterizerDiscardEnable = VK_FALSE;
    rasterization.polygonMode = VK_POLYGON_MODE_FILL;
    rasterization.cullMode = VK_CULL_MODE_NONE;
    rasterization.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rasterization.depthBiasEnable = VK_FALSE;
    rasterization.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo multisampling = {};
    multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisampling.rasterizationSamples = pipelineSamples;
    multisampling.sampleShadingEnable = VK_FALSE;

    VkPipelineDepthStencilStateCreateInfo depthStencil = {};
    depthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depthStencil.depthTestEnable = depthTest ? VK_TRUE : VK_FALSE;
    depthStencil.depthWriteEnable = depthWrite ? VK_TRUE : VK_FALSE;
    depthStencil.depthCompareOp = VK_COMPARE_OP_LESS;
    depthStencil.depthBoundsTestEnable = VK_FALSE;
    depthStencil.stencilTestEnable = VK_FALSE;

    VkPipelineColorBlendAttachmentState blendAttachment = {};
    blendAttachment.colorWriteMask =
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    if (additive) {
        blendAttachment.blendEnable = VK_TRUE;
        blendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
        blendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
        blendAttachment.colorBlendOp = VK_BLEND_OP_ADD;
        blendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blendAttachment.alphaBlendOp = VK_BLEND_OP_ADD;
    } else if (blend) {
        blendAttachment.blendEnable = VK_TRUE;
        blendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        blendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blendAttachment.colorBlendOp = VK_BLEND_OP_ADD;
        blendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blendAttachment.alphaBlendOp = VK_BLEND_OP_ADD;
    }

    VkPipelineColorBlendStateCreateInfo colorBlend = {};
    colorBlend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    colorBlend.logicOpEnable = VK_FALSE;
    colorBlend.attachmentCount = 1;
    colorBlend.pAttachments = &blendAttachment;

    const std::array<VkDynamicState, 2> dynamicStates = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamicState = {};
    dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamicState.dynamicStateCount = static_cast<uint32_t>(dynamicStates.size());
    dynamicState.pDynamicStates = dynamicStates.data();

    VkPipelineRenderingCreateInfo renderingCreateInfo = {};
    renderingCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    renderingCreateInfo.colorAttachmentCount = 1;
    renderingCreateInfo.pColorAttachmentFormats = &pipelineColorFormat;
    renderingCreateInfo.depthAttachmentFormat = targetHasDepth ? swapchain_.depthFormat() : VK_FORMAT_UNDEFINED;
    renderingCreateInfo.stencilAttachmentFormat = VK_FORMAT_UNDEFINED;

    VkGraphicsPipelineCreateInfo pipelineCreateInfo = {};
    pipelineCreateInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipelineCreateInfo.pNext = &renderingCreateInfo;
    pipelineCreateInfo.stageCount = static_cast<uint32_t>(stages.size());
    pipelineCreateInfo.pStages = stages.data();
    pipelineCreateInfo.pVertexInputState = &vertexInput;
    pipelineCreateInfo.pInputAssemblyState = &inputAssembly;
    pipelineCreateInfo.pViewportState = &viewportState;
    pipelineCreateInfo.pRasterizationState = &rasterization;
    pipelineCreateInfo.pMultisampleState = &multisampling;
    pipelineCreateInfo.pDepthStencilState = &depthStencil;
    pipelineCreateInfo.pColorBlendState = &colorBlend;
    pipelineCreateInfo.pDynamicState = &dynamicState;
    pipelineCreateInfo.layout = pipelineLayout_;
    pipelineCreateInfo.renderPass = VK_NULL_HANDLE;
    pipelineCreateInfo.subpass = 0;
    pipelineCreateInfo.basePipelineHandle = VK_NULL_HANDLE;
    pipelineCreateInfo.basePipelineIndex = -1;

    VkPipeline pipeline = VK_NULL_HANDLE;
    result = vkCreateGraphicsPipelines(context_->device, VK_NULL_HANDLE, 1, &pipelineCreateInfo, nullptr, &pipeline);
    vkDestroyShaderModule(context_->device, vertexModule, nullptr);
    vkDestroyShaderModule(context_->device, fragmentModule, nullptr);

    if (result != VK_SUCCESS) {
        error = std::string("vkCreateGraphicsPipelines failed: ") + resultString(result);
        return VK_NULL_HANDLE;
    }
    return pipeline;
}

bool Renderer::createPipelines(std::string& error) {
    if (!context_->deviceWaitIdle()) {
        error = "vkDeviceWaitIdle failed.";
        return false;
    }

    VkPipeline newOpaque = VK_NULL_HANDLE;
    VkPipeline newBvhAccel[4] = {};
    VkPipeline newTransparent = VK_NULL_HANDLE;
    VkPipeline newAdditive = VK_NULL_HANDLE;
    VkPipeline newOverlay = VK_NULL_HANDLE;
    VkPipeline newSky = VK_NULL_HANDLE;
    VkPipeline newCloudSky = VK_NULL_HANDLE;
    VkPipeline newRdr2CloudSky = VK_NULL_HANDLE;
    VkPipeline newRdr2CloudHalf = VK_NULL_HANDLE;
    VkPipeline newCloudComposite = VK_NULL_HANDLE;
    VkPipeline newRdr2V2Cloud = VK_NULL_HANDLE;
    VkPipeline newRdr2V2Temporal = VK_NULL_HANDLE;
    VkPipeline newRdr2V2Composite = VK_NULL_HANDLE;
    VkPipeline newSkyViewLut = VK_NULL_HANDLE;
    VkPipeline newText = VK_NULL_HANDLE;

    auto cleanup = [&]() {
        if (newOpaque != VK_NULL_HANDLE) vkDestroyPipeline(context_->device, newOpaque, nullptr);
        for (VkPipeline p : newBvhAccel) {
            if (p != VK_NULL_HANDLE) vkDestroyPipeline(context_->device, p, nullptr);
        }
        if (newTransparent != VK_NULL_HANDLE) vkDestroyPipeline(context_->device, newTransparent, nullptr);
        if (newAdditive != VK_NULL_HANDLE) vkDestroyPipeline(context_->device, newAdditive, nullptr);
        if (newOverlay != VK_NULL_HANDLE) vkDestroyPipeline(context_->device, newOverlay, nullptr);
        if (newSky != VK_NULL_HANDLE) vkDestroyPipeline(context_->device, newSky, nullptr);
        if (newCloudSky != VK_NULL_HANDLE) vkDestroyPipeline(context_->device, newCloudSky, nullptr);
        if (newRdr2CloudSky != VK_NULL_HANDLE) vkDestroyPipeline(context_->device, newRdr2CloudSky, nullptr);
        if (newRdr2CloudHalf != VK_NULL_HANDLE) vkDestroyPipeline(context_->device, newRdr2CloudHalf, nullptr);
        if (newCloudComposite != VK_NULL_HANDLE) vkDestroyPipeline(context_->device, newCloudComposite, nullptr);
        if (newRdr2V2Cloud != VK_NULL_HANDLE) vkDestroyPipeline(context_->device, newRdr2V2Cloud, nullptr);
        if (newRdr2V2Temporal != VK_NULL_HANDLE) vkDestroyPipeline(context_->device, newRdr2V2Temporal, nullptr);
        if (newRdr2V2Composite != VK_NULL_HANDLE) vkDestroyPipeline(context_->device, newRdr2V2Composite, nullptr);
        if (newSkyViewLut != VK_NULL_HANDLE) vkDestroyPipeline(context_->device, newSkyViewLut, nullptr);
        if (newText != VK_NULL_HANDLE) vkDestroyPipeline(context_->device, newText, nullptr);
    };

    newOpaque = buildPipeline("scene.vert", "scene.frag", false, false, true, true, false, false, error);
    if (newOpaque == VK_NULL_HANDLE) {
        cleanup();
        return false;
    }

    // Optional specialized BVH comparison traversal pipelines (DDA / Octree /
    // VDB / SDF). Missing/failed variants simply fall back to opaquePipeline_.
    for (int variant = 1; variant <= 4; ++variant) {
        const std::string fragName = "scene_accel" + std::to_string(variant) + ".frag";
        std::string variantError;
        newBvhAccel[variant - 1] = buildPipeline("scene.vert", fragName.c_str(), false, false, true, true, false,
                                                 false, variantError);
        if (newBvhAccel[variant - 1] == VK_NULL_HANDLE) {
            logging::warn("%s pipeline unavailable: %s", fragName.c_str(), variantError.c_str());
            error.clear();
        }
    }

    newTransparent = buildPipeline("scene.vert", "scene.frag", false, false, true, false, true, false, error);
    if (newTransparent == VK_NULL_HANDLE) {
        cleanup();
        return false;
    }

    newAdditive = buildPipeline("scene.vert", "scene.frag", false, false, true, false, true, true, error);
    if (newAdditive == VK_NULL_HANDLE) {
        cleanup();
        return false;
    }

    // Overlay: alpha blended, depth test/write disabled, drawn last so rig
    // overlays stay visible through geometry.
    newOverlay = buildPipeline("scene.vert", "scene.frag", false, false, false, false, true, false, error);
    if (newOverlay == VK_NULL_HANDLE) {
        cleanup();
        return false;
    }

    newSky = buildPipeline("sky.vert", "sky.frag", false, true, false, false, false, false, error);
    if (newSky == VK_NULL_HANDLE) {
        cleanup();
        return false;
    }

    newCloudSky = buildPipeline("sky.vert", "cloud.frag", false, true, false, false, false, false, error);
    if (newCloudSky == VK_NULL_HANDLE) {
        cleanup();
        return false;
    }

    // Optional RDR2-style procedural cloud pass (sky.vert + rdr2_clouds.frag).
    // Kept optional so a broken experimental shader cannot block the other
    // scenes; cloud.variant == 1 falls back to cloud.frag when it is missing.
    {
        std::string rdr2Error;
        newRdr2CloudSky = buildPipeline("sky.vert", "rdr2_clouds.frag", false, true, false, false, false, false,
                                        rdr2Error);
        if (newRdr2CloudSky == VK_NULL_HANDLE) {
            logging::warn("rdr2_clouds.frag pipeline unavailable: %s", rdr2Error.c_str());
            error.clear();
        }
    }
    // Half-resolution variant (RGBA16F offscreen, single sample, no depth) and
    // the bilateral upsample composite pass (full-res, swapchain format/MSAA).
    {
        std::string halfError;
        newRdr2CloudHalf = buildPipeline("sky.vert", "rdr2_clouds.frag", false, true, false, false, false, false,
                                         halfError, VK_FORMAT_R16G16B16A16_SFLOAT, VK_SAMPLE_COUNT_1_BIT, false);
        if (newRdr2CloudHalf == VK_NULL_HANDLE) {
            logging::warn("rdr2_clouds.frag half-res pipeline unavailable: %s", halfError.c_str());
            error.clear();
        }
        std::string compositeError;
        newCloudComposite = buildPipeline("sky.vert", "cloud_composite.frag", false, true, false, false, false, false,
                                          compositeError);
        if (newCloudComposite == VK_NULL_HANDLE) {
            logging::warn("cloud_composite.frag pipeline unavailable: %s", compositeError.c_str());
            error.clear();
        }
        // RDR2 clouds v2: raw half-res cloud pass, temporal resolve pass and
        // full-res depth-aware composite. All optional; variant 2 falls back to
        // the v1 full-screen pipeline when any stage is missing.
        std::string v2CloudError;
        newRdr2V2Cloud = buildPipeline("sky.vert", "rdr2_clouds_v2.frag", false, true, false, false, false, false,
                                       v2CloudError, VK_FORMAT_R16G16B16A16_SFLOAT, VK_SAMPLE_COUNT_1_BIT, false);
        if (newRdr2V2Cloud == VK_NULL_HANDLE) {
            logging::warn("rdr2_clouds_v2.frag pipeline unavailable: %s", v2CloudError.c_str());
            error.clear();
        }
        std::string v2TemporalError;
        newRdr2V2Temporal =
            buildPipeline("sky.vert", "rdr2_clouds_v2_temporal.frag", false, true, false, false, false, false,
                          v2TemporalError, VK_FORMAT_R16G16B16A16_SFLOAT, VK_SAMPLE_COUNT_1_BIT, false);
        if (newRdr2V2Temporal == VK_NULL_HANDLE) {
            logging::warn("rdr2_clouds_v2_temporal.frag pipeline unavailable: %s", v2TemporalError.c_str());
            error.clear();
        }
        std::string v2CompositeError;
        newRdr2V2Composite =
            buildPipeline("sky.vert", "rdr2_clouds_v2_composite.frag", false, true, false, false, false, false,
                          v2CompositeError);
        if (newRdr2V2Composite == VK_NULL_HANDLE) {
            logging::warn("rdr2_clouds_v2_composite.frag pipeline unavailable: %s", v2CompositeError.c_str());
            error.clear();
        }
        // Dynamic Sky-View LUT (192x108 RGBA16F): renders the physical sky
        // atmosphere from the current camera altitude / sun direction.
        std::string skyLutError;
        newSkyViewLut = buildPipeline("sky.vert", "sky_view_lut.frag", false, true, false, false, false, false,
                                      skyLutError, VK_FORMAT_R16G16B16A16_SFLOAT, VK_SAMPLE_COUNT_1_BIT, false);
        if (newSkyViewLut == VK_NULL_HANDLE) {
            logging::warn("sky_view_lut.frag pipeline unavailable: %s", skyLutError.c_str());
            error.clear();
        }
    }

    newText = buildPipeline("text.vert", "text.frag", true, false, false, false, true, false, error);
    if (newText == VK_NULL_HANDLE) {
        cleanup();
        return false;
    }

    destroyPipelines();
    opaquePipeline_ = newOpaque;
    for (int i = 0; i < 4; ++i) {
        bvhAccelPipelines_[i] = newBvhAccel[i];
    }
    transparentPipeline_ = newTransparent;
    additivePipeline_ = newAdditive;
    overlayPipeline_ = newOverlay;
    skyPipeline_ = newSky;
    cloudSkyPipeline_ = newCloudSky;
    rdr2CloudSkyPipeline_ = newRdr2CloudSky;
    rdr2CloudHalfPipeline_ = newRdr2CloudHalf;
    cloudCompositePipeline_ = newCloudComposite;
    rdr2V2CloudPipeline_ = newRdr2V2Cloud;
    rdr2V2TemporalPipeline_ = newRdr2V2Temporal;
    rdr2V2CompositePipeline_ = newRdr2V2Composite;
    skyViewLutPipeline_ = newSkyViewLut;
    textPipeline_ = newText;
    pipelineFormat_ = swapchain_.format();
    return true;
}

void Renderer::destroyPipelines() {
    if (context_ == nullptr || context_->device == VK_NULL_HANDLE) {
        return;
    }
    auto destroy = [&](VkPipeline& pipeline) {
        if (pipeline != VK_NULL_HANDLE) {
            vkDestroyPipeline(context_->device, pipeline, nullptr);
            pipeline = VK_NULL_HANDLE;
        }
    };
    destroy(opaquePipeline_);
    for (VkPipeline& p : bvhAccelPipelines_) {
        destroy(p);
    }
    destroy(transparentPipeline_);
    destroy(additivePipeline_);
    destroy(overlayPipeline_);
    destroy(skyPipeline_);
    destroy(cloudSkyPipeline_);
    destroy(rdr2CloudSkyPipeline_);
    destroy(rdr2CloudHalfPipeline_);
    destroy(cloudCompositePipeline_);
    destroy(rdr2V2CloudPipeline_);
    destroy(rdr2V2TemporalPipeline_);
    destroy(rdr2V2CompositePipeline_);
    destroy(skyViewLutPipeline_);
    destroy(textPipeline_);
}

bool Renderer::reloadPipelines(std::string& error) {
    if (!createPipelines(error)) {
        return false;
    }
    logging::info("[renderer] Graphics pipelines rebuilt with new shaders.");
    return true;
}

uint32_t Renderer::loadTexture(const std::filesystem::path& path, uint32_t flags) {
    return textureCache_.loadFromFile(path, flags);
}

uint32_t Renderer::attachAuxTexture(uint32_t baseTextureId, uint32_t auxTextureId) {
    textureCache_.setAuxTexture(baseTextureId, auxTextureId);
    return baseTextureId;
}

uint32_t Renderer::createDynamicTexture2D(uint32_t width, uint32_t height, const void* initialRgbaPixels) {
    const uint32_t id = textureCache_.createDynamicTexture2D(width, height);
    if (id == 0) {
        return 0;
    }
    if (initialRgbaPixels != nullptr) {
        textureCache_.queueDynamicTextureUpdate(id, static_cast<const uint8_t*>(initialRgbaPixels));
    }
    return id;
}

void Renderer::updateDynamicTexture2D(uint32_t textureId, const void* rgbaPixels) {
    if (rgbaPixels != nullptr) {
        textureCache_.queueDynamicTextureUpdate(textureId, static_cast<const uint8_t*>(rgbaPixels));
    }
}

void Renderer::requestScreenshot(const std::string& path) {
    screenshotPath_ = path;
    screenshotPending_ = true;
}

namespace {

void writeScreenshotTga(const std::string& path, const void* bgraPixels, uint32_t width, uint32_t height) {
    std::ofstream file(path, std::ios::binary);
    if (!file) {
        logging::error("Screenshot: cannot open '%s' for writing.", path.c_str());
        return;
    }
    uint8_t header[18] = {};
    header[2] = 2;  // uncompressed true-color
    header[12] = static_cast<uint8_t>(width & 0xFF);
    header[13] = static_cast<uint8_t>((width >> 8) & 0xFF);
    header[14] = static_cast<uint8_t>(height & 0xFF);
    header[15] = static_cast<uint8_t>((height >> 8) & 0xFF);
    header[16] = 32;    // BGRA8
    header[17] = 0x28;  // top-left origin, 8 alpha bits
    file.write(reinterpret_cast<const char*>(header), sizeof(header));
    file.write(static_cast<const char*>(bgraPixels), static_cast<std::streamsize>(width) * height * 4);
    if (!file) {
        logging::error("Screenshot: write failed for '%s'.", path.c_str());
        return;
    }
    logging::info("Screenshot saved: %s (%ux%u TGA)", path.c_str(), width, height);
}

}  // namespace

bool Renderer::createHalfCloudTarget() {
    if (context_ == nullptr || context_->device == VK_NULL_HANDLE) {
        return false;
    }
    destroyHalfCloudTarget();
    const VkExtent2D full = swapchain_.extent();
    halfCloudExtent_ = {std::max(1u, full.width / 2), std::max(1u, full.height / 2)};
    const VkFormat format = VK_FORMAT_R16G16B16A16_SFLOAT;
    if (!context_->createImage2D(halfCloudExtent_.width, halfCloudExtent_.height, format,
                                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, halfCloudImage_,
                                 halfCloudMemory_)) {
        logging::warn("Half-res cloud image creation failed (%ux%u).", halfCloudExtent_.width, halfCloudExtent_.height);
        halfCloudImage_ = VK_NULL_HANDLE;
        halfCloudMemory_ = VK_NULL_HANDLE;
        return false;
    }
    VkImageViewCreateInfo viewInfo = {};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = halfCloudImage_;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = format;
    viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (vkCreateImageView(context_->device, &viewInfo, nullptr, &halfCloudView_) != VK_SUCCESS) {
        destroyHalfCloudTarget();
        return false;
    }
    VkSamplerCreateInfo samplerInfo = {};
    samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samplerInfo.magFilter = VK_FILTER_LINEAR;
    samplerInfo.minFilter = VK_FILTER_LINEAR;
    samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.maxLod = 0.0f;
    if (vkCreateSampler(context_->device, &samplerInfo, nullptr, &halfCloudSampler_) != VK_SUCCESS) {
        destroyHalfCloudTarget();
        return false;
    }
    updateCompositeDescriptor();
    return true;
}

void Renderer::destroyHalfCloudTarget() {
    if (context_ == nullptr || context_->device == VK_NULL_HANDLE) {
        return;
    }
    if (halfCloudSampler_ != VK_NULL_HANDLE) {
        vkDestroySampler(context_->device, halfCloudSampler_, nullptr);
        halfCloudSampler_ = VK_NULL_HANDLE;
    }
    if (halfCloudView_ != VK_NULL_HANDLE) {
        vkDestroyImageView(context_->device, halfCloudView_, nullptr);
        halfCloudView_ = VK_NULL_HANDLE;
    }
    if (halfCloudImage_ != VK_NULL_HANDLE) {
        vkDestroyImage(context_->device, halfCloudImage_, nullptr);
        halfCloudImage_ = VK_NULL_HANDLE;
    }
    if (halfCloudMemory_ != VK_NULL_HANDLE) {
        vkFreeMemory(context_->device, halfCloudMemory_, nullptr);
        halfCloudMemory_ = VK_NULL_HANDLE;
    }
    halfCloudExtent_ = {0, 0};
}

void Renderer::updateCompositeDescriptor() {
    if (context_ == nullptr || compositeSet_ == VK_NULL_HANDLE || halfCloudView_ == VK_NULL_HANDLE ||
        halfCloudSampler_ == VK_NULL_HANDLE) {
        return;
    }
    VkDescriptorImageInfo info = {};
    info.sampler = halfCloudSampler_;
    info.imageView = halfCloudView_;
    info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet write = {};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = compositeSet_;
    write.dstBinding = 1;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &info;
    vkUpdateDescriptorSets(context_->device, 1, &write, 0, nullptr);
}

bool Renderer::createCloudTarget(uint32_t width, uint32_t height, VkFormat format, CloudTarget& target) {
    destroyCloudTarget(target);
    if (width == 0 || height == 0) {
        return false;
    }
    if (!context_->createImage2D(width, height, format, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                                 target.image, target.memory)) {
        logging::warn("RDR2 v2 cloud target creation failed (%ux%u).", width, height);
        target = {};
        return false;
    }
    VkImageViewCreateInfo viewInfo = {};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = target.image;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = format;
    viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (vkCreateImageView(context_->device, &viewInfo, nullptr, &target.view) != VK_SUCCESS) {
        logging::warn("RDR2 v2 cloud target image view creation failed.");
        destroyCloudTarget(target);
        return false;
    }
    return true;
}

void Renderer::destroyCloudTarget(CloudTarget& target) {
    if (context_ == nullptr || context_->device == VK_NULL_HANDLE) {
        target = {};
        return;
    }
    if (target.view != VK_NULL_HANDLE) {
        vkDestroyImageView(context_->device, target.view, nullptr);
    }
    if (target.image != VK_NULL_HANDLE) {
        vkDestroyImage(context_->device, target.image, nullptr);
    }
    if (target.memory != VK_NULL_HANDLE) {
        vkFreeMemory(context_->device, target.memory, nullptr);
    }
    target = {};
}

bool Renderer::createV2CloudTargets() {
    destroyV2CloudTargets();
    if (context_ == nullptr || context_->device == VK_NULL_HANDLE) {
        return false;
    }
    const VkExtent2D full = swapchain_.extent();
    const uint32_t width = std::max(1u, full.width / 2);
    const uint32_t height = std::max(1u, full.height / 2);
    const VkFormat format = VK_FORMAT_R16G16B16A16_SFLOAT;
    bool ok = true;
    for (uint32_t slot = 0; slot < kFramesInFlight && ok; ++slot) {
        ok = createCloudTarget(width, height, format, v2RawTargets_[slot]);
        for (uint32_t i = 0; i < 2 && ok; ++i) {
            ok = createCloudTarget(width, height, format, v2AccumTargets_[slot][i]);
        }
    }
    if (!ok) {
        destroyV2CloudTargets();
        return false;
    }
    // Prime every target in SHADER_READ_ONLY so the first render pass can
    // transition from a known layout and descriptor bindings are valid even if
    // v2 is never used during the lifetime of the process.
    VkCommandBuffer commandBuffer = context_->beginImmediateCommands();
    if (commandBuffer == VK_NULL_HANDLE) {
        destroyV2CloudTargets();
        return false;
    }
    for (uint32_t slot = 0; slot < kFramesInFlight; ++slot) {
        VkImage images[3] = {v2RawTargets_[slot].image, v2AccumTargets_[slot][0].image, v2AccumTargets_[slot][1].image};
        for (VkImage image : images) {
            VkImageMemoryBarrier barrier = {};
            barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            barrier.srcAccessMask = 0;
            barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.image = image;
            barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                 0, 0, nullptr, 0, nullptr, 1, &barrier);
        }
    }
    if (!context_->endImmediateCommands(commandBuffer)) {
        destroyV2CloudTargets();
        return false;
    }
    for (uint32_t slot = 0; slot < kFramesInFlight; ++slot) {
        v2HistoryIndex_[slot] = 0;
        v2HistoryValid_[slot] = false;
        std::memset(v2PrevViewProj_[slot], 0, sizeof(v2PrevViewProj_[slot]));
        std::memset(v2PrevCameraPosition_[slot], 0, sizeof(v2PrevCameraPosition_[slot]));
    }
    updateV2DescriptorSets();
    return true;
}

void Renderer::destroyV2CloudTargets() {
    for (uint32_t slot = 0; slot < kFramesInFlight; ++slot) {
        destroyCloudTarget(v2RawTargets_[slot]);
        destroyCloudTarget(v2AccumTargets_[slot][0]);
        destroyCloudTarget(v2AccumTargets_[slot][1]);
        v2HistoryIndex_[slot] = 0;
        v2HistoryValid_[slot] = false;
    }
}

void Renderer::updateV2DescriptorsForSlot(uint32_t slot) {
    if (slot >= kFramesInFlight || context_ == nullptr || context_->device == VK_NULL_HANDLE) {
        return;
    }
    if (v2TemporalSets_[slot] == VK_NULL_HANDLE || v2CompositeSets_[slot] == VK_NULL_HANDLE) {
        return;
    }
    if (v2RawTargets_[slot].view == VK_NULL_HANDLE || v2AccumTargets_[slot][0].view == VK_NULL_HANDLE ||
        v2AccumTargets_[slot][1].view == VK_NULL_HANDLE) {
        return;
    }
    const uint32_t readIndex = v2HistoryIndex_[slot] & 1u;
    const uint32_t writeIndex = readIndex ^ 1u;
    VkSampler sampler = halfCloudSampler_ != VK_NULL_HANDLE ? halfCloudSampler_
                                                            : textureCache_.sampler(textureCache_.whiteTexture());
    VkDescriptorImageInfo rawInfo = {};
    rawInfo.sampler = sampler;
    rawInfo.imageView = v2RawTargets_[slot].view;
    rawInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkDescriptorImageInfo historyInfo = {};
    historyInfo.sampler = sampler;
    historyInfo.imageView = v2AccumTargets_[slot][readIndex].view;
    historyInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkDescriptorImageInfo resolvedInfo = {};
    resolvedInfo.sampler = sampler;
    resolvedInfo.imageView = v2AccumTargets_[slot][writeIndex].view;
    resolvedInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkWriteDescriptorSet writes[3] = {};
    writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].dstSet = v2TemporalSets_[slot];
    writes[0].dstBinding = 1;
    writes[0].descriptorCount = 1;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[0].pImageInfo = &rawInfo;
    writes[1] = writes[0];
    writes[1].dstSet = v2TemporalSets_[slot];
    writes[1].dstBinding = 2;
    writes[1].pImageInfo = &historyInfo;
    writes[2] = writes[0];
    writes[2].dstSet = v2CompositeSets_[slot];
    writes[2].dstBinding = 1;
    writes[2].pImageInfo = &resolvedInfo;
    vkUpdateDescriptorSets(context_->device, 3, writes, 0, nullptr);
}

void Renderer::updateV2DescriptorSets() {
    for (uint32_t slot = 0; slot < kFramesInFlight; ++slot) {
        updateV2DescriptorsForSlot(slot);
    }
}

bool Renderer::createSkyViewLutTarget() {
    if (context_ == nullptr || context_->device == VK_NULL_HANDLE) {
        return false;
    }
    destroySkyViewLutTarget();
    skyViewLutExtent_ = {192, 108};
    const VkFormat format = VK_FORMAT_R16G16B16A16_SFLOAT;
    if (!context_->createImage2D(skyViewLutExtent_.width, skyViewLutExtent_.height, format,
                                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                                 skyViewLutImage_, skyViewLutMemory_)) {
        logging::warn("Sky-view LUT image creation failed (%ux%u).", skyViewLutExtent_.width,
                      skyViewLutExtent_.height);
        skyViewLutImage_ = VK_NULL_HANDLE;
        skyViewLutMemory_ = VK_NULL_HANDLE;
        return false;
    }
    VkImageViewCreateInfo viewInfo = {};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = skyViewLutImage_;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = format;
    viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (vkCreateImageView(context_->device, &viewInfo, nullptr, &skyViewLutView_) != VK_SUCCESS) {
        destroySkyViewLutTarget();
        return false;
    }
    VkSamplerCreateInfo samplerInfo = {};
    samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samplerInfo.magFilter = VK_FILTER_LINEAR;
    samplerInfo.minFilter = VK_FILTER_LINEAR;
    samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.maxLod = 0.0f;
    if (vkCreateSampler(context_->device, &samplerInfo, nullptr, &skyViewLutSampler_) != VK_SUCCESS) {
        destroySkyViewLutTarget();
        return false;
    }
    // Prime the image in SHADER_READ_ONLY so the first frame's LUT pass can
    // transition from that layout and every descriptor binding stays valid.
    VkCommandBuffer commandBuffer = context_->beginImmediateCommands();
    if (commandBuffer == VK_NULL_HANDLE) {
        destroySkyViewLutTarget();
        return false;
    }
    VkImageMemoryBarrier toSampled = {};
    toSampled.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    toSampled.srcAccessMask = 0;
    toSampled.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    toSampled.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    toSampled.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    toSampled.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toSampled.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toSampled.image = skyViewLutImage_;
    toSampled.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &toSampled);
    if (!context_->endImmediateCommands(commandBuffer)) {
        destroySkyViewLutTarget();
        return false;
    }
    return true;
}

void Renderer::destroySkyViewLutTarget() {
    if (context_ == nullptr || context_->device == VK_NULL_HANDLE) {
        return;
    }
    if (skyViewLutSampler_ != VK_NULL_HANDLE) {
        vkDestroySampler(context_->device, skyViewLutSampler_, nullptr);
        skyViewLutSampler_ = VK_NULL_HANDLE;
    }
    if (skyViewLutView_ != VK_NULL_HANDLE) {
        vkDestroyImageView(context_->device, skyViewLutView_, nullptr);
        skyViewLutView_ = VK_NULL_HANDLE;
    }
    if (skyViewLutImage_ != VK_NULL_HANDLE) {
        vkDestroyImage(context_->device, skyViewLutImage_, nullptr);
        skyViewLutImage_ = VK_NULL_HANDLE;
    }
    if (skyViewLutMemory_ != VK_NULL_HANDLE) {
        vkFreeMemory(context_->device, skyViewLutMemory_, nullptr);
        skyViewLutMemory_ = VK_NULL_HANDLE;
    }
    skyViewLutExtent_ = {0, 0};
}

void Renderer::bindSceneLuts(FrameData& frame, uint32_t atmosphereLutTextureId, uint32_t weatherTextureId) {
    if (context_ == nullptr || context_->device == VK_NULL_HANDLE || frame.sceneSet == VK_NULL_HANDLE) {
        return;
    }
    uint32_t atmoId = atmosphereLutTextureId;
    if (atmoId == 0 || atmoId == FW_INVALID_TEXTURE) {
        atmoId = textureCache_.whiteTexture();
    }
    uint32_t weatherId = weatherTextureId;
    if (weatherId == 0 || weatherId == FW_INVALID_TEXTURE) {
        weatherId = textureCache_.whiteTexture();
    }
    VkDescriptorImageInfo infos[3] = {};
    infos[0].sampler = skyViewLutSampler_ != VK_NULL_HANDLE ? skyViewLutSampler_
                                                            : textureCache_.sampler(textureCache_.whiteTexture());
    infos[0].imageView = skyViewLutView_ != VK_NULL_HANDLE ? skyViewLutView_
                                                           : textureCache_.imageView(textureCache_.whiteTexture());
    infos[0].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    infos[1].sampler = textureCache_.sampler(atmoId);
    infos[1].imageView = textureCache_.imageView(atmoId);
    infos[1].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    infos[2].sampler = textureCache_.sampler(weatherId);
    infos[2].imageView = textureCache_.imageView(weatherId);
    infos[2].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet writes[3] = {};
    for (uint32_t i = 0; i < 3; ++i) {
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = frame.sceneSet;
        writes[i].dstBinding = 2 + i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[i].pImageInfo = &infos[i];
    }
    vkUpdateDescriptorSets(context_->device, 3, writes, 0, nullptr);
}

bool Renderer::drawFrame(const fw::FrameOutput& scene) {
    FrameData& frame = frames_[frameIndex_];

    VkResult result = vkWaitForFences(context_->device, 1, &frame.inFlightFence, VK_TRUE, UINT64_MAX);
    if (result != VK_SUCCESS) {
        logging::error("vkWaitForFences failed: %s", resultString(result));
        return false;
    }
    // Safe point to reclaim textures retired by earlier frames: the fence that
    // could still have referenced them has just completed.
    textureCache_.collectReleased();

    uint32_t imageIndex = 0;
    result = swapchain_.acquire(frame.imageAvailable, imageIndex);
    if (result == VK_ERROR_OUT_OF_DATE_KHR) {
        return recreateSwapchain();
    }
    if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) {
        logging::error("vkAcquireNextImageKHR failed: %s", resultString(result));
        return false;
    }
    const bool acquiredSuboptimal = result == VK_SUBOPTIMAL_KHR;

    result = vkResetFences(context_->device, 1, &frame.inFlightFence);
    if (result != VK_SUCCESS) {
        logging::error("vkResetFences failed: %s", resultString(result));
        return false;
    }
    result = vkResetCommandPool(context_->device, frame.commandPool, 0);
    if (result != VK_SUCCESS) {
        logging::error("vkResetCommandPool failed: %s", resultString(result));
        return false;
    }

    std::vector<DrawRange> opaqueDraws;
    std::vector<DrawRange> transparentDraws;
    std::vector<DrawRange> overlayDraws;
    if (!uploadScene(scene, frame, opaqueDraws, transparentDraws, overlayDraws)) {
        return false;
    }
    updateSceneUniforms(scene, frame);
    bindSceneLuts(frame, scene.cloud.atmosphereLutTextureId, scene.weatherTextureId);

    // Bind a 3D volume to scene-set binding 1: an app-supplied auxiliary volume
    // (rdr2_clouds.frag detail noise, dragon_fog's dragon SDF, ...) whenever
    // supplied; otherwise, with clouds active, the WDAS cloud volume for PBR
    // cloud-mist integration (empty volume when idle).
    uint32_t sceneVolumeTexture = textureCache_.whiteVolumeTexture();
    if (scene.volumeAuxTextureId != 0 && scene.volumeAuxTextureId != FW_INVALID_TEXTURE) {
        sceneVolumeTexture = scene.volumeAuxTextureId;
    } else if (scene.cloud.enabled != 0) {
        if (scene.skyTextureId != 0 && scene.skyTextureId != FW_INVALID_TEXTURE) {
            sceneVolumeTexture = scene.skyTextureId;
        }
    }
    bindSceneVolume(frame, sceneVolumeTexture);

    std::vector<TextDrawRange> textDraws;
    if (!buildText(scene, frame, textDraws)) {
        return false;
    }

    const bool captureThisFrame = screenshotPending_;
    const VkExtent2D captureExtent = swapchain_.extent();
    if (!recordCommands(frame, imageIndex, opaqueDraws, transparentDraws, overlayDraws, textDraws, scene)) {
        return false;
    }

    const VkSemaphore waitSemaphore = frame.imageAvailable;
    const VkSemaphore signalSemaphore = renderFinishedSemaphores_[imageIndex];
    const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;

    VkSubmitInfo submitInfo = {};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.waitSemaphoreCount = 1;
    submitInfo.pWaitSemaphores = &waitSemaphore;
    submitInfo.pWaitDstStageMask = &waitStage;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &frame.commandBuffer;
    submitInfo.signalSemaphoreCount = 1;
    submitInfo.pSignalSemaphores = &signalSemaphore;

    result = vkQueueSubmit(context_->graphicsQueue, 1, &submitInfo, frame.inFlightFence);
    if (result != VK_SUCCESS) {
        logging::error("vkQueueSubmit failed: %s", resultString(result));
        return false;
    }

    const VkResult presentResult = swapchain_.present(signalSemaphore, imageIndex);
    frameIndex_ = (frameIndex_ + 1) % kFramesInFlight;

    if (captureThisFrame) {
        if (vkWaitForFences(context_->device, 1, &frame.inFlightFence, VK_TRUE, UINT64_MAX) == VK_SUCCESS &&
            frame.screenshotBuffer.mapped != nullptr) {
            writeScreenshotTga(screenshotPath_, frame.screenshotBuffer.mapped, captureExtent.width, captureExtent.height);
        }
        screenshotPending_ = false;
    }

    if (presentResult == VK_SUCCESS || presentResult == VK_SUBOPTIMAL_KHR || presentResult == VK_ERROR_OUT_OF_DATE_KHR) {
        if (acquiredSuboptimal || presentResult != VK_SUCCESS) {
            return recreateSwapchain();
        }
        return true;
    }

    logging::error("vkQueuePresentKHR failed: %s", resultString(presentResult));
    return false;
}

bool Renderer::uploadScene(const fw::FrameOutput& scene, FrameData& frame, std::vector<DrawRange>& opaqueDraws,
                           std::vector<DrawRange>& transparentDraws, std::vector<DrawRange>& overlayDraws) {
    opaqueDraws.clear();
    transparentDraws.clear();
    overlayDraws.clear();

    uint64_t totalVertices = 0;
    uint64_t totalIndices = 0;
    const uint32_t meshCount = std::min(scene.meshCount, FW_MAX_MESHES_PER_FRAME);
    if (scene.meshCount > FW_MAX_MESHES_PER_FRAME && !warnedInvalidMesh_) {
        warnedInvalidMesh_ = true;
        logging::warn("App submitted %u meshes; only the first %u are drawn.", scene.meshCount, FW_MAX_MESHES_PER_FRAME);
    }

    for (uint32_t i = 0; i < meshCount; ++i) {
        const fw::MeshDraw& mesh = scene.meshes[i];
        if (mesh.vertices == nullptr || mesh.vertexCount == 0 || mesh.indices == nullptr || mesh.indexCount == 0) {
            if (!warnedInvalidMesh_) {
                warnedInvalidMesh_ = true;
                logging::warn("App submitted mesh %u with null data or zero counts; skipping invalid meshes.", i);
            }
            continue;
        }
        totalVertices += mesh.vertexCount;
        totalIndices += mesh.indexCount;
    }

    constexpr uint64_t kMaxVertices = 8ull * 1024ull * 1024ull;
    constexpr uint64_t kMaxIndices = 16ull * 1024ull * 1024ull;
    if (totalVertices > kMaxVertices || totalIndices > kMaxIndices) {
        logging::error("Scene is too large for one frame (%llu vertices, %llu indices).",
                   static_cast<unsigned long long>(totalVertices), static_cast<unsigned long long>(totalIndices));
        return false;
    }

    if (totalVertices > 0 &&
        !ensureBuffer(frame.vertexBuffer, totalVertices * sizeof(fw::Vertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT)) {
        return false;
    }
    if (totalIndices > 0 &&
        !ensureBuffer(frame.indexBuffer, totalIndices * sizeof(uint32_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT)) {
        return false;
    }

    auto* vertexDst = static_cast<uint8_t*>(frame.vertexBuffer.mapped);
    auto* indexDst = static_cast<uint8_t*>(frame.indexBuffer.mapped);
    uint32_t vertexCursor = 0;
    uint32_t indexCursor = 0;

    for (uint32_t i = 0; i < meshCount; ++i) {
        const fw::MeshDraw& mesh = scene.meshes[i];
        if (mesh.vertices == nullptr || mesh.vertexCount == 0 || mesh.indices == nullptr || mesh.indexCount == 0) {
            continue;
        }

        std::memcpy(vertexDst + static_cast<size_t>(vertexCursor) * sizeof(fw::Vertex), mesh.vertices,
                    static_cast<size_t>(mesh.vertexCount) * sizeof(fw::Vertex));
        std::memcpy(indexDst + static_cast<size_t>(indexCursor) * sizeof(uint32_t), mesh.indices,
                    static_cast<size_t>(mesh.indexCount) * sizeof(uint32_t));

        DrawRange draw = {};
        draw.firstVertex = vertexCursor;
        draw.vertexCount = mesh.vertexCount;
        draw.firstIndex = indexCursor;
        draw.indexCount = mesh.indexCount;
        draw.textureId = mesh.textureId;
        draw.transparent = isTransparent(mesh.materialFlags);
        draw.additive = isAdditive(mesh.materialFlags);
        draw.overlay = (mesh.materialFlags & fw::MATERIAL_OVERLAY) != 0;
        draw.bvhAccelVariant = 0;
        if ((mesh.materialFlags & fw::MATERIAL_PBR_BVH_SCENE) != 0) {
            const int accel = static_cast<int>(mesh.metallic + 0.5f);
            if (accel >= 1 && accel <= 4) {
                draw.bvhAccelVariant = accel;
            }
        }
        std::memcpy(draw.pushConstants.model, mesh.model, sizeof(draw.pushConstants.model));
        std::memcpy(draw.pushConstants.baseColor, mesh.baseColor, sizeof(draw.pushConstants.baseColor));
        draw.pushConstants.materialFlags = static_cast<int32_t>(mesh.materialFlags);
        draw.pushConstants.specular = mesh.specular;
        draw.pushConstants.emissive = mesh.emissive;
        draw.pushConstants.roughness = mesh.roughness;
        draw.pushConstants.metallic = mesh.metallic;
        draw.pushConstants.transmission = mesh.transmission;
        draw.pushConstants.ior = mesh.ior;
        draw.pushConstants.thicknessScale = mesh.thicknessScale;
        draw.pushConstants.attenuationDistance = mesh.attenuationDistance;
        draw.pushConstants.dispersion = mesh.dispersion;
        draw.pushConstants.transmissionRoughness = mesh.transmissionRoughness;

        if (draw.overlay) {
            overlayDraws.push_back(draw);
        } else if (draw.transparent) {
            transparentDraws.push_back(draw);
        } else {
            opaqueDraws.push_back(draw);
        }

        vertexCursor += mesh.vertexCount;
        indexCursor += mesh.indexCount;
    }

    return true;
}

void Renderer::updateSceneUniforms(const fw::FrameOutput& scene, FrameData& frame) {
    SceneUniforms uniforms = {};
    std::memcpy(uniforms.viewProj, scene.viewProj, sizeof(uniforms.viewProj));

    fw::Mat4 viewProjection;
    std::memcpy(viewProjection.m, scene.viewProj, sizeof(viewProjection.m));
    const fw::Mat4 inverseViewProjection = fw::inverse(viewProjection);
    std::memcpy(uniforms.inverseViewProj, inverseViewProjection.m, sizeof(uniforms.inverseViewProj));

    uniforms.cameraPosition[0] = scene.cameraPosition[0];
    uniforms.cameraPosition[1] = scene.cameraPosition[1];
    uniforms.cameraPosition[2] = scene.cameraPosition[2];
    uniforms.cameraPosition[3] = 1.0f;

    uniforms.lightPosition[0] = scene.lightPosition[0];
    uniforms.lightPosition[1] = scene.lightPosition[1];
    uniforms.lightPosition[2] = scene.lightPosition[2];
    uniforms.lightPosition[3] = scene.lightIntensity;

    uniforms.lightColor[0] = scene.lightColor[0];
    uniforms.lightColor[1] = scene.lightColor[1];
    uniforms.lightColor[2] = scene.lightColor[2];
    uniforms.lightColor[3] = 1.0f;

    uniforms.ambient[0] = scene.ambientColor[0];
    uniforms.ambient[1] = scene.ambientColor[1];
    uniforms.ambient[2] = scene.ambientColor[2];
    uniforms.ambient[3] = scene.exposure;

    uniforms.skyParams[0] = scene.time;

    uniforms.ringCenter[0] = scene.ringCenter[0];
    uniforms.ringCenter[1] = scene.ringCenter[1];
    uniforms.ringCenter[2] = scene.ringCenter[2];
    uniforms.ringCenter[3] = 1.0f;

    uniforms.ringNormal[0] = scene.ringNormal[0];
    uniforms.ringNormal[1] = scene.ringNormal[1];
    uniforms.ringNormal[2] = scene.ringNormal[2];
    uniforms.ringNormal[3] = 0.0f;

    uniforms.ringParams[0] = scene.ringInnerRadius;
    uniforms.ringParams[1] = scene.ringOuterRadius;
    uniforms.ringParams[2] = scene.ringShadowStrength;
    uniforms.ringParams[3] = 0.0f;

    int occluderCount = 0;
    const uint32_t meshCount = std::min(scene.meshCount, FW_MAX_MESHES_PER_FRAME);
    for (uint32_t i = 0; i < meshCount && occluderCount < static_cast<int>(FW_MAX_SHADOW_CASTERS); ++i) {
        const fw::MeshDraw& mesh = scene.meshes[i];
        if (mesh.shadowRadius <= 0.0f) {
            continue;
        }
        std::memcpy(uniforms.occluders[occluderCount], mesh.shadowCenter, sizeof(float) * 3);
        uniforms.occluders[occluderCount][3] = mesh.shadowRadius;
        ++occluderCount;
    }
    uniforms.flags[0] = occluderCount;
    uniforms.flags[1] = scene.cloud.enabled != 0 ? 1 : 0;

    uniforms.cloudShape[0] = scene.cloud.coverage;
    uniforms.cloudShape[1] = scene.cloud.density;
    uniforms.cloudShape[2] = scene.cloud.baseAltitude;
    uniforms.cloudShape[3] = scene.cloud.topAltitude;
    uniforms.cloudLook[0] = scene.cloud.wind;
    uniforms.cloudLook[1] = scene.cloud.noiseScale;
    uniforms.cloudLook[2] = scene.cloud.detail;
    uniforms.cloudLook[3] = scene.cloud.silver;
    uniforms.cloudQuality[0] = scene.cloud.steps;
    uniforms.cloudQuality[1] = scene.cloud.lightSteps;

    uniforms.pbrSkyAmbient[0] = scene.pbrSkyAmbient[0];
    uniforms.pbrSkyAmbient[1] = scene.pbrSkyAmbient[1];
    uniforms.pbrSkyAmbient[2] = scene.pbrSkyAmbient[2];
    uniforms.pbrSkyAmbient[3] = 1.0f;
    uniforms.pbrGroundAmbient[0] = scene.pbrGroundAmbient[0];
    uniforms.pbrGroundAmbient[1] = scene.pbrGroundAmbient[1];
    uniforms.pbrGroundAmbient[2] = scene.pbrGroundAmbient[2];
    uniforms.pbrGroundAmbient[3] = 1.0f;
    uniforms.pbrFog[0] = scene.cloudMistHeight;
    uniforms.pbrFog[1] = scene.cloudMistThickness;
    uniforms.pbrFog[2] = scene.cloudMistStrength;
    uniforms.pbrFog[3] = scene.cloudMistPad;
    uniforms.skyTint[0] = scene.skyTint[0];
    uniforms.skyTint[1] = scene.skyTint[1];
    uniforms.skyTint[2] = scene.skyTint[2];
    uniforms.skyTint[3] = scene.skyTintPad;

    // --- RDR2 clouds v2 temporal state ----------------------------------------
    const uint32_t slot = static_cast<uint32_t>(&frame - frames_.data());
    const bool v2Active = scene.cloud.enabled != 0 && scene.cloud.variant == 2;
    const bool v2TemporalActive = v2Active && scene.cloud.temporalEnabled != 0;
    if (!v2Active || scene.cloud.temporalEnabled == 0 || scene.cloud.historyReset != 0) {
        for (bool& valid : v2HistoryValid_) {
            valid = false;
        }
    }
    const bool historyValid = v2TemporalActive && v2HistoryValid_[slot];
    std::memcpy(uniforms.prevViewProj, v2PrevViewProj_[slot], sizeof(uniforms.prevViewProj));
    std::memcpy(uniforms.prevCameraPosition, v2PrevCameraPosition_[slot], sizeof(uniforms.prevCameraPosition));
    uniforms.cloudV2[0] = std::clamp(scene.cloud.temporalBlend, 0.01f, 1.0f);
    uniforms.cloudV2[1] = historyValid ? 1.0f : 0.0f;
    uniforms.cloudV2[2] = static_cast<float>(v2FrameCounter_ % 4096u);
    uniforms.cloudV2[3] = static_cast<float>(scene.cloud.debugView);

    std::memcpy(frame.sceneUniformBuffer.mapped, &uniforms, sizeof(uniforms));

    // This slot's history is written by the upcoming frame; the next time the
    // slot is used (two frames later) it reprojects against these matrices.
    std::memcpy(v2PrevViewProj_[slot], scene.viewProj, sizeof(v2PrevViewProj_[slot]));
    v2PrevCameraPosition_[slot][0] = scene.cameraPosition[0];
    v2PrevCameraPosition_[slot][1] = scene.cameraPosition[1];
    v2PrevCameraPosition_[slot][2] = scene.cameraPosition[2];
    v2PrevCameraPosition_[slot][3] = 1.0f;
    v2HistoryValid_[slot] = v2TemporalActive;
    ++v2FrameCounter_;
}

void Renderer::bindSceneVolume(FrameData& frame, uint32_t volumeTextureId) {
    if (frame.sceneSet == VK_NULL_HANDLE) {
        return;
    }
    const uint32_t id = volumeTextureId != 0 ? volumeTextureId : textureCache_.whiteVolumeTexture();
    VkDescriptorImageInfo volumeInfo = {};
    volumeInfo.sampler = textureCache_.sampler(id);
    volumeInfo.imageView = textureCache_.imageView(id);
    volumeInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet write = {};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = frame.sceneSet;
    write.dstBinding = 1;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &volumeInfo;
    vkUpdateDescriptorSets(context_->device, 1, &write, 0, nullptr);
}

bool Renderer::buildText(const fw::FrameOutput& scene, FrameData& frame, std::vector<TextDrawRange>& outDraws) {
    outDraws.clear();

    std::vector<TextRenderer::Vertex> textVertices;
    std::vector<TextRenderer::Draw> textDraws;
    textRenderer_.build(scene, swapchain_.extent().width, swapchain_.extent().height, textVertices, textDraws);
    if (textVertices.empty() || textDraws.empty()) {
        return true;
    }

    if (!ensureBuffer(frame.textVertexBuffer, textVertices.size() * sizeof(TextRenderer::Vertex),
                      VK_BUFFER_USAGE_VERTEX_BUFFER_BIT)) {
        return false;
    }
    std::memcpy(frame.textVertexBuffer.mapped, textVertices.data(),
                textVertices.size() * sizeof(TextRenderer::Vertex));

    outDraws.reserve(textDraws.size());
    for (const TextRenderer::Draw& draw : textDraws) {
        outDraws.push_back({draw.textureId, draw.firstVertex, draw.vertexCount});
    }
    return true;
}

bool Renderer::recordCommands(FrameData& frame, uint32_t imageIndex, const std::vector<DrawRange>& opaqueDraws,
                              const std::vector<DrawRange>& transparentDraws,
                              const std::vector<DrawRange>& overlayDraws,
                              const std::vector<TextDrawRange>& textDraws, const fw::FrameOutput& scene) {
    if (screenshotPending_) {
        const VkExtent2D captureSize = swapchain_.extent();
        if (!ensureBuffer(frame.screenshotBuffer,
                          static_cast<VkDeviceSize>(captureSize.width) * captureSize.height * 4,
                          VK_BUFFER_USAGE_TRANSFER_DST_BIT)) {
            logging::error("Screenshot: could not allocate readback buffer.");
            screenshotPending_ = false;
            return false;
        }
    }

    VkCommandBufferBeginInfo beginInfo = {};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

    VkResult result = vkBeginCommandBuffer(frame.commandBuffer, &beginInfo);
    if (result != VK_SUCCESS) {
        logging::error("vkBeginCommandBuffer failed: %s", resultString(result));
        return false;
    }

    // Text textures created this frame are uploaded inline instead of through a
    // blocking immediate submit, so orbiting with live HUD values never stalls.
    textureCache_.recordPendingUploads(frame.commandBuffer);

    const VkExtent2D extent = swapchain_.extent();

    // ---- Dynamic physical sky-view LUT (Hillaire 2020) ---------------------
    // Renders the atmosphere's in-scattered sky radiance + transmittance from
    // the current camera altitude and sun direction into a 192x108 RGBA16F
    // target sampled by rdr2_clouds.frag (scene-set binding 2).
    const bool renderSkyViewLut = scene.cloud.enabled != 0 &&
                                  (scene.cloud.variant == 1 || scene.cloud.variant == 2) &&
                                  skyViewLutPipeline_ != VK_NULL_HANDLE && skyViewLutImage_ != VK_NULL_HANDLE &&
                                  skyViewLutExtent_.width > 0 && skyViewLutExtent_.height > 0;
    if (renderSkyViewLut) {
        VkImageMemoryBarrier toAttachment = {};
        toAttachment.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        toAttachment.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
        toAttachment.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        toAttachment.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        toAttachment.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        toAttachment.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toAttachment.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toAttachment.image = skyViewLutImage_;
        toAttachment.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdPipelineBarrier(frame.commandBuffer, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                             VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, nullptr, 0, nullptr, 1,
                             &toAttachment);

        VkRenderingAttachmentInfo skyColor = {};
        skyColor.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        skyColor.imageView = skyViewLutView_;
        skyColor.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        skyColor.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        skyColor.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        skyColor.clearValue.color.float32[0] = 0.0f;
        skyColor.clearValue.color.float32[1] = 0.0f;
        skyColor.clearValue.color.float32[2] = 0.0f;
        skyColor.clearValue.color.float32[3] = 0.0f;
        VkRenderingInfo skyInfo = {};
        skyInfo.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        skyInfo.renderArea = {{0, 0}, skyViewLutExtent_};
        skyInfo.layerCount = 1;
        skyInfo.colorAttachmentCount = 1;
        skyInfo.pColorAttachments = &skyColor;
        vkCmdBeginRendering(frame.commandBuffer, &skyInfo);

        // Positive viewport: texture row 0 (v = 0) matches uv.y = 0 written by
        // sky_view_lut.frag from vNdc.
        VkViewport skyViewport = {};
        skyViewport.x = 0.0f;
        skyViewport.y = 0.0f;
        skyViewport.width = static_cast<float>(skyViewLutExtent_.width);
        skyViewport.height = static_cast<float>(skyViewLutExtent_.height);
        skyViewport.minDepth = 0.0f;
        skyViewport.maxDepth = 1.0f;
        vkCmdSetViewport(frame.commandBuffer, 0, 1, &skyViewport);
        VkRect2D skyScissor = {{0, 0}, skyViewLutExtent_};
        vkCmdSetScissor(frame.commandBuffer, 0, 1, &skyScissor);
        vkCmdBindPipeline(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, skyViewLutPipeline_);
        vkCmdBindDescriptorSets(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1,
                                &frame.sceneSet, 0, nullptr);
        vkCmdDraw(frame.commandBuffer, 3, 1, 0, 0);
        vkCmdEndRendering(frame.commandBuffer);

        VkImageMemoryBarrier toSampled = toAttachment;
        toSampled.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        toSampled.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        toSampled.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        toSampled.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        vkCmdPipelineBarrier(frame.commandBuffer, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toSampled);
    }

    // ---- Optional half-resolution RDR2 cloud pass --------------------------
    // Renders sky.vert + rdr2_clouds.frag into the RGBA16F half target before
    // the main dynamic rendering pass; the full-res composite pass samples it
    // with a depth-aware (alpha = distance key) bilateral upsample below.
    const uint32_t halfShapeSetId = scene.skyTextureId;
    const bool useRdr2Half = scene.cloud.enabled != 0 && scene.cloud.variant == 1 && scene.cloud.halfRes != 0 &&
                             rdr2CloudHalfPipeline_ != VK_NULL_HANDLE && cloudCompositePipeline_ != VK_NULL_HANDLE &&
                             compositeSet_ != VK_NULL_HANDLE && halfCloudImage_ != VK_NULL_HANDLE &&
                             halfCloudExtent_.width > 0 && halfCloudExtent_.height > 0 &&
                             halfShapeSetId != 0 && halfShapeSetId != FW_INVALID_TEXTURE;
    bool halfCloudRendered = false;
    if (useRdr2Half) {
        const VkDescriptorSet shapeSet = textureCache_.descriptorSet(halfShapeSetId);
        if (shapeSet != VK_NULL_HANDLE) {
            VkImageMemoryBarrier toAttachment = {};
            toAttachment.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            toAttachment.srcAccessMask = 0;
            toAttachment.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            toAttachment.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            toAttachment.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            toAttachment.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            toAttachment.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            toAttachment.image = halfCloudImage_;
            toAttachment.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            vkCmdPipelineBarrier(frame.commandBuffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                                 VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, nullptr, 0, nullptr, 1,
                                 &toAttachment);

            VkRenderingAttachmentInfo halfColor = {};
            halfColor.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
            halfColor.imageView = halfCloudView_;
            halfColor.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            halfColor.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            halfColor.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            halfColor.clearValue.color.float32[3] = 1.0f;
            VkRenderingInfo halfInfo = {};
            halfInfo.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
            halfInfo.renderArea = {{0, 0}, halfCloudExtent_};
            halfInfo.layerCount = 1;
            halfInfo.colorAttachmentCount = 1;
            halfInfo.pColorAttachments = &halfColor;
            vkCmdBeginRendering(frame.commandBuffer, &halfInfo);

            VkViewport halfViewport = {};
            halfViewport.x = 0.0f;
            halfViewport.y = static_cast<float>(halfCloudExtent_.height);
            halfViewport.width = static_cast<float>(halfCloudExtent_.width);
            halfViewport.height = -static_cast<float>(halfCloudExtent_.height);
            halfViewport.minDepth = 0.0f;
            halfViewport.maxDepth = 1.0f;
            vkCmdSetViewport(frame.commandBuffer, 0, 1, &halfViewport);
            VkRect2D halfScissor = {{0, 0}, halfCloudExtent_};
            vkCmdSetScissor(frame.commandBuffer, 0, 1, &halfScissor);
            vkCmdBindPipeline(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, rdr2CloudHalfPipeline_);
            vkCmdBindDescriptorSets(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1,
                                    &frame.sceneSet, 0, nullptr);
            vkCmdBindDescriptorSets(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 1, 1,
                                    &shapeSet, 0, nullptr);
            vkCmdDraw(frame.commandBuffer, 3, 1, 0, 0);
            vkCmdEndRendering(frame.commandBuffer);

            VkImageMemoryBarrier toSampled = toAttachment;
            toSampled.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            toSampled.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            toSampled.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            toSampled.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            vkCmdPipelineBarrier(frame.commandBuffer, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                 VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toSampled);
            halfCloudRendered = true;
        }
    }

    // ---- RDR2 clouds v2: raw half-res pass -> temporal resolve -> composite -
    // Per-slot resources: raw target + ping-pong accumulated targets. The
    // temporal pass reads history written by this slot two frames ago and
    // writes the opposite accumulator; the full-res composite pass (in the main
    // rendering scope below) samples the resolved accumulator.
    const uint32_t v2Slot = static_cast<uint32_t>(&frame - frames_.data()) % kFramesInFlight;
    uint32_t v2HistoryRead = v2HistoryIndex_[v2Slot] & 1u;
    const uint32_t v2HistoryWrite = v2HistoryRead ^ 1u;
    const bool v2ShapeValid = scene.skyTextureId != 0 && scene.skyTextureId != FW_INVALID_TEXTURE;
    const bool useRdr2V2 = scene.cloud.enabled != 0 && scene.cloud.variant == 2 &&
                           rdr2V2CloudPipeline_ != VK_NULL_HANDLE &&
                           rdr2V2TemporalPipeline_ != VK_NULL_HANDLE &&
                           rdr2V2CompositePipeline_ != VK_NULL_HANDLE &&
                           v2TemporalSets_[v2Slot] != VK_NULL_HANDLE &&
                           v2CompositeSets_[v2Slot] != VK_NULL_HANDLE &&
                           v2RawTargets_[v2Slot].image != VK_NULL_HANDLE &&
                           v2RawTargets_[v2Slot].view != VK_NULL_HANDLE &&
                           v2AccumTargets_[v2Slot][0].image != VK_NULL_HANDLE &&
                           v2AccumTargets_[v2Slot][1].image != VK_NULL_HANDLE &&
                           v2AccumTargets_[v2Slot][0].view != VK_NULL_HANDLE &&
                           v2AccumTargets_[v2Slot][1].view != VK_NULL_HANDLE && v2ShapeValid &&
                           halfCloudExtent_.width > 0 && halfCloudExtent_.height > 0;
    bool v2CloudRendered = false;
    if (useRdr2V2) {
        const VkDescriptorSet shapeSet = textureCache_.descriptorSet(scene.skyTextureId);
        if (shapeSet != VK_NULL_HANDLE) {
            // Point this slot's temporal/composite sets at the raw target, the
            // history accumulator and the output accumulator for this frame.
            // The slot's previous frame fence has already completed, so host
            // descriptor updates here cannot race an in-flight submission.
            updateV2DescriptorsForSlot(v2Slot);

            VkImage rawImage = v2RawTargets_[v2Slot].image;
            VkImage accumWriteImage = v2AccumTargets_[v2Slot][v2HistoryWrite].image;

            VkImageMemoryBarrier rawToAttachment = {};
            rawToAttachment.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            rawToAttachment.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
            rawToAttachment.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            rawToAttachment.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            rawToAttachment.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            rawToAttachment.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            rawToAttachment.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            rawToAttachment.image = rawImage;
            rawToAttachment.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            vkCmdPipelineBarrier(frame.commandBuffer, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                 VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, nullptr, 0, nullptr, 1,
                                 &rawToAttachment);

            VkRenderingAttachmentInfo rawColor = {};
            rawColor.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
            rawColor.imageView = v2RawTargets_[v2Slot].view;
            rawColor.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            rawColor.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            rawColor.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            rawColor.clearValue.color.float32[3] = 1.0f;
            VkRenderingInfo rawInfo = {};
            rawInfo.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
            rawInfo.renderArea = {{0, 0}, halfCloudExtent_};
            rawInfo.layerCount = 1;
            rawInfo.colorAttachmentCount = 1;
            rawInfo.pColorAttachments = &rawColor;
            vkCmdBeginRendering(frame.commandBuffer, &rawInfo);

            VkViewport offscreenViewport = {};
            offscreenViewport.x = 0.0f;
            offscreenViewport.y = static_cast<float>(halfCloudExtent_.height);
            offscreenViewport.width = static_cast<float>(halfCloudExtent_.width);
            offscreenViewport.height = -static_cast<float>(halfCloudExtent_.height);
            offscreenViewport.minDepth = 0.0f;
            offscreenViewport.maxDepth = 1.0f;
            vkCmdSetViewport(frame.commandBuffer, 0, 1, &offscreenViewport);
            VkRect2D offscreenScissor = {{0, 0}, halfCloudExtent_};
            vkCmdSetScissor(frame.commandBuffer, 0, 1, &offscreenScissor);
            vkCmdBindPipeline(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, rdr2V2CloudPipeline_);
            vkCmdBindDescriptorSets(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1,
                                    &frame.sceneSet, 0, nullptr);
            vkCmdBindDescriptorSets(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 1, 1,
                                    &shapeSet, 0, nullptr);
            vkCmdDraw(frame.commandBuffer, 3, 1, 0, 0);
            vkCmdEndRendering(frame.commandBuffer);

            VkImageMemoryBarrier rawToSampled = rawToAttachment;
            rawToSampled.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            rawToSampled.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            rawToSampled.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            rawToSampled.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            vkCmdPipelineBarrier(frame.commandBuffer, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                 VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1,
                                 &rawToSampled);

            VkImageMemoryBarrier accumToAttachment = rawToAttachment;
            accumToAttachment.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
            accumToAttachment.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            accumToAttachment.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            accumToAttachment.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            accumToAttachment.image = accumWriteImage;
            vkCmdPipelineBarrier(frame.commandBuffer, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                 VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, nullptr, 0, nullptr, 1,
                                 &accumToAttachment);

            VkRenderingAttachmentInfo temporalColor = {};
            temporalColor.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
            temporalColor.imageView = v2AccumTargets_[v2Slot][v2HistoryWrite].view;
            temporalColor.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            temporalColor.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            temporalColor.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            temporalColor.clearValue.color.float32[3] = 1.0f;
            VkRenderingInfo temporalInfo = {};
            temporalInfo.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
            temporalInfo.renderArea = {{0, 0}, halfCloudExtent_};
            temporalInfo.layerCount = 1;
            temporalInfo.colorAttachmentCount = 1;
            temporalInfo.pColorAttachments = &temporalColor;
            vkCmdBeginRendering(frame.commandBuffer, &temporalInfo);
            vkCmdSetViewport(frame.commandBuffer, 0, 1, &offscreenViewport);
            vkCmdSetScissor(frame.commandBuffer, 0, 1, &offscreenScissor);
            vkCmdBindPipeline(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, rdr2V2TemporalPipeline_);
            vkCmdBindDescriptorSets(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1,
                                    &v2TemporalSets_[v2Slot], 0, nullptr);
            vkCmdDraw(frame.commandBuffer, 3, 1, 0, 0);
            vkCmdEndRendering(frame.commandBuffer);

            VkImageMemoryBarrier accumToSampled = accumToAttachment;
            accumToSampled.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            accumToSampled.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            accumToSampled.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            accumToSampled.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            vkCmdPipelineBarrier(frame.commandBuffer, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                 VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1,
                                 &accumToSampled);

            v2HistoryIndex_[v2Slot] = v2HistoryWrite;
            v2CloudRendered = true;
        }
    }

    VkImageMemoryBarrier toRender[3] = {};
    uint32_t renderBarrierCount = 0;
    auto addRenderBarrier = [&](VkImage image, VkImageAspectFlags aspect, VkAccessFlags destinationAccess) {
        VkImageMemoryBarrier& barrier = toRender[renderBarrierCount++];
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.srcAccessMask = 0;
        barrier.dstAccessMask = destinationAccess;
        barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        barrier.newLayout = (aspect == VK_IMAGE_ASPECT_COLOR_BIT) ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
                                                                  : VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = image;
        barrier.subresourceRange = {aspect, 0, 1, 0, 1};
    };

    addRenderBarrier(swapchain_.images()[imageIndex], VK_IMAGE_ASPECT_COLOR_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    if (swapchain_.usesMsaa()) {
        addRenderBarrier(swapchain_.msaaColorImage(), VK_IMAGE_ASPECT_COLOR_BIT,
                         VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    }
    addRenderBarrier(swapchain_.depthImage(), VK_IMAGE_ASPECT_DEPTH_BIT, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);

    vkCmdPipelineBarrier(frame.commandBuffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                         VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                             VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT,
                         0, 0, nullptr, 0, nullptr, renderBarrierCount, toRender);

    VkRenderingAttachmentInfo colorAttachment = {};
    colorAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    if (swapchain_.usesMsaa()) {
        colorAttachment.imageView = swapchain_.msaaColorView();
        colorAttachment.resolveImageView = swapchain_.views()[imageIndex];
        colorAttachment.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        colorAttachment.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
        colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    } else {
        colorAttachment.imageView = swapchain_.views()[imageIndex];
        colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    }
    colorAttachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    std::memcpy(colorAttachment.clearValue.color.float32, scene.clearColor, sizeof(scene.clearColor));

    VkRenderingAttachmentInfo depthAttachment = {};
    depthAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    depthAttachment.imageView = swapchain_.depthView();
    depthAttachment.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    depthAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depthAttachment.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depthAttachment.clearValue.depthStencil = {1.0f, 0};

    VkRenderingInfo renderingInfo = {};
    renderingInfo.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    renderingInfo.renderArea = {{0, 0}, extent};
    renderingInfo.layerCount = 1;
    renderingInfo.colorAttachmentCount = 1;
    renderingInfo.pColorAttachments = &colorAttachment;
    renderingInfo.pDepthAttachment = &depthAttachment;

    vkCmdBeginRendering(frame.commandBuffer, &renderingInfo);

    VkViewport viewport = {};
    viewport.x = 0.0f;
    viewport.y = static_cast<float>(extent.height);
    viewport.width = static_cast<float>(extent.width);
    viewport.height = -static_cast<float>(extent.height);
    viewport.minDepth = 0.0f;
    viewport.maxDepth = 1.0f;

    VkRect2D scissor = {};
    scissor.offset = {0, 0};
    scissor.extent = extent;

    vkCmdSetViewport(frame.commandBuffer, 0, 1, &viewport);
    vkCmdSetScissor(frame.commandBuffer, 0, 1, &scissor);
    vkCmdBindDescriptorSets(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1,
                            &frame.sceneSet, 0, nullptr);

    // Starfield / sun glow background, the volumetric cloud sky passes
    // (variant 0 = cloud.frag, variant 1 = rdr2_clouds.frag full-res), or the
    // full-res bilateral composite of the half-resolution RDR2 cloud target.
    const uint32_t skyTexture = scene.skyTextureId;
    if (v2CloudRendered) {
        vkCmdBindPipeline(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, rdr2V2CompositePipeline_);
        vkCmdBindDescriptorSets(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1,
                                &v2CompositeSets_[v2Slot], 0, nullptr);
        vkCmdDraw(frame.commandBuffer, 3, 1, 0, 0);
    } else if (halfCloudRendered) {
        vkCmdBindPipeline(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, cloudCompositePipeline_);
        vkCmdBindDescriptorSets(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1,
                                &compositeSet_, 0, nullptr);
        vkCmdDraw(frame.commandBuffer, 3, 1, 0, 0);
    } else {
        VkPipeline backgroundPipeline = VK_NULL_HANDLE;
        if (scene.cloud.enabled != 0) {
            if ((scene.cloud.variant == 1 || scene.cloud.variant == 2) &&
                rdr2CloudSkyPipeline_ != VK_NULL_HANDLE) {
                backgroundPipeline = rdr2CloudSkyPipeline_;
            } else if (cloudSkyPipeline_ != VK_NULL_HANDLE) {
                backgroundPipeline = cloudSkyPipeline_;
            }
        } else if (skyTexture != 0 && skyPipeline_ != VK_NULL_HANDLE) {
            backgroundPipeline = skyPipeline_;
        }
        if (backgroundPipeline != VK_NULL_HANDLE) {
            vkCmdBindPipeline(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, backgroundPipeline);
            const VkDescriptorSet skySet = textureCache_.descriptorSet(skyTexture);
            if (skySet != VK_NULL_HANDLE) {
                vkCmdBindDescriptorSets(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 1, 1,
                                        &skySet, 0, nullptr);
                vkCmdDraw(frame.commandBuffer, 3, 1, 0, 0);
            }
        }
    }

    auto drawScene = [&](VkPipeline pipeline, const std::vector<DrawRange>& draws) {
        if (pipeline == VK_NULL_HANDLE || draws.empty()) {
            return;
        }
        VkPipeline currentPipeline = VK_NULL_HANDLE;
        for (const DrawRange& draw : draws) {
            VkPipeline chosen = pipeline;
            if (draw.bvhAccelVariant > 0 && draw.bvhAccelVariant <= 4 &&
                bvhAccelPipelines_[draw.bvhAccelVariant - 1] != VK_NULL_HANDLE) {
                chosen = bvhAccelPipelines_[draw.bvhAccelVariant - 1];
            }
            if (chosen != currentPipeline) {
                vkCmdBindPipeline(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, chosen);
                currentPipeline = chosen;
            }
            const VkDeviceSize vertexOffset = static_cast<VkDeviceSize>(draw.firstVertex) * sizeof(fw::Vertex);
            const VkDeviceSize indexOffset = static_cast<VkDeviceSize>(draw.firstIndex) * sizeof(uint32_t);
            vkCmdBindVertexBuffers(frame.commandBuffer, 0, 1, &frame.vertexBuffer.handle, &vertexOffset);
            vkCmdBindIndexBuffer(frame.commandBuffer, frame.indexBuffer.handle, indexOffset, VK_INDEX_TYPE_UINT32);
            const VkDescriptorSet textureSet = textureCache_.descriptorSet(draw.textureId);
            if (textureSet != VK_NULL_HANDLE) {
                vkCmdBindDescriptorSets(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 1, 1,
                                        &textureSet, 0, nullptr);
            }
            vkCmdPushConstants(frame.commandBuffer, pipelineLayout_,
                               VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(ScenePushConstants),
                               &draw.pushConstants);
            vkCmdDrawIndexed(frame.commandBuffer, draw.indexCount, 1, 0, 0, 0);
        }
    };

    drawScene(opaquePipeline_, opaqueDraws);

    std::vector<DrawRange> blendDraws;
    std::vector<DrawRange> additiveDraws;
    blendDraws.reserve(transparentDraws.size());
    additiveDraws.reserve(transparentDraws.size());
    for (const DrawRange& draw : transparentDraws) {
        (draw.additive ? additiveDraws : blendDraws).push_back(draw);
    }
    drawScene(transparentPipeline_, blendDraws);
    drawScene(additivePipeline_, additiveDraws);
    drawScene(overlayPipeline_, overlayDraws);

    if (!textDraws.empty() && textPipeline_ != VK_NULL_HANDLE && frame.textVertexBuffer.handle != VK_NULL_HANDLE) {
        vkCmdBindPipeline(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, textPipeline_);
        const VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(frame.commandBuffer, 0, 1, &frame.textVertexBuffer.handle, &offset);
        for (const TextDrawRange& draw : textDraws) {
            const VkDescriptorSet textSet = textureCache_.descriptorSet(draw.textureId);
            if (textSet != VK_NULL_HANDLE) {
                vkCmdBindDescriptorSets(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 1, 1,
                                        &textSet, 0, nullptr);
            }
            vkCmdDraw(frame.commandBuffer, draw.vertexCount, 1, draw.firstVertex, 0);
        }
    }

    vkCmdEndRendering(frame.commandBuffer);

    if (screenshotPending_) {
        VkImageMemoryBarrier toTransfer = {};
        toTransfer.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        toTransfer.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        toTransfer.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        toTransfer.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        toTransfer.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        toTransfer.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toTransfer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toTransfer.image = swapchain_.images()[imageIndex];
        toTransfer.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdPipelineBarrier(frame.commandBuffer, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toTransfer);

        VkBufferImageCopy copyRegion = {};
        copyRegion.bufferOffset = 0;
        copyRegion.bufferRowLength = 0;
        copyRegion.bufferImageHeight = 0;
        copyRegion.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copyRegion.imageOffset = {0, 0, 0};
        copyRegion.imageExtent = {extent.width, extent.height, 1};
        vkCmdCopyImageToBuffer(frame.commandBuffer, swapchain_.images()[imageIndex],
                               VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, frame.screenshotBuffer.handle, 1, &copyRegion);

        VkImageMemoryBarrier toPresent = {};
        toPresent.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        toPresent.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        toPresent.dstAccessMask = 0;
        toPresent.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        toPresent.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        toPresent.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toPresent.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toPresent.image = swapchain_.images()[imageIndex];
        toPresent.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdPipelineBarrier(frame.commandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &toPresent);
    } else {
        VkImageMemoryBarrier toPresent = {};
        toPresent.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        toPresent.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        toPresent.dstAccessMask = 0;
        toPresent.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        toPresent.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        toPresent.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toPresent.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toPresent.image = swapchain_.images()[imageIndex];
        toPresent.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};

        vkCmdPipelineBarrier(frame.commandBuffer, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                             VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 1, &toPresent);
    }

    result = vkEndCommandBuffer(frame.commandBuffer);
    if (result != VK_SUCCESS) {
        logging::error("vkEndCommandBuffer failed: %s", resultString(result));
        return false;
    }
    return true;
}

bool Renderer::ensureBuffer(Buffer& buffer, VkDeviceSize requiredSize, VkBufferUsageFlags usage) {
    if (requiredSize == 0 || requiredSize <= buffer.capacity) {
        return true;
    }

    VkDeviceSize newSize = std::max(requiredSize, std::max<VkDeviceSize>(buffer.capacity * 2, 1024 * 1024));
    newSize = (newSize + 0xFFFF) & ~static_cast<VkDeviceSize>(0xFFFF);

    if (!context_->deviceWaitIdle()) {
        return false;
    }
    destroyBuffer(buffer);

    if (!context_->createBuffer(newSize, usage,
                                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                buffer.handle, buffer.memory)) {
        return false;
    }

    if (vkMapMemory(context_->device, buffer.memory, 0, VK_WHOLE_SIZE, 0, &buffer.mapped) != VK_SUCCESS) {
        logging::error("vkMapMemory failed (buffer size %llu).", static_cast<unsigned long long>(newSize));
        context_->deviceWaitIdle();
        vkDestroyBuffer(context_->device, buffer.handle, nullptr);
        vkFreeMemory(context_->device, buffer.memory, nullptr);
        buffer = {};
        return false;
    }

    buffer.capacity = newSize;
    return true;
}

void Renderer::destroyBuffer(Buffer& buffer) {
    if (context_ == nullptr || context_->device == VK_NULL_HANDLE) {
        return;
    }
    if (buffer.mapped != nullptr) {
        vkUnmapMemory(context_->device, buffer.memory);
        buffer.mapped = nullptr;
    }
    if (buffer.handle != VK_NULL_HANDLE) {
        vkDestroyBuffer(context_->device, buffer.handle, nullptr);
        buffer.handle = VK_NULL_HANDLE;
    }
    if (buffer.memory != VK_NULL_HANDLE) {
        vkFreeMemory(context_->device, buffer.memory, nullptr);
        buffer.memory = VK_NULL_HANDLE;
    }
    buffer.capacity = 0;
}

bool Renderer::recreateSwapchain() {
    if (!context_->deviceWaitIdle()) {
        return false;
    }

    if (!swapchain_.recreate(*context_, *window_, vsync_)) {
        logging::error("Swapchain recreation failed.");
        return false;
    }

    destroyHalfCloudTarget();
    if (!createHalfCloudTarget()) {
        logging::warn("Half-resolution cloud target could not be recreated; falling back to full resolution.");
    }
    destroyV2CloudTargets();
    if (!createV2CloudTargets()) {
        logging::warn("RDR2 v2 temporal targets could not be recreated; v2 will fall back to v1.");
    }

    destroyRenderFinishedSemaphores();
    if (!createRenderFinishedSemaphores()) {
        return false;
    }

    VkSemaphoreCreateInfo semaphoreCreateInfo = {};
    semaphoreCreateInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    for (FrameData& frame : frames_) {
        if (frame.imageAvailable != VK_NULL_HANDLE) {
            vkDestroySemaphore(context_->device, frame.imageAvailable, nullptr);
            frame.imageAvailable = VK_NULL_HANDLE;
        }
        if (vkCreateSemaphore(context_->device, &semaphoreCreateInfo, nullptr, &frame.imageAvailable) != VK_SUCCESS) {
            logging::error("Could not recreate image-available semaphores.");
            return false;
        }
    }

    if (swapchain_.format() != pipelineFormat_) {
        std::string error;
        if (!reloadPipelines(error)) {
            logging::error("Pipeline rebuild after swapchain recreation failed: %s", error.c_str());
            return false;
        }
    }
    return true;
}
