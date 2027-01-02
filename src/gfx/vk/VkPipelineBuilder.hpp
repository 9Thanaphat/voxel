#pragma once

#include "core/Types.hpp"
#include "gfx/vk/VkHandle.hpp"

#include <vector>

namespace voxel::vk {

enum class BlendMode : u8 {
    Opaque = 0,
    AlphaBlend = 1,
    Multiply = 2, // DST_COLOR, ZERO (crack overlay)
};

/// Fluent Vulkan 1.3 Dynamic Rendering graphics pipeline builder.
class VkPipelineBuilder {
public:
    VkPipelineBuilder& setShaders(VkShaderModule vert, VkShaderModule frag) noexcept;
    VkPipelineBuilder& addVertexBinding(u32 binding, u32 stride, VkVertexInputRate rate = VK_VERTEX_INPUT_RATE_VERTEX);
    VkPipelineBuilder& addVertexAttribute(u32 location, u32 binding, VkFormat format, u32 offset);
    VkPipelineBuilder& setTopology(VkPrimitiveTopology topology) noexcept;
    VkPipelineBuilder& setCullMode(VkCullModeFlags cullMode, VkFrontFace frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE) noexcept;
    VkPipelineBuilder& setDepthState(bool testEnable, bool writeEnable, VkCompareOp compareOp = VK_COMPARE_OP_LESS) noexcept;
    VkPipelineBuilder& setDepthBias(bool enable) noexcept;
    VkPipelineBuilder& setBlendMode(BlendMode mode) noexcept;
    VkPipelineBuilder& setColorFormat(VkFormat format) noexcept;
    VkPipelineBuilder& setNoColorAttachment() noexcept;
    VkPipelineBuilder& setDepthFormat(VkFormat format) noexcept;

    [[nodiscard]] Pipeline build(
        VkDevice device,
        VkPipelineLayout layout,
        VkPipelineCache pipelineCache = VK_NULL_HANDLE) const;

private:
    VkShaderModule vertShader_ = VK_NULL_HANDLE;
    VkShaderModule fragShader_ = VK_NULL_HANDLE;
    std::vector<VkVertexInputBindingDescription> bindings_;
    std::vector<VkVertexInputAttributeDescription> attributes_;
    VkPrimitiveTopology topology_ = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkCullModeFlags cullMode_ = VK_CULL_MODE_BACK_BIT;
    VkFrontFace frontFace_ = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    bool depthTest_ = true;
    bool depthWrite_ = true;
    VkCompareOp depthCompare_ = VK_COMPARE_OP_LESS;
    bool depthBiasEnable_ = false;
    BlendMode blendMode_ = BlendMode::Opaque;
    bool hasColorAttachment_ = true;
    VkFormat colorFormat_ = VK_FORMAT_B8G8R8A8_UNORM;
    VkFormat depthFormat_ = VK_FORMAT_D32_SFLOAT;
};

} // namespace voxel::vk
