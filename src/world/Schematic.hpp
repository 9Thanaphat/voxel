#pragma once

#include "core/Types.hpp"

#include <glm/vec3.hpp>

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace voxel {

struct SchematicVoxel {
    i32 x = 0;
    i32 y = 0;
    i32 z = 0;
    BlockId block = BlockId::Air;
};

struct SchematicData {
    std::string name;
    i32 sizeX = 0;
    i32 sizeY = 0;
    i32 sizeZ = 0;
    std::vector<SchematicVoxel> voxels;

    [[nodiscard]] bool empty() const noexcept { return voxels.empty(); }
};

/// Captures all solid blocks/slabs inside `[minPos .. maxPos]` and trims tightly to `(0,0,0)..(size-1)`.
[[nodiscard]] SchematicData captureSchematicRegion(
    const glm::ivec3& minPos,
    const glm::ivec3& maxPos,
    const std::function<BlockId(i32, i32, i32)>& sampleBlock,
    std::string name = "untitled");

/// Saves schematic to a `.vschem` file (creates parent directories automatically).
[[nodiscard]] bool saveSchematicFile(
    const std::filesystem::path& path,
    const SchematicData& data);

/// Loads a `.vschem` file from disk.
[[nodiscard]] std::optional<SchematicData> loadSchematicFile(
    const std::filesystem::path& path);

/// Lists all `.vschem` files sorted alphabetically inside `dir`.
[[nodiscard]] std::vector<std::filesystem::path> listSchematicFiles(
    const std::filesystem::path& dir);

} // namespace voxel
