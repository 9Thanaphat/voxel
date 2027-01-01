#include "world/FishingSystem.hpp"

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

namespace voxel {

namespace {

constexpr f32 kPi = 3.14159265358979323846f;
constexpr f32 kRadToDeg = 180.0f / kPi;

constexpr std::array<FishFightProfile, kFishSpeciesCount> kFightProfiles{{
    // Freshwater (0..5)
    {FishSpecies::RiverMinnow,       FishRarity::Common,   18.0f,  0.06f,  34.0f, 1.15f, 1.3f, 2.2f, 1.2f, 1.8f, 34.0f, 2.6f},
    {FishSpecies::SwampBitterling,   FishRarity::Common,   20.0f,  0.11f,  38.0f, 1.20f, 1.4f, 2.3f, 1.2f, 1.9f, 36.0f, 2.5f},
    {FishSpecies::YellowPerch,       FishRarity::Common,   34.0f,  0.52f,  58.0f, 1.42f, 1.7f, 2.8f, 1.3f, 2.0f, 44.0f, 2.3f},
    {FishSpecies::RainbowTrout,      FishRarity::Uncommon, 48.0f,  1.45f,  76.0f, 1.68f, 1.9f, 3.2f, 1.2f, 1.9f, 52.0f, 2.2f},
    {FishSpecies::RiverSalmon,       FishRarity::Rare,     68.0f,  4.20f,  96.0f, 1.88f, 2.1f, 3.5f, 1.2f, 1.9f, 58.0f, 2.1f},
    {FishSpecies::MireCatfish,       FishRarity::Rare,     92.0f, 11.50f, 118.0f, 1.82f, 2.3f, 3.8f, 1.4f, 2.2f, 62.0f, 1.9f},
    // Saltwater (6..11)
    {FishSpecies::SilverSardine,     FishRarity::Common,   20.0f,  0.09f,  36.0f, 1.25f, 1.2f, 2.1f, 1.1f, 1.7f, 35.0f, 2.6f},
    {FishSpecies::CoastalDamselfish, FishRarity::Uncommon, 24.0f,  0.22f,  44.0f, 1.32f, 1.3f, 2.2f, 1.2f, 1.8f, 39.0f, 2.5f},
    {FishSpecies::SandFlounder,      FishRarity::Uncommon, 44.0f,  1.15f,  72.0f, 1.48f, 1.8f, 3.0f, 1.3f, 2.0f, 50.0f, 2.2f},
    {FishSpecies::CoastalSeaBass,    FishRarity::Uncommon, 56.0f,  2.65f,  84.0f, 1.72f, 1.9f, 3.2f, 1.2f, 2.0f, 54.0f, 2.1f},
    {FishSpecies::AtlanticCod,       FishRarity::Rare,     68.0f,  4.80f, 100.0f, 1.75f, 2.0f, 3.4f, 1.3f, 2.1f, 58.0f, 2.0f},
    {FishSpecies::BluefinTuna,       FishRarity::Epic,    118.0f, 32.00f, 155.0f, 2.30f, 2.5f, 4.2f, 1.2f, 2.0f, 70.0f, 1.8f},
    // Expanded Saltwater (12..21)
    {FishSpecies::Clownfish,           FishRarity::Uncommon, 14.0f,  0.08f,  36.0f, 1.22f, 1.2f, 2.1f, 1.2f, 1.9f, 36.0f, 2.6f},
    {FishSpecies::RoyalBlueTang,       FishRarity::Uncommon, 26.0f,  0.34f,  50.0f, 1.42f, 1.4f, 2.5f, 1.2f, 1.9f, 42.0f, 2.4f},
    {FishSpecies::YellowButterflyfish, FishRarity::Uncommon, 22.0f,  0.24f,  44.0f, 1.34f, 1.3f, 2.3f, 1.2f, 1.8f, 39.0f, 2.5f},
    {FishSpecies::RedSnapper,          FishRarity::Rare,     58.0f,  3.40f,  92.0f, 1.78f, 2.0f, 3.3f, 1.2f, 2.0f, 56.0f, 2.1f},
    {FishSpecies::EmeraldParrotfish,   FishRarity::Rare,     52.0f,  2.80f,  86.0f, 1.66f, 1.8f, 3.1f, 1.3f, 2.0f, 52.0f, 2.2f},
    {FishSpecies::PacificMackerel,     FishRarity::Common,   34.0f,  0.55f,  56.0f, 1.54f, 1.5f, 2.6f, 1.1f, 1.8f, 44.0f, 2.4f},
    {FishSpecies::GreatBarracuda,      FishRarity::Rare,    105.0f,  9.20f, 124.0f, 2.18f, 1.8f, 3.2f, 1.0f, 1.7f, 65.0f, 1.9f},
    {FishSpecies::MahiMahi,            FishRarity::Epic,    112.0f, 16.50f, 146.0f, 2.28f, 2.2f, 3.8f, 1.1f, 1.8f, 68.0f, 1.8f},
    {FishSpecies::SpottedEagleRay,     FishRarity::Epic,    138.0f, 28.00f, 162.0f, 1.98f, 2.6f, 4.4f, 1.5f, 2.3f, 72.0f, 1.7f},
    {FishSpecies::AbyssalLanternfish,  FishRarity::Rare,     18.0f,  0.10f,  42.0f, 1.30f, 1.3f, 2.2f, 1.2f, 1.9f, 38.0f, 2.5f},
    // Expanded Freshwater (22..23)
    {FishSpecies::NorthernPike,        FishRarity::Rare,     86.0f,  6.40f, 110.0f, 1.96f, 2.0f, 3.4f, 1.2f, 1.9f, 61.0f, 2.0f},
    {FishSpecies::GoldenCarp,          FishRarity::Uncommon, 46.0f,  2.10f,  74.0f, 1.52f, 1.7f, 2.9f, 1.3f, 2.1f, 49.0f, 2.2f},
}};

[[nodiscard]] f32 wrapDeg(f32 d) noexcept {
    while (d > 180.0f) d -= 360.0f;
    while (d < -180.0f) d += 360.0f;
    return d;
}

} // namespace

const FishFightProfile& fishFightProfile(FishSpecies sp) noexcept {
    const std::size_t idx = static_cast<std::size_t>(sp);
    return (idx < kFishSpeciesCount) ? kFightProfiles[idx] : kFightProfiles[0];
}

std::string CaughtFishRecord::formatBannerText() const {
    const FishSpeciesDef& def = fishSpeciesDef(species);
    char buf[160]{};
    if (weightKg < 1.0f) {
        const i32 grams = std::max(10, static_cast<i32>(std::round(weightKg * 1000.0f)));
        std::snprintf(
            buf,
            sizeof(buf),
            "CAUGHT [%s] %s - %.0f CM | %d G",
            fishRarityName(rarity),
            def.name,
            static_cast<double>(lengthCm),
            grams);
    } else {
        std::snprintf(
            buf,
            sizeof(buf),
            "CAUGHT [%s] %s - %.0f CM | %.2f KG",
            fishRarityName(rarity),
            def.name,
            static_cast<double>(lengthCm),
            static_cast<double>(weightKg));
    }
    return std::string(buf);
}

CounterEvalResult evaluateCounterDirection(
    const glm::vec3& playerPos,
    const glm::vec3& playerLookDir,
    const glm::vec3& fishPos,
    FishPullDir pullDir) noexcept {
    CounterEvalResult out{};

    glm::vec2 toFish{fishPos.x - playerPos.x, fishPos.z - playerPos.z};
    const f32 fLen = std::hypot(toFish.x, toFish.y);
    glm::vec2 lookXZ{playerLookDir.x, playerLookDir.z};
    const f32 lLen = std::hypot(lookXZ.x, lookXZ.y);
    if (fLen < 1e-4f || lLen < 1e-4f) {
        out.counterQuality01 = (pullDir == FishPullDir::Resting) ? 1.0f : 0.5f;
        return out;
    }
    toFish /= fLen;
    lookXZ /= lLen;

    // Right vector of toFish in right-handed Y-up: right = (-toFish.z, +toFish.x)
    //Wait: forward = (fx, 0, fz), up = (0, 1, 0) => cross(fwd, up) = (-fz, 0, fx).
    const glm::vec2 rightOfFish{-toFish.y, toFish.x};
    const f32 forwardDot = std::clamp(toFish.x * lookXZ.x + toFish.y * lookXZ.y, -1.0f, 1.0f);
    const f32 rightDot = rightOfFish.x * lookXZ.x + rightOfFish.y * lookXZ.y;
    // Positive signedYawOffsetDeg => player is looking to the RIGHT of the fish!
    // Negative signedYawOffsetDeg => player is looking to the LEFT of the fish!
    out.signedYawOffsetDeg = wrapDeg(std::atan2(rightDot, forwardDot) * kRadToDeg);

    if (pullDir == FishPullDir::Resting) {
        // When resting, simply facing roughly toward the fish lets you reel cleanly!
        out.counterQuality01 = 1.0f - std::clamp((std::abs(out.signedYawOffsetDeg) - 55.0f) / 60.0f, 0.0f, 0.5f);
        out.wrongDirection = false;
        return out;
    }

    if (pullDir == FishPullDir::DiveAway) {
        // Counter a dive/surge away by pulling rod UP (pitching camera upward >= +12 deg)
        const f32 pitchDeg = std::asin(std::clamp(playerLookDir.y, -1.0f, 1.0f)) * kRadToDeg;
        if (pitchDeg >= 12.0f) {
            out.counterQuality01 = std::clamp((pitchDeg - 10.0f) / 26.0f, 0.35f, 1.0f);
            out.wrongDirection = false;
        } else if (pitchDeg < -12.0f) {
            out.counterQuality01 = 0.0f;
            out.wrongDirection = true;
        } else {
            out.counterQuality01 = std::clamp((pitchDeg + 6.0f) / 36.0f, 0.0f, 0.35f);
            out.wrongDirection = false;
        }
        return out;
    }

    // Lateral fight!
    // FishPullDir::Left (-1) -> player MUST turn RIGHT (+signedYawOffsetDeg)!
    // FishPullDir::Right (+1) -> player MUST turn LEFT (-signedYawOffsetDeg)!
    const f32 desiredSign = (pullDir == FishPullDir::Left) ? 1.0f : -1.0f;
    const f32 counterDeg = out.signedYawOffsetDeg * desiredSign;

    if (counterDeg >= 18.0f && counterDeg <= 105.0f) {
        // Sweet spot peaks between 38..72 degrees opposite the fish's dart direction!
        if (counterDeg <= 45.0f) {
            out.counterQuality01 = 0.45f + 0.55f * ((counterDeg - 18.0f) / 27.0f);
        } else if (counterDeg <= 78.0f) {
            out.counterQuality01 = 1.0f;
        } else {
            out.counterQuality01 = std::clamp(1.0f - (counterDeg - 78.0f) / 40.0f, 0.35f, 1.0f);
        }
        out.wrongDirection = false;
    } else if (counterDeg > 0.0f && counterDeg < 18.0f) {
        out.counterQuality01 = (counterDeg / 18.0f) * 0.40f;
        out.wrongDirection = false;
    } else if (counterDeg < -10.0f) {
        // Actively aiming toward the direction the fish is escaping -> bad!
        out.counterQuality01 = 0.0f;
        out.wrongDirection = true;
    } else {
        out.counterQuality01 = 0.0f;
        out.wrongDirection = false;
    }
    return out;
}

f32 FishingSystem::nextFloat01() noexcept {
    rngState_ += 0x9E3779B97F4A7C15ULL;
    u64 z = rngState_;
    z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
    z ^= (z >> 31U);
    return static_cast<f32>(z & 0xFFFFFFU) / static_cast<f32>(0x1000000U);
}

f32 FishingSystem::nextRange(f32 lo, f32 hi) noexcept {
    return lo + (hi - lo) * nextFloat01();
}

CaughtFishRecord FishingSystem::rollFishSpecimen(FishSpecies sp) noexcept {
    const FishFightProfile& prof = fishFightProfile(sp);

    // Weighted size roll: most fish are near average (0.82..1.14), rarer big/trophy specimens reach 1.48x!
    const f32 r = nextFloat01();
    f32 sizeMul = 1.0f;
    u8 sizeRarityBoost = 0U;
    if (r > 0.965f) {
        // Top 3.5%: Giant Trophy!
        sizeMul = nextRange(1.36f, 1.54f);
        sizeRarityBoost = 2U;
    } else if (r > 0.84f) {
        // Next 12.5%: Large / Rare specimen!
        sizeMul = nextRange(1.18f, 1.35f);
        sizeRarityBoost = 1U;
    } else if (r > 0.20f) {
        sizeMul = nextRange(0.90f, 1.17f);
        sizeRarityBoost = 0U;
    } else {
        sizeMul = nextRange(0.76f, 0.90f);
        sizeRarityBoost = 0U;
    }

    const u8 rarityIdx = static_cast<u8>(std::min<u32>(
        static_cast<u32>(FishRarity::Trophy),
        static_cast<u32>(prof.baseRarity) + static_cast<u32>(sizeRarityBoost)));

    CaughtFishRecord rec{};
    rec.species = sp;
    rec.rarity = static_cast<FishRarity>(rarityIdx);
    rec.lengthCm = prof.refLengthCm * sizeMul;
    // Physically realistic allometric cube-law weight scaling (W ~ L^3) with +/-8% natural plumpness jitter
    const f32 plump = nextRange(0.92f, 1.08f);
    rec.weightKg = prof.refWeightKg * (sizeMul * sizeMul * sizeMul) * plump;
    rec.visualScale = std::clamp(sizeMul, 0.78f, 1.48f);
    return rec;
}

void FishingSystem::reset(FishSystem* fishSystem) noexcept {
    if (fishSystem && targetFishId_ != 0ULL) {
        fishSystem->releaseFish(targetFishId_, bobberPos_);
    }
    state_ = FishingState::Idle;
    castCharge01_ = 0.0f;
    bobberDipOffset_ = 0.0f;
    bobWaitTimer_ = 0.0f;
    sightScanTimer_ = 0.0f;
    fallbackSpawnTimer_ = 0.0f;
    fallbackSpawned_ = false;
    nibblesRemaining_ = 0;
    nibbleTimer_ = 0.0f;
    biteTimer_ = 0.0f;
    targetFishId_ = 0ULL;
    fishStamina_ = 0.0f;
    lineTension01_ = 0.0f;
    maxTensionGraceSec_ = 0.0f;
    pullDir_ = FishPullDir::Resting;
    phaseTimer_ = 0.0f;
    isReeling_ = false;
    counterEval_ = CounterEvalResult{};
    rodBendLocalXZ_ = glm::vec2{0.0f};
    catchAnimTimer_ = 0.0f;
}

glm::vec3 FishingSystem::lineEndPos() const noexcept {
    if (state_ == FishingState::Fighting || state_ == FishingState::CatchLanding) {
        return hookedFishPos_;
    }
    return bobberPos_ + glm::vec3{0.0f, bobberDipOffset_, 0.0f};
}

f32 FishingSystem::rodFlexAmount01() const noexcept {
    switch (state_) {
        case FishingState::ChargingCast:
            return castCharge01_ * 0.45f;
        case FishingState::Bobbing:
            return 0.10f;
        case FishingState::Biting:
            return 0.52f;
        case FishingState::Fighting:
            return std::clamp(0.24f + lineTension01_ * 0.76f, 0.24f, 1.0f);
        case FishingState::CatchLanding:
            return 0.30f;
        case FishingState::Idle:
        case FishingState::Casting:
            return 0.0f;
    }
    return 0.0f;
}

void FishingSystem::beginFightPhase(FishPullDir nextDir, f32 durationSec) noexcept {
    pullDir_ = nextDir;
    phaseTimer_ = durationSec;
}

void FishingSystem::pickNextFightPhase(const FishFightProfile& prof) noexcept {
    const f32 staminaFrac = fishStamina01();
    // Exhausted fish rest more often and pull less aggressively!
    if (pullDir_ != FishPullDir::Resting) {
        const f32 restDur = nextRange(prof.restMinSec, prof.restMaxSec) * (1.35f - 0.35f * staminaFrac);
        beginFightPhase(FishPullDir::Resting, restDur);
        return;
    }
    const f32 roll = nextFloat01();
    const FishSpeciesDef& def = fishSpeciesDef(prof.species);
    FishPullDir nextDir = FishPullDir::Left;
    // Flat bottom-huggers & large heavy fish dive away more often; nimble fish mostly dart Left/Right!
    const f32 diveChance = (def.isFlatUndulate || def.bottomHug) ? 0.34f : ((prof.maxStamina >= 80.0f) ? 0.24f : 0.12f);
    if (roll < diveChance) {
        nextDir = FishPullDir::DiveAway;
    } else if (roll < diveChance + (1.0f - diveChance) * 0.5f) {
        nextDir = FishPullDir::Left;
    } else {
        nextDir = FishPullDir::Right;
    }
    const f32 dur = nextRange(prof.burstMinSec, prof.burstMaxSec) * (0.65f + 0.35f * staminaFrac);
    beginFightPhase(nextDir, dur);
}

void FishingSystem::update(
    f32 dt,
    const FishingInput& input,
    FishSystem& fishSystem,
    const WaterQueryFn& sampleWater,
    const BiomeQueryFn& sampleBiome,
    const SolidQueryFn& isSolidBlock,
    std::vector<FishingEvent>& outEvents) {
    if (dt <= 0.0f) {
        return;
    }
    const f32 stepDt = std::min(dt, 0.05f);
    bobberAnimTime_ += stepDt;

    // Immediately retract if player switches off the fishing rod!
    if (!input.holdingRod) {
        if (state_ != FishingState::Idle) {
            reset(&fishSystem);
        }
        return;
    }

    // Smooth decay of flexible wooden rod bend toward current target
    glm::vec2 targetRodBend{0.0f, 0.0f};
    postActionCooldownSec_ = std::max(0.0f, postActionCooldownSec_ - stepDt);

    switch (state_) {
        case FishingState::Idle: {
            if (postActionCooldownSec_ <= 0.0f && (input.castPressed || input.castHold)) {
                state_ = FishingState::ChargingCast;
                castCharge01_ = 0.06f;
            }
            break;
        }

        case FishingState::ChargingCast: {
            if (input.castHold) {
                castCharge01_ = std::min(1.0f, castCharge01_ + stepDt * 0.95f);
                // Flex wooden rod gently backward while charging!
                targetRodBend = glm::vec2{0.0f, -0.45f * castCharge01_};
            }
            if (input.castReleased || !input.castHold) {
                // Launch bobber along camera forward + upward loft arc!
                const f32 power = std::clamp(castCharge01_, 0.18f, 1.0f);
                const f32 launchSpeed = 7.5f + power * 10.5f;
                glm::vec3 dir = input.playerLookDir;
                const f32 dLen = glm::length(dir);
                dir = (dLen > 1e-4f) ? (dir / dLen) : glm::vec3{0.0f, 0.0f, -1.0f};
                glm::vec3 launchDir = glm::normalize(glm::vec3{dir.x, std::max(dir.y, -0.05f) + 0.34f, dir.z});

                bobberPos_ = input.rodTipWorldPos;
                bobberVel_ = launchDir * launchSpeed;
                bobberDipOffset_ = 0.0f;
                state_ = FishingState::Casting;
                outEvents.push_back(FishingEvent{FishingEvent::Kind::CastLaunched, bobberPos_, power, {}});
            }
            break;
        }

        case FishingState::Casting: {
            if (input.castPressed) {
                reset(&fishSystem);
                outEvents.push_back(FishingEvent{FishingEvent::Kind::Cancelled, bobberPos_, 0.0f, {}});
                break;
            }
            // Gravity + subtle wind drift
            bobberVel_.y -= 17.5f * stepDt;
            bobberVel_.x += input.windVelXZ.x * 0.18f * stepDt;
            bobberVel_.z += input.windVelXZ.y * 0.18f * stepDt;
            const glm::vec3 nextPos = bobberPos_ + bobberVel_ * stepDt;

            // Check water surface splashdown!
            const WaterForceSample ws = sampleWater ? sampleWater(nextPos.x, nextPos.z) : WaterForceSample{};
            if (ws.hasWater && nextPos.y <= ws.waterSurfaceY + 0.08f) {
                bobberPos_ = glm::vec3{nextPos.x, ws.waterSurfaceY, nextPos.z};
                bobberWaterY_ = ws.waterSurfaceY;
                bobberVel_ = glm::vec3{0.0f};
                bobberDipOffset_ = -0.14f;
                bobWaitTimer_ = 0.0f;
                sightScanTimer_ = 0.15f;
                fallbackSpawnTimer_ = nextRange(kFallbackSpawnDelaySec, kFallbackSpawnDelaySec + 2.4f);
                fallbackSpawned_ = false;
                targetFishId_ = 0ULL;
                nibblesRemaining_ = (nextFloat01() < 0.55f) ? 2 : 1;
                nibbleTimer_ = 0.0f;
                state_ = FishingState::Bobbing;
                outEvents.push_back(FishingEvent{FishingEvent::Kind::BobberSplash, bobberPos_, 1.0f, {}});
                break;
            }

            // Check dry land impact or too far
            const bool hitSolid = isSolidBlock && isSolidBlock(
                static_cast<i32>(std::floor(nextPos.x)),
                static_cast<i32>(std::floor(nextPos.y)),
                static_cast<i32>(std::floor(nextPos.z)));
            const f32 distFromPlayer = glm::length(nextPos - input.playerEyePos);
            if (hitSolid || distFromPlayer > kMaxLineLengthMeters || nextPos.y < input.playerFeetPos.y - 32.0f) {
                reset(&fishSystem);
                outEvents.push_back(FishingEvent{FishingEvent::Kind::Cancelled, nextPos, 0.0f, {}});
                break;
            }
            bobberPos_ = nextPos;
            targetRodBend = glm::vec2{0.0f, 0.25f};
            break;
        }

        case FishingState::Bobbing: {
            // RMB retracts the bobber cleanly back to Idle
            if (input.castPressed) {
                reset(&fishSystem);
                outEvents.push_back(FishingEvent{FishingEvent::Kind::Cancelled, bobberPos_, 0.0f, {}});
                break;
            }

            // Float bobber on live water surface + gentle river drift
            const WaterForceSample ws = sampleWater ? sampleWater(bobberPos_.x, bobberPos_.z) : WaterForceSample{};
            if (!ws.hasWater) {
                reset(&fishSystem);
                outEvents.push_back(FishingEvent{FishingEvent::Kind::Cancelled, bobberPos_, 0.0f, {}});
                break;
            }
            bobberWaterY_ = ws.waterSurfaceY;
            const glm::vec3 driftPos = bobberPos_ + glm::vec3{ws.flowVelocity.x * 0.22f * stepDt, 0.0f, ws.flowVelocity.z * 0.22f * stepDt};
            const WaterForceSample dws = sampleWater(driftPos.x, driftPos.z);
            const f32 lineDist = glm::length(driftPos - input.playerEyePos);
            if (dws.hasWater && lineDist < kMaxLineLengthMeters - 1.0f) {
                bobberPos_.x = driftPos.x;
                bobberPos_.z = driftPos.z;
                bobberWaterY_ = dws.waterSurfaceY;
            }
            bobberPos_.y = bobberWaterY_ + std::sin(bobberAnimTime_ * 3.8f) * 0.025f;
            bobberDipOffset_ += (0.0f - bobberDipOffset_) * std::min(1.0f, stepDt * 8.0f);
            bobWaitTimer_ += stepDt;

            if (lineDist > kMaxLineLengthMeters) {
                reset(&fishSystem);
                outEvents.push_back(FishingEvent{FishingEvent::Kind::Cancelled, bobberPos_, 0.0f, {}});
                break;
            }

            // Sight-Fishing Priority: prefer real swimming fish within 8.5m FIRST!
            FishEntityState* curiousFish = fishSystem.findFishById(targetFishId_);
            if (!curiousFish) {
                targetFishId_ = 0ULL;
                sightScanTimer_ -= stepDt;
                if (sightScanTimer_ <= 0.0f) {
                    sightScanTimer_ = 0.25f;
                    targetFishId_ = fishSystem.attractNearestFishToBobber(bobberPos_, kSightFishRadiusMeters);
                    curiousFish = fishSystem.findFishById(targetFishId_);
                }
                // Fallback spawn only if no real fish came after waiting ~6.5..8.9s!
                if (!curiousFish && !fallbackSpawned_ && bobWaitTimer_ >= fallbackSpawnTimer_) {
                    fallbackSpawned_ = true;
                    targetFishId_ = fishSystem.spawnAttractedFallbackFish(
                        bobberPos_, sampleWater, sampleBiome, isSolidBlock);
                    curiousFish = fishSystem.findFishById(targetFishId_);
                }
            }

            if (curiousFish) {
                const glm::vec3 targetUnderBobber = glm::vec3{bobberPos_.x, bobberWaterY_ - 0.22f, bobberPos_.z};
                fishSystem.setFishAttractTarget(targetFishId_, targetUnderBobber);
                const f32 distToBobber = std::hypot(curiousFish->pos.x - bobberPos_.x, curiousFish->pos.z - bobberPos_.z);
                if (distToBobber <= 0.65f) {
                    nibbleTimer_ -= stepDt;
                    if (nibbleTimer_ <= 0.0f) {
                        if (nibblesRemaining_ > 0) {
                            --nibblesRemaining_;
                            nibbleTimer_ = nextRange(0.55f, 1.05f);
                            bobberDipOffset_ = -0.11f;
                            outEvents.push_back(FishingEvent{FishingEvent::Kind::FishNibble, bobberPos_, 0.55f, {}});
                        } else {
                            // BITE!! Bobber plunges underwater!
                            bobberDipOffset_ = -0.34f;
                            biteWindowTotal_ = 1.35f;
                            biteTimer_ = biteWindowTotal_;
                            state_ = FishingState::Biting;
                            outEvents.push_back(FishingEvent{FishingEvent::Kind::FishBite, bobberPos_, 1.25f, {}});
                        }
                    }
                }
            }
            targetRodBend = glm::vec2{0.0f, 0.30f + std::abs(bobberDipOffset_) * 1.6f};
            break;
        }

        case FishingState::Biting: {
            bobberPos_.y = bobberWaterY_ - 0.26f + std::sin(bobberAnimTime_ * 26.0f) * 0.04f;
            bobberDipOffset_ = -0.18f;
            biteTimer_ -= stepDt;
            targetRodBend = glm::vec2{std::sin(bobberAnimTime_ * 22.0f) * 0.15f, 0.72f};

            // Player hooks with RMB (or LMB as forgiving convenience if they slam either button on bite!)
            if (input.castPressed) {
                FishEntityState* hooked = fishSystem.findFishById(targetFishId_);
                const FishSpecies sp = hooked ? hooked->species : FishSpecies::RiverMinnow;
                activeSpecimen_ = rollFishSpecimen(sp);

                if (hooked) {
                    fishSystem.setFishHooked(targetFishId_, true);
                    hooked->scale = activeSpecimen_.visualScale;
                    hookedFishPos_ = hooked->pos;
                    hookedFishYaw_ = hooked->yawRad;
                    hookedFishPitch_ = hooked->pitchRad;
                } else {
                    hookedFishPos_ = bobberPos_ - glm::vec3{0.0f, 0.25f, 0.0f};
                    hookedFishYaw_ = 0.0f;
                    hookedFishPitch_ = 0.0f;
                }

                const FishFightProfile& prof = fishFightProfile(sp);
                // Larger/rarer specimens have more fight stamina!
                const f32 sizeBoost = 0.85f + 0.35f * activeSpecimen_.visualScale;
                fishMaxStamina_ = prof.maxStamina * sizeBoost;
                fishStamina_ = fishMaxStamina_;
                lineTension01_ = 0.28f;
                maxTensionGraceSec_ = 0.0f;
                fishDistMeters_ = std::clamp(
                    std::hypot(hookedFishPos_.x - input.playerFeetPos.x, hookedFishPos_.z - input.playerFeetPos.z),
                    3.2f,
                    kMaxLineLengthMeters - 3.0f);
                thrashSplashTimer_ = 0.12f;

                // Always start with an immediate energetic lateral dart so the player feels the tug-of-war instantly!
                const FishPullDir firstDir = (nextFloat01() < 0.5f) ? FishPullDir::Left : FishPullDir::Right;
                beginFightPhase(firstDir, nextRange(prof.burstMinSec, prof.burstMaxSec));
                state_ = FishingState::Fighting;
                outEvents.push_back(FishingEvent{FishingEvent::Kind::FishHooked, hookedFishPos_, 1.3f, activeSpecimen_});
                break;
            }

            if (biteTimer_ <= 0.0f) {
                // Missed the bite reaction window!
                if (targetFishId_ != 0ULL) {
                    fishSystem.releaseFish(targetFishId_, bobberPos_);
                    targetFishId_ = 0ULL;
                }
                bobberDipOffset_ = 0.0f;
                nibblesRemaining_ = 1;
                bobWaitTimer_ = 0.0f;
                fallbackSpawned_ = false;
                state_ = FishingState::Bobbing;
                outEvents.push_back(FishingEvent{FishingEvent::Kind::MissedBite, bobberPos_, 0.6f, {}});
            }
            break;
        }

        case FishingState::Fighting: {
            // NOTE: RMB is intentionally locked during Fighting so players never accidentally
            // release/re-cast after double-tapping RMB on Bite! Switch hotbar slot to abort.
            const FishFightProfile& prof = fishFightProfile(activeSpecimen_.species);
            const f32 sizeFightMul = 0.88f + 0.32f * activeSpecimen_.visualScale;

            // Evaluate how well the player is turning in the OPPOSITE direction of the fish's pull!
            counterEval_ = evaluateCounterDirection(input.playerEyePos, input.playerLookDir, hookedFishPos_, pullDir_);
            isReeling_ = input.reelHold;

            // Advance burst / rest timer
            phaseTimer_ -= stepDt;
            if (phaseTimer_ <= 0.0f) {
                pickNextFightPhase(prof);
            }

            const f32 cq = counterEval_.counterQuality01;
            const bool isBursting = (pullDir_ != FishPullDir::Resting);
            const f32 staminaFrac = fishStamina01();

            // 1. Fish Stamina Drain:
            // Counter-steering in the opposite direction drains stamina strongly; passive staring barely tires the fish!
            if (isBursting) {
                f32 drain = 1.6f; // tiny natural exertion
                if (cq > 0.25f) {
                    drain += (9.5f + (isReeling_ ? 4.5f : 0.0f)) * cq;
                }
                fishStamina_ = std::max(0.0f, fishStamina_ - drain * stepDt);
            } else if (isReeling_) {
                fishStamina_ = std::max(0.0f, fishStamina_ - 2.5f * stepDt);
            }

            // 2. Line Tension Solver:
            // - Bursting + Reeling while NOT countering -> rapid dangerous tension spike!
            // - Bursting + Countering properly -> tension stays manageable while you brake the fish!
            // - Releasing LMB -> tension cools down smoothly (but fish takes a bit of line if you aren't countering)!
            f32 tensionDelta = 0.0f;
            if (isBursting) {
                const f32 burstIntensity = (0.55f + 0.65f * staminaFrac) * sizeFightMul;
                if (isReeling_) {
                    const f32 wrongPen = counterEval_.wrongDirection ? 1.85f : (cq < 0.30f ? 1.35f : 1.0f);
                    const f32 counterRelief = 1.0f - 0.64f * cq;
                    tensionDelta = (prof.tensionPerSec * 0.01f) * burstIntensity * wrongPen * counterRelief;
                } else {
                    // Not reeling during a burst: cools down steadily, faster when countering properly
                    tensionDelta = -0.32f - 0.24f * cq;
                }
            } else {
                // Resting window: safe to hold LMB and winch the tired fish straight in!
                tensionDelta = isReeling_ ? -0.14f : -0.60f;
            }
            lineTension01_ = std::clamp(lineTension01_ + tensionDelta * stepDt, 0.08f, 1.0f);

            // Check line snap (brief 0.35s redline grace window so player has a fair split-second to release LMB!)
            if (lineTension01_ >= 0.995f) {
                maxTensionGraceSec_ += stepDt;
                if (maxTensionGraceSec_ >= 0.35f) {
                    reset(&fishSystem);
                    postActionCooldownSec_ = 0.45f;
                    outEvents.push_back(FishingEvent{FishingEvent::Kind::LineSnapped, hookedFishPos_, 1.2f, activeSpecimen_});
                    break;
                }
            } else {
                maxTensionGraceSec_ = std::max(0.0f, maxTensionGraceSec_ - stepDt * 1.5f);
            }

            // 3. Distance & 3D Hooked Fish Trajectory inside real water!
            glm::vec2 toFishXZ{hookedFishPos_.x - input.playerFeetPos.x, hookedFishPos_.z - input.playerFeetPos.z};
            const f32 curDist = std::hypot(toFishXZ.x, toFishXZ.y);
            const glm::vec2 radialOut = (curDist > 1e-4f)
                ? (toFishXZ / curDist)
                : glm::vec2{input.playerLookDir.x, input.playerLookDir.z};
            // Right-handed Y-up: right of radialOut = (-radialOut.y, +radialOut.x)
            const glm::vec2 tangRight{-radialOut.y, radialOut.x};

            f32 radialVel = 0.0f;
            f32 lateralVel = 0.0f;
            if (isBursting) {
                // Energetic fish really BOLTS laterally & pulls line out unless you turn opposite to brake it!
                const f32 vigor = (0.38f + 0.82f * staminaFrac) * prof.pullStrength * sizeFightMul;
                if (pullDir_ == FishPullDir::Left) {
                    lateralVel = -3.85f * vigor * (1.0f - 0.38f * cq);
                    radialVel = (2.25f * vigor) * (1.0f - 0.82f * cq);
                } else if (pullDir_ == FishPullDir::Right) {
                    lateralVel = +3.85f * vigor * (1.0f - 0.38f * cq);
                    radialVel = (2.25f * vigor) * (1.0f - 0.82f * cq);
                } else {
                    // DiveAway: powerful straight-out run!
                    radialVel = (3.35f * vigor) * (1.0f - 0.78f * cq);
                    lateralVel = std::sin(bobberAnimTime_ * 5.2f) * 1.15f * vigor;
                }
                if (isReeling_) {
                    // Fresh high-stamina fish resists winching during surges; countering + wearing it down lets you gain line!
                    const f32 tiredBonus = 1.15f - 0.65f * staminaFrac;
                    const f32 reelEff = counterEval_.wrongDirection ? 0.08f : (0.18f + 0.88f * cq);
                    radialVel -= prof.reelSpeed * reelEff * tiredBonus;
                }
            } else {
                // Resting! Reeling drags the tired fish decisively toward shore!
                lateralVel = std::sin(bobberAnimTime_ * 2.5f) * 0.35f;
                radialVel = isReeling_ ? (-prof.reelSpeed * (1.45f - 0.30f * staminaFrac)) : 0.25f;
            }

            auto isValidFishWaterXZ = [&](f32 wx, f32 wz, WaterForceSample& outWs) -> bool {
                outWs = sampleWater ? sampleWater(wx, wz) : WaterForceSample{};
                if (!outWs.hasWater) {
                    return false;
                }
                const bool solid = isSolidBlock && isSolidBlock(
                    static_cast<i32>(std::floor(wx)),
                    static_cast<i32>(std::floor(hookedFishPos_.y)),
                    static_cast<i32>(std::floor(wz)));
                return !solid;
            };

            const glm::vec2 moveXZ = (radialOut * radialVel + tangRight * lateralVel) * stepDt;
            const glm::vec3 candPos = hookedFishPos_ + glm::vec3{moveXZ.x, 0.0f, moveXZ.y};
            WaterForceSample cws{};
            if (isValidFishWaterXZ(candPos.x, candPos.z, cws)) {
                hookedFishPos_.x = candPos.x;
                hookedFishPos_.z = candPos.z;
                const f32 targetDepth = (pullDir_ == FishPullDir::DiveAway) ? 0.72f : (isBursting ? 0.24f : 0.16f);
                const f32 minY = cws.carvedBedY + 0.14f;
                const f32 maxY = std::max(minY + 0.04f, cws.waterSurfaceY - 0.12f);
                const f32 desiredY = std::clamp(cws.waterSurfaceY - targetDepth, minY, maxY);
                hookedFishPos_.y += (desiredY - hookedFishPos_.y) * std::min(1.0f, stepDt * 6.0f);
                bobberWaterY_ = cws.waterSurfaceY;
            } else {
                // Hit a riverbank/rock! Bounce away into open water & flip lateral dart direction
                // (never teleport the fish toward the player when it hits a side bank!)
                const glm::vec2 flippedXZ = (radialOut * radialVel - tangRight * lateralVel) * stepDt;
                const glm::vec2 radialOnlyXZ = (radialOut * radialVel) * stepDt;
                if (isValidFishWaterXZ(hookedFishPos_.x + flippedXZ.x, hookedFishPos_.z + flippedXZ.y, cws)) {
                    hookedFishPos_.x += flippedXZ.x;
                    hookedFishPos_.z += flippedXZ.y;
                    bobberWaterY_ = cws.waterSurfaceY;
                    if (pullDir_ == FishPullDir::Left) pullDir_ = FishPullDir::Right;
                    else if (pullDir_ == FishPullDir::Right) pullDir_ = FishPullDir::Left;
                } else if (isValidFishWaterXZ(hookedFishPos_.x + radialOnlyXZ.x, hookedFishPos_.z + radialOnlyXZ.y, cws)) {
                    hookedFishPos_.x += radialOnlyXZ.x;
                    hookedFishPos_.z += radialOnlyXZ.y;
                    bobberWaterY_ = cws.waterSurfaceY;
                } else if (radialVel < 0.0f) {
                    // Only allow shallow shoreline pull-in when player is actually reeling the fish in!
                    const glm::vec2 pullIn = radialOut * radialVel * stepDt;
                    hookedFishPos_.x += pullIn.x;
                    hookedFishPos_.z += pullIn.y;
                }
            }

            // Face fish along its swimming direction (thrashing away during bursts, dragged head-first when tired)
            const glm::vec2 faceDir = isBursting
                ? (radialOut * std::max(0.25f, radialVel) + tangRight * lateralVel)
                : (-radialOut);
            if (std::hypot(faceDir.x, faceDir.y) > 1e-4f) {
                hookedFishYaw_ = std::atan2(faceDir.x, faceDir.y);
            }
            hookedFishPitch_ = (pullDir_ == FishPullDir::DiveAway) ? 0.28f : (isBursting ? -0.06f : -0.14f);

            // Sync back into real FishSystem entity so GPU renders the actual fighting fish!
            if (FishEntityState* fe = fishSystem.findFishById(targetFishId_)) {
                fe->pos = hookedFishPos_;
                fe->yawRad = hookedFishYaw_;
                fe->pitchRad = hookedFishPitch_;
                fe->wagSpeedMul = isBursting ? 2.85f : 1.15f;
            }

            // Periodic whitewater thrash splashes while fish darts!
            if (isBursting) {
                thrashSplashTimer_ -= stepDt;
                if (thrashSplashTimer_ <= 0.0f) {
                    thrashSplashTimer_ = nextRange(0.24f, 0.48f);
                    outEvents.push_back(FishingEvent{
                        FishingEvent::Kind::FishThrashSplash,
                        glm::vec3{hookedFishPos_.x, bobberWaterY_, hookedFishPos_.z},
                        0.65f + 0.55f * lineTension01_,
                        {},
                    });
                }
            }

            fishDistMeters_ = std::hypot(hookedFishPos_.x - input.playerFeetPos.x, hookedFishPos_.z - input.playerFeetPos.z);

            // Compute flexible wooden rod bend vector in rod-local space (x = lateral toward fish, y = forward flex)
            const f32 flexMag = 0.42f + 0.58f * lineTension01_;
            const f32 latBend = std::clamp(-counterEval_.signedYawOffsetDeg / 65.0f, -1.0f, 1.0f) * flexMag;
            targetRodBend = glm::vec2{latBend, flexMag};

            // Check Escape (> Max Line) or Catch (<= 1.85m)!
            if (fishDistMeters_ >= kMaxLineLengthMeters) {
                reset(&fishSystem);
                postActionCooldownSec_ = 0.45f;
                outEvents.push_back(FishingEvent{FishingEvent::Kind::FishEscaped, hookedFishPos_, 1.0f, activeSpecimen_});
                break;
            }
            if (fishDistMeters_ <= kCatchDistanceMeters) {
                catchStartPos_ = hookedFishPos_;
                catchAnimTimer_ = 0.0f;
                state_ = FishingState::CatchLanding;
                outEvents.push_back(FishingEvent{
                    FishingEvent::Kind::FishThrashSplash,
                    glm::vec3{hookedFishPos_.x, bobberWaterY_, hookedFishPos_.z},
                    1.35f,
                    activeSpecimen_,
                });
                break;
            }
            break;
        }

        case FishingState::CatchLanding: {
            catchAnimTimer_ += stepDt;
            const f32 t = std::clamp(catchAnimTimer_ / kCatchAnimDurationSec, 0.0f, 1.0f);
            const glm::vec3 targetHand = input.playerEyePos + input.playerLookDir * 0.85f - glm::vec3{0.0f, 0.25f, 0.0f};
            const glm::vec3 basePos = catchStartPos_ + (targetHand - catchStartPos_) * t;
            const f32 arcY = std::sin(t * kPi) * 1.15f;
            hookedFishPos_ = basePos + glm::vec3{0.0f, arcY, 0.0f};
            if (FishEntityState* fe = fishSystem.findFishById(targetFishId_)) {
                fe->pos = hookedFishPos_;
                fe->yawRad += stepDt * 8.0f;
                fe->pitchRad = -0.35f + t * 0.70f;
                fe->wagSpeedMul = 3.2f;
            }
            targetRodBend = glm::vec2{0.0f, 0.35f * (1.0f - t)};

            if (t >= 1.0f) {
                const CaughtFishRecord caught = activeSpecimen_;
                const glm::vec3 pos = hookedFishPos_;
                if (targetFishId_ != 0ULL) {
                    fishSystem.removeFishById(targetFishId_);
                    targetFishId_ = 0ULL;
                }
                reset(nullptr);
                postActionCooldownSec_ = 0.40f;
                outEvents.push_back(FishingEvent{FishingEvent::Kind::CaughtFish, pos, 1.0f, caught});
            }
            break;
        }
    }

    // Smooth elastic spring on the flexible wooden rod bend!
    rodBendLocalXZ_ += (targetRodBend - rodBendLocalXZ_) * std::min(1.0f, stepDt * 11.0f);
}

void FishingSystem::buildLinePoints(
    const glm::vec3& rodTipPos,
    std::vector<glm::vec3>& outPoints,
    int segments) const {
    outPoints.clear();
    if (state_ == FishingState::Idle || state_ == FishingState::ChargingCast) {
        return;
    }
    const int n = std::max(2, segments);
    const glm::vec3 endPos = lineEndPos();
    const f32 dist = glm::length(endPos - rodTipPos);
    // Slack catenary sag when bobbing; pulls taut straight line under tension during Fighting!
    const f32 sag = (state_ == FishingState::Fighting)
        ? std::max(0.01f, (1.0f - lineTension01_) * 0.35f)
        : std::clamp(dist * 0.08f, 0.08f, 0.75f);

    outPoints.reserve(static_cast<std::size_t>(n + 1));
    for (int i = 0; i <= n; ++i) {
        const f32 t = static_cast<f32>(i) / static_cast<f32>(n);
        glm::vec3 p = rodTipPos + (endPos - rodTipPos) * t;
        const f32 parabola = 4.0f * t * (1.0f - t);
        p.y -= sag * parabola;
        // Subtle taut-line vibration when tension is high (> 65%)
        if (state_ == FishingState::Fighting && lineTension01_ > 0.65f) {
            const f32 vib = (lineTension01_ - 0.65f) * 0.05f * std::sin(bobberAnimTime_ * 68.0f + t * 9.0f) * parabola;
            p.x += vib;
        }
        outPoints.push_back(p);
    }
}

} // namespace voxel
