#include "gfx/vk/VkShaderModule.hpp"

#include <fstream>
#include <stdexcept>
#include <vector>

namespace voxel::vk {

ShaderModule loadSpirvShaderModule(
    VkDevice device,
    const std::filesystem::path& spvPath) {
    std::ifstream in(spvPath, std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
        throw std::runtime_error("Failed to open SPIR-V shader: " + spvPath.string());
    }

    const std::streamsize byteSize = in.tellg();
    if (byteSize <= 0 || (byteSize % 4) != 0) {
        throw std::runtime_error(
            "Invalid SPIR-V shader size (" + std::to_string(byteSize) + " bytes): " + spvPath.string());
    }

    std::vector<u32> words(static_cast<std::size_t>(byteSize) / sizeof(u32));
    in.seekg(0, std::ios::beg);
    if (!in.read(reinterpret_cast<char*>(words.data()), byteSize)) {
        throw std::runtime_error("Failed to read SPIR-V shader: " + spvPath.string());
    }

    auto ci = vkStruct<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
    ci.codeSize = static_cast<std::size_t>(byteSize);
    ci.pCode = words.data();

    VkShaderModule rawMod = VK_NULL_HANDLE;
    vkCheck(vkCreateShaderModule(device, &ci, nullptr, &rawMod), "vkCreateShaderModule");
    return ShaderModule{device, rawMod};
}

} // namespace voxel::vk
