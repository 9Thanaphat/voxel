#pragma once

#include "core/Types.hpp"

#include <glm/vec3.hpp>

#include <cstddef>
#include <vector>

namespace voxel {

enum class SoundCategory : u8 {
    Footstep = 0,
    WaterSplash = 1,
    Landing = 2,
    ToolWork = 3,
    TreeFall = 4,
    Combat = 5,
    Fire = 6,
};

/// Pure-CPU movement posture classification (mirrors PlayerStance without depending on core/App).
enum class AcousticStance : u8 {
    Standing = 0,
    Sneaking = 1,
    Crouching = 2,
    Prone = 3,
    Swimming = 4,
    Diving = 5,
    Climbing = 6,
};

struct PlayerNoiseInput {
    glm::vec3 pos{0.0f};
    f32 horizontalSpeed = 0.0f;
    AcousticStance stance = AcousticStance::Standing;
    bool sprinting = false;
    bool onGround = true;
    bool inWater = false;
    bool submerged = false;
    bool flying = false;
    BlockId underfootBlock = BlockId::Dirt;
    f32 ambientWindSpeedMs = 0.0f;
};

struct SoundPulse {
    glm::vec3 origin{0.0f};
    f32 maxRadiusM = 12.0f;
    f32 currentRadiusM = 0.5f;
    f32 ageSec = 0.0f;
    f32 durationSec = 0.90f;
    f32 intensity01 = 1.0f; // 1 -> 0 fade as pulse expands and decays
    SoundCategory category = SoundCategory::Landing;
    bool underwater = false;
    bool dualMedium = false; // Water surface splashes propagate strongly into both air & water
};

struct HearingQueryResult {
    bool heard = false;
    f32 strength01 = 0.0f;
    glm::vec3 sourcePos{0.0f};
    SoundCategory category = SoundCategory::Footstep;
};

/// Returns acoustic footstep loudness multiplier for the block beneath the player's feet.
/// Soft snow/grass/mud ~0.80..0.88x, soil ~1.00x, stone/planks ~1.15x, crunchy gravel/leaf-litter ~1.30..1.40x.
[[nodiscard]] f32 surfaceNoiseMultiplier(BlockId block) noexcept;

/// Pure-CPU Player Acoustic & Wildlife Hearing System.
/// Tracks continuous movement noise aura + expanding transient action pulses + surface acoustics + wind masking.
/// Strictly zero OpenGL/SDL dependencies so it runs deterministically in headless tests & future hunting AI.
class SoundSystem {
public:
    static constexpr std::size_t kMaxActivePulses = 24U;
    static constexpr f32 kMaxHudRadiusM = 24.0f;

    SoundSystem() = default;

    void clear() noexcept;

    /// Updates continuous player acoustic aura and advances/expires transient sound pulses.
    void updatePlayerNoise(f32 dt, const PlayerNoiseInput& input) noexcept;

    /// Emits an expanding transient acoustic impulse (landing thud, axe chop, tree fall, mining, combat, splash).
    void emitPulse(
        const glm::vec3& origin,
        f32 maxRadiusM,
        SoundCategory category,
        bool underwater = false,
        f32 durationSec = 0.0f) noexcept;

    /// Unified wildlife hearing API (used by BirdSystem, FishSystem, and future Deer/Boar/Wolf hunting AI).
    /// Evaluates continuous player aura + all active transient pulses with wind masking and air/water attenuation.
    [[nodiscard]] HearingQueryResult evaluateHearing(
        const glm::vec3& listenerPos,
        f32 listenerSensitivity = 1.0f,
        bool listenerUnderwater = false) const noexcept;

    [[nodiscard]] const glm::vec3& playerOrigin() const noexcept { return playerOrigin_; }
    [[nodiscard]] f32 currentNoiseRadiusM() const noexcept { return currentRadiusM_; }
    [[nodiscard]] f32 effectiveNoiseRadiusM() const noexcept { return currentRadiusM_ * windMaskFactor_; }
    [[nodiscard]] f32 displayNoiseRadiusM() const noexcept;
    [[nodiscard]] f32 noiseLevel01() const noexcept;
    [[nodiscard]] f32 windMaskFactor() const noexcept { return windMaskFactor_; }
    [[nodiscard]] f32 lastSurfaceMultiplier() const noexcept { return lastSurfaceMul_; }
    [[nodiscard]] bool playerUnderwater() const noexcept { return playerUnderwater_; }
    [[nodiscard]] const char* noiseStatusLabel() const noexcept;
    [[nodiscard]] const std::vector<SoundPulse>& pulses() const noexcept { return pulses_; }

private:
    glm::vec3 playerOrigin_{0.0f};
    f32 currentRadiusM_ = 0.0f;
    f32 windMaskFactor_ = 1.0f;
    f32 lastSurfaceMul_ = 1.0f;
    bool playerUnderwater_ = false;
    bool playerDualMedium_ = false;
    SoundCategory playerCategory_ = SoundCategory::Footstep;
    std::vector<SoundPulse> pulses_;
};

} // namespace voxel
