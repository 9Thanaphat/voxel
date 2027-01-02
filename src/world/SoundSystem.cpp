#include "world/SoundSystem.hpp"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>

namespace voxel {

f32 surfaceNoiseMultiplier(BlockId block) noexcept {
    switch (baseBlock(block)) {
        // Soft damp/absorptive ground (quiet footsteps)
        case BlockId::Snow:
            return 0.80f;
        case BlockId::Mud:
            return 0.82f;
        case BlockId::Grass:
        case BlockId::HeatherGrass:
            return 0.84f;
        case BlockId::Sand:
        case BlockId::RedSand:
            return 0.86f;
        case BlockId::MossyStone:
        case BlockId::AlluvialSilt:
            return 0.88f;

        // Baseline loam / clay / soil
        case BlockId::Air:
        case BlockId::Dirt:
        case BlockId::Subsoil:
        case BlockId::Clay:
        case BlockId::Farmland:
        case BlockId::WetMossyCobble:
            return 1.00f;

        // Hard resonant stone, masonry, timber & ice
        case BlockId::Stone:
        case BlockId::DeepStone:
        case BlockId::Limestone:
        case BlockId::Slate:
        case BlockId::Shale:
        case BlockId::Chalk:
        case BlockId::Granite:
        case BlockId::Basalt:
        case BlockId::BasaltScoria:
        case BlockId::Sandstone:
        case BlockId::RedSandstone:
        case BlockId::Terracotta:
        case BlockId::OchreTerracotta:
        case BlockId::Travertine:
        case BlockId::CopperOre:
        case BlockId::StoneBrick:
        case BlockId::CrackedStoneBrick:
        case BlockId::OakPlanks:
        case BlockId::PinePlanks:
        case BlockId::Scaffold:
        case BlockId::OakLog:
        case BlockId::PineLog:
        case BlockId::BirchLog:
        case BlockId::MapleLog:
        case BlockId::SakuraLog:
        case BlockId::AcaciaLog:
        case BlockId::WillowLog:
        case BlockId::RedwoodLog:
        case BlockId::CypressLog:
        case BlockId::DeadwoodLog:
        case BlockId::JungleLog:
        case BlockId::PalmLog:
            return 1.15f;
        case BlockId::Ice:
        case BlockId::PackedGlacierIce:
            return 1.18f;
        case BlockId::SulfurCrust:
        case BlockId::SaltCrust:
            return 1.22f;
        case BlockId::VolcanicAsh:
            return 0.88f;

        // Crunchy gravel, loose pebbles, scree & dry forest leaf-litter (loudest underfoot!)
        case BlockId::DryDirt:
            return 1.26f;
        case BlockId::Podzol:
            return 1.30f;
        case BlockId::PineLeaves:
            return 1.34f;
        case BlockId::Gravel:
        case BlockId::RiverPebbles:
        case BlockId::ForestLitter:
            return 1.35f;
        case BlockId::OakLeaves:
            return 1.36f;
        case BlockId::Scree:
            return 1.38f;
        case BlockId::AutumnLeaves:
            return 1.40f;
    }
    return 1.00f;
}

void SoundSystem::clear() noexcept {
    currentRadiusM_ = 0.0f;
    windMaskFactor_ = 1.0f;
    lastSurfaceMul_ = 1.0f;
    playerUnderwater_ = false;
    playerDualMedium_ = false;
    playerCategory_ = SoundCategory::Footstep;
    pulses_.clear();
}

void SoundSystem::updatePlayerNoise(f32 dt, const PlayerNoiseInput& input) noexcept {
    const f32 stepDt = std::clamp(dt, 0.0f, 0.10f);
    playerOrigin_ = input.pos;

    // Strong ambient wind masks footsteps & distant movement (up to -25% effective hearing radius)
    const f32 windNorm = std::clamp((input.ambientWindSpeedMs - 3.0f) / 14.0f, 0.0f, 1.0f);
    windMaskFactor_ = 1.0f - windNorm * 0.25f;

    const f32 surfMul = surfaceNoiseMultiplier(input.underfootBlock);
    lastSurfaceMul_ = surfMul;

    const f32 spd = std::max(0.0f, input.horizontalSpeed);
    const bool moving = (spd > 0.08f);

    f32 targetRadiusM = 0.0f;
    playerUnderwater_ = false;
    playerDualMedium_ = false;
    playerCategory_ = SoundCategory::Footstep;

    if (input.flying) {
        targetRadiusM = 0.0f;
    } else if (input.stance == AcousticStance::Diving || input.submerged) {
        playerUnderwater_ = true;
        playerCategory_ = SoundCategory::WaterSplash;
        if (moving) {
            const f32 move01 = std::clamp(spd / 4.2f, 0.0f, 1.0f);
            targetRadiusM = input.sprinting
                ? (6.5f + 3.2f * move01)
                : (3.2f + 2.3f * move01);
        } else {
            targetRadiusM = 0.55f; // Faint underwater breathing / treading drift
        }
    } else if (input.stance == AcousticStance::Swimming) {
        playerDualMedium_ = true;
        playerCategory_ = SoundCategory::WaterSplash;
        if (moving) {
            const f32 move01 = std::clamp(spd / 4.4f, 0.0f, 1.0f);
            targetRadiusM = input.sprinting
                ? (13.8f + 2.8f * move01)
                : (10.8f + 3.2f * move01);
        } else {
            targetRadiusM = 2.4f; // Treading water surface ripples
        }
    } else if (input.stance == AcousticStance::Climbing) {
        targetRadiusM = 5.4f;
    } else if (!moving) {
        // Standing / crouching / prone motionless -> fades cleanly to silent
        targetRadiusM = 0.0f;
    } else {
        // Ground locomotion: Prone < Sneak/Crouch < Walk < Sprint, scaled by underfoot surface material
        f32 baseRadius = 0.0f;
        switch (input.stance) {
            case AcousticStance::Prone: {
                const f32 move01 = std::clamp(spd / 1.8f, 0.0f, 1.0f);
                baseRadius = 1.45f + 0.85f * move01; // 1.45 .. 2.30 m
                break;
            }
            case AcousticStance::Sneaking:
            case AcousticStance::Crouching: {
                const f32 move01 = std::clamp(spd / 2.6f, 0.0f, 1.0f);
                baseRadius = 2.55f + 1.45f * move01; // 2.55 .. 4.00 m
                break;
            }
            case AcousticStance::Standing:
            default: {
                if (input.sprinting) {
                    const f32 move01 = std::clamp((spd - 4.0f) / 3.8f, 0.0f, 1.0f);
                    baseRadius = 16.0f + 4.2f * move01; // 16.0 .. 20.2 m
                } else {
                    const f32 move01 = std::clamp(spd / 4.8f, 0.0f, 1.0f);
                    baseRadius = 7.4f + 2.8f * move01;  // 7.4 .. 10.2 m
                }
                break;
            }
        }
        if (input.inWater) {
            // Wading through shallow water splashes loudly in both air and water!
            playerDualMedium_ = true;
            playerCategory_ = SoundCategory::WaterSplash;
            targetRadiusM = baseRadius * 1.45f;
        } else if (!input.onGround) {
            // Airborne between jump and landing (minimal continuous sound until landing thud)
            targetRadiusM = baseRadius * 0.25f;
        } else {
            targetRadiusM = baseRadius * surfMul;
        }
    }

    // Smooth asymmetric response: rises crisply when making noise, decays smoothly when stopping
    const f32 rate = (targetRadiusM > currentRadiusM_) ? 10.5f : 4.2f;
    const f32 alpha = 1.0f - std::exp(-rate * stepDt);
    currentRadiusM_ += (targetRadiusM - currentRadiusM_) * alpha;
    if (currentRadiusM_ < 0.03f && targetRadiusM <= 0.0f) {
        currentRadiusM_ = 0.0f;
    }

    // Advance & expire transient expanding sound pulses
    for (std::size_t i = 0U; i < pulses_.size(); ) {
        SoundPulse& p = pulses_[i];
        p.ageSec += stepDt;
        if (p.ageSec >= p.durationSec) {
            pulses_[i] = pulses_.back();
            pulses_.pop_back();
            continue;
        }
        const f32 t = std::clamp(p.ageSec / std::max(0.05f, p.durationSec), 0.0f, 1.0f);
        // Fast ease-out wavefront expansion (reaches ~92% radius quickly so wildlife & player read it cleanly)
        const f32 easeOut = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
        p.currentRadiusM = std::max(0.45f, p.maxRadiusM * easeOut);
        p.intensity01 = std::clamp(1.0f - t * t, 0.0f, 1.0f);
        ++i;
    }
}

void SoundSystem::emitPulse(
    const glm::vec3& origin,
    f32 maxRadiusM,
    SoundCategory category,
    bool underwater,
    f32 durationSec) noexcept {
    if (maxRadiusM <= 0.5f) {
        return;
    }
    const f32 resolvedDuration = (durationSec > 0.05f)
        ? durationSec
        : std::clamp(0.55f + maxRadiusM * 0.024f, 0.65f, 1.45f);

    SoundPulse pulse{};
    pulse.origin = origin;
    pulse.maxRadiusM = maxRadiusM;
    pulse.currentRadiusM = std::min(maxRadiusM, 0.65f);
    pulse.ageSec = 0.0f;
    pulse.durationSec = resolvedDuration;
    pulse.intensity01 = 1.0f;
    pulse.category = category;
    pulse.underwater = underwater;
    pulse.dualMedium = (category == SoundCategory::WaterSplash && !underwater);

    if (pulses_.size() >= kMaxActivePulses) {
        // Evict the oldest/faintest pulse
        std::size_t oldestIdx = 0U;
        for (std::size_t i = 1U; i < pulses_.size(); ++i) {
            if (pulses_[i].intensity01 < pulses_[oldestIdx].intensity01) {
                oldestIdx = i;
            }
        }
        pulses_[oldestIdx] = pulse;
    } else {
        pulses_.push_back(pulse);
    }
}

HearingQueryResult SoundSystem::evaluateHearing(
    const glm::vec3& listenerPos,
    f32 listenerSensitivity,
    bool listenerUnderwater) const noexcept {
    HearingQueryResult best{};
    const f32 sens = std::clamp(listenerSensitivity, 0.1f, 3.0f);

    auto mediumFactor = [](bool srcUnderwater, bool srcDualMedium, bool dstUnderwater) noexcept -> f32 {
        if (srcDualMedium) {
            return dstUnderwater ? 0.92f : 1.0f;
        }
        if (srcUnderwater == dstUnderwater) {
            return 1.0f;
        }
        // Sound attenuates strongly across the air <-> water interface
        return srcUnderwater ? 0.35f : 0.45f;
    };

    // 1. Continuous player acoustic aura
    if (currentRadiusM_ > 0.15f) {
        const f32 effR = currentRadiusM_ * windMaskFactor_ * sens *
            mediumFactor(playerUnderwater_, playerDualMedium_, listenerUnderwater);
        if (effR > 0.15f) {
            const f32 dist = glm::length(listenerPos - playerOrigin_);
            if (dist <= effR) {
                const f32 strength = std::clamp(1.0f - (dist / effR), 0.01f, 1.0f);
                best.heard = true;
                best.strength01 = strength;
                best.sourcePos = playerOrigin_;
                best.category = playerCategory_;
            }
        }
    }

    // 2. Active expanding transient impulses (chop, tree fall, landing thud, mining, combat, splash)
    for (const SoundPulse& p : pulses_) {
        // Pulses carry slightly stronger through wind than quiet footsteps (half wind-masking penalty)
        const f32 pulseWindMask = 0.5f + 0.5f * windMaskFactor_;
        const f32 effR = p.maxRadiusM * pulseWindMask * sens *
            mediumFactor(p.underwater, p.dualMedium, listenerUnderwater);
        if (effR <= 0.25f) {
            continue;
        }
        const f32 dist = glm::length(listenerPos - p.origin);
        if (dist <= effR) {
            const f32 distAtten = std::clamp(1.0f - (dist / effR), 0.01f, 1.0f);
            const f32 strength = distAtten * std::max(0.25f, p.intensity01);
            if (!best.heard || strength > best.strength01) {
                best.heard = true;
                best.strength01 = strength;
                best.sourcePos = p.origin;
                best.category = p.category;
            }
        }
    }

    return best;
}

f32 SoundSystem::displayNoiseRadiusM() const noexcept {
    f32 peak = effectiveNoiseRadiusM();
    for (const SoundPulse& p : pulses_) {
        if (p.intensity01 > 0.12f) {
            const f32 pulseWindMask = 0.5f + 0.5f * windMaskFactor_;
            peak = std::max(peak, p.maxRadiusM * pulseWindMask * p.intensity01);
        }
    }
    return peak;
}

f32 SoundSystem::noiseLevel01() const noexcept {
    return std::clamp(displayNoiseRadiusM() / kMaxHudRadiusM, 0.0f, 1.0f);
}

const char* SoundSystem::noiseStatusLabel() const noexcept {
    const f32 r = displayNoiseRadiusM();
    if (r < 1.8f) {
        return "SILENT";
    }
    if (r < 5.5f) {
        return "QUIET";
    }
    if (r < 12.5f) {
        return "AUDIBLE";
    }
    return "LOUD";
}

} // namespace voxel
