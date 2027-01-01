#include "world/GullyDetailCache.hpp"

#include "world/ErosionGrid.hpp"

#include <algorithm>
#include <cmath>

namespace voxel {

namespace {

[[nodiscard]] std::shared_ptr<const GullyDetailTile> buildGullyTile(
    const SimulatedContinent& continent,
    i32 tx,
    i32 tz) {
    constexpr std::size_t N = GullyDetailTile::kGridN;
    constexpr std::size_t kPad = GullyDetailTile::kPadCells;
    constexpr f32 kCell = GullyDetailTile::kCellMeters;
    constexpr f32 kCoreM = GullyDetailTile::kCoreMeters;
    constexpr std::size_t len = N * N;

    const f32 tileOriginX = static_cast<f32>(tx) * kCoreM - static_cast<f32>(kPad) * kCell;
    const f32 tileOriginZ = static_cast<f32>(tz) * kCoreM - static_cast<f32>(kPad) * kCell;
    const u32 tileSeed = erosionHashU32(tx, tz, continent.seed() ^ 0x60117U);

    std::vector<f32> h0(len, 0.0f);
    std::vector<u8> fixed(len, 0U);
    std::vector<f32> erod(len, 0.65f);
    f32 maxRelief = 0.0f;

    for (std::size_t z = 0U; z < N; ++z) {
        for (std::size_t x = 0U; x < N; ++x) {
            const std::size_t i = z * N + x;
            const f32 lx = tileOriginX + (static_cast<f32>(x) + 0.5f) * kCell;
            const f32 lz = tileOriginZ + (static_cast<f32>(z) + 0.5f) * kCell;
            const f32 baseG = continent.groundAtLocal(lx, lz).ground;
            const f32 hard = continent.sampleHardnessLocal(lx, lz);
            const f32 jit = erosionFbm2D(lx * 0.032f, lz * 0.032f, 2, tileSeed) * 0.55f;
            h0[i] = baseG + jit;
            erod[i] = 0.24f * std::exp2((0.5f - hard) * 1.4f);
            maxRelief = std::max(maxRelief, baseG - continent.seaLevelY());
            if (x == 0U || z == 0U || x + 1U == N || z + 1U == N || baseG <= continent.seaLevelY() + 1.0f) {
                fixed[i] = 1U;
            }
        }
    }

    auto tile = std::make_shared<GullyDetailTile>();
    tile->deltaY.assign(len, 0.0f);
    if (maxRelief < 8.0f) {
        return tile; // Ocean or flat coastal plain needs zero hillside gullies
    }

    std::vector<f32> h = h0;
    std::vector<f32> area(len, 1.0f);
    const std::vector<f32> alpha(len, 0.055f);

    // 7 fast Braun & Willett implicit stream-power steps at 8m scale carve realistic dendritic flank rills!
    for (u32 step = 0U; step < 7U; ++step) {
        const PriorityFloodResult fl = priorityFlood(h, N, fixed, 1e-4f);
        h = fl.filled;
        const ReceiversResult rr = computeReceiversD8(h, N, fixed, true, tileSeed ^ step);
        std::fill(area.begin(), area.end(), 1.0f);
        for (auto it = fl.order.rbegin(); it != fl.order.rend(); ++it) {
            const std::size_t c = static_cast<std::size_t>(*it);
            const std::size_t r = static_cast<std::size_t>(rr.recv[c]);
            if (r != c) {
                area[r] += area[c];
            }
        }
        for (const u32 cU : fl.order) {
            const std::size_t c = static_cast<std::size_t>(cU);
            if (fixed[c] != 0U) continue;
            const std::size_t r = static_cast<std::size_t>(rr.recv[c]);
            if (r == c) continue;
            const f32 k = erod[c] * std::pow(area[c], 0.44f) / rr.dist[c];
            h[c] = (h[c] + k * h[r]) / (1.0f + k);
        }
        diffuseImplicit(h, N, fixed, alpha);
    }

    // Extract pure high-pass gully residual so low-frequency continent elevation stays untouched!
    const std::vector<f32> smooth = boxBlur2Pass(h, N, 2U);
    for (std::size_t z = 0U; z < N; ++z) {
        for (std::size_t x = 0U; x < N; ++x) {
            const std::size_t i = z * N + x;
            const f32 edgeX = std::min(static_cast<f32>(x), static_cast<f32>(N - 1U - x));
            const f32 edgeZ = std::min(static_cast<f32>(z), static_cast<f32>(N - 1U - z));
            const f32 padFade = erosionSmoothstep(0.0f, static_cast<f32>(kPad), std::min(edgeX, edgeZ));
            const f32 resid = (h[i] - smooth[i]) * 0.85f;
            tile->deltaY[i] = std::clamp(resid, -4.5f, 2.8f) * padFade;
        }
    }
    return tile;
}

} // namespace

std::shared_ptr<const GullyDetailTile> GullyDetailCache::getOrBuildTile(
    const SimulatedContinent& continent,
    i32 tx,
    i32 tz) const {
    const GullyTileKey key{continent.seed(), tx, tz};
    {
        std::scoped_lock lock(mutex_);
        if (const auto it = tiles_.find(key); it != tiles_.end()) {
            return it->second;
        }
    }
    std::shared_ptr<const GullyDetailTile> built = buildGullyTile(continent, tx, tz);
    {
        std::scoped_lock lock(mutex_);
        if (const auto it = tiles_.find(key); it != tiles_.end()) {
            return it->second;
        }
        if (tiles_.size() >= kMaxCachedTiles) {
            // Evict deterministic first entry when cache fills (tiles are pure functions of key)
            tiles_.erase(tiles_.begin());
        }
        tiles_.emplace(key, built);
    }
    return built;
}

f32 GullyDetailCache::sampleGullyDelta(
    const SimulatedContinent& continent,
    f32 lx,
    f32 lz) const {
    constexpr f32 kCoreM = GullyDetailTile::kCoreMeters;
    constexpr f32 kCell = GullyDetailTile::kCellMeters;
    constexpr f32 kPadF = static_cast<f32>(GullyDetailTile::kPadCells);

    const i32 tx = static_cast<i32>(std::floor(lx / kCoreM));
    const i32 tz = static_cast<i32>(std::floor(lz / kCoreM));
    const auto tile = getOrBuildTile(continent, tx, tz);

    const f32 localX = lx - static_cast<f32>(tx) * kCoreM;
    const f32 localZ = lz - static_cast<f32>(tz) * kCoreM;
    const f32 gx = localX / kCell + kPadF - 0.5f;
    const f32 gz = localZ / kCell + kPadF - 0.5f;
    return sampleGridBilinear(tile->deltaY, GullyDetailTile::kGridN, gx, gz);
}

} // namespace voxel
