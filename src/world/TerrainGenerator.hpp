#pragma once

#include "core/Types.hpp"
#include "world/Chunk.hpp"
#include "world/ContinentWorld.hpp"
#include "world/RavineSystem.hpp"
#include "world/RiverHydrology.hpp"
#include "world/SurfaceColumn.hpp"

#include <glm/vec3.hpp>

#include <memory>
#include <vector>

namespace voxel {

struct TerrainConfig {
    i32 seed = 1337;
    i32 seaLevelY = 0;
    f32 mountainScale = 375.0f; // Colossal 320-420m+ alpine spines & eroded mountain massifs across expanded 4-6km biomes
    bool flatLand = false;      // Pure flat grassland sandbox (y = 0 grass, dirt/subsoil/stone layers, no rivers/trees)
};

struct ScenicSpawn {
    glm::vec3 cameraPos{8.5f, 34.0f, 8.5f};
    f32 yawDeg = -45.0f;
    f32 pitchDeg = -12.0f;
};

struct LodSample {
    i32 surfaceY = 0;
    glm::vec3 topColor{0.48f, 0.72f, 0.30f};
    glm::vec3 sideColor{0.44f, 0.30f, 0.19f};
    f32 forestDensity = 0.0f;
    f32 temperature = 0.5f;
    f32 waterSurfaceY = 0.0f;
    f32 waterDepth = 0.0f;
    f32 waterFoam = 0.0f;
    BiomeId biome = BiomeId::Meadow;
    WaterPoolType waterPoolType = WaterPoolType::FreshWater;
    u8 isWater = 0U;
    u8 canGrowTree = 0U;
};

struct TerrainNoiseCache;

/// Pure-CPU deterministic 3D Cubic Chunk terrain generator (thread-safe, immutable cached noise).
class TerrainGenerator {
public:
    explicit TerrainGenerator(
        const TerrainConfig& config = {},
        std::shared_ptr<RiverHydrologyCache> sharedHydrology = nullptr,
        std::shared_ptr<ContinentWorld> sharedContinents = nullptr);
    ~TerrainGenerator() noexcept;

    TerrainGenerator(const TerrainGenerator&) = default;
    TerrainGenerator& operator=(const TerrainGenerator&) = default;
    TerrainGenerator(TerrainGenerator&&) noexcept = default;
    TerrainGenerator& operator=(TerrainGenerator&&) noexcept = default;

    /// Pre-simulates the spawn continent `(0, 0)` with optional loading-screen progress callback.
    void prewarmSpawnContinent(const SimulatedContinent::ProgressFn& progress = nullptr) const;

    [[nodiscard]] SurfaceColumn generateSurfaceColumn(ColumnCoord coord) const;

    /// Generates one 16x16x16 cubic chunk at any vertical `coord.y` with bounded 3D overhangs,
    /// folded geological strata, discoverable cliff cave mouths, boulders, and fallen mossy logs.
    /// Returns nullptr if the cubic chunk is 100% air (zero RAM allocated for sky chunks!).
    [[nodiscard]] std::shared_ptr<const Chunk> generateCubicChunk(
        ChunkCoord coord,
        const SurfaceColumn& column) const;

    /// Samples a grid of `(gridCount x gridCount)` points spaced by `stepBlocks` for distant LOD meshing.
    void sampleLodGrid(
        i32 originWx,
        i32 originWz,
        i32 stepBlocks,
        i32 gridCount,
        std::vector<LodSample>& outSamples) const;

    [[nodiscard]] i32 sampleSurfaceHeight(i32 wx, i32 wz) const noexcept;
    [[nodiscard]] WaterForceSample sampleWaterForce(f32 wx, f32 wz) const;
    [[nodiscard]] RavineSample sampleRavineAt(f32 wx, f32 wz) const;
    [[nodiscard]] BiomeId sampleBiomeAt(f32 wx, f32 wz) const;

    /// Deterministically scans for a breathtaking spawn spot on a walkable meadow/valley near water
    /// oriented toward a towering eroded mountain massif.
    [[nodiscard]] ScenicSpawn findScenicSpawn() const;

    [[nodiscard]] std::shared_ptr<RiverHydrologyCache> hydrology() const noexcept { return hydrology_; }
    [[nodiscard]] std::shared_ptr<ContinentWorld> continentWorld() const noexcept { return continents_; }
    [[nodiscard]] const TerrainConfig& config() const noexcept { return config_; }

private:
    TerrainConfig config_{};
    std::shared_ptr<const TerrainNoiseCache> noise_;
    std::shared_ptr<ContinentWorld> continents_;
    std::shared_ptr<RiverHydrologyCache> hydrology_;
    RavineEvaluator ravines_{};
};

} // namespace voxel
