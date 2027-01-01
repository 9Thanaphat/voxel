#pragma once

#include "core/Types.hpp"

#include <glm/vec4.hpp>

namespace voxel {

enum class SeasonId : u8 {
    Spring = 0,
    Summer = 1,
    Autumn = 2,
    Winter = 3,
};

inline constexpr std::size_t kSeasonCount = 4U;

/// Complete continuous seasonal evaluation for GPU shaders, climate, crops, particles, and HUD.
/// Pure CPU struct — zero OpenGL / SDL headers.
struct SeasonFrameState {
    SeasonId season = SeasonId::Spring;
    i32 yearNumber = 1;
    i32 dayInSeason = 1;      // 1 .. daysPerSeason
    i32 daysPerSeason = 12;
    f32 yearDay = 2.5f;       // Continuous day in [0 .. daysPerSeason * 4)
    f32 yearProgress01 = 0.0f;
    f32 seasonProgress01 = 0.0f;

    // Smoothly-blended season weights (sum == 1.0f, zero 1-frame discontinuities!)
    f32 springW = 1.0f;
    f32 summerW = 0.0f;
    f32 autumnW = 0.0f;
    f32 winterW = 0.0f;

    // High-level biological & meteorological curves [0..1]
    f32 sakuraBloom01 = 1.0f;  // Peaks exclusively in Spring; 0 in Summer/Autumn/Winter
    f32 autumnColor01 = 0.0f;  // Golden birch -> amber oak -> scarlet maple & copper sakura
    f32 leafDrop01 = 0.0f;     // Deciduous leaf shedding: late Autumn -> bare winter branches
    f32 winterFrost01 = 0.0f;  // Frost/snow dusting on grass, ground & evergreen tops

    // Gameplay & atmosphere coupling
    f32 tempOffsetC = 0.0f;         // Spring ~0C, Summer +6C, Autumn -1.5C, Winter -11C
    f32 cropGrowthMul = 1.15f;      // Spring 1.15x, Summer 1.25x, Autumn 0.85x, Winter 0.20x
    f32 sunTiltOffset = 0.0f;       // Higher warm summer arc, lower crisp winter sun
    f32 petalSpawnRate = 1.0f;      // Spring Sakura blossom petals drifting on WindSystem
    f32 autumnLeafSpawnRate = 0.0f; // Autumn deciduous falling leaves
    f32 snowSpawnRate = 0.0f;       // Winter snow flurries in temperate/cold biomes

    [[nodiscard]] glm::vec4 shaderParams() const noexcept {
        return glm::vec4{sakuraBloom01, autumnColor01, leafDrop01, winterFrost01};
    }

    [[nodiscard]] glm::vec4 shaderWeights() const noexcept {
        return glm::vec4{springW, summerW, autumnW, winterW};
    }
};

[[nodiscard]] const char* seasonName(SeasonId id) noexcept;
[[nodiscard]] const char* subSeasonLabel(const SeasonFrameState& state) noexcept;

/// Pure-CPU deterministic 4-season calendar & continuous seasonal curve evaluator.
/// Default: 12 in-game days per season (48 days/year, Vintage Story style).
class SeasonSystem {
public:
    static constexpr i32 kDefaultDaysPerSeason = 12;
    static constexpr i32 kDefaultDaysPerYear = kDefaultDaysPerSeason * 4;

    explicit SeasonSystem(i32 daysPerSeason = kDefaultDaysPerSeason) noexcept;

    /// Advances the calendar by `deltaDays` (multiplied by `timeScale_`).
    void advanceDays(f32 deltaDays) noexcept;

    /// Jumps straight to `season` at normalized progress `[0..1)` within that season.
    void setSeason(SeasonId season, f32 progressInSeason = 0.35f) noexcept;

    /// Advances to the next season in cycle (`Spring -> Summer -> Autumn -> Winter -> Spring`).
    void nextSeason() noexcept;

    /// Restores exact saved calendar state (`WorldMetadata`).
    void restore(f32 yearDay, i32 yearNumber) noexcept;

    void setTimeScale(f32 scale) noexcept;
    [[nodiscard]] f32 timeScale() const noexcept { return timeScale_; }

    [[nodiscard]] i32 daysPerSeason() const noexcept { return daysPerSeason_; }
    [[nodiscard]] i32 daysPerYear() const noexcept { return daysPerSeason_ * 4; }
    [[nodiscard]] f32 yearDay() const noexcept { return yearDay_; }
    [[nodiscard]] i32 yearNumber() const noexcept { return yearNumber_; }

    [[nodiscard]] SeasonFrameState evaluate() const noexcept;

private:
    i32 daysPerSeason_ = kDefaultDaysPerSeason;
    f32 yearDay_ = 3.0f; // Starts in Mid-Early Spring (Day 4/12) with Sakura in full bloom!
    i32 yearNumber_ = 1;
    f32 timeScale_ = 1.0f;
};

} // namespace voxel
