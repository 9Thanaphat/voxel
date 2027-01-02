#pragma once

#include "core/Types.hpp"
#include "world/Chunk.hpp"
#include "world/ChunkMesher.hpp"
#include "world/GrassSystem.hpp"
#include "world/GroundPropSystem.hpp"
#include "world/SurfaceColumn.hpp"
#include "world/TerrainGenerator.hpp"
#include "world/TreeSystem.hpp"
#include "world/WaterMesher.hpp"
#include "world/WorldStorage.hpp"

#include <glm/vec3.hpp>

#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace voxel {

struct ChunkWorldConfig {
    TerrainConfig terrain{};
    i32 horizontalRadius = 12; // Forward-stretched to 20 chunks (320m) ahead in ChunkWorld::updateStreaming
    i32 verticalRadius = 30;   // +/-480m vertical span (surface-band only!) so 420m peaks & -75m ravines NEVER slice off!
    u32 workerThreads = 6;
};

struct CompletedChunkMesh {
    ChunkCoord coord{};
    ChunkMeshData mesh{};
};

/// Pre-baked world-space GPU instance data for one 3D tree (computed 100% on worker threads -> zero per-frame cos/sin!).
struct BuiltTreeData {
    u64 key = 0;
    TreeSpecies species = TreeSpecies::Oak;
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
    f32 trunkHeight = 3.5f;
    f32 yawRad = 0.0f;
    std::vector<BranchInstanceData> branches;
    std::vector<BranchInstanceData> shadowBranches; // depth < 2 only for fast shadow pass
    std::vector<FoliageInstanceData> foliage;
};

/// Fast terrain-only column result (WaterMesh) produced at HIGH priority so terrain streams instantly!
struct CompletedColumnWater {
    ColumnCoord coord{};
    WaterMeshData waterMesh{};
};

/// Async decoration bundle (Grass + 3D Space-Colonization Tree skeletons) produced at lower priority
/// so heavy tree skeleton generation NEVER stalls terrain mesh loading!
struct CompletedColumnDecoration {
    ColumnCoord coord{};
    ColumnGrassResult grass{};
    std::vector<BuiltTreeData> trees;
    ColumnGroundPropResult groundProps{};
};

/// Result of a shape-aware 3D voxel raycast (supports full blocks, 0.5m slabs, and custom plants/shapes).
struct BlockHit {
    glm::ivec3 blockPos{0};
    glm::ivec3 faceNormal{0};
    BlockId block = BlockId::Air;
    glm::vec3 boxMin{0.0f};
    glm::vec3 boxMax{1.0f};
    f32 distance = 0.0f;
    const char* customName = nullptr;
};

/// Pure-CPU Pure 3D Cubic Chunk world & multi-threaded std::jthread streaming/meshing pool.
/// Zero OpenGL / SDL headers — hands CompletedChunkMesh to main thread for GPU upload.
class ChunkWorld {
public:
    explicit ChunkWorld(const ChunkWorldConfig& config = {});
    ~ChunkWorld() noexcept;

    ChunkWorld(const ChunkWorld&) = delete;
    ChunkWorld& operator=(const ChunkWorld&) = delete;
    ChunkWorld(ChunkWorld&&) = delete;
    ChunkWorld& operator=(ChunkWorld&&) = delete;

    /// Updates 3D cubic chunk streaming around `cameraPos`, prioritizing chunks in front of `cameraForward`.
    /// Appends any unloaded ChunkCoords to `outUnloaded` so the main thread can destroy GPU meshes.
    void updateStreaming(
        const glm::vec3& cameraPos,
        const glm::vec3& cameraForward,
        std::vector<ChunkCoord>& outUnloaded);

    /// Drains up to `maxCount` finished chunk meshes for main-thread GPU upload.
    [[nodiscard]] std::vector<CompletedChunkMesh> drainCompletedMeshes(std::size_t maxCount = 64U);

    /// Drains up to `maxCount` finished fast water meshes from async SurfaceColumn generation.
    [[nodiscard]] std::vector<CompletedColumnWater> drainCompletedWater(std::size_t maxCount = 48U);

    /// Drains up to `maxCount` finished async decoration bundles (Grass + 3D Trees).
    [[nodiscard]] std::vector<CompletedColumnDecoration> drainCompletedDecorations(std::size_t maxCount = 32U);

    [[nodiscard]] i32 sampleSurfaceHeight(i32 wx, i32 wz) const noexcept {
        return generator_.sampleSurfaceHeight(wx, wz);
    }

    [[nodiscard]] WaterForceSample sampleWaterForce(f32 wx, f32 wz) const {
        return generator_.sampleWaterForce(wx, wz);
    }

    [[nodiscard]] BiomeId sampleBiomeAt(f32 wx, f32 wz) const {
        return generator_.sampleBiomeAt(wx, wz);
    }

