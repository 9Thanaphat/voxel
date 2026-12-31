#include "world/FishSystem.hpp"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>

namespace voxel {

namespace {

constexpr f32 kPi = 3.14159265358979323846f;
constexpr f32 kTwoPi = 6.28318530717958647692f;

constexpr std::array<const char*, kFishArchetypeCount> kArchetypeFiles{{
    "fish_tiny.bbmodel",
    "fish_tiny_flat.bbmodel",
    "fish_medium.bbmodel",
    "fish_sleek.bbmodel",
    "fish_catfish.bbmodel",
    "fish_flat.bbmodel",
    "fish_large_pelagic.bbmodel",
}};

constexpr std::array<FishSpeciesDef, kFishSpeciesCount> kSpeciesTable{{
    // 0..5 Freshwater
    {FishSpecies::RiverMinnow, "RIVER MINNOW", "river_minnow.png", FishArchetype::Tiny,
     false, false, false, false, 0.35f, 3.6f, 10U, 18U, 0.85f, 1.18f, 1.25f, 3.6f, 11.5f, 0.065f, 0.14f},
    {FishSpecies::SwampBitterling, "SWAMP BITTERLING", "swamp_bitterling.png", FishArchetype::TinyFlat,
     false, false, false, false, 0.35f, 1.1f, 6U, 12U, 0.85f, 1.15f, 0.95f, 2.9f, 10.5f, 0.060f, 0.13f},
    {FishSpecies::YellowPerch, "YELLOW PERCH", "yellow_perch.png", FishArchetype::Medium,
     false, false, false, false, 0.65f, 2.0f, 3U, 6U, 0.72f, 0.92f, 1.05f, 2.8f, 8.2f, 0.085f, 0.25f},
    {FishSpecies::RainbowTrout, "RAINBOW TROUT", "rainbow_trout.png", FishArchetype::Sleek,
     false, false, false, true, 0.60f, 4.5f, 2U, 4U, 0.68f, 0.88f, 1.45f, 3.8f, 9.0f, 0.090f, 0.30f},
    {FishSpecies::RiverSalmon, "RIVER SALMON", "river_salmon.png", FishArchetype::Sleek,
     false, false, false, true, 0.90f, 5.0f, 2U, 5U, 0.92f, 1.16f, 1.65f, 4.2f, 8.5f, 0.105f, 0.38f},
    {FishSpecies::MireCatfish, "MIRE CATFISH", "mire_catfish.png", FishArchetype::Catfish,
     false, false, true, false, 1.15f, 1.4f, 1U, 2U, 0.92f, 1.18f, 0.78f, 2.3f, 6.2f, 0.110f, 0.44f},
    // 6..11 Saltwater
    {FishSpecies::SilverSardine, "SILVER SARDINE", "silver_sardine.png", FishArchetype::Tiny,
     true, false, false, false, 0.70f, 4.0f, 14U, 24U, 0.85f, 1.15f, 1.55f, 4.1f, 12.5f, 0.070f, 0.14f},
    {FishSpecies::CoastalDamselfish, "COASTAL DAMSELFISH", "coastal_damselfish.png", FishArchetype::TinyFlat,
     true, false, false, false, 0.65f, 3.0f, 5U, 10U, 0.90f, 1.22f, 1.10f, 3.2f, 11.0f, 0.068f, 0.14f},
    {FishSpecies::SandFlounder, "SAND FLOUNDER", "sand_flounder.png", FishArchetype::Flat,
     true, true, true, false, 0.65f, 2.5f, 1U, 3U, 0.82f, 1.12f, 0.72f, 2.4f, 7.2f, 0.062f, 0.26f},
    {FishSpecies::CoastalSeaBass, "COASTAL SEA BASS", "coastal_seabass.png", FishArchetype::Medium,
     true, false, false, false, 1.20f, 4.0f, 2U, 5U, 0.95f, 1.20f, 1.35f, 3.6f, 7.8f, 0.095f, 0.30f},
    {FishSpecies::AtlanticCod, "ATLANTIC COD", "atlantic_cod.png", FishArchetype::Sleek,
     true, false, false, false, 2.60f, 4.5f, 2U, 5U, 0.95f, 1.18f, 1.25f, 3.4f, 7.4f, 0.100f, 0.38f},
    {FishSpecies::BluefinTuna, "BLUEFIN TUNA", "bluefin_tuna.png", FishArchetype::LargePelagic,
     true, false, false, false, 4.20f, 5.5f, 2U, 4U, 0.92f, 1.22f, 2.35f, 5.2f, 7.0f, 0.135f, 0.56f},
}};

[[nodiscard]] f32 wrapAngleRad(f32 a) noexcept {
    while (a > kPi) a -= kTwoPi;
    while (a < -kPi) a += kTwoPi;
    return a;
}

[[nodiscard]] f32 resolveActualBedY(
    f32 wx,
    f32 wz,
    const WaterForceSample& ws,
    const FishSystem::SolidQueryFn& isSolid) noexcept {
    f32 bedY = ws.carvedBedY;
    if (!isSolid) {
        return bedY;
    }
    const i32 ix = static_cast<i32>(std::floor(wx));
    const i32 iz = static_cast<i32>(std::floor(wz));
    const i32 topCheck = static_cast<i32>(std::floor(ws.waterSurfaceY - 0.15f));
    const i32 botCheck = std::max(topCheck - 16, static_cast<i32>(std::floor(ws.carvedBedY)) - 2);
    for (i32 y = topCheck; y >= botCheck; --y) {
        if (isSolid(ix, y, iz)) {
            bedY = std::max(bedY, static_cast<f32>(y + 1));
            break;
        }
    }
    return bedY;
}

} // namespace

const char* fishArchetypeModelFile(FishArchetype arch) noexcept {
    const std::size_t idx = static_cast<std::size_t>(arch);
    return (idx < kFishArchetypeCount) ? kArchetypeFiles[idx] : kArchetypeFiles[0];
}

const FishSpeciesDef& fishSpeciesDef(FishSpecies sp) noexcept {
    const std::size_t idx = static_cast<std::size_t>(sp);
    return (idx < kFishSpeciesCount) ? kSpeciesTable[idx] : kSpeciesTable[0];
}

bool isSaltwaterBiome(BiomeId biome) noexcept {
    return biome == BiomeId::Ocean ||
           biome == BiomeId::DeepOcean ||
           biome == BiomeId::Beach ||
           biome == BiomeId::RockyCoast;
}

bool fishCanSpawnInHabitat(
    FishSpecies sp,
    BiomeId biome,
    f32 waterDepth,
    f32 flowSpeedMs,
    bool isRiver) noexcept {
    const FishSpeciesDef& def = fishSpeciesDef(sp);
    const bool salt = isSaltwaterBiome(biome);
    if (def.isSaltwater != salt) {
        return false;
    }
    if (waterDepth < def.minDepth || flowSpeedMs > def.maxFlowSpeed) {
        return false;
    }
    switch (sp) {
        case FishSpecies::RiverMinnow:
            return true;
        case FishSpecies::SwampBitterling:
            return biome == BiomeId::Swamp || biome == BiomeId::Lake || (!isRiver && flowSpeedMs < 0.75f);
        case FishSpecies::YellowPerch:
            return biome == BiomeId::Lake || biome == BiomeId::Meadow ||
                   biome == BiomeId::AutumnForest || biome == BiomeId::TemperateForest ||
                   biome == BiomeId::FlowerValley || biome == BiomeId::Swamp;
        case FishSpecies::RainbowTrout:
            return isRiver || biome == BiomeId::Taiga || biome == BiomeId::HighlandMoor ||
                   biome == BiomeId::AlpineTundra || biome == BiomeId::RedwoodForest;
        case FishSpecies::RiverSalmon:
            return isRiver || biome == BiomeId::Taiga || biome == BiomeId::RedwoodForest ||
                   biome == BiomeId::TemperateForest || biome == BiomeId::Lake;
        case FishSpecies::MireCatfish:
            return biome == BiomeId::Swamp || biome == BiomeId::Lake || flowSpeedMs < 1.0f;
        case FishSpecies::SilverSardine:
            return true;
        case FishSpecies::CoastalDamselfish:
            return biome != BiomeId::DeepOcean && waterDepth <= 7.5f;
        case FishSpecies::SandFlounder:
            return (biome == BiomeId::Beach || biome == BiomeId::Ocean) && waterDepth <= 8.5f;
        case FishSpecies::CoastalSeaBass:
            return biome == BiomeId::Ocean || biome == BiomeId::RockyCoast || biome == BiomeId::Beach;
        case FishSpecies::AtlanticCod:
            return biome == BiomeId::DeepOcean || (biome == BiomeId::Ocean && waterDepth >= 3.0f);
        case FishSpecies::BluefinTuna:
            return biome == BiomeId::DeepOcean || waterDepth >= 5.0f;
    }
    return false;
}

void FishSystem::clear() noexcept {
    fish_.clear();
    spawnAccumSec_ = 0.0f;
}

f32 FishSystem::nextFloat01() noexcept {
    rngState_ += 0x9E3779B97F4A7C15ULL;
    u64 z = rngState_;
    z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
    z ^= (z >> 31U);
    return static_cast<f32>(z & 0xFFFFFFU) / static_cast<f32>(0x1000000U);
}

f32 FishSystem::nextRange(f32 lo, f32 hi) noexcept {
    return lo + (hi - lo) * nextFloat01();
}

bool FishSystem::trySpawnSchoolAt(
    FishSpecies sp,
    f32 wx,
    f32 wz,
    const WaterQueryFn& sampleWater,
    const SolidQueryFn& isSolidBlock) {
    if (!sampleWater || fish_.size() >= kMaxActiveFish) {
        return false;
    }
    const WaterForceSample ws = sampleWater(wx, wz);
    if (!ws.hasWater || ws.poolType == WaterPoolType::SulfideAcid) {
        return false;
    }
    const f32 bedY = resolveActualBedY(wx, wz, ws, isSolidBlock);
    const f32 clearDepth = ws.waterSurfaceY - bedY;
    const FishSpeciesDef& def = fishSpeciesDef(sp);
    if (clearDepth < std::max(0.32f, def.minDepth * 0.70f)) {
        return false;
    }

    const u8 span = static_cast<u8>(std::max<int>(1, static_cast<int>(def.schoolMax) - static_cast<int>(def.schoolMin) + 1));
    const std::size_t desiredCount = static_cast<std::size_t>(
        def.schoolMin + static_cast<u8>(nextFloat01() * static_cast<f32>(span)));
    const std::size_t budget = std::min(desiredCount, kMaxActiveFish - fish_.size());
    if (budget == 0U) {
        return false;
    }

    const u32 schoolId = nextSchoolId_++;
    const f32 baseYaw = nextRange(-kPi, kPi);
    const f32 spread = (def.archetype == FishArchetype::Tiny || def.archetype == FishArchetype::TinyFlat)
        ? 1.15f
        : 2.10f;

    std::size_t spawned = 0U;
    for (std::size_t i = 0U; i < budget; ++i) {
        const f32 ang = nextRange(0.0f, kTwoPi);
        const f32 rad = std::sqrt(nextFloat01()) * spread;
        const f32 fx = wx + std::cos(ang) * rad;
        const f32 fz = wz + std::sin(ang) * rad;
        const WaterForceSample fws = sampleWater(fx, fz);
        if (!fws.hasWater || fws.poolType == WaterPoolType::SulfideAcid) {
            continue;
        }
        const f32 fBedY = resolveActualBedY(fx, fz, fws, isSolidBlock);
        const f32 minY = fBedY + (def.bottomHug ? 0.12f : 0.22f);
        const f32 maxY = fws.waterSurfaceY - (def.bottomHug ? 0.24f : 0.18f);
        if (maxY <= minY + 0.04f) {
            continue;
        }
        const f32 depthBias = def.bottomHug ? nextRange(0.02f, 0.16f) : nextRange(0.24f, 0.78f);
        const f32 fy = minY + (maxY - minY) * depthBias;
        const f32 yaw = wrapAngleRad(baseYaw + nextRange(-0.45f, 0.45f));

        FishEntityState st{};
        st.fishId = nextFishId_++;
        st.species = sp;
        st.schoolId = schoolId;
        st.pos = glm::vec3{fx, fy, fz};
        st.vel = glm::vec3{std::sin(yaw) * def.cruiseSpeed, 0.0f, std::cos(yaw) * def.cruiseSpeed};
        st.scale = nextRange(def.scaleMin, def.scaleMax);
        st.yawRad = yaw;
        st.pitchRad = 0.0f;
        st.wagPhase = nextRange(0.0f, kTwoPi);
        st.wagSpeedMul = 1.0f;
        st.wanderTimer = nextRange(0.8f, 3.2f);
        st.wanderTurn = nextRange(-0.55f, 0.55f);
        st.depthBias01 = depthBias;
        fish_.push_back(st);
        ++spawned;
    }
    return spawned > 0U;
}

void FishSystem::update(
    f32 dt,
    const glm::vec3& focusPos,
    const glm::vec3& playerBodyPos,
    bool playerInWater,
    const WaterQueryFn& sampleWater,
    const BiomeQueryFn& sampleBiome,
    const SolidQueryFn& isSolidBlock) {
    if (!sampleWater || !sampleBiome || dt <= 0.0f) {
        return;
    }
    const f32 stepDt = std::min(dt, 0.05f);

    // 1. Despawn fish far outside the active player bubble (62m), never despawning hooked fish!
    constexpr f32 kDespawnDistSq = 62.0f * 62.0f;
    for (std::size_t i = 0U; i < fish_.size(); ) {
        const glm::vec3 d = fish_[i].pos - focusPos;
        if (!fish_[i].hookedByPlayer && (d.x * d.x + d.z * d.z) > kDespawnDistSq) {
            fish_[i] = fish_.back();
            fish_.pop_back();
        } else {
            ++i;
        }
    }

    // 2. Periodically spawn biome-matched freshwater & saltwater schools around player!
    spawnAccumSec_ += stepDt;
    const f32 spawnInterval = (fish_.size() < 48U) ? 0.16f : 0.45f;
    if (spawnAccumSec_ >= spawnInterval && fish_.size() < kMaxActiveFish) {
        spawnAccumSec_ = 0.0f;
        const int attempts = (fish_.size() < 48U) ? 8 : 4;
        for (int a = 0; a < attempts && fish_.size() < kMaxActiveFish; ++a) {
            const f32 minR = playerInWater ? 5.5f : 7.0f;
            const f32 maxR = playerInWater ? 34.0f : 44.0f;
            const f32 ang = nextRange(0.0f, kTwoPi);
            const f32 dist = nextRange(minR, maxR);
            const f32 wx = focusPos.x + std::cos(ang) * dist;
            const f32 wz = focusPos.z + std::sin(ang) * dist;
            const WaterForceSample ws = sampleWater(wx, wz);
            if (!ws.hasWater || ws.depth < 0.35f || ws.poolType == WaterPoolType::SulfideAcid) {
                continue;
            }
            const BiomeId biome = sampleBiome(wx, wz);
            const f32 flowSpd = std::hypot(ws.flowVelocity.x, ws.flowVelocity.z);

            // Gather all eligible species for this exact habitat
            std::array<FishSpecies, kFishSpeciesCount> cands{};
            std::size_t candCount = 0U;
            for (std::size_t si = 0U; si < kFishSpeciesCount; ++si) {
                const FishSpecies sp = static_cast<FishSpecies>(si);
                if (fishCanSpawnInHabitat(sp, biome, ws.depth, flowSpd, ws.isRiver)) {
                    cands[candCount++] = sp;
                }
            }
            if (candCount == 0U) {
                continue;
            }
            const FishSpecies chosen = cands[static_cast<std::size_t>(nextFloat01() * static_cast<f32>(candCount)) % candCount];
            if (trySpawnSchoolAt(chosen, wx, wz, sampleWater, isSolidBlock)) {
                break;
            }
        }
    }

    // 3. Advance Boids schooling + river current alignment + player flee + strict water containment
    const std::size_t n = fish_.size();
    for (std::size_t i = 0U; i < n; ++i) {
        FishEntityState& f = fish_[i];
        const FishSpeciesDef& def = fishSpeciesDef(f.species);

        // Hooked fish are driven directly by FishingSystem tug-of-war physics (still animated smoothly!)
        if (f.hookedByPlayer) {
            f.wagPhase += stepDt * def.wagFreq * f.wagSpeedMul;
            if (f.wagPhase > 1000.0f) {
                f.wagPhase = std::fmod(f.wagPhase, kTwoPi);
            }
            continue;
        }

        const WaterForceSample ws = sampleWater(f.pos.x, f.pos.z);
        if (!ws.hasWater) {
            // Emergency rescue back toward player or despawn if chunk dried out
            f.pos.x = focusPos.x + 1000.0f;
            continue;
        }
        const f32 bedY = resolveActualBedY(f.pos.x, f.pos.z, ws, isSolidBlock);
        const f32 minY = bedY + (def.bottomHug ? 0.11f : 0.20f);
        const f32 maxY = std::max(minY + 0.04f, ws.waterSurfaceY - (def.bottomHug ? 0.20f : 0.16f));

        // 3a. Wander timer
        f.wanderTimer -= stepDt;
        if (f.wanderTimer <= 0.0f) {
            f.wanderTimer = nextRange(1.2f, 3.6f);
            f.wanderTurn = nextRange(-0.75f, 0.75f);
        }

        // 3b. Lightweight same-school Boids (Separation + Alignment + Cohesion)
        glm::vec3 sep{0.0f};
        glm::vec3 ali{0.0f};
        glm::vec3 coh{0.0f};
        int neighbors = 0;
        const f32 schoolRad = (def.archetype == FishArchetype::Tiny || def.archetype == FishArchetype::TinyFlat)
            ? 2.6f : 4.2f;
        const f32 sepDist = (def.archetype == FishArchetype::Tiny || def.archetype == FishArchetype::TinyFlat)
            ? 0.42f : 0.95f;
        const f32 schoolRadSq = schoolRad * schoolRad;
        const f32 sepDistSq = sepDist * sepDist;

        for (std::size_t j = 0U; j < n && neighbors < 12; ++j) {
            if (j == i || fish_[j].schoolId != f.schoolId) {
                continue;
            }
            const glm::vec3 diff = f.pos - fish_[j].pos;
            const f32 dSq = glm::dot(diff, diff);
            if (dSq < 1e-6f || dSq > schoolRadSq) {
                continue;
            }
            ++neighbors;
            ali += fish_[j].vel;
            coh += fish_[j].pos;
            if (dSq < sepDistSq) {
                sep += diff / std::max(dSq, 0.02f);
            }
        }

        glm::vec3 steer{0.0f};
        if (neighbors > 0) {
            const f32 invN = 1.0f / static_cast<f32>(neighbors);
            const glm::vec3 avgVel = ali * invN;
            const glm::vec3 center = coh * invN;
            steer += sep * 1.45f;
            steer += (avgVel - f.vel) * 0.85f;
            steer += (center - f.pos) * 0.55f;
        }

        // Gentle organic wander
        const glm::vec3 curFwd{std::sin(f.yawRad), 0.0f, std::cos(f.yawRad)};
        const glm::vec3 curRight{curFwd.z, 0.0f, -curFwd.x};
        steer += curRight * (f.wanderTurn * 0.9f);

        // 3c. Upstream station-holding for river Trout & Salmon!
        const f32 flowSpd = std::hypot(ws.flowVelocity.x, ws.flowVelocity.z);
        if (def.faceUpstream && flowSpd > 0.25f) {
            const glm::vec3 upstream{-ws.flowVelocity.x / flowSpd, 0.0f, -ws.flowVelocity.z / flowSpd};
            steer += upstream * (1.35f * std::min(flowSpd, 2.5f));
        }

        // 3d. Player flee scatter when player dives/wades nearby (suppressed while curious about bobber!)
        f.fleeTimer = std::max(0.0f, f.fleeTimer - stepDt);
        if (f.attractedToBobber) {
            const glm::vec3 toBob = f.attractTargetPos - f.pos;
            const f32 dBob = glm::length(toBob);
            if (dBob > 0.16f) {
                steer += (toBob / dBob) * 5.2f;
            }
        } else {
            const f32 fleeRadius = (def.archetype == FishArchetype::Tiny || def.archetype == FishArchetype::TinyFlat)
                ? 4.2f : 3.2f;
            const glm::vec3 fromPlayer = f.pos - playerBodyPos;
            const f32 playerDistSq = glm::dot(fromPlayer, fromPlayer);
            if (playerDistSq < fleeRadius * fleeRadius && playerDistSq > 1e-4f) {
                const f32 pDist = std::sqrt(playerDistSq);
                const f32 urgency = 1.0f - (pDist / fleeRadius);
                steer += (fromPlayer / pDist) * (7.5f * urgency);
                f.fleeTimer = std::max(f.fleeTimer, 0.85f);
            }
        }

        // 3e. Shore & solid-voxel obstacle avoidance probe (look ahead 1.1m)
        const f32 probeDist = std::max(0.85f, def.halfLengthMeters * 3.0f);
        const glm::vec3 ahead = f.pos + curFwd * probeDist;
        const WaterForceSample aheadWs = sampleWater(ahead.x, ahead.z);
        const bool blockedAhead =
            !aheadWs.hasWater ||
            aheadWs.depth < 0.28f ||
            (isSolidBlock && isSolidBlock(
                static_cast<i32>(std::floor(ahead.x)),
                static_cast<i32>(std::floor(f.pos.y)),
                static_cast<i32>(std::floor(ahead.z))));
        if (blockedAhead) {
            // Sample left & right probes to turn toward deeper open water
            const glm::vec3 leftP = f.pos + (curFwd * 0.5f - curRight * 0.86f) * probeDist;
            const glm::vec3 rightP = f.pos + (curFwd * 0.5f + curRight * 0.86f) * probeDist;
            const WaterForceSample lWs = sampleWater(leftP.x, leftP.z);
            const WaterForceSample rWs = sampleWater(rightP.x, rightP.z);
            const f32 lScore = lWs.hasWater ? lWs.depth : -1.0f;
            const f32 rScore = rWs.hasWater ? rWs.depth : -1.0f;
            const f32 turnSign = (rScore >= lScore) ? 1.0f : -1.0f;
            steer += curRight * (turnSign * 6.5f) - curFwd * 3.5f;
        }

        // 3f. Preferred vertical depth keeping
        const f32 targetY = f.attractedToBobber
            ? std::clamp(f.attractTargetPos.y, minY, maxY)
            : (minY + (maxY - minY) * f.depthBias01);
        steer.y += (targetY - f.pos.y) * (f.attractedToBobber ? 4.0f : (def.bottomHug ? 3.2f : 1.6f));

        // Integrate velocity smoothly
        const f32 targetSpeed = (f.fleeTimer > 0.0f) ? def.fleeSpeed : def.cruiseSpeed;
        f.vel += steer * stepDt;
        const f32 spd = glm::length(f.vel);
        if (spd > 1e-4f) {
            const f32 clampedSpd = std::clamp(spd, targetSpeed * 0.55f, targetSpeed);
            f.vel = (f.vel / spd) * clampedSpd;
        } else {
            f.vel = curFwd * targetSpeed;
        }

        // Gentle passive drift from river flow (except bottom-huggers anchored to mud/sand)
        const glm::vec3 drift = def.bottomHug
            ? glm::vec3{0.0f}
            : glm::vec3{ws.flowVelocity.x * 0.14f, 0.0f, ws.flowVelocity.z * 0.14f};

        const glm::vec3 nextPos = f.pos + (f.vel + drift) * stepDt;
        const WaterForceSample nextWs = sampleWater(nextPos.x, nextPos.z);
        const bool nextSolid = isSolidBlock && isSolidBlock(
            static_cast<i32>(std::floor(nextPos.x)),
            static_cast<i32>(std::floor(nextPos.y)),
            static_cast<i32>(std::floor(nextPos.z)));
        if (nextWs.hasWater && !nextSolid) {
            f.pos.x = nextPos.x;
            f.pos.z = nextPos.z;
            const f32 nBedY = resolveActualBedY(f.pos.x, f.pos.z, nextWs, isSolidBlock);
            const f32 nMinY = nBedY + (def.bottomHug ? 0.11f : 0.20f);
            const f32 nMaxY = std::max(nMinY + 0.04f, nextWs.waterSurfaceY - (def.bottomHug ? 0.20f : 0.16f));
            f.pos.y = std::clamp(nextPos.y, nMinY, nMaxY);
        } else {
            // Bounce cleanly inward so fish never clip onto dry shore blocks
            f.vel.x = -f.vel.x * 0.75f;
            f.vel.z = -f.vel.z * 0.75f;
            f.pos.y = std::clamp(f.pos.y, minY, maxY);
        }

        // Smooth heading yaw & subtle dive/climb pitch
        const f32 horizSpd = std::hypot(f.vel.x, f.vel.z);
        if (horizSpd > 0.05f) {
            const f32 targetYaw = std::atan2(f.vel.x, f.vel.z);
            const f32 dyaw = wrapAngleRad(targetYaw - f.yawRad);
            f.yawRad = wrapAngleRad(f.yawRad + dyaw * std::min(1.0f, stepDt * 7.5f));
            const f32 targetPitch = std::clamp(-std::atan2(f.vel.y, horizSpd), -0.45f, 0.45f);
            f.pitchRad += (targetPitch - f.pitchRad) * std::min(1.0f, stepDt * 6.0f);
        }

        // Advance continuous wag phase proportional to live swim speed!
        const f32 speedRatio = std::clamp(glm::length(f.vel) / std::max(0.25f, def.cruiseSpeed), 0.65f, 2.8f);
        f.wagSpeedMul += (speedRatio - f.wagSpeedMul) * std::min(1.0f, stepDt * 8.0f);
        f.wagPhase += stepDt * def.wagFreq * f.wagSpeedMul;
        if (f.wagPhase > 1000.0f) {
            f.wagPhase = std::fmod(f.wagPhase, kTwoPi);
        }
    }
}

void FishSystem::buildRenderBuckets(
    std::array<std::vector<FishRenderInstance>, kFishArchetypeCount>& outBuckets) const {
    for (auto& b : outBuckets) {
        b.clear();
    }
    for (const FishEntityState& f : fish_) {
        const FishSpeciesDef& def = fishSpeciesDef(f.species);
        const std::size_t archIdx = static_cast<std::size_t>(def.archetype);
        if (archIdx >= kFishArchetypeCount) {
            continue;
        }
        outBuckets[archIdx].push_back(FishRenderInstance{
            glm::vec4{f.pos, f.scale},
            glm::vec4{f.yawRad, f.pitchRad, f.wagPhase, f.wagSpeedMul},
            glm::vec4{
                static_cast<f32>(static_cast<u8>(f.species)),
                def.wagAmp,
                def.isFlatUndulate ? 1.0f : 0.0f,
                def.halfLengthMeters,
            },
        });
    }
}

u64 FishSystem::attractNearestFishToBobber(
    const glm::vec3& bobberPos,
    f32 maxRadius) noexcept {
    const f32 maxRadSq = maxRadius * maxRadius;
    f32 bestDistSq = maxRadSq;
    FishEntityState* best = nullptr;
    for (FishEntityState& f : fish_) {
        if (f.hookedByPlayer || f.fleeTimer > 0.25f) {
            continue;
        }
        const glm::vec3 d = f.pos - bobberPos;
        const f32 dSq = d.x * d.x + d.z * d.z;
        if (dSq < bestDistSq) {
            bestDistSq = dSq;
            best = &f;
        }
    }
    if (!best) {
        return 0ULL;
    }
    best->attractedToBobber = true;
    best->attractTargetPos = bobberPos - glm::vec3{0.0f, 0.22f, 0.0f};
    return best->fishId;
}

u64 FishSystem::spawnAttractedFallbackFish(
    const glm::vec3& bobberPos,
    const WaterQueryFn& sampleWater,
    const BiomeQueryFn& sampleBiome,
    const SolidQueryFn& isSolidBlock) {
    if (!sampleWater || !sampleBiome || fish_.size() >= kMaxActiveFish) {
        return 0ULL;
    }
    const WaterForceSample centerWs = sampleWater(bobberPos.x, bobberPos.z);
    if (!centerWs.hasWater || centerWs.poolType == WaterPoolType::SulfideAcid) {
        return 0ULL;
    }
    const BiomeId biome = sampleBiome(bobberPos.x, bobberPos.z);
    const f32 flowSpd = std::hypot(centerWs.flowVelocity.x, centerWs.flowVelocity.z);

    std::array<FishSpecies, kFishSpeciesCount> cands{};
    std::size_t candCount = 0U;
    for (std::size_t si = 0U; si < kFishSpeciesCount; ++si) {
        const FishSpecies sp = static_cast<FishSpecies>(si);
        if (fishCanSpawnInHabitat(sp, biome, std::max(centerWs.depth, 0.45f), flowSpd, centerWs.isRiver)) {
            cands[candCount++] = sp;
        }
    }
    const FishSpecies chosen = (candCount > 0U)
        ? cands[static_cast<std::size_t>(nextFloat01() * static_cast<f32>(candCount)) % candCount]
        : (isSaltwaterBiome(biome) ? FishSpecies::SilverSardine : FishSpecies::RiverMinnow);
    const FishSpeciesDef& def = fishSpeciesDef(chosen);

    // Try placing 2.8..4.4m away from the bobber inside valid water so the player watches it swim in!
    glm::vec3 spawnPos = bobberPos - glm::vec3{0.0f, 0.25f, 0.0f};
    for (int attempt = 0; attempt < 12; ++attempt) {
        const f32 ang = nextRange(0.0f, kTwoPi);
        const f32 dist = nextRange(2.8f, 4.4f);
        const f32 wx = bobberPos.x + std::cos(ang) * dist;
        const f32 wz = bobberPos.z + std::sin(ang) * dist;
        const WaterForceSample ws = sampleWater(wx, wz);
        if (!ws.hasWater || ws.depth < 0.35f || ws.poolType == WaterPoolType::SulfideAcid) {
            continue;
        }
        const f32 bedY = resolveActualBedY(wx, wz, ws, isSolidBlock);
        const f32 fy = std::clamp(ws.waterSurfaceY - 0.30f, bedY + 0.16f, ws.waterSurfaceY - 0.16f);
        if (isSolidBlock && isSolidBlock(
                static_cast<i32>(std::floor(wx)),
                static_cast<i32>(std::floor(fy)),
                static_cast<i32>(std::floor(wz)))) {
            continue;
        }
        spawnPos = glm::vec3{wx, fy, wz};
        break;
    }

    const glm::vec3 toBob = bobberPos - spawnPos;
    const f32 yaw = std::atan2(toBob.x, toBob.z);

    FishEntityState st{};
    st.fishId = nextFishId_++;
    st.species = chosen;
    st.schoolId = nextSchoolId_++;
    st.pos = spawnPos;
    st.vel = glm::vec3{std::sin(yaw) * def.cruiseSpeed, 0.0f, std::cos(yaw) * def.cruiseSpeed};
    st.scale = nextRange(def.scaleMin, def.scaleMax);
    st.yawRad = yaw;
    st.pitchRad = 0.0f;
    st.wagPhase = nextRange(0.0f, kTwoPi);
    st.wagSpeedMul = 1.15f;
    st.wanderTimer = 2.0f;
    st.depthBias01 = 0.55f;
    st.attractedToBobber = true;
    st.attractTargetPos = bobberPos - glm::vec3{0.0f, 0.22f, 0.0f};
    fish_.push_back(st);
    return st.fishId;
}

FishEntityState* FishSystem::findFishById(u64 fishId) noexcept {
    if (fishId == 0ULL) {
        return nullptr;
    }
    for (FishEntityState& f : fish_) {
        if (f.fishId == fishId) {
            return &f;
        }
    }
    return nullptr;
}

const FishEntityState* FishSystem::findFishById(u64 fishId) const noexcept {
    if (fishId == 0ULL) {
        return nullptr;
    }
    for (const FishEntityState& f : fish_) {
        if (f.fishId == fishId) {
            return &f;
        }
    }
    return nullptr;
}

void FishSystem::setFishAttractTarget(u64 fishId, const glm::vec3& targetPos) noexcept {
    if (FishEntityState* f = findFishById(fishId)) {
        f->attractedToBobber = true;
        f->attractTargetPos = targetPos;
    }
}

void FishSystem::setFishHooked(u64 fishId, bool hooked) noexcept {
    if (FishEntityState* f = findFishById(fishId)) {
        f->hookedByPlayer = hooked;
        f->attractedToBobber = false;
    }
}

void FishSystem::releaseFish(u64 fishId, const glm::vec3& fleeAwayFrom) noexcept {
    if (FishEntityState* f = findFishById(fishId)) {
        f->hookedByPlayer = false;
        f->attractedToBobber = false;
        f->fleeTimer = 2.2f;
        const glm::vec3 away = f->pos - fleeAwayFrom;
        const f32 len = std::hypot(away.x, away.z);
        const FishSpeciesDef& def = fishSpeciesDef(f->species);
        if (len > 1e-4f) {
            f->vel = glm::vec3{(away.x / len) * def.fleeSpeed, 0.0f, (away.z / len) * def.fleeSpeed};
            f->yawRad = std::atan2(f->vel.x, f->vel.z);
        }
    }
}

bool FishSystem::removeFishById(u64 fishId) noexcept {
    for (std::size_t i = 0U; i < fish_.size(); ++i) {
        if (fish_[i].fishId == fishId) {
            fish_[i] = fish_.back();
            fish_.pop_back();
            return true;
        }
    }
    return false;
}

} // namespace voxel
