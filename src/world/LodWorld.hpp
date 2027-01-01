#pragma once

#include "core/GraphicsSettings.hpp"
#include "core/Types.hpp"
#include "world/TerrainGenerator.hpp"
#include "world/TreeSystem.hpp"

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <condition_variable>
#include <deque>
#include <mutex>
#include <stop_token>
#include <thread>
#include <unordered_set>
#include <vector>

namespace voxel {

struct LodTileKey {
    i32 level = 1; // 1 = 2m, 2 = 4m, 3 = 8m, 4 = 16m, 5 = 32m
    i32 tx = 0;
    i32 tz = 0;

    [[nodiscard]] constexpr bool operator==(const LodTileKey&) const noexcept = default;
};

struct LodTileKeyHash {
    [[nodiscard]] std::size_t operator()(const LodTileKey& k) const noexcept {
        u64 h = static_cast<u64>(static_cast<u32>(k.level)) * 2654435761ULL;
        h ^= static_cast<u64>(static_cast<u32>(k.tx)) * 73856093ULL;
        h ^= static_cast<u64>(static_cast<u32>(k.tz)) * 83492791ULL;
        h ^= (h >> 33U);
        h *= 0xFF51AFD7ED558CCDULL;
        h ^= (h >> 33U);
        return static_cast<std::size_t>(h);
    }
};

struct LodBuildOptions {
    LodStyle style = LodStyle::Smooth;
    LodTreeQuality treeQuality = LodTreeQuality::High;

    [[nodiscard]] constexpr bool operator==(const LodBuildOptions&) const noexcept = default;
};

struct LodVertex {
    glm::vec3 pos{0.0f};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
    glm::vec3 color{1.0f};
    glm::vec3 waterMeta{0.0f};  // x = isWater (0/1), y = waterDepth, z = waterFoam
    glm::vec4 detailMeta{0.0f}; // x = forestDensity, y = temperature, z = slope01, w = isAcidWater (0/1)
};

struct LodTreeImpostor {
    glm::vec3 basePos{0.0f};
    f32 height = 6.0f;
    f32 crownRadius = 2.4f;
    glm::vec3 foliageColor{0.26f, 0.40f, 0.22f};
    f32 foliageLayer = 0.0f; // 0 = broadleaf, 1 = conifer
    f32 yawRad = 0.0f;
    TreeSpecies species = TreeSpecies::Oak;
};

struct LodMeshData {
    std::vector<LodVertex> vertices;
    std::vector<u32> indices;
    std::vector<LodTreeImpostor> trees;
    glm::vec3 boundsMin{0.0f};
    glm::vec3 boundsMax{0.0f};

    [[nodiscard]] bool empty() const noexcept { return indices.empty(); }
};

struct CompletedLodTile {
    LodTileKey key{};
    u32 generation = 0U;
    LodMeshData mesh{};
};

/// Returns the voxel step size (2, 4, 8, 16, or 32 blocks) for LOD level 1..5.
[[nodiscard]] constexpr i32 lodStepBlocks(i32 level) noexcept {
    if (level <= 1) return 2;
    if (level == 2) return 4;
    if (level == 3) return 8;
    if (level == 4) return 16;
    return 32;
}

/// Every LOD tile has 32x32 stepped cells -> 64m (LOD1), 128m (LOD2), 256m (LOD3), 512m (LOD4), 1024m (LOD5).
inline constexpr i32 kLodTileCells = 32;

[[nodiscard]] constexpr i32 lodTileWorldSize(i32 level) noexcept {
    return kLodTileCells * lodStepBlocks(level);
}

/// Pure-CPU Distant LOD tile mesher supporting Smooth Sculpted Heightfield and Classic Voxel-Stepped modes,
/// with edge stitching skirts and volumetric multi-lobe distant tree impostors.
[[nodiscard]] LodMeshData buildLodTileMesh(
    const TerrainGenerator& generator,
    LodTileKey key,
    LodBuildOptions options = {});

/// Multi-tier distant LOD ring streamer (LOD 1..5 covering 1.5 km .. 10.0 km horizon).
/// Pure CPU with background std::jthread workers; hands CompletedLodTile to main thread.
class LodWorld {
public:
    explicit LodWorld(
        const TerrainConfig& terrainConfig = {},
        u32 workerThreads = 2,
        std::shared_ptr<RiverHydrologyCache> sharedHydrology = nullptr,
        std::shared_ptr<ContinentWorld> sharedContinents = nullptr);
    ~LodWorld() noexcept;

    LodWorld(const LodWorld&) = delete;
    LodWorld& operator=(const LodWorld&) = delete;
    LodWorld(LodWorld&&) = delete;
    LodWorld& operator=(LodWorld&&) = delete;

    void updateStreaming(
        const glm::vec3& cameraPos,
        const glm::vec3& cameraForward,
        f32 nearChunkRadiusMeters,
        std::vector<LodTileKey>& outUnloaded);

    void updateStreaming(
        const glm::vec3& cameraPos,
        const glm::vec3& cameraForward,
        f32 nearChunkRadiusMeters,
        f32 lodHorizonMeters,
        LodBuildOptions buildOptions,
        std::vector<LodTileKey>& outUnloaded);

    /// Cancels queued work and unloads all currently tracked tiles (e.g., when switching LOD style or disabling LOD).
    void clearAllTiles(std::vector<LodTileKey>& outUnloaded);

    [[nodiscard]] std::vector<CompletedLodTile> drainCompletedTiles(std::size_t maxCount = 8U);
    [[nodiscard]] std::size_t loadedTileCount() const noexcept { return loadedTiles_.size(); }

private:
    struct BuildTask {
        LodTileKey key{};
        LodBuildOptions options{};
        u32 generation = 0U;
    };

    void workerLoop(std::stop_token stoken);

    TerrainGenerator generator_;

    LodBuildOptions activeOptions_{};
    u32 activeGeneration_ = 1U;
    std::unordered_set<LodTileKey, LodTileKeyHash> loadedTiles_;
    std::unordered_set<LodTileKey, LodTileKeyHash> inFlight_;

    std::mutex queueMutex_;
    std::condition_variable_any queueCv_;
    std::deque<BuildTask> taskQueue_;

    std::mutex resultMutex_;
    std::deque<CompletedLodTile> completedQueue_;

    std::vector<std::jthread> workers_;
};

} // namespace voxel
