#include "world/OreDepositSystem.hpp"

#include <algorithm>
#include <cmath>

namespace voxel {

namespace {

[[nodiscard]] inline u64 splitMix64(u64 x) noexcept {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27U)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31U);
}

[[nodiscard]] inline f32 hashTo01(u64 h) noexcept {
    return static_cast<f32>(h & 0x00FFFFFFULL) / 16777215.0f;
}

[[nodiscard]] inline u64 hashCell(i32 cx, i32 cz, u64 seed) noexcept {
    const u64 ux = static_cast<u64>(static_cast<u32>(cx));
    const u64 uz = static_cast<u64>(static_cast<u32>(cz));
    return splitMix64((ux * 0xD6E8FEB86659FD93ULL) ^ (uz * 0x9E3779B97F4A7C15ULL) ^ seed);
}

[[nodiscard]] inline u64 hashVoxel(i32 x, i32 y, i32 z, u64 seed) noexcept {
    const u64 ux = static_cast<u64>(static_cast<u32>(x));
    const u64 uy = static_cast<u64>(static_cast<u32>(y));
    const u64 uz = static_cast<u64>(static_cast<u32>(z));
    return splitMix64(
        (ux * 0x9E3779B97F4A7C15ULL) ^
        (uy * 0xBF58476D1CE4E5B9ULL) ^
        (uz * 0x94D049BB133111EBULL) ^
        seed);
}

} // namespace

std::vector<SurfaceOreDeposit> querySurfaceOreDeposits(
    i32 worldSeed,
    i32 minWorldX,
    i32 maxWorldX,
    i32 minWorldZ,
    i32 maxWorldZ) {
    std::vector<SurfaceOreDeposit> out;

    // Pad query bounds by 6 blocks so surface bits (discRadius + 1.2m) & pockets never clip at chunk seams
    constexpr i32 kPad = 6;
    const i32 minCx = floorDiv(minWorldX - kPad, kSurfaceOreCellSize);
    const i32 maxCx = floorDiv(maxWorldX + kPad, kSurfaceOreCellSize);
    const i32 minCz = floorDiv(minWorldZ - kPad, kSurfaceOreCellSize);
    const i32 maxCz = floorDiv(maxWorldZ + kPad, kSurfaceOreCellSize);

    const u64 baseSeed = static_cast<u64>(static_cast<u32>(worldSeed)) ^ 0xC099E7005EA5105FULL;

    for (i32 cz = minCz; cz <= maxCz; ++cz) {
        for (i32 cx = minCx; cx <= maxCx; ++cx) {
            const u64 h0 = hashCell(cx, cz, baseSeed);
            // Choice 3A: ~32% dry-land spawn chance per 56x56m macro geological cell
            if (hashTo01(h0) >= 0.32f) {
                continue;
            }

            const u64 h1 = splitMix64(h0 ^ 0x13198A2E03707344ULL);
            const u64 h2 = splitMix64(h1 ^ 0xA4093822299F31D0ULL);

            // Keep center inset [8 .. 47] inside the 56x56 cell so neighboring deposits remain distinct
            const i32 offX = 8 + static_cast<i32>(h1 % static_cast<u64>(kSurfaceOreCellSize - 16));
            const i32 offZ = 8 + static_cast<i32>((h1 >> 20U) % static_cast<u64>(kSurfaceOreCellSize - 16));
            const i32 centerX = cx * kSurfaceOreCellSize + offX;
            const i32 centerZ = cz * kSurfaceOreCellSize + offZ;

            const f32 discR = 2.15f + hashTo01(h2) * 1.15f; // [2.15 .. 3.30]m -> ~6..14 ore blocks
            const i32 depthBelow = 3 + static_cast<i32>((h2 >> 24U) % 4U); // 3..6 blocks below surface
            const i32 thicknessY = 1 + static_cast<i32>((h2 >> 32U) % 2U); // 1..2 blocks thick
            const u8 bitCount = static_cast<u8>(3U + ((h2 >> 40U) % 4U));  // 3..6 surface bits

            const i32 reach = static_cast<i32>(std::ceil(discR)) + 2;
            if (centerX + reach < minWorldX || centerX - reach > maxWorldX ||
                centerZ + reach < minWorldZ || centerZ - reach > maxWorldZ) {
                continue;
            }

            out.push_back(SurfaceOreDeposit{
                h0,
                OreKind::NativeCopper,
                centerX,
                centerZ,
                discR,
                depthBelow,
                thicknessY,
                bitCount,
                h1,
            });
        }
    }

    return out;
}

bool shouldPlaceSurfaceOreAt(
    const SurfaceOreDeposit& dep,
    i32 wx,
    i32 wy,
    i32 wz,
    i32 surfY) noexcept {
    // Never replace the top 2 blocks (grass/topsoil) so shallow veins stay authentically buried beneath indicators!
    if (wy > surfY - 2) {
        return false;
    }

    const i32 targetCenterY = surfY - dep.depthBelowSurface;
    const i32 dyI = wy - targetCenterY;
    const i32 maxDy = (dep.thicknessY >= 2) ? 1 : 0;
    if (dyI < -maxDy || dyI > maxDy) {
        return false;
    }

    const f32 dx = static_cast<f32>(wx - dep.centerX);
    const f32 dz = static_cast<f32>(wz - dep.centerZ);
    const f32 r = std::max(1.5f, dep.discRadiusXZ);
    const f32 distSqXZ = dx * dx + dz * dz;
    if (distSqXZ > (r + 0.5f) * (r + 0.5f)) {
        return false;
    }

    // Always guarantee a solid inner core right beneath (centerX, centerZ) so digging down ALWAYS rewards the player!
    if (distSqXZ <= 1.25f && dyI == 0) {
        return true;
    }

    const f32 normR2 = distSqXZ / (r * r);
    const f32 normY2 = (dep.thicknessY >= 2) ? (static_cast<f32>(dyI * dyI) * 0.62f) : 0.0f;
    const u64 vh = hashVoxel(wx, wy, wz, dep.seed);
    const f32 warp = (hashTo01(vh) - 0.5f) * 0.42f;
    if (normR2 + normY2 + warp > 0.92f) {
        return false;
    }

    // Modest surface vein density (~64% fill inside the irregular disc -> ~6..14 ore blocks per pocket)
    const f32 fillRoll = hashTo01(splitMix64(vh ^ 0x517CC1B727220A95ULL));
    return fillRoll < (0.78f - 0.30f * normR2);
}

} // namespace voxel
