#pragma once

#include "core/Types.hpp"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <functional>

namespace voxel {

struct WindConfig {
    f32 baseBearingFromDeg = 305.0f; // Meteorological "FROM" bearing (0=N/-Z, 90=E/+X, 180=S/+Z, 270=W/-X)
    f32 baseSpeedMs = 8.5f;          // Typical open-plains breeze (m/s)
    f32 bearingDriftAmpDeg = 38.0f;  // Natural slow weather wind-shift amplitude (degrees)
    f32 gustAmpMs = 4.2f;            // Organic gust wave amplitude (m/s)
};

struct WindSample {
    glm::vec3 velocity{0.0f};        // Effective local wind flow vector in m/s (downwind)
    glm::vec2 globalFlowDirXZ{1.0f, 0.0f}; // Unit XZ vector pointing DOWNWIND (direction wind blows toward)
    f32 globalSpeedMs = 8.5f;        // Unobstructed regional wind speed (m/s)
    f32 localSpeedMs = 8.5f;         // Effective local wind speed after mountain/voxel shelter & ridge speedup
    f32 shelterFactor = 0.0f;        // [0 = fully exposed .. 1 = 100% sheltered behind mountain or inside cave]
    f32 terrainShelter = 0.0f;       // [0..1] leeward mountain/valley wind-shadow contribution
    f32 voxelShelter = 0.0f;         // [0..1] local cave/overhang/wall shelter contribution
    f32 fromBearingDeg = 305.0f;     // Meteorological "FROM" bearing in [0..360)
    const char* compassFrom = "NW";  // 8-point compass direction wind is blowing FROM
    const char* exposureLabel = "OPEN"; // "CAVE", "SHELTERED", "OPEN", "EXPOSED", "GALE"
};

/// Pure-CPU deterministic 3D terrain-aware wind system (zero OpenGL / SDL headers).
/// Computes macro prevailing wind + gusts, leeward mountain wind-shadow via 8-step upwind
/// horizon ray-marching, Venturi/altitude ridge speedup, and local 3D voxel cave/wall shelter.
class WindSystem {
public:
    using HeightQueryFn = std::function<f32(f32 wx, f32 wz)>;
    using SolidQueryFn = std::function<bool(i32 wx, i32 wy, i32 wz)>;

    explicit WindSystem(const WindConfig& config = {}) noexcept;

    [[nodiscard]] WindSample sampleAt(
        const glm::vec3& worldPos,
        f32 timeSec,
        const HeightQueryFn& heightFn,
        const SolidQueryFn& solidFn = nullptr) const;

    [[nodiscard]] static const char* compassNameFromBearing(f32 bearingDeg) noexcept;

private:
    WindConfig config_{};
};

} // namespace voxel
