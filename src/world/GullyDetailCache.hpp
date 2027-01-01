#pragma once

#include "core/Types.hpp"
#include "world/ContinentSim.hpp"

#include <cstddef>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace voxel {

struct GullyTileKey {
    u32 continentSeed = 0U;
    i32 tx = 0;
    i32 tz = 0;

    [[nodiscard]] constexpr bool operator==(const GullyTileKey&) const noexcept = default;
};

struct GullyTileKeyHash {
    [[nodiscard]] std::size_t operator()(const GullyTileKey& k) const noexcept {
        u64 h = static_cast<u64>(k.continentSeed) * 2654435761ULL;
        h ^= static_cast<u64>(static_cast<u32>(k.tx)) * 73856093ULL;
        h ^= static_cast<u64>(static_cast<u32>(k.tz)) * 83492791ULL;
        h ^= (h >> 33U);
        h *= 0xFF51AFD7ED558CCDULL;
        return static_cast<std::size_t>(h ^ (h >> 33U));
    }
};

struct GullyDetailTile {
    static constexpr std::size_t kCoreCells = 28U;
    static constexpr std::size_t kPadCells = 4U;
    static constexpr std::size_t kGridN = kCoreCells + 2U * kPadCells; // 36 x 36 @ 8m = 288m padded
    static constexpr f32 kCellMeters = 8.0f;
    static constexpr f32 kCoreMeters = static_cast<f32>(kCoreCells) * kCellMeters; // 224m

    std::vector<f32> deltaY; // High-pass eroded gully incision residual (m)
    u64 lastUseStamp = 0ULL;
};

/// Thread-safe LRU cache of 8m-resolution fine-scale fluvial gully erosion tiles.
/// Runs a miniature Braun & Willett stream-power pass per tile and extracts only the high-pass
/// dendritic gully residual so mountain flanks gain crisp sub-cell ravines with zero tile seams.
class GullyDetailCache {
public:
    static constexpr std::size_t kMaxCachedTiles = 64U;

    GullyDetailCache() = default;

    /// Returns smooth fine-scale gully offset (m) at continent-local `(lx, lz)`.
    [[nodiscard]] f32 sampleGullyDelta(
        const SimulatedContinent& continent,
        f32 lx,
        f32 lz) const;

private:
    [[nodiscard]] std::shared_ptr<const GullyDetailTile> getOrBuildTile(
        const SimulatedContinent& continent,
        i32 tx,
        i32 tz) const;

    mutable std::mutex mutex_;
    mutable std::unordered_map<GullyTileKey, std::shared_ptr<const GullyDetailTile>, GullyTileKeyHash> tiles_;
};

} // namespace voxel
