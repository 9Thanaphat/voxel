#include "gfx/vk/VkPipelineBuilder.hpp"

namespace voxel::vk {

VkPipelineBuilder& VkPipelineBuilder::setShaders(VkShaderModule vert, VkShaderModule frag) noexcept {
    vertShader_ = vert;
    fragShader_ = frag;
    return *this;
}

VkPipelineBuilder& VkPipelineBuilder::addVertexBinding(
    u32 binding, u32 stride, VkVertexInputRate rate) {
    bindings_.push_back(VkVertexInputBindingDescription{binding, stride, rate});
    return *this;
}

VkPipelineBuilder& VkPipelineBuilder::addVertexAttribute(
    u32 location, u32 binding, VkFormat format, u32 offset) {
    attributes_.push_back(VkVertexInputAttributeDescription{location, binding, format, offset});
    return *this;
}

VkPipelineBuilder& VkPipelineBuilder::setTopology(VkPrimitiveTopology topology) noexcept {
    topology_ = topology;
    return *this;
}

VkPipelineBuilder& VkPipelineBuilder::setCullMode(
    VkCullModeFlags cullMode, VkFrontFace frontFace) noexcept {
    cullMode_ = cullMode;
    frontFace_ = frontFace;
    return *this;
}

VkPipelineBuilder& VkPipelineBuilder::setDepthState(
    bool testEnable, bool writeEnable, VkCompareOp compareOp) noexcept {
    depthTest_ = testEnable;
    depthWrite_ = writeEnable;
    depthCompare_ = compareOp;
    return *this;
}

VkPipelineBuilder& VkPipelineBuilder::setDepthBias(bool enable) noexcept {
    depthBiasEnable_ = enable;
    return *this;
}

VkPipelineBuilder& VkPipelineBuilder::setBlendMode(BlendMode mode) noexcept {
    blendMode_ = mode;
    return *this;
}

VkPipelineBuilder& VkPipelineBuilder::setColorFormat(VkFormat format) noexcept {
    hasColorAttachment_ = true;
    colorFormat_ = format;
    return *this;
}

VkPipelineBuilder& VkPipelineBuilder::setNoColorAttachment() noexcept {
    hasColorAttachment_ = false;
    return *this;
}

VkPipelineBuilder& VkPipelineBuilder::setDepthFormat(VkFormat format) noexcept {
    depthFormat_ = format;
    return *this;
}

Pipeline VkPipelineBuilder::build(
    VkDevice device,
    VkPipelineLayout layout,
    VkPipelineCache pipelineCache) const {
    auto vertStage = vkStruct<VkPipelineShaderStageCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO);
    vertStage.stage = VK_SHADER_STAGE_VERTEX_BIT;
    vertStage.module = vertShader_;
    vertStage.pName = "main";

