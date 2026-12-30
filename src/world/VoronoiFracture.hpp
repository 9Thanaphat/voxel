#pragma once

#include "core/Types.hpp"

#include <glm/gtc/quaternion.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <functional>
#include <vector>

namespace voxel {

struct ShardVertex {
    glm::vec3 pos{0.0f};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
    glm::vec2 uv{0.0f};
};

struct VoronoiShard {
    glm::vec3 pos{0.0f};        // World-space centroid
    glm::vec3 vel{0.0f};        // Linear velocity (m/s)
    glm::quat rot{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 angVel{0.0f};     // Angular velocity (rad/s)
    f32 radius = 0.16f;
    f32 age = 0.0f;
    f32 maxAge = 1.35f;
    std::vector<ShardVertex> localVerts; // Triangulated (3 verts per tri) in centroid-local space
};

/// Generates 3D convex Voronoi-fractured shards for a broken Full Block or Slab.
void spawnVoronoiBlockFracture(
    const glm::ivec3& blockPos,
    BlockId block,
    u32 rngSeed,
    std::vector<VoronoiShard>& outShards);

/// Generates a lightweight burst of small rock/block chips bursting off a struck face (e.g. partial pickaxe strike).
void spawnVoronoiChipBurst(
    const glm::ivec3& blockPos,
    const glm::ivec3& faceNormal,
    BlockId block,
    u32 rngSeed,
    u8 chipCount,
    std::vector<VoronoiShard>& outShards);

/// Builds a true 3D carved Voronoi-fractured mesh of a partially mined block:
/// chips out real 3D concave crater pieces on the struck face and opens progressive 3D fissures
/// between interlocking fractured chunks as `damage01` increases in (0..1).
void buildCarvedVoronoiBlockMesh(
    const glm::ivec3& blockPos,
    const glm::ivec3& faceNormal,
    BlockId block,
    f32 damage01,
    std::vector<ShardVertex>& outVerts);

/// Steps rigid-body gravity, voxel ground/wall bounce, tumbling, and fade-out shrinkage.
/// Appends world-transformed triangles for all active shards into `outRenderVerts` (1 draw call!).
void updateVoronoiShards(
    std::vector<VoronoiShard>& shards,
    f32 dt,
    const std::function<BlockId(i32, i32, i32)>& sampleBlock,
    std::vector<ShardVertex>& outRenderVerts);

} // namespace voxel
