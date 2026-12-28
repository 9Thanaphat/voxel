#include "world/WindSystem.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace voxel {

namespace {

constexpr f32 kDegToRad = 3.14159265358979323846f / 180.0f;

[[nodiscard]] inline f32 smoothstepF(f32 e0, f32 e1, f32 x) noexcept {
    if (std::abs(e1 - e0) < 1e-6f) {
        return (x >= e1) ? 1.0f : 0.0f;
    }
    const f32 t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

[[nodiscard]] inline f32 wrap360(f32 deg) noexcept {
    f32 r = std::fmod(deg, 360.0f);
    if (r < 0.0f) {
        r += 360.0f;
    }
    return r;
}

} // namespace

WindSystem::WindSystem(const WindConfig& config) noexcept
    : config_(config) {}

const char* WindSystem::compassNameFromBearing(f32 bearingDeg) noexcept {
    static constexpr std::array<const char*, 8> kNames{{
        "N", "NE", "E", "SE", "S", "SW", "W", "NW",
    }};
    const f32 w = wrap360(bearingDeg);
    const std::size_t idx = static_cast<std::size_t>(std::floor((w + 22.5f) / 45.0f)) & 7U;
    return kNames[idx];
}

WindSample WindSystem::sampleAt(
    const glm::vec3& worldPos,
    f32 timeSec,
    const HeightQueryFn& heightFn,
    const SolidQueryFn& solidFn) const {
    WindSample out{};

    // 1. Macro prevailing wind bearing (slow natural weather drift) & multi-wave gust speed
    //    Convention: bearing 0 deg = North (-Z), 90 deg = East (+X), 180 deg = South (+Z), 270 deg = West (-X)
    const f32 driftDeg =
        std::sin(timeSec * 0.011f) * config_.bearingDriftAmpDeg +
        std::sin(timeSec * 0.027f + 1.4f) * (config_.bearingDriftAmpDeg * 0.35f);
    const f32 fromBearing = wrap360(config_.baseBearingFromDeg + driftDeg);
    const f32 fromRad = fromBearing * kDegToRad;

    // Upwind vector points TOWARD where wind comes FROM; flow vector points DOWNWIND (where wind blows TO)
    const glm::vec2 upwindXZ{std::sin(fromRad), -std::cos(fromRad)};
    const glm::vec2 flowXZ{-upwindXZ.x, -upwindXZ.y};

    const f32 gustWave =
        std::sin(timeSec * 0.19f + worldPos.x * 0.0025f + worldPos.z * 0.0018f) * 0.58f +
        std::sin(timeSec * 0.47f - worldPos.x * 0.0040f + worldPos.z * 0.0032f) * 0.42f;
    const f32 weatherSurge = 0.5f + 0.5f * std::sin(timeSec * 0.031f + 0.8f);
    const f32 globalSpeed = std::max(
        1.2f,
        config_.baseSpeedMs + weatherSurge * 3.2f + gustWave * config_.gustAmpMs);

    out.fromBearingDeg = fromBearing;
    out.compassFrom = compassNameFromBearing(fromBearing);
    out.globalFlowDirXZ = flowXZ;
    out.globalSpeedMs = globalSpeed;

    // 2. Upwind Terrain Horizon Ray-March (Leeward Mountain Wind-Shadow!)
    //    8 exponential samples upwind from 12m out to 480m (~2-3 microseconds total!)
    f32 terrainShelter = 0.0f;
    f32 localGroundY = worldPos.y;
    if (heightFn) {
        localGroundY = heightFn(worldPos.x, worldPos.z);
        static constexpr std::array<f32, 8> kDists{{12.0f, 26.0f, 48.0f, 85.0f, 140.0f, 220.0f, 330.0f, 480.0f}};
        f32 maxBlockSlope = -1.0f;
        const f32 refY = worldPos.y + 1.5f;

        for (const f32 d : kDists) {
            const f32 sx = worldPos.x + upwindXZ.x * d;
            const f32 sz = worldPos.z + upwindXZ.y * d;
            const f32 sh = heightFn(sx, sz);
            // Closer mountains shelter more strongly than distant hills
            const f32 distWeight = 1.0f - (d / 480.0f) * 0.42f;
            const f32 blockSlope = ((sh - refY) / d) * distWeight;
            if (blockSlope > maxBlockSlope) {
                maxBlockSlope = blockSlope;
            }
        }
        // Smooth leeward wind-shadow: slope <= 0.04 -> open, slope >= 0.42 -> 86% wind blocked!
        terrainShelter = smoothstepF(0.04f, 0.42f, maxBlockSlope) * 0.86f;
    }

    // 3. Local 3D Voxel Shelter (Caves, Cliff Overhangs, Boulders, Walls)
    f32 voxelShelter = 0.0f;
    bool inCave = false;
    if (solidFn) {
        const i32 ix = static_cast<i32>(std::floor(worldPos.x));
        const i32 iy = static_cast<i32>(std::floor(worldPos.y));
        const i32 iz = static_cast<i32>(std::floor(worldPos.z));

        // Check overhead ceiling (+2m .. +10m) for caves & overhangs
        bool overheadBlocked = false;
        for (i32 dy = 2; dy <= 10; dy += 2) {
            if (solidFn(ix, iy + dy, iz)) {
                overheadBlocked = true;
                break;
            }
        }
        // Check immediate upwind solid blocks (2m, 5m, 9m)
        i32 upwindHits = 0;
        for (const f32 d : {2.0f, 5.0f, 9.0f}) {
            const i32 ux = static_cast<i32>(std::floor(worldPos.x + upwindXZ.x * d));
            const i32 uz = static_cast<i32>(std::floor(worldPos.z + upwindXZ.y * d));
            if (solidFn(ux, iy, uz) || solidFn(ux, iy + 1, uz)) {
                ++upwindHits;
            }
        }
        if (overheadBlocked) {
            inCave = true;
            voxelShelter = 0.90f;
        } else if (upwindHits > 0) {
            voxelShelter = std::min(0.82f, 0.38f + static_cast<f32>(upwindHits) * 0.16f);
        }
    }

    // Combine terrain & local voxel shelter multiplicatively (1 - (1-sT)*(1-sV))
    const f32 totalShelter = std::clamp(1.0f - (1.0f - terrainShelter) * (1.0f - voxelShelter), 0.0f, 0.95f);

    // 4. Altitude & Exposed Ridge Speedup (stronger winds high up on mountain peaks & open sky!)
    const f32 altBoost = 1.0f + smoothstepF(32.0f, 220.0f, worldPos.y) * 0.65f * (1.0f - totalShelter);
    const f32 agl = std::max(0.0f, worldPos.y - localGroundY);
    // Subtle surface friction right near ground (< 6m above terrain)
    const f32 groundFriction = 0.84f + smoothstepF(0.0f, 10.0f, agl) * 0.16f;

    const f32 localSpeed = std::max(0.1f, globalSpeed * altBoost * groundFriction * (1.0f - totalShelter));

    out.terrainShelter = terrainShelter;
    out.voxelShelter = voxelShelter;
    out.shelterFactor = totalShelter;
    out.localSpeedMs = localSpeed;
    out.velocity = glm::vec3{flowXZ.x * localSpeed, 0.0f, flowXZ.y * localSpeed};

    if (inCave) {
        out.exposureLabel = "CAVE";
    } else if (totalShelter >= 0.35f) {
        out.exposureLabel = "SHELTERED";
    } else if (localSpeed >= 15.0f) {
        out.exposureLabel = "GALE";
    } else if (altBoost >= 1.22f && totalShelter < 0.12f) {
        out.exposureLabel = "EXPOSED";
    } else {
        out.exposureLabel = "OPEN";
    }

    return out;
}

} // namespace voxel