    [[nodiscard]] RavineSample sampleRavineAt(f32 wx, f32 wz) const {
        return generator_.sampleRavineAt(wx, wz);
    }

    [[nodiscard]] ScenicSpawn findScenicSpawn() const {
        return generator_.findScenicSpawn();
    }

    /// Immutable, thread-safe terrain generator (copyable for background map/LOD sampling).
    [[nodiscard]] const TerrainGenerator& terrainGenerator() const noexcept {
        return generator_;
    }

    /// Reads the voxel at integer world coordinates (wx, wy, wz) from currently loaded chunks.
    [[nodiscard]] BlockId getBlock(i32 wx, i32 wy, i32 wz) const noexcept;

    /// Reads the snow pad level [0..10] (= 0%..100%) resting on top of block (wx, wy, wz).
    [[nodiscard]] u8 getSnowLevel(i32 wx, i32 wy, i32 wz) const noexcept;

    /// Returns true if (wx, wy, wz) has an unobstructed vertical path to the open sky (not under roofs/caves).
    [[nodiscard]] bool isSkyExposed(i32 wx, i32 wy, i32 wz) const noexcept;

    /// Finds the highest loaded solid block Y in column (wx, wz) within [minY..maxY], or std::nullopt.
    [[nodiscard]] std::optional<i32> findHighestSolidY(i32 wx, i32 wz, i32 minY, i32 maxY) const noexcept;

    /// Thread-safe Copy-on-Write snow pad update on (wx, wy, wz) with level in [0..10].
    /// When `promoteFullBlockAt100` is true and a Full Block reaches level 10 with Air above,
    /// promotes it cleanly to a real `BlockId::Snow` full block at (wx, wy+1, wz) and resets pad to 0!
    bool setSnowLevel(
        i32 wx,
        i32 wy,
        i32 wz,
        u8 newLevel,
        std::vector<CompletedChunkMesh>& outImmediateMeshes,
        bool promoteFullBlockAt100 = true);

    /// Batched snow pad updates (max 1 COW clone & remesh per touched chunk -> zero hitch during snowfall!).
    void applySnowPadBatch(
        const std::vector<SavedSnowPad>& updates,
        std::vector<CompletedChunkMesh>& outImmediateMeshes,
        bool promoteFullBlockAt100 = true);

    /// Seeds persistent sparse snow pad levels (loaded from WorldStorage).
    void loadSnowPads(const std::vector<SavedSnowPad>& pads);

    /// Exports all non-zero sparse snow pads accumulated during this session + loaded saves.
    [[nodiscard]] std::vector<SavedSnowPad> exportSnowPads() const;

    /// Thread-safe Copy-on-Write voxel edit (break or place).
    /// Immediately builds fresh meshes for the edited chunk and any touched boundary neighbors
    /// into `outImmediateMeshes` for zero-latency same-frame GPU upload.
    bool setBlock(
        i32 wx,
        i32 wy,
        i32 wz,
        BlockId newId,
        std::vector<CompletedChunkMesh>& outImmediateMeshes);

    /// Visually hides (or restores) one world-space voxel in its chunk mesh WITHOUT mutating
    /// underlying voxel data so a live 3D carved Voronoi fracture mesh can render in its place.
    void setCarvedVisualBlock(
        std::optional<glm::ivec3> worldPos,
        std::vector<CompletedChunkMesh>& outImmediateMeshes);

    /// Seeds persistent sparse block edits (loaded from WorldStorage) so they apply automatically
    /// whenever their chunks generate or stream in, even far above/below the terrain surface!
    void loadBlockEdits(const std::vector<SavedBlockEdit>& edits);

    /// Exports all sparse player block edits accumulated during this session + loaded saves.
    [[nodiscard]] std::vector<SavedBlockEdit> exportBlockEdits() const;

    /// Shape-aware 3D DDA raycast returning the exact hit block & shape AABB (full block or 0.5m slab).
    [[nodiscard]] std::optional<BlockHit> raycastBlock(
        const glm::vec3& origin,
        const glm::vec3& dir,
        f32 maxDistance = 14.0f) const noexcept;

    [[nodiscard]] std::shared_ptr<RiverHydrologyCache> hydrology() const noexcept {
        return generator_.hydrology();
    }

    /// Returns the cached [minSurfaceCy, maxSurfaceCy] range for column `col`, if cached.
    [[nodiscard]] std::optional<std::pair<i32, i32>> cachedColumnSurfaceCyRange(ColumnCoord col) const noexcept {
        if (const auto it = columns_.find(col); it != columns_.end() && it->second) {
            return std::pair<i32, i32>{
                floorDiv(it->second->minSurfaceY, kChunkSize),
                floorDiv(it->second->maxSurfaceY, kChunkSize),
            };
        }
        return std::nullopt;
    }

