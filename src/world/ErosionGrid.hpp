#pragma once

#include "core/Types.hpp"

#include <array>
#include <cstddef>
#include <vector>

namespace voxel {

/// Pure-CPU deterministic square-grid geomorphology & hydrology algorithms:
///   - Barnes et al. (2014) Priority-Flood depression filling & topological drain order
///   - O'Callaghan & Mark (1984) D8 steepest-descent receivers with optional hashed slope jitter
///   - Unconditionally stable Thomas tridiagonal implicit hillslope diffusion
///   - Separable 2-pass box blur & van Herk / Gil-Werman O(1) running max filter
///   - 8-neighbor label-correcting Euclidean distance transform
///   - Seamless Catmull-Rom bicubic & bilinear sampling
/// Strictly zero OpenGL/SDL dependencies.

struct D8Offset {
    i32 dx = 0;
    i32 dz = 0;
    f32 dist = 1.0f;
};

inline constexpr std::array<D8Offset, 8> kD8Offsets{{
    { 1,  0, 1.0f},
    {-1,  0, 1.0f},
    { 0,  1, 1.0f},
    { 0, -1, 1.0f},
    { 1,  1, 1.41421356237f},
    {-1,  1, 1.41421356237f},
    { 1, -1, 1.41421356237f},
    {-1, -1, 1.41421356237f},
}};

struct PriorityFloodResult {
    std::vector<f32> filled; // Heights with every depression raised to spill level (+ eps per step)
    std::vector<u32> order;  // Cells ordered from outlets upward (receiver always precedes sender)
};

struct ReceiversResult {
    std::vector<u32> recv; // Downhill receiver cell index (self for outlets/local minima)
    std::vector<f32> dist; // Distance in cells (1.0 or sqrt(2))
};

[[nodiscard]] u32 erosionHashU32(i32 x, i32 z, u32 seed) noexcept;
[[nodiscard]] f32 erosionHash01(i32 x, i32 z, u32 seed) noexcept;
[[nodiscard]] f32 erosionSmoothstep(f32 e0, f32 e1, f32 x) noexcept;
[[nodiscard]] f32 erosionValueNoise2D(f32 x, f32 z, u32 seed) noexcept;
[[nodiscard]] f32 erosionFbm2D(f32 x, f32 z, i32 octaves, u32 seed) noexcept;
[[nodiscard]] f32 erosionRidged2D(f32 x, f32 z, i32 octaves, u32 seed) noexcept;

/// Barnes et al. (2014) Priority-Flood depression filler with deterministic tie-breaking.
/// When `eps > 0`, every non-outlet cell gets a strictly lower neighbor so flow drains across lakes/flats.
[[nodiscard]] PriorityFloodResult priorityFlood(
    const std::vector<f32>& h,
    std::size_t n,
    const std::vector<u8>& outlet,
    f32 eps);

/// Steepest-descent D8 receiver per cell. When `applyJitter` is true, each slope is multiplied
/// by a deterministic hash in [0.75, 1.25] to prevent artificial grid-aligned parallel valleys.
[[nodiscard]] ReceiversResult computeReceiversD8(
    const std::vector<f32>& h,
    std::size_t n,
    const std::vector<u8>& outlet,
    bool applyJitter = false,
    u32 jitterSeed = 0U);

/// Implicit linear hillslope diffusion (Thomas tridiagonal solver along rows then columns).
/// Fixed cells (`fixed[i] != 0`) are held constant.
void diffuseImplicit(
    std::vector<f32>& h,
    std::size_t n,
    const std::vector<u8>& fixed,
    const std::vector<f32>& alpha);

/// Two-pass separable box blur approximating a Gaussian with clamped borders.
[[nodiscard]] std::vector<f32> boxBlur2Pass(
    const std::vector<f32>& src,
    std::size_t n,
    std::size_t radius);

/// Separable O(1)-per-cell running maximum over a (2*radius+1)^2 window (van Herk / Gil-Werman).
[[nodiscard]] std::vector<f32> maxFilterSeparable(
    const std::vector<f32>& src,
    std::size_t n,
    std::size_t radius);

/// Approximate Euclidean distance (in grid cells) from every `source[i] != 0` cell.
[[nodiscard]] std::vector<f32> distanceFromMask(
    const std::vector<u8>& source,
    std::size_t n);

/// Bilinear interpolation at fractional cell coordinates (cell centers at integer coordinates).
[[nodiscard]] f32 sampleGridBilinear(
    const std::vector<f32>& g,
    std::size_t n,
    f32 x,
    f32 z) noexcept;

/// Smooth C1 Catmull-Rom bicubic interpolation across grid cell boundaries.
[[nodiscard]] f32 sampleGridBicubic(
    const std::vector<f32>& g,
    std::size_t n,
    f32 x,
    f32 z) noexcept;

} // namespace voxel
