#include "world/RiverHydrology.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <queue>

namespace voxel {

namespace {

constexpr i32 kPadMeters = 256; // +256m border overlap (512m shared watershed) so rivers & lakes connect seamlessly!
constexpr i32 kPadCells = kPadMeters / kRiverGridStep;
constexpr i32 kCoreCells = kRiverRegionSize / kRiverGridStep;
constexpr i32 kGridDim = kCoreCells + kPadCells * 2; // 128 x 128 coarse cells
constexpr i32 kGridTotal = kGridDim * kGridDim;

constexpr std::array<std::pair<i32, i32>, 8> kD8Offsets{{
    { 1,  0}, { 1,  1}, { 0,  1}, {-1,  1},
    {-1,  0}, {-1, -1}, { 0, -1}, { 1, -1},
}};
constexpr std::array<f32, 8> kD8Dist{{
    1.0f, 1.41421356f, 1.0f, 1.41421356f,
    1.0f, 1.41421356f, 1.0f, 1.41421356f,
}};

[[nodiscard]] inline f32 smoothstep01(f32 t) noexcept {
    const f32 c = std::clamp(t, 0.0f, 1.0f);
    return c * c * (3.0f - 2.0f * c);
}

[[nodiscard]] inline u64 hash2D(i32 x, i32 z, u64 seed) noexcept {
    u64 h = seed ^ (static_cast<u64>(static_cast<u32>(x)) * 0xBF58476D1CE4E5B9ULL)
                 ^ (static_cast<u64>(static_cast<u32>(z)) * 0x94D049BB133111EBULL);
    h = (h ^ (h >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    h = (h ^ (h >> 27U)) * 0x94D049BB133111EBULL;
    return h ^ (h >> 31U);
}

[[nodiscard]] inline f32 smoothNoise2D(f32 x, f32 z, u64 seed) noexcept {
    const i32 xi = static_cast<i32>(std::floor(x));
    const i32 zi = static_cast<i32>(std::floor(z));
    const f32 fx = x - static_cast<f32>(xi);
    const f32 fz = z - static_cast<f32>(zi);
    const f32 ux = fx * fx * (3.0f - 2.0f * fx);
    const f32 uz = fz * fz * (3.0f - 2.0f * fz);
    auto sample = [seed](i32 ix, i32 iz) noexcept -> f32 {
        return (static_cast<f32>(hash2D(ix, iz, seed) & 0xFFFFFFU) / static_cast<f32>(0x800000U)) - 1.0f;
    };
    const f32 a = sample(xi, zi);
    const f32 b = sample(xi + 1, zi);
    const f32 c = sample(xi, zi + 1);
    const f32 d = sample(xi + 1, zi + 1);
    const f32 ab = a + (b - a) * ux;
    const f32 cd = c + (d - c) * ux;
    return ab + (cd - ab) * uz;
}

/// Continuous 2D organic meander domain-warp that bends straight 45/90-deg D8 river paths
/// into sweeping, natural winding rivers with 100% C0 continuity across region & chunk seams!
inline void applyRiverMeanderWarp(f32 wx, f32 wz, f32& outX, f32& outZ) noexcept {
    const f32 ox1 = smoothNoise2D(wx * 0.011f, wz * 0.011f, 0x243F6A8885A308D3ULL);
    const f32 oz1 = smoothNoise2D(wx * 0.011f + 37.2f, wz * 0.011f - 19.7f, 0x13198A2E03707344ULL);
    const f32 ox2 = smoothNoise2D(wx * 0.026f, wz * 0.026f, 0xA4093822299F31D0ULL);
    const f32 oz2 = smoothNoise2D(wx * 0.026f - 14.5f, wz * 0.026f + 29.1f, 0x082EFA98EC4E6C89ULL);
    outX = wx + ox1 * 10.5f + ox2 * 3.2f;
    outZ = wz + oz1 * 10.5f + oz2 * 3.2f;
}

} // namespace

WaterForceSample RiverRegion::sampleRiverAt(f32 wx, f32 wz, f32 rawTerrainY) const noexcept {
    WaterForceSample out{};
    // Query using meander-warped coordinates so straight D8 segments curve organically!
    const f32 localX = wx - static_cast<f32>(coord.x * kRiverRegionSize);
    const f32 localZ = wz - static_cast<f32>(coord.z * kRiverRegionSize);
    const i32 bx = std::clamp(static_cast<i32>(std::floor(localX / static_cast<f32>(kRiverSpatialCell))),
                              0, kRiverSpatialDim - 1);
    const i32 bz = std::clamp(static_cast<i32>(std::floor(localZ / static_cast<f32>(kRiverSpatialCell))),
                              0, kRiverSpatialDim - 1);

    const auto& bin = spatialBins[static_cast<std::size_t>(bx + bz * kRiverSpatialDim)];
    if (bin.empty()) {
        return out;
    }

    f32 bestNormDist = 1e9f;
    f32 bestDist = 1e9f;
    f32 bestHalfW = 2.0f;
    f32 bestBankMargin = 3.5f;
    f32 bestValleyMargin = 0.0f;

    // Smooth inverse-distance blend across nearby segments eliminates straight Voronoi seams at D8 joints!
    f32 weightSum = 0.0f;
    f32 surfYSum = 0.0f;
    f32 depthSum = 0.0f;
    f32 dischargeSum = 0.0f;
    f32 powerSum = 0.0f;
    f32 speedSum = 0.0f;
    glm::vec3 flowSum{0.0f};
    bool anyWaterfall = false;

    const f32 oceanSurfaceY = seaLevelY + 0.35f;

    for (const u32 segIdx : bin) {
        const RiverSegment& seg = segments[segIdx];
        const f32 abx = seg.end.x - seg.start.x;
        const f32 abz = seg.end.z - seg.start.z;
        const f32 abLenSq = abx * abx + abz * abz;
        const f32 apx = wx - seg.start.x;
        const f32 apz = wz - seg.start.z;
        const f32 t = (abLenSq > 1e-5f)
            ? std::clamp((apx * abx + apz * abz) / abLenSq, 0.0f, 1.0f)
            : 0.0f;
        const f32 cx = seg.start.x + abx * t;
        const f32 cz = seg.start.z + abz * t;
        const f32 d = std::hypot(wx - cx, wz - cz);
        const f32 halfW = std::max(seg.width * 0.5f, 1.2f);
        const f32 bankMargin = std::clamp(halfW * 1.15f, 3.5f, 8.5f);
        // Broad U-shaped floodplain valley envelope around major rivers (eliminates narrow ditch look!)
        const f32 valleyScale = smoothstep01((seg.dischargeQ - 8.0f) / 30.0f);
        const f32 valleyMargin = valleyScale * std::clamp(halfW * 3.6f, 16.0f, 38.0f);
        const f32 influenceR = halfW + bankMargin + valleyMargin + 4.5f;
        if (d > influenceR) {
            continue;
        }
        const f32 normD = d / halfW;
        if (normD < bestNormDist) {
            bestNormDist = normD;
            bestDist = d;
            bestHalfW = halfW;
            bestBankMargin = bankMargin;
            bestValleyMargin = valleyMargin;
        }

        // Smooth weighting for hydraulic & surface elevation fields
        const f32 falloff = 1.0f - smoothstep01(d / influenceR);
        const f32 w = (falloff * falloff) / (normD * normD + 0.08f);
        const f32 segSurfY = std::max(oceanSurfaceY, seg.start.y + (seg.end.y - seg.start.y) * t);

        glm::vec3 dir = seg.end - seg.start;
        const f32 dirLen = std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
        if (dirLen > 1e-4f) {
            dir /= dirLen;
        } else {
            dir = glm::vec3{1.0f, 0.0f, 0.0f};
        }

        weightSum += w;
        surfYSum += segSurfY * w;
        depthSum += seg.depth * w;
        dischargeSum += seg.dischargeQ * w;
        powerSum += seg.hydraulicPowerKw * w;
        speedSum += seg.speedMs * w;
        flowSum += (dir * seg.speedMs) * w;
        if (seg.isWaterfall && normD <= 1.15f) {
            anyWaterfall = true;
        }
    }

    if (weightSum <= 1e-6f) {
        return out;
    }

    const f32 invW = 1.0f / weightSum;
    const f32 surfY = std::max(oceanSurfaceY, surfYSum * invW);
    const f32 blendedDepth = depthSum * invW;
    const f32 blendedQ = dischargeSum * invW;
    const f32 blendedPower = powerSum * invW;
    const f32 blendedSpeed = speedSum * invW;
    const glm::vec3 blendedFlow = flowSum * invW;

    // Riparian moisture halo around rivers (makes grass lush green along river valleys!)
    out.riparianFactor = 1.0f - smoothstep01((bestDist - bestHalfW) / (bestBankMargin + bestValleyMargin * 0.45f + 5.0f));

    const f32 outerValleyDist = bestHalfW + bestBankMargin + bestValleyMargin;
    if (bestDist < outerValleyDist) {
        const f32 u = bestDist / std::max(bestHalfW, 0.5f);
        if (u <= 1.0f) {
            // Inside river channel: smooth U-shaped carved bed well below waterSurfaceY (prevents voxel tops poking through!)
            const f32 bedProfile = 1.0f - u * u;
            const f32 targetBedY = surfY - std::max(0.75f, blendedDepth * (0.55f + 0.45f * bedProfile));
            out.carvedBedY = std::min(rawTerrainY, targetBedY);
            out.bankBlend = (out.carvedBedY < rawTerrainY - 0.02f) ? 1.0f : 0.0f;
            out.hasWater = true;
            out.isRiver = true;
            out.isWaterfall = anyWaterfall;
            out.waterSurfaceY = surfY;
            out.depth = std::max(0.25f, surfY - out.carvedBedY);

            // Parabolic cross-channel velocity profile: fastest in center, slower near banks
            const f32 centerFactor = 0.55f + 0.45f * (1.0f - u * u);
            out.flowVelocity = blendedFlow * centerFactor;
            if (anyWaterfall) {
                out.flowVelocity.y = std::min(out.flowVelocity.y, -5.5f);
            }
            out.dischargeQ = blendedQ;
            out.hydraulicPowerKw = blendedPower;
            const f32 speedFoam = std::clamp((blendedSpeed - 2.6f) / 4.5f, 0.0f, 0.85f);
            const f32 bankFoam = smoothstep01((u - 0.78f) / 0.22f) * 0.35f;
            out.foam = anyWaterfall
                ? 0.95f
                : std::clamp(std::max(speedFoam, bankFoam), 0.0f, 1.0f);
        } else if (bestDist < bestHalfW + bestBankMargin) {
            // Smooth riverbank slope transitioning from water edge up to natural floodplain terrace.
            const f32 bt = smoothstep01((bestDist - bestHalfW) / bestBankMargin);
            const f32 edgeBedY = surfY + 0.28f;
            const f32 valleyShoulderY = (bestValleyMargin > 1.0f)
                ? std::min(rawTerrainY, surfY + 2.4f + std::max(0.0f, rawTerrainY - (surfY + 2.4f)) * 0.28f)
                : rawTerrainY;
            const f32 bankTargetY = edgeBedY + (valleyShoulderY - edgeBedY) * bt;
            out.carvedBedY = std::min(rawTerrainY, bankTargetY);
            out.bankBlend = (out.carvedBedY < rawTerrainY - 0.05f) ? (1.0f - bt * 0.65f) : 0.0f;
        } else if (bestValleyMargin > 1.0f) {
            // Broad U-shaped macro river valley smoothly blending floodplain terrace into hillsides!
            const f32 vt = smoothstep01((bestDist - (bestHalfW + bestBankMargin)) / bestValleyMargin);
            const f32 valleyShoulderY = std::min(rawTerrainY, surfY + 2.4f + std::max(0.0f, rawTerrainY - (surfY + 2.4f)) * 0.28f);
            const f32 valleyTargetY = valleyShoulderY + (rawTerrainY - valleyShoulderY) * vt;
            out.carvedBedY = std::min(rawTerrainY, valleyTargetY);
            out.bankBlend = (out.carvedBedY < rawTerrainY - 0.08f) ? ((1.0f - vt) * 0.35f) : 0.0f;
        }
    }

    return out;
}

f32 RiverRegion::samplePerchedLakeY(f32 wx, f32 wz) const noexcept {
    if (perchedLakeSurfaceY.empty()) {
        return -1e6f;
    }
    const f32 localX = wx - static_cast<f32>(coord.x * kRiverRegionSize);
    const f32 localZ = wz - static_cast<f32>(coord.z * kRiverRegionSize);
    const i32 gx = std::clamp(static_cast<i32>(std::floor(localX / static_cast<f32>(kRiverGridStep))),
                              0, kLakeGridDim - 1);
    const i32 gz = std::clamp(static_cast<i32>(std::floor(localZ / static_cast<f32>(kRiverGridStep))),
                              0, kLakeGridDim - 1);
    return perchedLakeSurfaceY[static_cast<std::size_t>(gx + gz * kLakeGridDim)];
}

RiverHydrologyCache::RiverHydrologyCache(f32 seaLevelY, HeightEvalFn heightEval)
    : seaLevelY_(seaLevelY),
      heightEval_(std::move(heightEval)) {}

std::shared_ptr<const RiverRegion> RiverHydrologyCache::getOrBuildRegion(RegionCoord coord) {
    {
        std::shared_lock lock(mutex_);
        if (const auto it = regions_.find(coord); it != regions_.end()) {
            return it->second;
        }
    }
    auto built = buildRegion(coord);
    {
        std::unique_lock lock(mutex_);
        // Prevent unbounded RAM growth when flying far across the world
        if (regions_.size() > 36U) {
            for (auto it = regions_.begin(); it != regions_.end();) {
                if (std::abs(it->first.x - coord.x) > 3 || std::abs(it->first.z - coord.z) > 3) {
                    it = regions_.erase(it);
                } else {
                    ++it;
                }
            }
        }
        auto [it, inserted] = regions_.emplace(coord, std::move(built));
        return it->second;
    }
}

WaterForceSample RiverHydrologyCache::sampleWater(f32 wx, f32 wz, f32 rawTerrainY) {
    // Apply smooth 2D meander domain-warp before region lookup so rivers wind organically
    // with zero seams across chunk or 512m region boundaries!
    f32 qwx = wx;
    f32 qwz = wz;
    applyRiverMeanderWarp(wx, wz, qwx, qwz);

    const RegionCoord rc{
        floorDiv(static_cast<i32>(std::floor(qwx)), kRiverRegionSize),
        floorDiv(static_cast<i32>(std::floor(qwz)), kRiverRegionSize),
    };
    const auto region = getOrBuildRegion(rc);
    WaterForceSample sample = region->sampleRiverAt(qwx, qwz, rawTerrainY);

    // Check perched highland / alpine tarn lakes at unwarped (wx, wz).
    // Strictly test rawTerrainY (NOT river-carved effBedY!) so the lake shoreline ALWAYS follows
    // the organic 1m terrain contour and NEVER snaps along an 8m hydrology grid cell edge!
    const RegionCoord rawRc{
        floorDiv(static_cast<i32>(std::floor(wx)), kRiverRegionSize),
        floorDiv(static_cast<i32>(std::floor(wz)), kRiverRegionSize),
    };
    const auto rawRegion = (rawRc == rc) ? region : getOrBuildRegion(rawRc);
    const f32 perchedY = rawRegion->samplePerchedLakeY(wx, wz);
    const f32 effBedY = (sample.bankBlend > 0.01f) ? sample.carvedBedY : rawTerrainY;
    if (perchedY > seaLevelY_ + 16.0f && rawTerrainY < perchedY - 0.15f) {
        if (!sample.hasWater || perchedY > sample.waterSurfaceY) {
            sample.hasWater = true;
            sample.isPerchedLake = true;
            sample.waterSurfaceY = perchedY;
            sample.depth = std::max(0.20f, perchedY - effBedY);
            sample.riparianFactor = std::max(sample.riparianFactor, 0.85f);
            if (!sample.isRiver) {
                sample.flowVelocity = glm::vec3{0.18f, 0.0f, 0.12f};
                sample.dischargeQ = 0.0f;
                sample.hydraulicPowerKw = 0.0f;
                sample.foam = (sample.depth < 0.70f) ? (1.0f - sample.depth / 0.70f) * 0.35f : 0.0f;
            }
        }
    }

    // Check sea-level ocean / lowland lakes below seaLevelY (takes over where river empties into sea/lake!)
    const f32 oceanSurfaceY = seaLevelY_ + 0.35f;
    if (effBedY < oceanSurfaceY - 0.10f) {
        if (!sample.hasWater || sample.waterSurfaceY <= oceanSurfaceY) {
            sample.hasWater = true;
            sample.waterSurfaceY = oceanSurfaceY;
            sample.depth = std::max(0.15f, oceanSurfaceY - effBedY);
            if (!sample.isRiver) {
                // Gentle coastal water drift
                sample.flowVelocity = glm::vec3{0.35f, 0.0f, 0.18f};
                sample.dischargeQ = 0.0f;
                sample.hydraulicPowerKw = 0.0f;
                sample.foam = (sample.depth < 0.85f) ? (1.0f - sample.depth / 0.85f) * 0.45f : 0.0f;
            }
        }
    }
    return sample;
}

std::shared_ptr<const RiverRegion> RiverHydrologyCache::buildRegion(RegionCoord coord) const {
    auto region = std::make_shared<RiverRegion>();
    region->coord = coord;
    region->seaLevelY = seaLevelY_;

    const f32 originX = static_cast<f32>(coord.x * kRiverRegionSize - kPadMeters);
    const f32 originZ = static_cast<f32>(coord.z * kRiverRegionSize - kPadMeters);

    auto cellIdx = [](i32 x, i32 z) noexcept -> std::size_t {
        return static_cast<std::size_t>(x + z * kGridDim);
    };

    // 1. Sample macro terrain height on 96x96 (8m spacing) grid
    std::vector<f32> rawH(static_cast<std::size_t>(kGridTotal), 0.0f);
    for (i32 z = 0; z < kGridDim; ++z) {
        for (i32 x = 0; x < kGridDim; ++x) {
            const f32 wx = originX + (static_cast<f32>(x) + 0.5f) * static_cast<f32>(kRiverGridStep);
            const f32 wz = originZ + (static_cast<f32>(z) + 0.5f) * static_cast<f32>(kRiverGridStep);
            rawH[cellIdx(x, z)] = heightEval_(wx, wz);
        }
    }

    // 2. Priority-Flood depression filling (Barnes 2014) -> guarantees every cell drains downhill to sea/border!
    struct FloodNode {
        f32 elev = 0.0f;
        i32 x = 0;
        i32 z = 0;
        bool operator>(const FloodNode& o) const noexcept { return elev > o.elev; }
    };
    std::priority_queue<FloodNode, std::vector<FloodNode>, std::greater<FloodNode>> pq;
    std::vector<f32> filledH = rawH;
    std::vector<u8> visited(static_cast<std::size_t>(kGridTotal), 0U);

    for (i32 z = 0; z < kGridDim; ++z) {
        for (i32 x = 0; x < kGridDim; ++x) {
            const std::size_t idx = cellIdx(x, z);
            const bool isBorder = (x == 0 || z == 0 || x == kGridDim - 1 || z == kGridDim - 1);
            const bool isOcean = (rawH[idx] <= seaLevelY_);
            if (isBorder || isOcean) {
                visited[idx] = 1U;
                pq.push(FloodNode{filledH[idx], x, z});
            }
        }
    }

    constexpr f32 kEpsSlope = 0.015f;
    while (!pq.empty()) {
        const FloodNode cur = pq.top();
        pq.pop();
        for (const auto [dx, dz] : kD8Offsets) {
            const i32 nx = cur.x + dx;
            const i32 nz = cur.z + dz;
            if (nx < 0 || nz < 0 || nx >= kGridDim || nz >= kGridDim) {
                continue;
            }
            const std::size_t nIdx = cellIdx(nx, nz);
            if (visited[nIdx] != 0U) {
                continue;
            }
            visited[nIdx] = 1U;
            if (filledH[nIdx] <= cur.elev + kEpsSlope) {
                filledH[nIdx] = cur.elev + kEpsSlope;
            }
            pq.push(FloodNode{filledH[nIdx], nx, nz});
        }
    }

    // 2b. Extract genuine Perched Highland / Alpine Tarn Lakes from enclosed natural mountain bowls!
    //     Connected depressions above seaLevelY + 26m with depth >= 2.6m and area >= 6 cells (~384 m^2)
    //     that do NOT touch the outer grid border become elevated alpine tarn lakes.
    region->perchedLakeSurfaceY.assign(
        static_cast<std::size_t>(RiverRegion::kLakeGridDim * RiverRegion::kLakeGridDim),
        -1e6f);
    std::vector<f32> cellLakeY(static_cast<std::size_t>(kGridTotal), -1e6f);
    {
        std::vector<u8> lakeVis(static_cast<std::size_t>(kGridTotal), 0U);
        std::vector<i32> basinCells;
        basinCells.reserve(128);
        for (i32 z = 1; z < kGridDim - 1; ++z) {
            for (i32 x = 1; x < kGridDim - 1; ++x) {
                const std::size_t idx = cellIdx(x, z);
                if (lakeVis[idx] != 0U) {
                    continue;
                }
                const f32 dep = filledH[idx] - rawH[idx];
                if (rawH[idx] <= seaLevelY_ + 26.0f || dep < 2.6f) {
                    continue;
                }
                // Flood-fill this connected highland basin
                basinCells.clear();
                std::queue<i32> q;
                const i32 startId = x + z * kGridDim;
                lakeVis[idx] = 1U;
                q.push(startId);
                f32 minRimY = filledH[idx];
                bool touchesOuterBorder = false;
                while (!q.empty()) {
                    const i32 cur = q.front();
                    q.pop();
                    basinCells.push_back(cur);
                    minRimY = std::min(minRimY, filledH[static_cast<std::size_t>(cur)]);
                    const i32 cx = cur % kGridDim;
                    const i32 cz = cur / kGridDim;
                    if (cx <= 1 || cz <= 1 || cx >= kGridDim - 2 || cz >= kGridDim - 2) {
                        touchesOuterBorder = true;
                    }
                    for (const auto [dx, dz] : kD8Offsets) {
                        const i32 nx = cx + dx;
                        const i32 nz = cz + dz;
                        if (nx <= 0 || nz <= 0 || nx >= kGridDim - 1 || nz >= kGridDim - 1) {
                            continue;
                        }
                        const std::size_t nIdx = cellIdx(nx, nz);
                        if (lakeVis[nIdx] != 0U) {
                            continue;
                        }
                        if (rawH[nIdx] > seaLevelY_ + 22.0f && (filledH[nIdx] - rawH[nIdx]) >= 1.4f) {
                            lakeVis[nIdx] = 1U;
                            q.push(nx + nz * kGridDim);
                        }
                    }
                }
                if (!touchesOuterBorder && basinCells.size() >= 6U) {
                    const f32 lakeSurfY = minRimY - 0.45f;
                    for (const i32 cell : basinCells) {
                        cellLakeY[static_cast<std::size_t>(cell)] = lakeSurfY;
                        const i32 cx = (cell % kGridDim) - kPadCells;
                        const i32 cz = (cell / kGridDim) - kPadCells;
                        // Write into 3x3 halo of core grid cells so rawTerrainY smoothly clips the shoreline
                        for (i32 oz = -1; oz <= 1; ++oz) {
                            for (i32 ox = -1; ox <= 1; ++ox) {
                                const i32 lx = cx + ox;
                                const i32 lz = cz + oz;
                                if (lx >= 0 && lz >= 0 &&
                                    lx < RiverRegion::kLakeGridDim && lz < RiverRegion::kLakeGridDim) {
                                    f32& slot = region->perchedLakeSurfaceY[static_cast<std::size_t>(
                                        lx + lz * RiverRegion::kLakeGridDim)];
                                    slot = std::max(slot, lakeSurfY);
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // 3. D8 steepest-descent flow direction & topological Flow Accumulation (Q)
    std::vector<i8> flowDir(static_cast<std::size_t>(kGridTotal), -1);
    std::vector<u16> inDegree(static_cast<std::size_t>(kGridTotal), 0U);
    for (i32 z = 1; z < kGridDim - 1; ++z) {
        for (i32 x = 1; x < kGridDim - 1; ++x) {
            const std::size_t idx = cellIdx(x, z);
            if (rawH[idx] <= seaLevelY_) {
                continue;
            }
            f32 bestSlope = 0.0f;
            i8 bestDir = -1;
            for (i8 d = 0; d < 8; ++d) {
                const auto [dx, dz] = kD8Offsets[static_cast<std::size_t>(d)];
                const std::size_t nIdx = cellIdx(x + dx, z + dz);
                const f32 slope = (filledH[idx] - filledH[nIdx]) / kD8Dist[static_cast<std::size_t>(d)];
                if (slope > bestSlope) {
                    bestSlope = slope;
                    bestDir = d;
                }
            }
            flowDir[idx] = bestDir;
            if (bestDir >= 0) {
                const auto [dx, dz] = kD8Offsets[static_cast<std::size_t>(bestDir)];
                ++inDegree[cellIdx(x + dx, z + dz)];
            }
        }
    }

    // 3b. Compute strictly monotonic downhill nodeWaterY over the D8 graph in topological order
    //     so adjacent segments share exact C0 water height and river mouths meet oceanSurfaceY seamlessly!
    const f32 oceanSurfaceY = seaLevelY_ + 0.35f;
    std::vector<f32> nodeWaterY(static_cast<std::size_t>(kGridTotal), oceanSurfaceY);
    for (i32 i = 0; i < kGridTotal; ++i) {
        const std::size_t u = static_cast<std::size_t>(i);
        if (rawH[u] <= seaLevelY_) {
            nodeWaterY[u] = oceanSurfaceY;
        } else if (cellLakeY[u] > seaLevelY_) {
            // Sync river outlet elevation seamlessly with the perched alpine lake surface!
            nodeWaterY[u] = cellLakeY[u];
        } else {
            nodeWaterY[u] = std::max(oceanSurfaceY, std::min(rawH[u], filledH[u]) - 0.85f);
        }
    }

    std::vector<f32> accum(static_cast<std::size_t>(kGridTotal), 1.0f);
    std::queue<i32> topo;
    for (i32 i = 0; i < kGridTotal; ++i) {
        if (inDegree[static_cast<std::size_t>(i)] == 0U) {
            topo.push(i);
        }
    }
    while (!topo.empty()) {
        const i32 cur = topo.front();
        topo.pop();
        const i8 d = flowDir[static_cast<std::size_t>(cur)];
        if (d < 0) {
            continue;
        }
        const i32 cx = cur % kGridDim;
        const i32 cz = cur / kGridDim;
        const auto [dx, dz] = kD8Offsets[static_cast<std::size_t>(d)];
        const i32 next = (cx + dx) + (cz + dz) * kGridDim;
        accum[static_cast<std::size_t>(next)] += accum[static_cast<std::size_t>(cur)];
        nodeWaterY[static_cast<std::size_t>(next)] = std::min(
            nodeWaterY[static_cast<std::size_t>(next)],
            nodeWaterY[static_cast<std::size_t>(cur)]);
        if (--inDegree[static_cast<std::size_t>(next)] == 0U) {
            topo.push(next);
        }
    }

    // 4. Extract major river & primary tributary segments where upstream catchment >= threshold
    //    (High threshold avoids cluttered parallel ditches across broad flat plains!)
    constexpr f32 kMinAccum = 82.0f; // ~5,250 m^2 catchment -> only genuine major rivers & main tributaries!
    const f32 regMinX = static_cast<f32>(coord.x * kRiverRegionSize);
    const f32 regMinZ = static_cast<f32>(coord.z * kRiverRegionSize);

    for (i32 z = 1; z < kGridDim - 1; ++z) {
        for (i32 x = 1; x < kGridDim - 1; ++x) {
            const std::size_t idx = cellIdx(x, z);
            const f32 acc = accum[idx];
            const i8 d = flowDir[idx];
            if (acc < kMinAccum || d < 0) {
                continue;
            }
            const auto [dx, dz] = kD8Offsets[static_cast<std::size_t>(d)];
            const i32 nx = x + dx;
            const i32 nz = z + dz;
            const std::size_t nIdx = cellIdx(nx, nz);

            const f32 sx = originX + (static_cast<f32>(x) + 0.5f) * static_cast<f32>(kRiverGridStep);
            const f32 sz = originZ + (static_cast<f32>(z) + 0.5f) * static_cast<f32>(kRiverGridStep);
            const f32 ex = originX + (static_cast<f32>(nx) + 0.5f) * static_cast<f32>(kRiverGridStep);
            const f32 ez = originZ + (static_cast<f32>(nz) + 0.5f) * static_cast<f32>(kRiverGridStep);

            // Monotonic shared node water elevation (zero step at segment joints or river mouth!)
            const f32 y0 = nodeWaterY[idx];
            const f32 y1 = nodeWaterY[nIdx];

            const f32 runLen = kD8Dist[static_cast<std::size_t>(d)] * static_cast<f32>(kRiverGridStep);
            const f32 dropY = std::max(0.0f, y0 - y1);
            const f32 slope = dropY / std::max(runLen, 1.0f);

            // Physical hydraulic scaling from drainage area -> discharge Q, width, depth, velocity, power
            const f32 effAcc = std::max(1.0f, acc - kMinAccum * 0.65f);
            const f32 dischargeQ = std::clamp(0.42f * std::pow(effAcc, 0.80f), 2.2f, 180.0f);
            const f32 width = std::clamp(2.8f + 1.30f * std::pow(dischargeQ, 0.42f), 4.0f, 18.0f);
            const f32 depth = std::clamp(0.95f + 0.36f * std::pow(dischargeQ, 0.32f), 1.1f, 4.4f);
            const bool isWaterfall = (dropY >= 2.2f);

            // Manning-style open-channel flow speed (m/s)
            const f32 manningSpeed = 2.4f * std::pow(depth, 0.66f) * std::sqrt(std::max(slope, 0.012f));
            const f32 speedMs = std::clamp(isWaterfall ? (manningSpeed + 3.8f) : manningSpeed, 1.1f, 13.5f);
            // Hydraulic power P = rho * g * Q * dH (in kW, rho=1000 kg/m^3, g=9.81 -> 9.81 * Q * dH_eff)
            const f32 effectiveHead = std::max(dropY, 0.15f + 0.05f * speedMs * speedMs);
            const f32 powerKw = 9.81f * dischargeQ * effectiveHead * 0.22f;

            // Keep only segments whose full valley influence overlaps this 512m x 512m region
            const f32 halfW = std::max(width * 0.5f, 1.2f);
            const f32 bankMargin = std::clamp(halfW * 1.15f, 3.5f, 8.5f);
            const f32 valleyScale = smoothstep01((dischargeQ - 8.0f) / 30.0f);
            const f32 valleyMargin = valleyScale * std::clamp(halfW * 3.6f, 16.0f, 38.0f);
            const f32 pad = halfW + bankMargin + valleyMargin + 6.0f;
            const f32 segMinX = std::min(sx, ex) - pad;
            const f32 segMaxX = std::max(sx, ex) + pad;
            const f32 segMinZ = std::min(sz, ez) - pad;
            const f32 segMaxZ = std::max(sz, ez) + pad;
            if (segMaxX < regMinX || segMinX > regMinX + static_cast<f32>(kRiverRegionSize) ||
                segMaxZ < regMinZ || segMinZ > regMinZ + static_cast<f32>(kRiverRegionSize)) {
                continue;
            }

            const u32 segId = static_cast<u32>(region->segments.size());
            region->segments.push_back(RiverSegment{
                glm::vec3{sx, y0, sz},
                glm::vec3{ex, y1, ez},
                width,
                depth,
                dischargeQ,
                speedMs,
                powerKw,
                isWaterfall,
            });

            const i32 bx0 = std::clamp(static_cast<i32>(std::floor((segMinX - regMinX) / static_cast<f32>(kRiverSpatialCell))), 0, kRiverSpatialDim - 1);
            const i32 bx1 = std::clamp(static_cast<i32>(std::floor((segMaxX - regMinX) / static_cast<f32>(kRiverSpatialCell))), 0, kRiverSpatialDim - 1);
            const i32 bz0 = std::clamp(static_cast<i32>(std::floor((segMinZ - regMinZ) / static_cast<f32>(kRiverSpatialCell))), 0, kRiverSpatialDim - 1);
            const i32 bz1 = std::clamp(static_cast<i32>(std::floor((segMaxZ - regMinZ) / static_cast<f32>(kRiverSpatialCell))), 0, kRiverSpatialDim - 1);
            for (i32 bz = bz0; bz <= bz1; ++bz) {
                for (i32 bx = bx0; bx <= bx1; ++bx) {
                    region->spatialBins[static_cast<std::size_t>(bx + bz * kRiverSpatialDim)].push_back(segId);
                }
            }
        }
    }

    return region;
}

} // namespace voxel
