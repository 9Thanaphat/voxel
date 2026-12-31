#pragma once

#include "core/Types.hpp"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <functional>

namespace voxel {

struct WaterForceSample {
    bool hasWater = false;
    bool isRiver = false;
    bool isStream = false;        // Narrow tapered mountain brook / creek (2.5-6.5m)
    bool isWaterfall = false;
    bool isPlungePool = false;    // Foaming turbulent pool at steep rapids/falls
    bool isPerchedLake = false;   // High-altitude alpine tarn lake above seaLevelY
    bool isInlandLake = false;    // Wide organic river-fed inland lake swell (80-240m) with islands
    f32 waterSurfaceY = 0.0f;
    f32 carvedBedY = 0.0f;
    f32 bankBlend = 0.0f;         // [0..1] 1 = inside carved channel/bank/valley, 0 = untouched terrain
    f32 riparianFactor = 0.0f;    // [0..1] moisture boost along riverbanks & lake shores
    f32 pointBarFactor = 0.0f;    // [0..1] sandy/pebble beach on inner meander bend of wide rivers
    f32 gorgeWallFactor = 0.0f;   // [0..1] steep exposed rock cliff wall in river gorges
    f32 channelWidth = 0.0f;      // Effective channel width (m) when in/near a river or brook
    f32 depth = 0.0f;
    f32 foam = 0.0f;              // [0..1] whitewater foam intensity on rapids, waterfalls & shores
    glm::vec3 flowVelocity{0.0f}; // m/s (XZ current + negative Y plunge on steep rapids)
    f32 dischargeQ = 0.0f;        // m^3/s
    f32 hydraulicPowerKw = 0.0f;  // kW
    WaterPoolType poolType = WaterPoolType::FreshWater;
};

/// Pure-CPU, lock-free, O(1) Continuous Domain-Warped Analytical River & Lake Engine.
/// Replaces grid-based D8 flow routing with 100% continuous C2 meandering river contours:
///   - Main Continental Rivers (18-52m wide, 48-68m coastal deltas, ZERO 45/90-deg PCB lines!)
///   - Organic River-Fed Inland Lake Swells (80-240m wide with natural wooded islands!)
///   - Smoothly Tapered Tributary Streams & Mountain Brooks (2.5-10m, ZERO blunt headwater stubs!)
///   - Valley-Coupled Terrain Carving (floodplain U-valleys in lowlands, steep River Gorges in mountains!)
///   - Grid-Free Glacial Alpine Tarns in high mountain basins!
class RiverHydrologyCache {
public:
    using HeightEvalFn = std::function<f32(f32 wx, f32 wz)>;
    using ContEvalFn = std::function<f32(f32 wx, f32 wz)>;

    RiverHydrologyCache(
        f32 seaLevelY,
        HeightEvalFn heightEval,
        i32 worldSeed = 1337,
        ContEvalFn contEval = nullptr);

    /// Fast O(1) analytical evaluation when caller already computed `cont` and `rawTerrainY` (zero redundant noise!).
    [[nodiscard]] WaterForceSample sampleWaterWithCont(
        f32 wx,
        f32 wz,
        f32 rawTerrainY,
        f32 cont) const noexcept;

    /// Convenience overload (evaluates `cont` via callback if needed).
    [[nodiscard]] WaterForceSample sampleWater(f32 wx, f32 wz, f32 rawTerrainY) const;

    [[nodiscard]] f32 seaLevelY() const noexcept { return seaLevelY_; }

private:
    f32 seaLevelY_ = 0.0f;
    u64 seed_ = 1337ULL;
    HeightEvalFn heightEval_;
    ContEvalFn contEval_;
};

} // namespace voxel
