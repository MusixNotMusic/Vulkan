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
    VkDescriptorSetLayoutBinding bindings[2] = {};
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

    VkDescriptorSetLayoutCreateInfo layoutCreateInfo = {};
    layoutCreateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutCreateInfo.bindingCount = 2;
    layoutCreateInfo.pBindings = bindings;
    if (vkCreateDescriptorSetLayout(context_->device, &layoutCreateInfo, nullptr, &sceneSetLayout_) != VK_SUCCESS) {
        logging::error("Could not create the scene descriptor set layout.");
        return false;
    }

    VkDescriptorPoolSize poolSizes[2] = {};
    poolSizes[0].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    poolSizes[0].descriptorCount = kFramesInFlight;
    poolSizes[1].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    poolSizes[1].descriptorCount = kFramesInFlight;

    VkDescriptorPoolCreateInfo poolCreateInfo = {};
    poolCreateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolCreateInfo.maxSets = kFramesInFlight;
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

        VkWriteDescriptorSet writes[2] = {};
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
        vkUpdateDescriptorSets(context_->device, 2, writes, 0, nullptr);
    }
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
                                   bool depthTest, bool depthWrite, bool blend, bool additive, std::string& error) {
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
    multisampling.rasterizationSamples = swapchain_.sampleCount();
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
    const VkFormat colorFormat = swapchain_.format();
    renderingCreateInfo.colorAttachmentCount = 1;
    renderingCreateInfo.pColorAttachmentFormats = &colorFormat;
    renderingCreateInfo.depthAttachmentFormat = swapchain_.depthFormat();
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
    VkPipeline newTransparent = VK_NULL_HANDLE;
    VkPipeline newAdditive = VK_NULL_HANDLE;
    VkPipeline newOverlay = VK_NULL_HANDLE;
    VkPipeline newSky = VK_NULL_HANDLE;
    VkPipeline newCloudSky = VK_NULL_HANDLE;
    VkPipeline newText = VK_NULL_HANDLE;

    auto cleanup = [&]() {
        if (newOpaque != VK_NULL_HANDLE) vkDestroyPipeline(context_->device, newOpaque, nullptr);
        if (newTransparent != VK_NULL_HANDLE) vkDestroyPipeline(context_->device, newTransparent, nullptr);
        if (newAdditive != VK_NULL_HANDLE) vkDestroyPipeline(context_->device, newAdditive, nullptr);
        if (newOverlay != VK_NULL_HANDLE) vkDestroyPipeline(context_->device, newOverlay, nullptr);
        if (newSky != VK_NULL_HANDLE) vkDestroyPipeline(context_->device, newSky, nullptr);
        if (newCloudSky != VK_NULL_HANDLE) vkDestroyPipeline(context_->device, newCloudSky, nullptr);
        if (newText != VK_NULL_HANDLE) vkDestroyPipeline(context_->device, newText, nullptr);
    };

    newOpaque = buildPipeline("scene.vert", "scene.frag", false, false, true, true, false, false, error);
    if (newOpaque == VK_NULL_HANDLE) {
        cleanup();
        return false;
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

    newText = buildPipeline("text.vert", "text.frag", true, false, false, false, true, false, error);
    if (newText == VK_NULL_HANDLE) {
        cleanup();
        return false;
    }

    destroyPipelines();
    opaquePipeline_ = newOpaque;
    transparentPipeline_ = newTransparent;
    additivePipeline_ = newAdditive;
    overlayPipeline_ = newOverlay;
    skyPipeline_ = newSky;
    cloudSkyPipeline_ = newCloudSky;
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
    destroy(transparentPipeline_);
    destroy(additivePipeline_);
    destroy(overlayPipeline_);
    destroy(skyPipeline_);
    destroy(cloudSkyPipeline_);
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

    // Bind the WDAS cloud volume to scene-set binding 1 so PBR fragments can
    // integrate against the real density field (empty volume otherwise).
    const uint32_t volumeTexture =
        (scene.cloud.enabled != 0 && scene.skyTextureId != 0 && scene.skyTextureId != FW_INVALID_TEXTURE)
            ? scene.skyTextureId
            : textureCache_.whiteVolumeTexture();
    bindSceneVolume(frame, volumeTexture);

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
        std::memcpy(draw.pushConstants.model, mesh.model, sizeof(draw.pushConstants.model));
        std::memcpy(draw.pushConstants.baseColor, mesh.baseColor, sizeof(draw.pushConstants.baseColor));
        draw.pushConstants.materialFlags = static_cast<int32_t>(mesh.materialFlags);
        draw.pushConstants.specular = mesh.specular;
        draw.pushConstants.emissive = mesh.emissive;
        draw.pushConstants.roughness = mesh.roughness;
        draw.pushConstants.metallic = mesh.metallic;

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

    std::memcpy(frame.sceneUniformBuffer.mapped, &uniforms, sizeof(uniforms));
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

    // Starfield / sun glow background, or the volumetric cloud sky when enabled.
    const uint32_t skyTexture = scene.skyTextureId;
    const bool useCloudSky = scene.cloud.enabled != 0 && cloudSkyPipeline_ != VK_NULL_HANDLE;
    if ((useCloudSky || skyTexture != 0) && skyPipeline_ != VK_NULL_HANDLE) {
        vkCmdBindPipeline(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                          useCloudSky ? cloudSkyPipeline_ : skyPipeline_);
        const VkDescriptorSet skySet = textureCache_.descriptorSet(skyTexture);
        if (skySet != VK_NULL_HANDLE) {
            vkCmdBindDescriptorSets(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 1, 1,
                                    &skySet, 0, nullptr);
            vkCmdDraw(frame.commandBuffer, 3, 1, 0, 0);
        }
    }

    auto drawScene = [&](VkPipeline pipeline, const std::vector<DrawRange>& draws) {
        if (pipeline == VK_NULL_HANDLE || draws.empty()) {
            return;
        }
        vkCmdBindPipeline(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        for (const DrawRange& draw : draws) {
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
