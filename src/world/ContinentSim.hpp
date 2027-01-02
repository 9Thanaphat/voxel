#pragma once

#include "core/Types.hpp"
#include "world/ContinentBiomeRecipe.hpp"

#include <glm/vec2.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <vector>

namespace voxel {

/// One straight piece of a meandering river channel in continent-local block coordinates [0 .. size].
/// Strictly monotonic downhill: `sa >= sb >= seaLevelY`.
struct RiverSegment {
    f32 ax = 0.0f;
    f32 az = 0.0f;
    f32 bx = 0.0f;
    f32 bz = 0.0f;
    f32 sa = 0.0f; // Water surface Y at upstream end
    f32 sb = 0.0f; // Water surface Y at downstream end (<= sa)
    f32 wa = 2.0f; // Channel width (m) at upstream end
    f32 wb = 2.0f; // Channel width (m) at downstream end
    f32 da = 1.0f; // Center channel depth (m) at upstream end
    f32 db = 1.0f; // Center channel depth (m) at downstream end
    f32 fa = 0.0f; // Floodplain reach beyond bank (m) at upstream end
    f32 fb = 0.0f; // Floodplain reach beyond bank (m) at downstream end
    f32 flowKm2 = 0.5f;
};

struct RiverHit {
    f32 dist = 0.0f;        // Distance from channel centerline (m)
    f32 width = 2.0f;       // Channel width (m)
    f32 bank = 4.0f;        // Bank/floodplain blend width outside channel (m)
    f32 surfaceY = 0.0f;    // Strictly downhill water surface Y
    f32 depth = 1.0f;       // Centerline channel depth below surfaceY (m)
    f32 flowKm2 = 0.5f;     // Upstream rain-fed catchment (km^2)
    f32 slope = 0.0f;       // Channel surface gradient (drop/length)
    glm::vec2 flowDirXZ{1.0f, 0.0f}; // Downstream unit tangent
};

/// One biome region placed on a continent's Power Diagram.
struct ContinentRegion {
    u32 id = 0U;
    std::size_t recipeIndex = 0U;
    glm::vec2 siteLocal{0.0f}; // Site position in continent-local blocks [0 .. size]
    f32 powerWeight = 0.0f;    // Aurenhammer power-diagram additive weight
};

struct RegionBlend {
    static constexpr std::size_t kMaxEntries = 4U;
    std::array<u16, kMaxEntries> regionIdx{};
    std::array<f32, kMaxEntries> weight{};
    std::size_t count = 0U;

