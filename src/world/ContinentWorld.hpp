#pragma once

#include "core/Types.hpp"
#include "world/ContinentSim.hpp"
#include "world/GullyDetailCache.hpp"
#include "world/RiverHydrology.hpp"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <condition_variable>
#include <cstddef>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

namespace voxel {

struct ContinentCellKey {
    i32 cx = 0;
    i32 cz = 0;

    [[nodiscard]] constexpr bool operator==(const ContinentCellKey&) const noexcept = default;
};

struct ContinentCellKeyHash {
    [[nodiscard]] std::size_t operator()(const ContinentCellKey& k) const noexcept {
        u64 h = static_cast<u64>(static_cast<u32>(k.cx)) * 73856093ULL ^
                static_cast<u64>(static_cast<u32>(k.cz)) * 83492791ULL;
        h ^= (h >> 33U);
        h *= 0xFF51AFD7ED558CCDULL;
        return static_cast<std::size_t>(h ^ (h >> 33U));
    }
};

/// Complete evaluated terrain, hydrology, biome & landform state at world `(wx, wz)`.
struct ContinentColumnSample {
    f32 macroGroundY = 0.0f;     // Smooth continent ground + landform BEFORE river carving (ideal for surf/ravines)
    f32 finalGroundY = 0.0f;     // Final terrain surface height AFTER river carving, lake bed & gully detail
    f32 coastSignedM = -100.0f;  // > 0 inland distance (m), < 0 offshore ocean distance (m)
    f32 contProxy = -0.35f;      // Normalized continentalness [-0.8..+0.8] for legacy biome/ravine compatibility
    f32 hardness = 0.5f;
    f32 volcanic = 0.0f;
    f32 glaciation = 0.0f;
    f32 temp01 = 0.5f;
    f32 moist01 = 0.5f;
    f32 forest01 = 0.4f;
    f32 weirdness = 0.0f;
    BiomeId primaryBiome = BiomeId::Ocean;
    BiomeId secondaryBiome = BiomeId::Ocean;
    f32 ecotoneBlend01 = 0.0f;   // 0.0 = pure primary interior, up to 0.5 = exact ecotone border
    f32 scorchFactor01 = 0.0f;   // 0.0 = healthy flora, 1.0 = scorched volcanic core
    f32 geothermal01 = 0.0f;     // 0.0..1.0 volcanic foothill / caldera hot-spring affinity
    LandformKind primaryLandform = LandformKind::Standard;
    f32 chalkWeight = 0.0f;
    f32 canyonWeight = 0.0f;
    f32 duneWeight = 0.0f;
    f32 karstWeight = 0.0f;
    f32 peatWeight = 0.0f;
    f32 volcanicWeight = 0.0f;
    WaterForceSample water{};
};

/// Infinite Seamless Connected-Continent World Manager with Overlapping Padded Erosion Tiles.
/// Each 16.384 km core tile is simulated on a 24.576 km padded domain (4.096 km overlap apron on all 4 sides)
/// driven by continuous world-space tectonic plates and climate belts, then C1-blended across tile seams.
/// Landmasses span continuously across tiles (real Earth-like connected continents, land bridges, inland seas & oceans!).
class ContinentWorld {
public:
    static constexpr std::size_t kContinentCoreCells = 128U;
    static constexpr std::size_t kContinentPadCells = 32U;
    static constexpr std::size_t kContinentGridN = kContinentCoreCells + 2U * kContinentPadCells; // 192
    static constexpr f32 kContinentCellM = 128.0f;
    static constexpr f32 kContinentCoreM = static_cast<f32>(kContinentCoreCells) * kContinentCellM; // 16,384m core
    static constexpr f32 kContinentPadM = static_cast<f32>(kContinentPadCells) * kContinentCellM;   // 4,096m overlap
    static constexpr f32 kContinentSizeM = static_cast<f32>(kContinentGridN) * kContinentCellM;     // 24,576m padded
    static constexpr f32 kContinentSpacingM = kContinentCoreM;                                      // Zero gap!
    static constexpr f32 kSeamBlendM = 1536.0f;                                                     // Smooth C1 seam weld
    static constexpr std::size_t kMaxCachedContinents = 16U;

    explicit ContinentWorld(i32 worldSeed, f32 seaLevelY = 0.0f);

    /// Pre-warms and returns the spawn continent `(0, 0)` (with optional Loading Screen progress callback).
    [[nodiscard]] std::shared_ptr<const SimulatedContinent> ensureSpawnContinent(
        const SimulatedContinent::ProgressFn& progress = nullptr) const;

    /// Returns the immutable simulated continent for brick-grid cell `(cx, cz)` (thread-safe & deduplicated).
    [[nodiscard]] std::shared_ptr<const SimulatedContinent> getContinent(
        i32 cx,
        i32 cz,
        const SimulatedContinent::ProgressFn& progress = nullptr) const;

    /// Resolves which brick-grid continent cell owns world coordinate `(wx, wz)`.
    [[nodiscard]] static ContinentCellKey worldToContinentCell(f32 wx, f32 wz) noexcept;
    [[nodiscard]] static glm::vec2 continentOriginWorld(i32 cx, i32 cz) noexcept;

    /// Evaluates full physical terrain, double-surface lakes, strictly-downhill rivers,
    /// 8m fine gullies, and specialized landforms at world `(wx, wz)`.
    [[nodiscard]] ContinentColumnSample sampleColumn(
        f32 wx,
        f32 wz,
        bool includeGullyDetail = true) const;

    /// Fast height-only macro query (skips gully detail) for distant LOD & World Map.
    [[nodiscard]] f32 sampleFastMacroHeight(f32 wx, f32 wz) const;

    [[nodiscard]] i32 worldSeed() const noexcept { return worldSeed_; }
    [[nodiscard]] f32 seaLevelY() const noexcept { return seaLevelY_; }

private:
    struct CacheEntry {
        std::shared_ptr<const SimulatedContinent> continent;
        u64 lastUsed = 0ULL;
    };

    i32 worldSeed_ = 1337;
    f32 seaLevelY_ = 0.0f;

    mutable std::mutex cacheMutex_;
    mutable std::condition_variable buildCv_;
    mutable std::unordered_map<ContinentCellKey, CacheEntry, ContinentCellKeyHash> cache_;
    mutable std::unordered_set<ContinentCellKey, ContinentCellKeyHash> inFlight_;
    mutable u64 accessCounter_ = 0ULL;
    GullyDetailCache gullyCache_{};
};

} // namespace voxel
