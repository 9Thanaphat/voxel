#pragma once

#include "gfx/vk/VkHandle.hpp"

#include <filesystem>

namespace voxel::vk {

/// Loads a compiled SPIR-V binary (.spv) from disk and creates a RAII VkShaderModule.
[[nodiscard]] ShaderModule loadSpirvShaderModule(
    VkDevice device,
    const std::filesystem::path& spvPath);

} // namespace voxel::vk
