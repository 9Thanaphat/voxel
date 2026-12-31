#pragma once

#include "core/Types.hpp"
#include "world/FishSystem.hpp"

#include <glm/vec3.hpp>

#include <algorithm>
#include <functional>
#include <string>
#include <vector>

namespace voxel {

enum class FishingState : u8 {
    Idle = 0,
    ChargingCast = 1,
    Casting = 2,
    Bobbing = 3,
    Biting = 4,
    Fighting = 5,
    CatchLanding = 6,
};

enum class FishPullDir : i8 {
    Left = -1,
    DiveAway = 0,
    Right = 1,
    Resting = 2,
};

enum class FishRarity : u8 {
    Common = 0,
    Uncommon = 1,
    Rare = 2,
    Epic = 3,
    Trophy = 4,
};

[[nodiscard]] constexpr const char* fishRarityName(FishRarity r) noexcept {
    switch (r) {
        case FishRarity::Common:   return "COMMON";
        case FishRarity::Uncommon: return "UNCOMMON";
        case FishRarity::Rare:     return "RARE";
        case FishRarity::Epic:     return "EPIC";
        case FishRarity::Trophy:   return "TROPHY";
    }
    return "COMMON";
}

struct FishFightProfile {
    FishSpecies species = FishSpecies::RiverMinnow;
    FishRarity baseRarity = FishRarity::Common;
    f32 refLengthCm = 20.0f;
    f32 refWeightKg = 0.10f;
    f32 maxStamina = 35.0f;
    f32 pullStrength = 1.15f;     // Lateral/escape swimming speed multiplier during bursts
    f32 burstMinSec = 1.2f;
    f32 burstMaxSec = 2.4f;
    f32 restMinSec = 1.4f;
    f32 restMaxSec = 2.2f;
    f32 tensionPerSec = 24.0f;    // Base tension buildup while fish thrashes + player reels
    f32 reelSpeed = 3.2f;         // Base meters/sec reeled in when safe/countered
};

[[nodiscard]] const FishFightProfile& fishFightProfile(FishSpecies sp) noexcept;

struct CaughtFishRecord {
    FishSpecies species = FishSpecies::RiverMinnow;
    FishRarity rarity = FishRarity::Common;
    f32 lengthCm = 20.0f;
    f32 weightKg = 0.10f;
    f32 visualScale = 1.0f;

    [[nodiscard]] std::string formatBannerText() const;
};

struct FishingInput {
    bool holdingRod = false;
    bool castHold = false;       // RMB held
    bool castPressed = false;    // RMB edge press
    bool castReleased = false;   // RMB edge release
    bool reelHold = false;       // LMB held during Fighting
    glm::vec3 playerEyePos{0.0f};
    glm::vec3 playerFeetPos{0.0f};
    glm::vec3 playerLookDir{0.0f, 0.0f, -1.0f};
    glm::vec3 rodTipWorldPos{0.0f};
    glm::vec2 windVelXZ{0.0f};
};

struct FishingEvent {
    enum class Kind : u8 {
        None = 0,
        CastLaunched,
        BobberSplash,
        FishNibble,
        FishBite,
        FishHooked,
        FishThrashSplash,
        CaughtFish,
        LineSnapped,
        FishEscaped,
        MissedBite,
        Cancelled,
    };
    Kind kind = Kind::None;
    glm::vec3 worldPos{0.0f};
    f32 intensity = 1.0f;
    CaughtFishRecord caught{};
};

/// Result of comparing player's camera look direction against the fish's pull direction.
struct CounterEvalResult {
    f32 signedYawOffsetDeg = 0.0f; // + = looking right of fish, - = looking left of fish
    f32 counterQuality01 = 0.0f;   // 1.0 = textbook opposite counter-pull, 0.0 = wrong direction
    bool wrongDirection = false;   // True if player is aiming *toward* the fish's escape side
};

/// Pure-math counter-direction evaluator (unit-testable headless!).
/// When fish pulls Left (-1), player counters by looking Right (+22..+85 deg).
/// When fish pulls Right (+1), player counters by looking Left (-85..-22 deg).
/// When fish dives away (0), player counters by pitching upward (>= +14 deg).
[[nodiscard]] CounterEvalResult evaluateCounterDirection(
    const glm::vec3& playerPos,
    const glm::vec3& playerLookDir,
    const glm::vec3& fishPos,
    FishPullDir pullDir) noexcept;

/// Pure-CPU counter-direction tug-of-war fishing state machine (zero OpenGL/SDL).
class FishingSystem {
public:
    using WaterQueryFn = FishSystem::WaterQueryFn;
    using BiomeQueryFn = FishSystem::BiomeQueryFn;
    using SolidQueryFn = FishSystem::SolidQueryFn;

    static constexpr f32 kMaxLineLengthMeters = 24.0f;
    static constexpr f32 kCatchDistanceMeters = 1.85f;
    static constexpr f32 kSightFishRadiusMeters = 8.5f;
    static constexpr f32 kFallbackSpawnDelaySec = 6.5f;

    FishingSystem() = default;

    void reset(FishSystem* fishSystem = nullptr) noexcept;

