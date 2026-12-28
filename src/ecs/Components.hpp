#pragma once

#include "core/Types.hpp"
#include "gfx/GlHandle.hpp"
#include "world/GrassSystem.hpp"
#include "world/LodWorld.hpp"
#include "world/TreeSystem.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/vec3.hpp>

#include <cmath>

namespace voxel {

struct Transform {
    glm::vec3 position{0.0f, 0.0f, 0.0f};
    f32 yawDeg = -135.0f;
    f32 pitchDeg = -24.0f;

    [[nodiscard]] glm::vec3 forward() const noexcept {
        const f32 yaw = glm::radians(yawDeg);
        const f32 pitch = glm::radians(pitchDeg);
        return glm::normalize(glm::vec3{
            std::cos(yaw) * std::cos(pitch),
            std::sin(pitch),
            std::sin(yaw) * std::cos(pitch),
        });
    }

    [[nodiscard]] glm::vec3 right() const noexcept {
        return glm::normalize(glm::cross(forward(), glm::vec3{0.0f, 1.0f, 0.0f}));
    }
};

struct Camera {
    f32 fovDeg = 60.0f;
    f32 nearPlane = 0.1f;
    f32 farPlane = 500.0f;

    [[nodiscard]] glm::mat4 viewMatrix(const Transform& t) const noexcept {
        return glm::lookAt(t.position, t.position + t.forward(), glm::vec3{0.0f, 1.0f, 0.0f});
    }

    [[nodiscard]] glm::mat4 projectionMatrix(f32 aspect) const noexcept {
        return glm::perspective(glm::radians(fovDeg), aspect, nearPlane, farPlane);
    }
};

struct ChunkTag {
    ChunkCoord coord{};
};

/// Move-only GPU buffers for one 16x16x16 chunk (owned on main OpenGL thread).
struct ChunkGpuMesh {
    gl::VertexArray vao;
    gl::Buffer vbo;
    gl::Buffer ebo;
    u32 opaqueIndexCount = 0;
    u32 indexCount = 0;

    [[nodiscard]] bool empty() const noexcept { return indexCount == 0; }
};

struct LodTileTag {
    LodTileKey key{};
    glm::vec3 boundsMin{0.0f};
    glm::vec3 boundsMax{0.0f};
    std::vector<LodTreeImpostor> trees;
};

/// Move-only GPU buffers for one distant LOD terrain tile (owned on main OpenGL thread).
struct LodGpuMesh {
    gl::VertexArray vao;
    gl::Buffer vbo;
    gl::Buffer ebo;
    u32 indexCount = 0;

    [[nodiscard]] bool empty() const noexcept { return indexCount == 0; }
};

/// Pre-baked procedural 3D model tree entity anchored to a SurfaceColumn (zero per-frame trig/palette work!).
struct TreeEntity {
    u64 key = 0;
    ColumnCoord column{};
    glm::vec3 basePos{0.0f};
    glm::vec3 boundsMin{0.0f};
    glm::vec3 boundsMax{0.0f};
    glm::vec3 barkColor{0.34f, 0.26f, 0.18f};
    glm::vec3 leafColor{0.32f, 0.48f, 0.24f};
    f32 foliageLayer = 0.0f;
    f32 treeHeight = 6.0f;
    f32 treeRadius = 3.0f;
    f32 baseTrunkRadius = 0.24f;
    f32 yawRad = 0.0f;
    std::vector<BranchInstanceData> branches;
    std::vector<BranchInstanceData> shadowBranches;
    std::vector<FoliageInstanceData> foliage;
};

struct WaterColumnTag {
    ColumnCoord coord{};
    glm::vec3 boundsMin{0.0f};
    glm::vec3 boundsMax{0.0f};
};

/// Move-only GPU buffers for one 16x16 column's flowing water & waterfall mesh.
struct WaterGpuMesh {
    gl::VertexArray vao;
    gl::Buffer vbo;
    gl::Buffer ebo;
    u32 indexCount = 0;

    [[nodiscard]] bool empty() const noexcept { return indexCount == 0; }
};

/// Buoyant wooden log dropped with [F] to test river currents, rapids, and waterfalls!
struct FloatingBody {
    glm::vec3 position{0.0f};
    glm::vec3 velocity{0.0f};
    f32 yawRad = 0.0f;
    f32 yawVel = 0.0f;
    f32 radius = 0.28f;
    f32 length = 1.55f;
    f32 ageSec = 0.0f;
};

/// Cached 1-block/2-block grass, aquatic plants & floating lily pad instances for one 16x16 SurfaceColumn.
struct ColumnGrassData {
    ColumnCoord coord{};
    glm::vec3 boundsMin{0.0f};
    glm::vec3 boundsMax{0.0f};
    std::vector<GrassInstanceData> instances;
    std::vector<GrassInstanceData> lilyPads;
};

} // namespace voxel