    auto fragStage = vkStruct<VkPipelineShaderStageCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO);
    fragStage.stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    fragStage.module = fragShader_;
    fragStage.pName = "main";

    const VkPipelineShaderStageCreateInfo stages[2] = {vertStage, fragStage};

    auto vertexInput = vkStruct<VkPipelineVertexInputStateCreateInfo>(
        VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
    vertexInput.vertexBindingDescriptionCount = static_cast<u32>(bindings_.size());
    vertexInput.pVertexBindingDescriptions = bindings_.empty() ? nullptr : bindings_.data();
    vertexInput.vertexAttributeDescriptionCount = static_cast<u32>(attributes_.size());
    vertexInput.pVertexAttributeDescriptions = attributes_.empty() ? nullptr : attributes_.data();

    auto inputAssembly = vkStruct<VkPipelineInputAssemblyStateCreateInfo>(
        VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
    inputAssembly.topology = topology_;
    inputAssembly.primitiveRestartEnable = VK_FALSE;

    auto viewportState = vkStruct<VkPipelineViewportStateCreateInfo>(
        VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO);
    viewportState.viewportCount = 1U;
    viewportState.scissorCount = 1U;

    auto raster = vkStruct<VkPipelineRasterizationStateCreateInfo>(
        VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = cullMode_;
    raster.frontFace = frontFace_;
    raster.depthBiasEnable = depthBiasEnable_ ? VK_TRUE : VK_FALSE;
    raster.lineWidth = 1.0f;

    auto multisample = vkStruct<VkPipelineMultisampleStateCreateInfo>(
        VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    auto depthStencil = vkStruct<VkPipelineDepthStencilStateCreateInfo>(
        VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);
    depthStencil.depthTestEnable = depthTest_ ? VK_TRUE : VK_FALSE;
    depthStencil.depthWriteEnable = depthWrite_ ? VK_TRUE : VK_FALSE;
    depthStencil.depthCompareOp = depthCompare_;

    VkPipelineColorBlendAttachmentState colorAtt{};
    colorAtt.colorWriteMask =
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
        VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    if (blendMode_ == BlendMode::AlphaBlend) {
        colorAtt.blendEnable = VK_TRUE;
        colorAtt.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        colorAtt.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        colorAtt.colorBlendOp = VK_BLEND_OP_ADD;
        colorAtt.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        colorAtt.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        colorAtt.alphaBlendOp = VK_BLEND_OP_ADD;
    } else if (blendMode_ == BlendMode::Multiply) {
        colorAtt.blendEnable = VK_TRUE;
        colorAtt.srcColorBlendFactor = VK_BLEND_FACTOR_DST_COLOR;
        colorAtt.dstColorBlendFactor = VK_BLEND_FACTOR_ZERO;
        colorAtt.colorBlendOp = VK_BLEND_OP_ADD;
        colorAtt.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        colorAtt.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        colorAtt.alphaBlendOp = VK_BLEND_OP_ADD;
    }

    auto colorBlend = vkStruct<VkPipelineColorBlendStateCreateInfo>(
        VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO);
    colorBlend.attachmentCount = hasColorAttachment_ ? 1U : 0U;
    colorBlend.pAttachments = hasColorAttachment_ ? &colorAtt : nullptr;

    std::vector<VkDynamicState> dynStates = {
        VK_DYNAMIC_STATE_VIEWPORT,
        VK_DYNAMIC_STATE_SCISSOR,
    };
    if (depthBiasEnable_) {
        dynStates.push_back(VK_DYNAMIC_STATE_DEPTH_BIAS);
    }

    auto dynamicState = vkStruct<VkPipelineDynamicStateCreateInfo>(
        VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO);
    dynamicState.dynamicStateCount = static_cast<u32>(dynStates.size());
    dynamicState.pDynamicStates = dynStates.data();

    auto renderingInfo = vkStruct<VkPipelineRenderingCreateInfo>(
        VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO);
    renderingInfo.colorAttachmentCount = hasColorAttachment_ ? 1U : 0U;
    renderingInfo.pColorAttachmentFormats = hasColorAttachment_ ? &colorFormat_ : nullptr;
    renderingInfo.depthAttachmentFormat = depthFormat_;

    auto pipeInfo = vkStruct<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
    pipeInfo.pNext = &renderingInfo;
    pipeInfo.stageCount = 2U;
    pipeInfo.pStages = stages;
    pipeInfo.pVertexInputState = &vertexInput;
    pipeInfo.pInputAssemblyState = &inputAssembly;
    pipeInfo.pViewportState = &viewportState;
    pipeInfo.pRasterizationState = &raster;
    pipeInfo.pMultisampleState = &multisample;
    pipeInfo.pDepthStencilState = &depthStencil;
    pipeInfo.pColorBlendState = &colorBlend;
    pipeInfo.pDynamicState = &dynamicState;
    pipeInfo.layout = layout;

    VkPipeline rawPipe = VK_NULL_HANDLE;
    vkCheck(
        vkCreateGraphicsPipelines(device, pipelineCache, 1U, &pipeInfo, nullptr, &rawPipe),
        "vkCreateGraphicsPipelines");
    return Pipeline{device, rawPipe};
}

} // namespace voxel::vk
