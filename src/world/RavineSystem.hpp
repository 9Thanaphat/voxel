#pragma once

#include "core/Types.hpp"

#include <glm/vec3.hpp>

namespace voxel {

/// Analytical column evaluation for tectonic ravines, karst sinkholes (cenotes),
/// and geothermal sulfide acid pools. Pure CPU, thread-safe, O(1) deterministic.
struct RavineSample {
    bool inRavine = false;
    bool inSinkhole = false;
    bool inSulfidePool = false;   // Inside water basin of a geothermal sulfide acid pool
    bool inSulfideRim = false;    // On the Travertine / SulfurCrust / BasaltScoria apron around a pool
    bool hasNaturalBridge = false;

    f32 carveDepth = 0.0f;        // Vertical depth carved below macro surface (0..75m)
    f32 floorY = 0.0f;            // Chasm / sinkhole / acid pool bed elevation
    f32 bridgeBottomY = 0.0f;     // Underside of natural stone arch (when hasNaturalBridge)
    f32 bridgeTopY = 0.0f;        // Walkable top of natural stone arch (when hasNaturalBridge)
    f32 wallFactor01 = 0.0f;      // [0..1] 1 = steep exposed cliff wall, 0 = rim/outside
    f32 rimFactor01 = 0.0f;       // [0..1] 1 = immediate chasm/sinkhole rim
    f32 acidRimFactor01 = 0.0f;   // [0..1] mineral terrace intensity around sulfide pool
    f32 acidIntensity01 = 0.0f;   // [0..1] geothermal sulfide acidity/heat strength
    f32 centerDistNorm = 1.0f;    // [0..1] normalized radial/lateral distance inside feature

    bool hasPoolWater = false;    // Cenote / chasm floor stream / sulfide acid pool
    f32 poolWaterY = 0.0f;
    WaterPoolType poolType = WaterPoolType::FreshWater;
};

/// Maps sulfide `acidIntensity01` [0..1] to realistic geothermal acid pool pH (2.8 down to 1.5).
[[nodiscard]] constexpr f32 sulfidePoolPh(f32 acidIntensity01) noexcept {
    const f32 t = (acidIntensity01 < 0.0f) ? 0.0f : ((acidIntensity01 > 1.0f) ? 1.0f : acidIntensity01);
    return 2.8f - 1.3f * t;
}

/// Maps sulfide `acidIntensity01` [0..1] to geothermal pool temperature in Celsius (65..95 C).
[[nodiscard]] constexpr f32 sulfidePoolTempC(f32 acidIntensity01) noexcept {
    const f32 t = (acidIntensity01 < 0.0f) ? 0.0f : ((acidIntensity01 > 1.0f) ? 1.0f : acidIntensity01);
    return 65.0f + 30.0f * t;
}

/// Immutable, thread-safe evaluator for ravines, natural bridges, karst sinkholes, and sulfide acid pools.
class RavineEvaluator {
public:
    explicit RavineEvaluator(i32 worldSeed = 1337, f32 seaLevelY = 0.0f) noexcept;

    /// Evaluates column-level ravine, karst sinkhole, and geothermal sulfide acid pool geometry.
    /// `riverInfluence01`: [0..1] suppression mask where major rivers/lakes dominate so basins don't clash awkwardly.
    [[nodiscard]] RavineSample sampleColumn(
        f32 wx,
        f32 wz,
        f32 macroH,
        f32 cont,
        f32 riverInfluence01 = 0.0f) const noexcept;

    /// 3D voxel carve check inside `generateCubicChunk()` for stepped cliff ledges,
    /// bell-shaped chasm overhangs, sinkhole lip overhangs, and natural stone bridges.
    [[nodiscard]] bool shouldCarve3D(
        i32 wx,
        i32 wy,
        i32 wz,
        f32 macroH,
        const RavineSample& s) const noexcept;

private:
    u64 seed_ = 1337ULL;
    f32 seaLevelY_ = 0.0f;
};

} // namespace voxel
