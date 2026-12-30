#pragma once

#include "core/Types.hpp"
#include "world/Chunk.hpp"
#include "world/SurfaceColumn.hpp"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <array>
#include <memory>
#include <optional>
#include <vector>

namespace voxel {

struct ChunkVertex {
    glm::vec3 pos{0.0f};
    glm::vec3 normal{0.0f};
    glm::vec2 uv{0.0f};
    glm::vec3 biomeColor{0.52f, 0.82f, 0.32f};
    f32 tintMode = 0.0f; // 0 = untinted, 1 = full biome tint (grass top), 2 = grass side overlay
    f32 ao = 1.0f;       // Per-vertex voxel ambient occlusion [0.54..1.0]
};

struct ChunkMeshData {
    std::vector<ChunkVertex> vertices;
    std::vector<u32> indices;
    u32 opaqueIndexCount = 0; // [0..opaqueIndexCount) = opaque blocks (Early-Z!), [opaqueIndexCount..end) = fluffy X-leaves

    [[nodiscard]] bool empty() const noexcept { return indices.empty(); }
};

/// 6 face-adjacent immutable cubic chunk snapshots (+Y, -Y, +Z, -Z, +X, -X)
/// so faces and AO are 100% seamless across 3D chunk boundaries!
struct ChunkNeighbors {
    std::array<std::shared_ptr<const Chunk>, 6> faces{};
};

/// Builds a neighbor-culled, per-vertex AO + biome-tinted mesh for one 16x16x16 cubic chunk (pure CPU).
/// Optional `skipWorldBlock` visually hides one world-space voxel (exposing its neighbors' faces)
/// so a live 3D carved Voronoi fracture mesh can render in its place without breaking terrain Early-Z!
[[nodiscard]] ChunkMeshData buildChunkMesh(
    const Chunk& chunk,
    ChunkCoord chunkCoord = {},
    const ChunkNeighbors& neighbors = {},
    const SurfaceColumn* column = nullptr,
    std::optional<glm::ivec3> skipWorldBlock = std::nullopt);

} // namespace voxel