    /// Advances the fishing state machine and appends any discrete visual/gameplay events to `outEvents`.
    void update(
        f32 dt,
        const FishingInput& input,
        FishSystem& fishSystem,
        const WaterQueryFn& sampleWater,
        const BiomeQueryFn& sampleBiome,
        const SolidQueryFn& isSolidBlock,
        std::vector<FishingEvent>& outEvents);

    /// Generates smooth 3D catenary line vertices from `rodTipPos` to current bobber/fish mouth.
    void buildLinePoints(const glm::vec3& rodTipPos, std::vector<glm::vec3>& outPoints, int segments = 12) const;

    /// Rolls realistic size multiplier, length (cm), weight (kg ~ L^3), and rarity tier for a species.
    [[nodiscard]] CaughtFishRecord rollFishSpecimen(FishSpecies sp) noexcept;

    [[nodiscard]] FishingState state() const noexcept { return state_; }
    [[nodiscard]] bool isActive() const noexcept { return state_ != FishingState::Idle; }
    [[nodiscard]] f32 castCharge01() const noexcept { return castCharge01_; }
    [[nodiscard]] glm::vec3 bobberPos() const noexcept { return bobberPos_; }
    [[nodiscard]] glm::vec3 lineEndPos() const noexcept;
    [[nodiscard]] f32 lineTension01() const noexcept { return lineTension01_; }
    [[nodiscard]] f32 fishStamina01() const noexcept {
        return (fishMaxStamina_ > 1e-4f) ? std::clamp(fishStamina_ / fishMaxStamina_, 0.0f, 1.0f) : 0.0f;
    }
    [[nodiscard]] FishPullDir pullDir() const noexcept { return pullDir_; }
    [[nodiscard]] f32 counterQuality01() const noexcept { return counterEval_.counterQuality01; }
    [[nodiscard]] f32 aimYawOffsetDeg() const noexcept { return counterEval_.signedYawOffsetDeg; }
    [[nodiscard]] bool wrongDirection() const noexcept { return counterEval_.wrongDirection; }
    [[nodiscard]] f32 fishDistanceMeters() const noexcept { return fishDistMeters_; }
    [[nodiscard]] f32 biteTimeLeft01() const noexcept {
        return (biteWindowTotal_ > 1e-4f) ? std::clamp(biteTimer_ / biteWindowTotal_, 0.0f, 1.0f) : 0.0f;
    }
    [[nodiscard]] const CaughtFishRecord& activeSpecimen() const noexcept { return activeSpecimen_; }
    [[nodiscard]] bool isReeling() const noexcept { return isReeling_; }
    [[nodiscard]] f32 rodFlexAmount01() const noexcept;
    [[nodiscard]] glm::vec2 rodBendLocalXZ() const noexcept { return rodBendLocalXZ_; }

private:
    [[nodiscard]] f32 nextFloat01() noexcept;
    [[nodiscard]] f32 nextRange(f32 lo, f32 hi) noexcept;
    void beginFightPhase(FishPullDir nextDir, f32 durationSec) noexcept;
    void pickNextFightPhase(const FishFightProfile& prof) noexcept;

    FishingState state_ = FishingState::Idle;
    u64 rngState_ = 0xF154CA7C4B0B91E3ULL;

    // Cast & bobber physics
    f32 castCharge01_ = 0.0f;
    glm::vec3 bobberPos_{0.0f};
    glm::vec3 bobberVel_{0.0f};
    f32 bobberWaterY_ = 0.0f;
    f32 bobberDipOffset_ = 0.0f;
    f32 bobberAnimTime_ = 0.0f;
    f32 bobWaitTimer_ = 0.0f;
    f32 sightScanTimer_ = 0.0f;
    f32 fallbackSpawnTimer_ = 0.0f;
    bool fallbackSpawned_ = false;
    int nibblesRemaining_ = 0;
    f32 nibbleTimer_ = 0.0f;

    // Bite reaction window
    f32 biteTimer_ = 0.0f;
    f32 biteWindowTotal_ = 1.25f;

    // Hooked fish & counter-direction fight state
    u64 targetFishId_ = 0ULL;
    CaughtFishRecord activeSpecimen_{};
    glm::vec3 hookedFishPos_{0.0f};
    f32 hookedFishYaw_ = 0.0f;
    f32 hookedFishPitch_ = 0.0f;
    f32 fishStamina_ = 0.0f;
    f32 fishMaxStamina_ = 40.0f;
    f32 lineTension01_ = 0.0f;
    f32 maxTensionGraceSec_ = 0.0f;
    f32 fishDistMeters_ = 6.0f;
    FishPullDir pullDir_ = FishPullDir::Resting;
    f32 phaseTimer_ = 0.0f;
    f32 thrashSplashTimer_ = 0.0f;
    bool isReeling_ = false;
    CounterEvalResult counterEval_{};
    glm::vec2 rodBendLocalXZ_{0.0f}; // Smoothed flexible wooden rod bend (x = lateral, y = forward/down)

    // Catch landing leap arc
    glm::vec3 catchStartPos_{0.0f};
    f32 catchAnimTimer_ = 0.0f;
    f32 postActionCooldownSec_ = 0.0f;
    static constexpr f32 kCatchAnimDurationSec = 0.50f;
};

} // namespace voxel