    [[nodiscard]] std::size_t loadedChunkCount() const noexcept { return chunks_.size(); }

    /// Dynamically updates near full-detail chunk render radius (8..24 chunks) from Graphics Options.
    void setHorizontalRadius(i32 radius) noexcept {
        config_.horizontalRadius = std::clamp(radius, 8, 24);
    }

    /// Returns the cached SurfaceColumn pointer for `col`, if currently loaded.
    [[nodiscard]] std::shared_ptr<const SurfaceColumn> cachedColumn(ColumnCoord col) const noexcept {
        if (const auto it = columns_.find(col); it != columns_.end()) {
            return it->second;
        }
        return nullptr;
    }

    /// Returns all currently cached ColumnCoords so main-thread systems (e.g. trees) can stay in sync.
    [[nodiscard]] const std::unordered_map<ColumnCoord, std::shared_ptr<const SurfaceColumn>, ColumnCoordHash>&
    cachedColumns() const noexcept {
        return columns_;
    }
    [[nodiscard]] std::size_t cachedColumnCount() const noexcept { return columns_.size(); }
    [[nodiscard]] const ChunkWorldConfig& config() const noexcept { return config_; }

private:
    struct GenTask {
        ChunkCoord coord{};
        std::shared_ptr<const SurfaceColumn> column;
    };

    struct MeshTask {
        ChunkCoord coord{};
        u64 version = 0ULL;
        std::shared_ptr<const Chunk> chunk;
        ChunkNeighbors neighbors{};
        std::shared_ptr<const SurfaceColumn> column;
        std::optional<glm::ivec3> skipWorldBlock;
    };

    struct PendingMeshResult {
        ChunkCoord coord{};
        u64 version = 0ULL;
        ChunkMeshData mesh{};
    };

    struct GeneratedChunkResult {
        ChunkCoord coord{};
        std::shared_ptr<const Chunk> chunk; // nullptr if all-air sky/cave chunk
    };

    struct DecoTask {
        ColumnCoord coord{};
        std::shared_ptr<const SurfaceColumn> column;
    };

    struct GeneratedColumnResult {
        ColumnCoord coord{};
        std::shared_ptr<const SurfaceColumn> column;
        WaterMeshData waterMesh{};
    };

    void workerLoop(std::stop_token stoken);
    [[nodiscard]] bool scheduleMesh(ChunkCoord coord);

    ChunkWorldConfig config_{};
    TerrainGenerator generator_;

    // Main-thread-owned canonical world state
    std::unordered_map<ColumnCoord, std::shared_ptr<const SurfaceColumn>, ColumnCoordHash> columns_;
    std::unordered_set<ColumnCoord, ColumnCoordHash> colInFlight_;
    std::unordered_set<ColumnCoord, ColumnCoordHash> decoScheduled_;
    std::deque<CompletedColumnWater> readyWater_;
    std::unordered_map<ChunkCoord, std::shared_ptr<const Chunk>, ChunkCoordHash> chunks_;
    std::unordered_map<ChunkCoord, u64, ChunkCoordHash> chunkVersions_;
    u64 nextChunkVersion_ = 1ULL;
    std::unordered_set<ChunkCoord, ChunkCoordHash> emptyAirChunks_;
    std::unordered_set<ChunkCoord, ChunkCoordHash> genInFlight_;
    std::unordered_set<ChunkCoord, ChunkCoordHash> meshInFlight_;
    std::unordered_set<ChunkCoord, ChunkCoordHash> dirtyMeshes_;
    std::optional<glm::ivec3> carvedVisualBlock_;
    // Main-thread-only sparse persistent block & snow-pad deltas per chunk
    std::unordered_map<ChunkCoord, std::unordered_map<u16, BlockId>, ChunkCoordHash> blockEdits_;
    std::unordered_map<ChunkCoord, std::unordered_map<u16, u8>, ChunkCoordHash> snowPadEdits_;
    std::unordered_map<ColumnCoord, std::pair<i32, i32>, ColumnCoordHash> editedColCyRange_;

    // Worker queues & synchronization (strict priority: mesh > col > gen > deco)
    std::mutex queueMutex_;
    std::condition_variable_any queueCv_;
    std::deque<ColumnCoord> colQueue_;
    std::deque<GenTask> genQueue_;
    std::deque<MeshTask> meshQueue_;
    std::deque<DecoTask> decoQueue_;

    std::mutex resultMutex_;
    std::deque<GeneratedColumnResult> colResults_;
    std::deque<GeneratedChunkResult> genResults_;
    std::deque<PendingMeshResult> meshResults_;
    std::deque<CompletedColumnDecoration> decoResults_;

    std::vector<std::jthread> workers_;
};

} // namespace voxel
