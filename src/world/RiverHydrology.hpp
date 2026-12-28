#pragma once

#include "core/Types.hpp"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <array>
#include <functional>
#include <memory>
#include <shared_mutex>
#include <unordered_map>
#include <vector>

namespace voxel {

inline constexpr i32 kRiverRegionSize = 512; // 512m x 512m macro hydrology region
inline constexpr i32 kRiverGridStep = 8;     // 8m coarse D8 hydrology cell
inline constexpr i32 kRiverSpatialCell = 32; // 32m spatial hash cell inside region (16x16)
inline constexpr i32 kRiverSpatialDim = kRiverRegionSize / kRiverSpatialCell;

struct RiverSegment {
    glm::vec3 start{0.0f};
    glm::vec3 end{0.0f};
    f32 width = 4.0f;
    f32 depth = 1.4f;
    f32 dischargeQ = 4.0f;       // m^3/s
    f32 speedMs = 2.0f;          // m/s
    f32 hydraulicPowerKw = 5.0f; // kW
    bool isWaterfall = false;
};

struct WaterForceSample {
    bool hasWater = false;
    bool isRiver = false;
    bool isWaterfall = false;
    bool isPerchedLake = false;   // High-altitude alpine tarn lake above seaLevelY!
    f32 waterSurfaceY = 0.0f;
    f32 carvedBedY = 0.0f;
    f32 bankBlend = 0.0f;         // [0..1] 1 = inside carved channel/bank/valley, 0 = untouched terrain
    f32 riparianFactor = 0.0f;    // [0..1] moisture boost along riverbanks & lake shores
    f32 depth = 0.0f;
    f32 foam = 0.0f;              // [0..1] whitewater foam intensity on rapids & waterfalls
    glm::vec3 flowVelocity{0.0f}; // m/s (XZ current + negative Y plunge on waterfalls)
    f32 dischargeQ = 0.0f;        // m^3/s
    f32 hydraulicPowerKw = 0.0f;  // kW
};

/// Immutable precomputed D8 hydrology + river spline network + perched alpine lakes for one 512m x 512m macro region.
struct RiverRegion {
    RegionCoord coord{};
    f32 seaLevelY = 0.0f;
    std::vector<RiverSegment> segments;
    std::array<std::vector<u32>, static_cast<std::size_t>(kRiverSpatialDim * kRiverSpatialDim)> spatialBins{};

    // 64x64 coarse grid of perched highland tarn lake surface elevations (-1e6f = no perched lake)
    static constexpr i32 kLakeGridDim = kRiverRegionSize / kRiverGridStep;
    std::vector<f32> perchedLakeSurfaceY;

    /// O(1) spatial query for river channel carving, broad U-shaped valley shaping, water height, and hydraulic force.
    [[nodiscard]] WaterForceSample sampleRiverAt(f32 wx, f32 wz, f32 rawTerrainY) const noexcept;

    /// O(1) query for perched highland alpine tarn lakes at unwarped world coordinates (wx, wz).
    [[nodiscard]] f32 samplePerchedLakeY(f32 wx, f32 wz) const noexcept;
};

/// Pure-CPU thread-safe cache of 512m x 512m Priority-Flood D8 hydrology regions.
class RiverHydrologyCache {
public:
    using HeightEvalFn = std::function<f32(f32 wx, f32 wz)>;

    RiverHydrologyCache(f32 seaLevelY, HeightEvalFn heightEval);

    [[nodiscard]] std::shared_ptr<const RiverRegion> getOrBuildRegion(RegionCoord coord);

    /// Samples both rivers (from cached D8 hydrology) and ocean (below seaLevelY) at (wx, wz).
    [[nodiscard]] WaterForceSample sampleWater(f32 wx, f32 wz, f32 rawTerrainY);

    [[nodiscard]] f32 seaLevelY() const noexcept { return seaLevelY_; }

private:
    [[nodiscard]] std::shared_ptr<const RiverRegion> buildRegion(RegionCoord coord) const;

    f32 seaLevelY_ = 0.0f;
    HeightEvalFn heightEval_;
    mutable std::shared_mutex mutex_;
    std::unordered_map<RegionCoord, std::shared_ptr<const RiverRegion>, RegionCoordHash> regions_;
};

} // namespace voxel