    [[nodiscard]] f32 weightOf(u16 idx) const noexcept {
        for (std::size_t i = 0U; i < count; ++i) {
            if (regionIdx[i] == idx) {
                return weight[i];
            }
        }
        return 0.0f;
    }
};

struct DoubleGroundSample {
    f32 ground = 0.0f; // Dry land surface (higher of bed & shore near lakes -> zero sagging rims!)
    f32 bed = 0.0f;    // True underlying bed height
    f32 shore = std::numeric_limits<f32>::quiet_NaN(); // Shore-crossing surface near lakes (NaN away from lakes)
};

struct ContinentBuildStats {
    std::size_t gridN = 0U;
    f32 cellBlocks = 32.0f;
    f32 maxHeightY = 0.0f;
    f32 landFraction = 0.0f;
    std::size_t lakeCellCount = 0U;
    std::size_t riverSegmentCount = 0U;
    f32 largestCatchmentKm2 = 0.0f;
};

struct PlanetaryClimateSample {
    f32 plateCont = 0.0f;    // Continuous continentalness (> 0 = connected continent land, < 0 = ocean/sea)
    f32 uplift01 = 0.0f;     // World-space tectonic mountain chain intensity [0..1]
    f32 reliefScale = 1.0f;  // Local peak scale (0.08 plains .. 1.0 colossal alpine massifs)
    f32 hardness = 0.5f;     // Rock hardness [0..1]
    f32 glaciation = 0.0f;   // Glacial U-valley / cirque intensity [0..1]
    f32 rawTemp01 = 0.5f;    // Macro planetary temperature [0..1] (smooth ~22km bands)
    f32 rawMoist01 = 0.5f;   // Macro planetary moisture [0..1] (smooth ~18km bands)
    f32 weirdness = 0.0f;    // Organic variation [-1..1] (AutumnForest / FlowerValley / Fjords)
    f32 precipMm = 1100.0f;  // Annual precipitation (mm/yr)
};

/// Pure-math deterministic world-space planetary plates, tectonic belts, and climate fields.
/// 100% continuous across all tiles -> connected Earth-like continents & coherent climate zones!
[[nodiscard]] PlanetaryClimateSample samplePlanetaryField(f32 wx, f32 wz, u32 worldSeed) noexcept;

struct ContinentBuildConfig {
    u32 seed = 1337U;
    u32 worldSeed = 1337U;
    i32 cellX = 0; // Seamless continent tile coordinate X
    i32 cellZ = 0; // Seamless continent tile coordinate Z
    f32 originWorldX = -12288.0f; // Padded simulation origin (coreOrigin - padCells * cellBlocks)
    f32 originWorldZ = -12288.0f;
    std::size_t gridN = 192U;     // 128 core + 32 pad on each side = 192
    std::size_t padCells = 32U;   // 32 * 128m = 4,096m overlap apron on every side!
    f32 cellBlocks = 128.0f;
    f32 seaLevelY = 0.0f;
    bool isSpawnContinent = false;
};

/// Immutable, thread-safe simulated continent (Pure CPU, zero OpenGL/SDL headers).
/// Built once in ~0.25-0.7s, then queried lock-free in O(1) by all chunk & map workers!
class SimulatedContinent {
public:
    static constexpr f32 kRiverFadeMeters = 12.0f;
    static constexpr std::size_t kLakeRimRings = 2U;

    using ProgressFn = std::function<void(const char* stage, const char* detail, f32 frac01)>;

    [[nodiscard]] static std::shared_ptr<const SimulatedContinent> build(
        const ContinentBuildConfig& cfg,
        const ProgressFn& progress = nullptr);

    [[nodiscard]] f32 sizeBlocks() const noexcept { return static_cast<f32>(n_) * cell_; }
    [[nodiscard]] f32 originWorldX() const noexcept { return originX_; }
    [[nodiscard]] f32 originWorldZ() const noexcept { return originZ_; }
    [[nodiscard]] f32 seaLevelY() const noexcept { return sea_; }
    [[nodiscard]] f32 oceanSurfaceY() const noexcept { return sea_ + 0.35f; }
    [[nodiscard]] std::size_t gridN() const noexcept { return n_; }
    [[nodiscard]] std::size_t padCells() const noexcept { return padCells_; }
    [[nodiscard]] f32 cellBlocks() const noexcept { return cell_; }
    [[nodiscard]] u32 seed() const noexcept { return seed_; }
    [[nodiscard]] u32 worldSeed() const noexcept { return worldSeed_; }
    [[nodiscard]] glm::vec2 focusWorldXZ() const noexcept { return glm::vec2{originX_ + focusLocal_.x, originZ_ + focusLocal_.y}; }
    [[nodiscard]] const ContinentBuildStats& stats() const noexcept { return stats_; }

    /// Evaluates smooth warped Power Diagram region blend weights at continent-local (lx, lz).
    [[nodiscard]] RegionBlend blendRegionsLocal(f32 lx, f32 lz) const noexcept;
    [[nodiscard]] u16 primaryRegionLocal(f32 lx, f32 lz) const noexcept;

    /// Double-Surface Catmull-Rom bicubic ground interpolation `(ground, bed, shore)` at fractional cell `(gx, gz)`.
    [[nodiscard]] DoubleGroundSample groundAtGrid(f32 gx, f32 gz) const noexcept;
    [[nodiscard]] DoubleGroundSample groundAtLocal(f32 lx, f32 lz) const noexcept;

    /// O(1) CSR spatial query for the nearest meandering river segment within channel + bank + fade.
    [[nodiscard]] std::optional<RiverHit> nearestRiverLocal(f32 lx, f32 lz) const noexcept;

    /// Smoothly sampled fields at continent-local block coordinates `(lx, lz)`.
    [[nodiscard]] f32 sampleLakeSurfaceLocal(f32 lx, f32 lz) const noexcept;
    [[nodiscard]] f32 sampleLakeDistLocal(f32 lx, f32 lz) const noexcept;
    [[nodiscard]] f32 sampleLakeZoneLocal(f32 lx, f32 lz) const noexcept;
    [[nodiscard]] f32 sampleCoastSignedLocal(f32 lx, f32 lz) const noexcept; // >0 land, <0 ocean
    [[nodiscard]] f32 sampleRiverDistLocal(f32 lx, f32 lz) const noexcept;
    [[nodiscard]] f32 sampleHardnessLocal(f32 lx, f32 lz) const noexcept;
    [[nodiscard]] f32 sampleVolcanicLocal(f32 lx, f32 lz) const noexcept;
    [[nodiscard]] f32 sampleGlaciationLocal(f32 lx, f32 lz) const noexcept;
    [[nodiscard]] f32 samplePrecipMmLocal(f32 lx, f32 lz) const noexcept;
    [[nodiscard]] f32 sampleFlowKm2Local(f32 lx, f32 lz) const noexcept;
    [[nodiscard]] f32 sampleLandformWeightLocal(LandformKind lf, f32 lx, f32 lz) const noexcept;
    [[nodiscard]] bool isOceanCell(std::size_t idx) const noexcept { return idx < ocean_.size() && ocean_[idx] != 0U; }

    [[nodiscard]] const std::vector<ContinentRegion>& regions() const noexcept { return regions_; }
    [[nodiscard]] const std::vector<RiverSegment>& riverSegments() const noexcept { return segs_; }
    [[nodiscard]] const std::vector<f32>& heightGrid() const noexcept { return height_; }
    [[nodiscard]] const std::vector<f32>& lakeGrid() const noexcept { return lake_; }
    [[nodiscard]] const std::vector<u8>& oceanGrid() const noexcept { return ocean_; }
    [[nodiscard]] const std::vector<u8>& riverGrid() const noexcept { return river_; }

private:
    u32 seed_ = 1337U;
    u32 worldSeed_ = 1337U;
    std::size_t n_ = 192U;
    std::size_t padCells_ = 32U;
    f32 cell_ = 128.0f;
    f32 sea_ = 0.0f;
    f32 originX_ = 0.0f;
    f32 originZ_ = 0.0f;
    f32 blendBandMeters_ = 440.0f;
    glm::vec2 focusLocal_{3072.0f, 3072.0f};
    ContinentBuildStats stats_{};

    std::vector<ContinentRegion> regions_;
    std::vector<u16> owner_;
    std::vector<f32> lowland_;
    std::vector<f32> height_;
    std::vector<f32> shore_;
    std::vector<f32> lake_;
    std::vector<f32> lakeZone_;
    std::vector<u8> ocean_;
    std::vector<u8> river_;
    std::vector<f32> flowKm2_;
    std::vector<f32> hardness_;
    std::vector<f32> volcanic_;
    std::vector<f32> glaciation_;
    std::vector<f32> precipMm_;
    std::vector<f32> slope_;
    std::vector<f32> coastDist_;
    std::vector<f32> coastSigned_;
    std::vector<f32> riverDist_;
    std::vector<f32> lakeDist_;
    std::array<std::vector<f32>, kLandformKindCount> landformW_{};

    std::vector<RiverSegment> segs_;
    std::vector<u32> segStart_;
    std::vector<u32> segItems_;
};

/// Channel bank blend width (m) outside a river of width `w`.
[[nodiscard]] inline f32 riverBankWidth(f32 widthM) noexcept {
    return std::clamp(3.0f + widthM * 0.48f, 3.5f, 18.0f);
}

} // namespace voxel
