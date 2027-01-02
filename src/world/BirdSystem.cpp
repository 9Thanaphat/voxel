#include "world/BirdSystem.hpp"

#include "world/SoundSystem.hpp"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>

namespace voxel {

namespace {

constexpr f32 kPi = 3.14159265358979323846f;
constexpr f32 kTwoPi = 6.28318530717958647692f;

constexpr std::array<const char*, kBirdArchetypeCount> kArchetypeFiles{{
    "bird_songbird.bbmodel",
    "bird_corvid.bbmodel",
    "bird_raptor.bbmodel",
    "bird_seabird.bbmodel",
    "bird_waterfowl.bbmodel",
    "bird_owl.bbmodel",
}};

constexpr std::array<BirdSpeciesDef, kBirdSpeciesCount> kSpeciesTable{{
    // 0..3 Songbirds (shoulderX = 1.25/16 = 0.078m)
    {BirdSpecies::ForestRobin, "FOREST ROBIN", "forest-robin", "forest_robin.png",
     BirdArchetype::Songbird, BirdGuild::Songbird, false, false, true, true, false,
     2U, 5U, 0.86f, 1.12f, 7.8f, 3.5f, 18.0f, 15.0f, 0.82f, 0.078f, 0.41f, 7.5f, 1.00f},
    {BirdSpecies::BlueJay, "BLUE JAY", "blue-jay", "blue_jay.png",
     BirdArchetype::Songbird, BirdGuild::Songbird, false, false, true, true, false,
     2U, 5U, 0.94f, 1.20f, 8.6f, 4.5f, 22.0f, 13.8f, 0.80f, 0.078f, 0.44f, 8.5f, 1.08f},
    {BirdSpecies::CrimsonCardinal, "CRIMSON CARDINAL", "crimson-cardinal", "crimson_cardinal.png",
     BirdArchetype::Songbird, BirdGuild::Songbird, false, false, true, true, false,
     2U, 4U, 0.90f, 1.15f, 8.0f, 3.8f, 19.0f, 14.4f, 0.80f, 0.078f, 0.42f, 8.0f, 1.02f},
    {BirdSpecies::SavannaSparrow, "SAVANNA SPARROW", "savanna-sparrow", "savanna_sparrow.png",
     BirdArchetype::Songbird, BirdGuild::Songbird, false, false, true, true, false,
     3U, 7U, 0.82f, 1.06f, 8.4f, 2.8f, 15.0f, 15.8f, 0.84f, 0.078f, 0.39f, 7.0f, 0.95f},
    // 4..5 Corvid & Stream Darter (shoulderX = 1.65/16 = 0.103m)
    {BirdSpecies::NorthernRaven, "NORTHERN RAVEN", "northern-raven", "northern_raven.png",
     BirdArchetype::Corvid, BirdGuild::Corvid, false, false, true, true, false,
     1U, 3U, 0.96f, 1.22f, 10.6f, 8.0f, 34.0f, 8.8f, 0.72f, 0.103f, 0.65f, 11.0f, 1.12f},
    {BirdSpecies::RiverKingfisher, "RIVER KINGFISHER", "river-kingfisher", "river_kingfisher.png",
     BirdArchetype::Corvid, BirdGuild::StreamDarter, false, false, false, true, false,
     1U, 2U, 0.64f, 0.78f, 11.8f, 1.4f, 9.0f, 16.2f, 0.84f, 0.103f, 0.46f, 9.5f, 1.05f},
    // 6..7 Thermal Raptors (solitary apex predators, shoulderX = 2.20/16 = 0.138m)
    {BirdSpecies::GoldenEagle, "GOLDEN EAGLE", "golden-eagle", "golden_eagle.png",
     BirdArchetype::Raptor, BirdGuild::ThermalRaptor, false, false, false, false, false,
     1U, 1U, 1.02f, 1.26f, 14.5f, 26.0f, 72.0f, 5.4f, 0.62f, 0.138f, 0.98f, 16.0f, 1.15f},
    {BirdSpecies::RedTailedHawk, "RED-TAILED HAWK", "red-tailed-hawk", "red_tailed_hawk.png",
     BirdArchetype::Raptor, BirdGuild::ThermalRaptor, false, false, false, true, false,
     1U, 1U, 0.86f, 1.06f, 13.2f, 18.0f, 52.0f, 6.2f, 0.66f, 0.138f, 0.86f, 14.0f, 1.12f},
    // 8..9 Coastal & Pelagic Seabirds (shoulderX = 1.70/16 = 0.106m)
    {BirdSpecies::CoastalSeagull, "COASTAL SEAGULL", "coastal-seagull", "coastal_seagull.png",
     BirdArchetype::Seabird, BirdGuild::Seabird, false, false, true, false, true,
     2U, 6U, 0.86f, 1.08f, 11.4f, 5.0f, 28.0f, 7.6f, 0.68f, 0.106f, 0.84f, 9.5f, 0.92f},
    {BirdSpecies::WanderingAlbatross, "WANDERING ALBATROSS", "wandering-albatross", "wandering_albatross.png",
     BirdArchetype::Seabird, BirdGuild::Seabird, false, false, false, false, true,
     1U, 2U, 1.14f, 1.38f, 14.8f, 2.5f, 18.0f, 4.6f, 0.54f, 0.106f, 1.10f, 13.0f, 0.90f},
    // 10 Waterfowl (shoulderX = 2.10/16 = 0.131m)
    {BirdSpecies::MallardDuck, "MALLARD DUCK", "mallard-duck", "mallard_duck.png",
     BirdArchetype::Waterfowl, BirdGuild::Waterfowl, false, true, true, false, false,
     2U, 5U, 0.88f, 1.10f, 10.2f, 4.0f, 20.0f, 11.8f, 0.78f, 0.131f, 0.58f, 9.0f, 1.00f},
    // 11 Nocturnal Owl (shoulderX = 2.05/16 = 0.128m)
    {BirdSpecies::GreatHornedOwl, "GREAT HORNED OWL", "great-horned-owl", "great_horned_owl.png",
     BirdArchetype::Owl, BirdGuild::NocturnalOwl, true, false, false, true, false,
     1U, 2U, 0.92f, 1.14f, 9.8f, 7.0f, 24.0f, 6.0f, 0.68f, 0.128f, 0.74f, 10.5f, 1.28f},
}};

[[nodiscard]] f32 wrapAngleRad(f32 a) noexcept {
    while (a > kPi) a -= kTwoPi;
    while (a < -kPi) a += kTwoPi;
    return a;
}

[[nodiscard]] bool isSaltwaterOrCoast(BiomeId b, WaterPoolType pt) noexcept {
    return pt == WaterPoolType::SaltWater ||
           b == BiomeId::Ocean || b == BiomeId::DeepOcean ||
           b == BiomeId::CoralReef || b == BiomeId::FrozenOcean ||
           b == BiomeId::Beach || b == BiomeId::RockyCoast || b == BiomeId::ChalkCliffs;
}

/// Ecological bird density cap per biome: lush forests & wetlands teem with birds,
/// while frigid high-altitude snow peaks & ice sheets only host 1-2 solitary soaring eagles!
[[nodiscard]] std::size_t biomeBirdDensityCap(BiomeId biome, f32 groundY, bool hasWater) noexcept {
    if (biome == BiomeId::SnowPeaks || biome == BiomeId::GlacierIceSheet || groundY >= 205.0f) {
        return 2U;
    }
    switch (biome) {
        case BiomeId::TemperateForest:
        case BiomeId::AutumnForest:
        case BiomeId::RedwoodForest:
        case BiomeId::FlowerValley:
        case BiomeId::CherryBlossomGrove:
        case BiomeId::BirchForest:
        case BiomeId::TropicalRainforest:
        case BiomeId::BambooForest:
        case BiomeId::MangroveSwamp:
        case BiomeId::Swamp:
            return 44U;
        case BiomeId::Taiga:
        case BiomeId::KarstPeaks:
            return 34U;
        case BiomeId::Meadow:
        case BiomeId::Lake:
        case BiomeId::DesertOasis:
            return hasWater ? 28U : 24U;
        case BiomeId::Beach:
        case BiomeId::RockyCoast:
        case BiomeId::ChalkCliffs:
        case BiomeId::MediterraneanChaparral:
            return 16U;
        case BiomeId::Savanna:
        case BiomeId::SteppePrairie:
        case BiomeId::HighlandMoor:
            return 12U;
        case BiomeId::Ocean:
        case BiomeId::DeepOcean:
        case BiomeId::CoralReef:
        case BiomeId::FrozenOcean:
            return 7U;
        case BiomeId::Desert:
        case BiomeId::RedDesert:
        case BiomeId::Badlands:
        case BiomeId::SaltFlats:
        case BiomeId::AlpineTundra:
        case BiomeId::PolarTundra:
        case BiomeId::VolcanicWasteland:
        case BiomeId::GeothermalSprings:
            return 5U;
        case BiomeId::SnowPeaks:
        case BiomeId::GlacierIceSheet:
            return 2U;
    }
    return 18U;
}

[[nodiscard]] f32 biomeSpawnAcceptChance(BiomeId biome, f32 groundY) noexcept {
    if (biome == BiomeId::SnowPeaks || biome == BiomeId::GlacierIceSheet || groundY >= 205.0f) {
        return 0.18f;
    }
    switch (biome) {
        case BiomeId::TemperateForest:
        case BiomeId::AutumnForest:
        case BiomeId::RedwoodForest:
        case BiomeId::FlowerValley:
        case BiomeId::CherryBlossomGrove:
        case BiomeId::BirchForest:
        case BiomeId::TropicalRainforest:
        case BiomeId::BambooForest:
        case BiomeId::MangroveSwamp:
        case BiomeId::Swamp:
        case BiomeId::Taiga:
        case BiomeId::KarstPeaks:
            return 1.00f;
        case BiomeId::Meadow:
        case BiomeId::Lake:
        case BiomeId::DesertOasis:
            return 0.72f;
        case BiomeId::Beach:
        case BiomeId::RockyCoast:
        case BiomeId::ChalkCliffs:
        case BiomeId::MediterraneanChaparral:
            return 0.55f;
        case BiomeId::Savanna:
        case BiomeId::SteppePrairie:
        case BiomeId::HighlandMoor:
            return 0.42f;
        case BiomeId::Ocean:
        case BiomeId::DeepOcean:
        case BiomeId::CoralReef:
        case BiomeId::FrozenOcean:
            return 0.28f;
        case BiomeId::Desert:
        case BiomeId::RedDesert:
        case BiomeId::Badlands:
        case BiomeId::SaltFlats:
        case BiomeId::AlpineTundra:
        case BiomeId::PolarTundra:
        case BiomeId::VolcanicWasteland:
        case BiomeId::GeothermalSprings:
            return 0.24f;
        case BiomeId::SnowPeaks:
        case BiomeId::GlacierIceSheet:
            return 0.18f;
    }
    return 0.50f;
}

[[nodiscard]] const BirdTreePerch* findPerchByKey(
    std::span<const BirdTreePerch> perches,
    u64 key) noexcept {
    if (key == 0U) {
        return nullptr;
    }
    for (const BirdTreePerch& p : perches) {
        if (p.treeKey == key) {
            return &p;
        }
    }
    return nullptr;
}

} // namespace

const char* birdArchetypeModelFile(BirdArchetype arch) noexcept {
    const std::size_t idx = static_cast<std::size_t>(arch);
    return (idx < kBirdArchetypeCount) ? kArchetypeFiles[idx] : kArchetypeFiles[0];
}

const BirdSpeciesDef& birdSpeciesDef(BirdSpecies sp) noexcept {
    const std::size_t idx = static_cast<std::size_t>(sp);
    return (idx < kBirdSpeciesCount) ? kSpeciesTable[idx] : kSpeciesTable[0];
}

std::optional<BirdSpecies> findBirdSpeciesByToken(std::string_view token) noexcept {
    std::string norm;
    norm.reserve(token.size());
    for (char ch : token) {
        if (ch == '_' || ch == '-' || ch == ' ') {
            continue;
        }
        norm.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    if (norm.empty()) {
        return std::nullopt;
    }
    for (std::size_t i = 0U; i < kBirdSpeciesCount; ++i) {
        std::string slugNorm;
        for (char ch : std::string_view{kSpeciesTable[i].slug}) {
            if (ch != '-') slugNorm.push_back(ch);
        }
        if (norm == slugNorm || slugNorm.find(norm) != std::string::npos) {
            return kSpeciesTable[i].id;
        }
    }
    return std::nullopt;
}

bool birdCanSpawnInHabitat(
    BirdSpecies sp,
    BiomeId biome,
    bool hasWater,
    f32 waterDepth,
    f32 flowSpeedMs,
    WaterPoolType poolType,
    f32 groundY) noexcept {
    if (poolType == WaterPoolType::SulfideAcid) {
        return false;
    }
    const bool salt = isSaltwaterOrCoast(biome, poolType);
    switch (sp) {
        case BirdSpecies::ForestRobin:
            return !salt && (biome == BiomeId::TemperateForest || biome == BiomeId::Meadow ||
                             biome == BiomeId::FlowerValley || biome == BiomeId::AutumnForest ||
                             biome == BiomeId::CherryBlossomGrove || biome == BiomeId::BirchForest ||
                             biome == BiomeId::BambooForest);
        case BirdSpecies::BlueJay:
            return !salt && (biome == BiomeId::TemperateForest || biome == BiomeId::AutumnForest ||
                             biome == BiomeId::RedwoodForest || biome == BiomeId::Taiga ||
                             biome == BiomeId::BirchForest || biome == BiomeId::TropicalRainforest ||
                             biome == BiomeId::KarstPeaks);
        case BirdSpecies::CrimsonCardinal:
            return !salt && (biome == BiomeId::AutumnForest || biome == BiomeId::FlowerValley ||
                             biome == BiomeId::Meadow || biome == BiomeId::TemperateForest ||
                             biome == BiomeId::CherryBlossomGrove || biome == BiomeId::TropicalRainforest ||
                             biome == BiomeId::BambooForest);
        case BirdSpecies::SavannaSparrow:
            return !salt && (biome == BiomeId::Savanna || biome == BiomeId::Desert ||
                             biome == BiomeId::RedDesert || biome == BiomeId::DesertOasis ||
                             biome == BiomeId::MediterraneanChaparral || biome == BiomeId::SteppePrairie ||
                             biome == BiomeId::Meadow || biome == BiomeId::HighlandMoor);
        case BirdSpecies::NorthernRaven:
            return biome == BiomeId::Taiga || biome == BiomeId::RedwoodForest ||
                   biome == BiomeId::HighlandMoor || biome == BiomeId::Swamp ||
                   biome == BiomeId::Badlands || biome == BiomeId::AlpineTundra ||
                   biome == BiomeId::PolarTundra || biome == BiomeId::VolcanicWasteland;
        case BirdSpecies::RiverKingfisher:
            return !salt && (hasWater || biome == BiomeId::Lake || biome == BiomeId::Swamp ||
                             biome == BiomeId::MangroveSwamp || biome == BiomeId::DesertOasis ||
                             biome == BiomeId::TropicalRainforest || biome == BiomeId::KarstPeaks ||
                             biome == BiomeId::FlowerValley || biome == BiomeId::Meadow);
        case BirdSpecies::GoldenEagle:
            return biome == BiomeId::SnowPeaks || biome == BiomeId::GlacierIceSheet ||
                   biome == BiomeId::AlpineTundra || biome == BiomeId::PolarTundra ||
                   biome == BiomeId::HighlandMoor || biome == BiomeId::Badlands ||
                   biome == BiomeId::KarstPeaks || biome == BiomeId::VolcanicWasteland ||
                   biome == BiomeId::RockyCoast || biome == BiomeId::ChalkCliffs || groundY >= 56.0f;
        case BirdSpecies::RedTailedHawk:
            return !salt && (biome == BiomeId::Meadow || biome == BiomeId::Savanna ||
                             biome == BiomeId::SteppePrairie || biome == BiomeId::MediterraneanChaparral ||
                             biome == BiomeId::TemperateForest || biome == BiomeId::AutumnForest ||
                             biome == BiomeId::Badlands || biome == BiomeId::HighlandMoor);
        case BirdSpecies::CoastalSeagull:
            return biome == BiomeId::Beach || biome == BiomeId::RockyCoast ||
                   biome == BiomeId::ChalkCliffs || biome == BiomeId::Ocean ||
                   biome == BiomeId::CoralReef || biome == BiomeId::MangroveSwamp;
        case BirdSpecies::WanderingAlbatross:
            return biome == BiomeId::Ocean || biome == BiomeId::DeepOcean ||
                   biome == BiomeId::CoralReef || biome == BiomeId::FrozenOcean ||
                   biome == BiomeId::RockyCoast || biome == BiomeId::ChalkCliffs;
        case BirdSpecies::MallardDuck:
            return !salt && hasWater && waterDepth >= 0.35f && flowSpeedMs <= 1.35f &&
                   (biome == BiomeId::Lake || biome == BiomeId::Swamp ||
                    biome == BiomeId::MangroveSwamp || biome == BiomeId::DesertOasis ||
                    biome == BiomeId::Meadow || biome == BiomeId::FlowerValley ||
                    biome == BiomeId::CherryBlossomGrove || biome == BiomeId::BirchForest ||
                    biome == BiomeId::TemperateForest || biome == BiomeId::Taiga);
        case BirdSpecies::GreatHornedOwl:
            return !salt && (biome == BiomeId::Taiga || biome == BiomeId::RedwoodForest ||
                             biome == BiomeId::TemperateForest || biome == BiomeId::BirchForest ||
                             biome == BiomeId::TropicalRainforest || biome == BiomeId::BambooForest ||
                             biome == BiomeId::Swamp || biome == BiomeId::AutumnForest);
    }
    return false;
}

void BirdSystem::clear() noexcept {
    birds_.clear();
    spawnAccumSec_ = 0.0f;
}

f32 BirdSystem::nextFloat01() noexcept {
    rngState_ += 0x9E3779B97F4A7C15ULL;
    u64 z = rngState_;
    z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
    z ^= (z >> 31U);
    return static_cast<f32>(z & 0xFFFFFFU) / static_cast<f32>(0x1000000U);
}

f32 BirdSystem::nextRange(f32 lo, f32 hi) noexcept {
    return lo + (hi - lo) * nextFloat01();
}

bool BirdSystem::trySpawnFlockAt(
    BirdSpecies sp,
    const glm::vec3& originPos,
    f32 nightVisibility01,
    const SurfaceQueryFn& sampleSurface,
    std::span<const BirdTreePerch> treePerches,
    std::optional<BirdAIState> forcedState,
    u64 forcedPerchTreeKey) {
    if (!sampleSurface || birds_.size() >= kMaxActiveBirds) {
        return false;
    }
    const BirdSpeciesDef& def = birdSpeciesDef(sp);
    const BirdSurfaceSample surf = sampleSurface(originPos.x, originPos.z);
    if (surf.poolType == WaterPoolType::SulfideAcid) {
        return false;
    }

    const u8 span = static_cast<u8>(std::max<int>(1, static_cast<int>(def.flockMax) - static_cast<int>(def.flockMin) + 1));
    const std::size_t desired = static_cast<std::size_t>(
        def.flockMin + static_cast<u8>(nextFloat01() * static_cast<f32>(span)));
    const std::size_t budget = std::min(desired, kMaxActiveBirds - birds_.size());
    if (budget == 0U) {
        return false;
    }

    const bool isNight = (nightVisibility01 > 0.52f);
    const bool shouldRoostNow = def.isNocturnal ? !isNight : isNight;

    // Pick initial behavioral state matching species guild, time of day, and habitat
    BirdAIState initState = BirdAIState::FlockCruise;
    glm::vec3 spawnAnchor = originPos;
    u64 anchorTreeKey = forcedPerchTreeKey;

    if (forcedState.has_value()) {
        initState = *forcedState;
    } else if (def.guild == BirdGuild::Waterfowl && surf.hasWater && surf.flowSpeedMs <= 1.35f) {
        initState = BirdAIState::WaterFloat;
        spawnAnchor.y = surf.waterSurfaceY + 0.04f;
    } else if (def.guild == BirdGuild::ThermalRaptor || def.id == BirdSpecies::WanderingAlbatross) {
        initState = shouldRoostNow ? BirdAIState::FlockCruise : BirdAIState::ThermalSoar;
        const f32 floorRef = surf.hasWater ? surf.waterSurfaceY : surf.groundY;
        spawnAnchor.y = floorRef + nextRange(def.minAltAboveGround, def.maxAltAboveGround);
    } else if ((shouldRoostNow || (def.prefersTreePerch && nextFloat01() < 0.52f)) && !treePerches.empty()) {
        // Find nearest undisturbed tree canopy perch to originPos
        const BirdTreePerch* bestP = nullptr;
        f32 bestDistSq = 34.0f * 34.0f;
        for (const BirdTreePerch& tp : treePerches) {
            if (tp.disturbed) continue;
            const glm::vec2 d{tp.pos.x - originPos.x, tp.pos.z - originPos.z};
            const f32 dSq = glm::dot(d, d);
            if (dSq < bestDistSq) {
                bestDistSq = dSq;
                bestP = &tp;
            }
        }
        if (bestP) {
            initState = shouldRoostNow ? BirdAIState::RoostSleep : BirdAIState::Perched;
            spawnAnchor = bestP->pos;
            anchorTreeKey = bestP->treeKey;
        }
    } else if (def.canGroundForage && !surf.hasWater && !shouldRoostNow && nextFloat01() < 0.34f) {
        initState = BirdAIState::GroundForage;
        spawnAnchor.y = surf.groundY + 0.08f;
    } else {
        const f32 floorRef = surf.hasWater ? surf.waterSurfaceY : surf.groundY;
        spawnAnchor.y = floorRef + nextRange(def.minAltAboveGround, def.maxAltAboveGround);
    }

    const u32 flockId = nextFlockId_++;
    const f32 baseYaw = nextRange(-kPi, kPi);
    const f32 thermalDir = (nextFloat01() < 0.5f) ? 1.0f : -1.0f;
    const f32 thermalRad = nextRange(18.0f, 36.0f);

    std::size_t spawned = 0U;
    for (std::size_t i = 0U; i < budget; ++i) {
        BirdEntityState b{};
        b.birdId = nextBirdId_++;
        b.species = sp;
        b.flockId = flockId;
        b.state = initState;
        b.scale = nextRange(def.scaleMin, def.scaleMax);
        b.yawRad = wrapAngleRad(baseYaw + nextRange(-0.45f, 0.45f));
        b.flapPhase = nextRange(0.0f, kTwoPi);
        b.stateTimer = nextRange(5.0f, 16.0f);
        b.glideCycleTimer = nextRange(0.8f, 2.6f);
        b.swoopCooldown = nextRange(14.0f, 34.0f);
        b.hopTimer = nextRange(0.4f, 1.8f);
        b.targetAltOffset = nextRange(def.minAltAboveGround, def.maxAltAboveGround);
        b.thermalSign = thermalDir;
        b.thermalCenter = glm::vec3{spawnAnchor.x, 0.0f, spawnAnchor.z};
        b.thermalRadius = thermalRad;
        b.perchTreeKey = anchorTreeKey;

        const f32 ang = nextRange(0.0f, kTwoPi);
        if (initState == BirdAIState::Perched || initState == BirdAIState::RoostSleep) {
            const f32 r = (i == 0U) ? 0.0f : nextRange(0.35f, 1.45f);
            b.pos = spawnAnchor + glm::vec3{std::cos(ang) * r, nextRange(-0.25f, 0.35f), std::sin(ang) * r};
            b.vel = glm::vec3{0.0f};
        } else if (initState == BirdAIState::WaterFloat) {
            const f32 r = (i == 0U) ? 0.0f : nextRange(0.75f, 2.60f);
            const f32 bx = spawnAnchor.x + std::cos(ang) * r;
            const f32 bz = spawnAnchor.z + std::sin(ang) * r;
            const BirdSurfaceSample bs = sampleSurface(bx, bz);
            if (!bs.hasWater || bs.poolType == WaterPoolType::SulfideAcid || bs.flowSpeedMs > 1.5f) {
                continue;
            }
            b.pos = glm::vec3{bx, bs.waterSurfaceY + 0.04f, bz};
            b.vel = glm::vec3{std::sin(b.yawRad) * 0.65f, 0.0f, std::cos(b.yawRad) * 0.65f};
        } else if (initState == BirdAIState::GroundForage) {
            const f32 r = (i == 0U) ? 0.0f : nextRange(0.55f, 2.40f);
            const f32 bx = spawnAnchor.x + std::cos(ang) * r;
            const f32 bz = spawnAnchor.z + std::sin(ang) * r;
            const BirdSurfaceSample bs = sampleSurface(bx, bz);
            if (bs.hasWater || bs.poolType == WaterPoolType::SulfideAcid) {
                continue;
            }
            b.pos = glm::vec3{bx, bs.groundY + 0.08f, bz};
            b.vel = glm::vec3{0.0f};
        } else {
            const f32 r = (i == 0U) ? 0.0f : nextRange(1.2f, 4.2f);
            b.pos = spawnAnchor + glm::vec3{std::cos(ang) * r, nextRange(-1.2f, 1.8f), std::sin(ang) * r};
            b.vel = glm::vec3{std::sin(b.yawRad) * def.cruiseSpeed, 0.0f, std::cos(b.yawRad) * def.cruiseSpeed};
        }
        birds_.push_back(b);
        ++spawned;
    }
    return spawned > 0U;
}

void BirdSystem::update(
    f32 dt,
    const glm::vec3& focusPos,
    const glm::vec3& focusForward,
    const glm::vec3& playerBodyPos,
    const glm::vec3& windVelocity,
    f32 nightVisibility01,
    const SurfaceQueryFn& sampleSurface,
    std::span<const BirdTreePerch> treePerches,
    const SoundSystem* soundSystem) {
    if (!sampleSurface || dt <= 0.0f) {
        return;
    }
    const f32 stepDt = std::min(dt, 0.05f);
    const bool isNight = (nightVisibility01 > 0.52f);

    // 1. 3D Despawn outside active sky bubble (115m horiz / 95m vertical)
    constexpr f32 kDespawnDistSq = 115.0f * 115.0f;
    for (std::size_t i = 0U; i < birds_.size(); ) {
        const glm::vec3 d = birds_[i].pos - focusPos;
        if ((d.x * d.x + d.z * d.z) > kDespawnDistSq || std::abs(d.y) > 95.0f) {
            birds_[i] = birds_.back();
            birds_.pop_back();
        } else {
            ++i;
        }
    }

    // 2. Periodically spawn biome- & time-matched bird flocks around the player
    //    Strongly favors lush forests & wetlands; keeps barren alpine peaks sparse (1-2 solitary eagles max!)
    const BirdSurfaceSample focusSurf = sampleSurface(focusPos.x, focusPos.z);
    const std::size_t localBiomeCap = std::min<std::size_t>(
        kMaxActiveBirds,
        biomeBirdDensityCap(focusSurf.biome, focusSurf.groundY, focusSurf.hasWater));

    std::size_t activeRaptors = 0U;
    std::size_t activeAlbatross = 0U;
    std::size_t activeRavens = 0U;
    for (const BirdEntityState& b : birds_) {
        const BirdSpeciesDef& d = birdSpeciesDef(b.species);
        if (d.guild == BirdGuild::ThermalRaptor) ++activeRaptors;
        else if (b.species == BirdSpecies::WanderingAlbatross) ++activeAlbatross;
        else if (b.species == BirdSpecies::NorthernRaven) ++activeRavens;
    }

    spawnAccumSec_ += stepDt;
    const f32 spawnInterval = (birds_.size() < std::min<std::size_t>(localBiomeCap, 24U)) ? 0.30f : 0.85f;
    if (spawnAccumSec_ >= spawnInterval && birds_.size() < localBiomeCap) {
        spawnAccumSec_ = 0.0f;
        const int attempts = (birds_.size() < localBiomeCap / 2U) ? 6 : 3;
        const f32 fwdLen = std::hypot(focusForward.x, focusForward.z);
        const f32 fwdAng = (fwdLen > 1e-4f) ? std::atan2(focusForward.z, focusForward.x) : 0.0f;

        for (int a = 0; a < attempts && birds_.size() < localBiomeCap; ++a) {
            const f32 ang = (nextFloat01() < 0.62f && fwdLen > 1e-4f)
                ? (fwdAng + nextRange(-1.35f, 1.35f))
                : nextRange(0.0f, kTwoPi);
            const f32 dist = nextRange(18.0f, 82.0f);
            const f32 wx = focusPos.x + std::cos(ang) * dist;
            const f32 wz = focusPos.z + std::sin(ang) * dist;
            const BirdSurfaceSample surf = sampleSurface(wx, wz);

            // Respect local spot habitat density (barren summits & open sea spawn far less often than forests!)
            if (nextFloat01() > biomeSpawnAcceptChance(surf.biome, surf.groundY)) {
                continue;
            }
            const std::size_t spotCap = biomeBirdDensityCap(surf.biome, surf.groundY, surf.hasWater);
            if (birds_.size() >= spotCap && spotCap <= 6U) {
                continue;
            }

            std::array<BirdSpecies, kBirdSpeciesCount> cands{};
            std::size_t candCount = 0U;
            for (std::size_t si = 0U; si < kBirdSpeciesCount; ++si) {
                const BirdSpecies sp = static_cast<BirdSpecies>(si);
                const BirdSpeciesDef& def = birdSpeciesDef(sp);
                // Enforce realistic solitary / sparse territory caps on apex raptors, albatrosses & ravens
                if (def.guild == BirdGuild::ThermalRaptor && activeRaptors >= 2U) {
                    continue;
                }
                if (sp == BirdSpecies::WanderingAlbatross && activeAlbatross >= 3U) {
                    continue;
                }
                if (sp == BirdSpecies::NorthernRaven && activeRavens >= 5U) {
                    continue;
                }
                // Prefer active species for the current day/night phase (Owls shine at night!)
                if (def.isNocturnal && !isNight && nextFloat01() > 0.22f) {
                    continue;
                }
                if (!def.isNocturnal && isNight && nextFloat01() > 0.30f) {
                    continue;
                }
                if (birdCanSpawnInHabitat(
                        sp, surf.biome, surf.hasWater, surf.waterDepth, surf.flowSpeedMs, surf.poolType, surf.groundY)) {
                    cands[candCount++] = sp;
                }
            }
            if (candCount == 0U) {
                continue;
            }
            const BirdSpecies chosen = cands[static_cast<std::size_t>(nextFloat01() * static_cast<f32>(candCount)) % candCount];
            if (trySpawnFlockAt(chosen, glm::vec3{wx, surf.groundY + 12.0f, wz}, nightVisibility01, sampleSurface, treePerches)) {
                break;
            }
        }
    }

    // Helper: initiate crisp startled or natural takeoff into flight
    auto triggerTakeoff = [&](BirdEntityState& b, const BirdSpeciesDef& def, const glm::vec3& awayFrom) {
        b.state = BirdAIState::Takeoff;
        b.stateTimer = nextRange(1.4f, 2.4f);
        b.perchTreeKey = 0U;
        b.glidingNow = false;
        glm::vec2 fleeDir{b.pos.x - awayFrom.x, b.pos.z - awayFrom.z};
        const f32 len = glm::length(fleeDir);
        if (len > 0.05f) {
            fleeDir /= len;
        } else {
            fleeDir = glm::vec2{std::sin(b.yawRad), std::cos(b.yawRad)};
        }
        const f32 jitter = nextRange(-0.45f, 0.45f);
        const f32 c = std::cos(jitter);
        const f32 s = std::sin(jitter);
        const glm::vec2 launchXZ{fleeDir.x * c - fleeDir.y * s, fleeDir.x * s + fleeDir.y * c};
        b.vel = glm::vec3{launchXZ.x * def.cruiseSpeed * 0.85f, 4.2f + nextRange(0.4f, 1.8f), launchXZ.y * def.cruiseSpeed * 0.85f};
        b.yawRad = std::atan2(b.vel.x, b.vel.z);
    };

    // 3. Advance 8-state behavioral AI FSM + 3D Boids + Wind Thermals
    const std::size_t n = birds_.size();
    for (std::size_t i = 0U; i < n; ++i) {
        BirdEntityState& b = birds_[i];
        const BirdSpeciesDef& def = birdSpeciesDef(b.species);
        const BirdSurfaceSample surf = sampleSurface(b.pos.x, b.pos.z);
        const f32 floorY = surf.hasWater ? surf.waterSurfaceY : surf.groundY;
        const bool shouldRoostNow = def.isNocturnal ? !isNight : isNight;

        const glm::vec3 fromPlayer = b.pos - playerBodyPos;
        const f32 playerDistSq = glm::dot(fromPlayer, fromPlayer);
        const f32 fleeSq = def.fleeRadius * def.fleeRadius;

        // When SoundSystem is wired in, sneaking/crouching lets players approach within ~3.2m
        // without startling birds; louder footsteps, sprinting, or chopping flushes them acoustically!
        bool startledByPlayer = false;
        glm::vec3 startleOrigin = playerBodyPos;
        if (soundSystem != nullptr) {
            constexpr f32 kCloseSightRadiusSq = 3.2f * 3.2f;
            const HearingQueryResult heard = soundSystem->evaluateHearing(b.pos, def.hearingSensitivity, false);
            if (heard.heard) {
                startledByPlayer = true;
                startleOrigin = heard.sourcePos;
            } else if (playerDistSq < kCloseSightRadiusSq) {
                startledByPlayer = true;
            }
        } else {
            startledByPlayer = (playerDistSq < fleeSq);
        }

        b.stateTimer -= stepDt;
        b.swoopCooldown = std::max(0.0f, b.swoopCooldown - stepDt);

        switch (b.state) {
            case BirdAIState::Perched:
            case BirdAIState::RoostSleep: {
                // Check host tree status: if tree is chopped, shaking, falling, or gone -> INSTANT STARTLED FLUSH!
                bool treeDisturbed = false;
                if (b.perchTreeKey != 0U) {
                    if (const BirdTreePerch* tp = findPerchByKey(treePerches, b.perchTreeKey)) {
                        if (tp->disturbed) {
                            treeDisturbed = true;
                        }
                    } else if (!treePerches.empty()) {
                        // Tree was felled/removed while we were perched on it!
                        treeDisturbed = true;
                    }
                }
                if (treeDisturbed || startledByPlayer) {
                    triggerTakeoff(b, def, startleOrigin);
                    break;
                }

                // Transition smoothly between awake Perched and RoostSleep based on day/night cycle
                if (shouldRoostNow) {
                    b.state = BirdAIState::RoostSleep;
                    b.vel = glm::vec3{0.0f};
                    b.pitchRad = 0.08f;
                    b.bankRollRad = 0.0f;
                    b.flapPhase += stepDt * 1.4f; // Calm slow breathing
                    break;
                }
                if (b.state == BirdAIState::RoostSleep && !shouldRoostNow) {
                    // Dawn wake-up (or dusk wake-up for Owls!) -> launch into flight!
                    triggerTakeoff(b, def, b.pos - glm::vec3{std::sin(b.yawRad), 0.0f, std::cos(b.yawRad)});
                    break;
                }

                // Occasional curious head-turn while perched
                b.hopTimer -= stepDt;
                if (b.hopTimer <= 0.0f) {
                    b.hopTimer = nextRange(1.4f, 3.8f);
                    b.yawRad = wrapAngleRad(b.yawRad + nextRange(-0.85f, 0.85f));
                }
                b.vel = glm::vec3{0.0f};
                b.pitchRad = 0.0f;
                b.bankRollRad = 0.0f;
                b.flapPhase += stepDt * 2.0f;

                if (b.stateTimer <= 0.0f) {
                    triggerTakeoff(b, def, b.pos - glm::vec3{std::sin(b.yawRad), 0.0f, std::cos(b.yawRad)});
                }
                break;
            }

            case BirdAIState::GroundForage: {
                if (startledByPlayer || surf.hasWater || surf.poolType == WaterPoolType::SulfideAcid || shouldRoostNow) {
                    triggerTakeoff(b, def, startleOrigin);
                    break;
                }
                b.hopTimer -= stepDt;
                if (b.hopTimer <= 0.0f) {
                    b.hopTimer = nextRange(0.7f, 2.2f);
                    b.yawRad = wrapAngleRad(b.yawRad + nextRange(-1.1f, 1.1f));
                    const f32 hopSpd = nextRange(0.6f, 1.4f);
                    b.vel = glm::vec3{std::sin(b.yawRad) * hopSpd, 0.0f, std::cos(b.yawRad) * hopSpd};
                }
                b.vel.x *= std::exp(-3.5f * stepDt);
                b.vel.z *= std::exp(-3.5f * stepDt);
                const glm::vec3 nextP = b.pos + b.vel * stepDt;
                const BirdSurfaceSample nextS = sampleSurface(nextP.x, nextP.z);
                if (!nextS.hasWater && std::abs(nextS.groundY - surf.groundY) < 1.2f) {
                    b.pos.x = nextP.x;
                    b.pos.z = nextP.z;
                    b.pos.y = nextS.groundY + 0.08f;
                }
                b.pitchRad = 0.0f;
                b.bankRollRad = 0.0f;
                b.flapPhase += stepDt * 4.5f; // Drives cute hopping & pecking rhythm in bird.vert!

                if (b.stateTimer <= 0.0f) {
                    triggerTakeoff(b, def, b.pos - glm::vec3{std::sin(b.yawRad), 0.0f, std::cos(b.yawRad)});
                }
                break;
            }

            case BirdAIState::WaterFloat: {
                // Mallard Duck floating & paddling smoothly on calm water!
                if (startledByPlayer || !surf.hasWater || surf.flowSpeedMs > 1.6f || surf.poolType == WaterPoolType::SulfideAcid) {
                    triggerTakeoff(b, def, startleOrigin);
                    break;
                }
                b.hopTimer -= stepDt;
                if (b.hopTimer <= 0.0f) {
                    b.hopTimer = nextRange(1.8f, 4.5f);
                    b.yawRad = wrapAngleRad(b.yawRad + nextRange(-0.9f, 0.9f));
                }
                const f32 paddleSpd = 0.72f;
                const glm::vec3 wishVel{std::sin(b.yawRad) * paddleSpd, 0.0f, std::cos(b.yawRad) * paddleSpd};
                b.vel = b.vel + (wishVel - b.vel) * std::min(1.0f, stepDt * 2.5f);
                const glm::vec3 nextP = b.pos + b.vel * stepDt;
                const BirdSurfaceSample nextS = sampleSurface(nextP.x, nextP.z);
                if (nextS.hasWater && nextS.waterDepth >= 0.30f && nextS.flowSpeedMs <= 1.5f && nextS.poolType != WaterPoolType::SulfideAcid) {
                    b.pos.x = nextP.x;
                    b.pos.z = nextP.z;
                    b.pos.y = nextS.waterSurfaceY + 0.04f;
                } else {
                    // Gently turn back toward open calm water
                    b.yawRad = wrapAngleRad(b.yawRad + kPi * 0.65f);
                    b.vel = -b.vel * 0.5f;
                }
                b.pitchRad = 0.0f;
                b.bankRollRad = 0.0f;
                b.flapPhase += stepDt * 2.4f; // Calm water bobbing

                if (b.stateTimer <= 0.0f && !shouldRoostNow) {
                    triggerTakeoff(b, def, b.pos - glm::vec3{std::sin(b.yawRad), 0.0f, std::cos(b.yawRad)});
                }
                break;
            }

            case BirdAIState::Takeoff: {
                // Steep rapid flapping climb to safe cruising height
                const f32 targetClimbY = floorY + def.minAltAboveGround + 3.0f;
                b.vel.y += ((b.pos.y < targetClimbY ? 3.8f : 0.0f) - b.vel.y) * std::min(1.0f, stepDt * 3.0f);
                const f32 hSpd = std::hypot(b.vel.x, b.vel.z);
                if (hSpd < def.cruiseSpeed) {
                    const f32 dirX = (hSpd > 0.1f) ? (b.vel.x / hSpd) : std::sin(b.yawRad);
                    const f32 dirZ = (hSpd > 0.1f) ? (b.vel.z / hSpd) : std::cos(b.yawRad);
                    b.vel.x += dirX * 6.0f * stepDt;
                    b.vel.z += dirZ * 6.0f * stepDt;
                }
                b.pos += b.vel * stepDt;
                b.pos.y = std::max(b.pos.y, floorY + 0.6f);
                b.glidingNow = false;
                b.flapPhase += stepDt * def.flapFreq * 1.35f;

                const f32 horiz = std::hypot(b.vel.x, b.vel.z);
                if (horiz > 0.1f) {
                    b.yawRad = std::atan2(b.vel.x, b.vel.z);
                    b.pitchRad = std::clamp(-std::atan2(b.vel.y, horiz), -0.55f, 0.45f);
                }
                b.bankRollRad *= std::exp(-4.0f * stepDt);

                if (b.stateTimer <= 0.0f || b.pos.y >= targetClimbY) {
                    if (def.guild == BirdGuild::ThermalRaptor || def.id == BirdSpecies::WanderingAlbatross) {
                        b.state = BirdAIState::ThermalSoar;
                        b.thermalCenter = glm::vec3{b.pos.x, 0.0f, b.pos.z};
                        b.stateTimer = nextRange(18.0f, 36.0f);
                    } else {
                        b.state = BirdAIState::FlockCruise;
                        b.stateTimer = nextRange(8.0f, 20.0f);
                    }
                }
                break;
            }

            case BirdAIState::FlockCruise:
            case BirdAIState::ThermalSoar:
            case BirdAIState::SwoopDive: {
                // 3a. Same-flock Boids (Separation + Alignment + Cohesion)
                glm::vec3 sep{0.0f};
                glm::vec3 ali{0.0f};
                glm::vec3 coh{0.0f};
                int nbrs = 0;
                const f32 flockRadSq = 18.0f * 18.0f;
                const f32 sepDistSq = 2.4f * 2.4f;
                for (std::size_t j = 0U; j < n && nbrs < 8; ++j) {
                    if (j == i || birds_[j].flockId != b.flockId) continue;
                    if (birds_[j].state != BirdAIState::FlockCruise && birds_[j].state != BirdAIState::ThermalSoar) continue;
                    const glm::vec3 diff = b.pos - birds_[j].pos;
                    const f32 dSq = glm::dot(diff, diff);
                    if (dSq < 1e-4f || dSq > flockRadSq) continue;
                    ++nbrs;
                    ali += birds_[j].vel;
                    coh += birds_[j].pos;
                    if (dSq < sepDistSq) {
                        sep += diff / std::max(dSq, 0.15f);
                    }
                }

                glm::vec3 steer{0.0f};
                if (nbrs > 0) {
                    const f32 invN = 1.0f / static_cast<f32>(nbrs);
                    steer += sep * 2.8f;
                    steer += (ali * invN - b.vel) * 0.70f;
                    steer += (coh * invN - b.pos) * 0.32f;
                }

                // 3b. Guild-specific flight steering
                f32 desiredAltY = floorY + b.targetAltOffset;
                f32 targetSpeed = def.cruiseSpeed;

                if (b.state == BirdAIState::ThermalSoar) {
                    // Graceful banked circling on live wind thermals!
                    const glm::vec2 rel{b.pos.x - b.thermalCenter.x, b.pos.z - b.thermalCenter.z};
                    const f32 r = std::max(glm::length(rel), 1.0f);
                    const glm::vec2 radDir = rel / r;
                    const glm::vec2 tanDir{-radDir.y * b.thermalSign, radDir.x * b.thermalSign};
                    const f32 radErr = b.thermalRadius - r;
                    const glm::vec2 circleXZ = tanDir * def.cruiseSpeed + radDir * (radErr * 0.45f);
                    steer.x += (circleXZ.x - b.vel.x) * 1.4f;
                    steer.z += (circleXZ.y - b.vel.z) * 1.4f;
                    // Albatross dynamic soaring wave (rises & skims low over ocean swells!)
                    if (def.id == BirdSpecies::WanderingAlbatross) {
                        desiredAltY = floorY + 2.6f + (0.5f + 0.5f * std::sin(b.flapPhase * 0.32f)) * 12.0f;
                    } else {
                        const f32 windLift = std::clamp(glm::length(windVelocity) * 0.55f, 0.0f, 6.0f);
                        desiredAltY = floorY + b.targetAltOffset + windLift;
                    }
                    b.glidingNow = true;
                    // Periodic dramatic hunting stoop for Hawks/Eagles!
                    if (def.guild == BirdGuild::ThermalRaptor && b.swoopCooldown <= 0.0f) {
                        b.state = BirdAIState::SwoopDive;
                        b.stateTimer = nextRange(2.4f, 3.8f);
                        b.swoopCooldown = nextRange(22.0f, 42.0f);
                    }
                } else if (b.state == BirdAIState::SwoopDive) {
                    // Kingfisher skims 1.2m over water; Raptor stoops down toward ~10m then pulls up!
                    desiredAltY = (def.guild == BirdGuild::StreamDarter) ? (floorY + 1.4f) : (floorY + 10.5f);
                    targetSpeed = def.cruiseSpeed * 1.38f;
                    b.glidingNow = true;
                    if (b.stateTimer <= 0.0f || b.pos.y <= desiredAltY + 0.8f) {
                        b.state = (def.guild == BirdGuild::ThermalRaptor) ? BirdAIState::ThermalSoar : BirdAIState::FlockCruise;
                        b.stateTimer = nextRange(10.0f, 22.0f);
                    }
                } else {
                    // FlockCruise: organic gentle meandering + soft leash back toward player region
                    b.glideCycleTimer -= stepDt;
                    if (b.glideCycleTimer <= 0.0f) {
                        b.glidingNow = !b.glidingNow;
                        b.glideCycleTimer = b.glidingNow ? nextRange(0.7f, 1.8f) : nextRange(1.2f, 2.8f);
                    }
                    const glm::vec3 curFwd{std::sin(b.yawRad), 0.0f, std::cos(b.yawRad)};
                    const glm::vec3 curRight{curFwd.z, 0.0f, -curFwd.x};
                    steer += curRight * (std::sin(static_cast<f32>(b.birdId) * 1.7f + b.stateTimer * 0.65f) * 2.2f);

                    // Gently curve seabirds back toward ocean if they drift inland
                    if (def.oceanOnly && !isSaltwaterOrCoast(surf.biome, surf.poolType)) {
                        steer += (focusPos - b.pos) * 0.14f;
                    }
                    // Kingfisher periodic low river skim!
                    if (def.guild == BirdGuild::StreamDarter && surf.hasWater && b.swoopCooldown <= 0.0f) {
                        b.state = BirdAIState::SwoopDive;
                        b.stateTimer = nextRange(2.2f, 3.6f);
                        b.swoopCooldown = nextRange(12.0f, 24.0f);
                    }
                }

                // Soft vertical altitude hold + terrain clearance safety
                steer.y += (desiredAltY - b.pos.y) * 1.35f;

                // Soft outer tether so flocks cruise around the player's scenic horizon instead of vanishing instantly
                const glm::vec2 toFocus{focusPos.x - b.pos.x, focusPos.z - b.pos.z};
                const f32 distFocus = glm::length(toFocus);
                if (distFocus > 72.0f) {
                    const glm::vec2 pull = toFocus / distFocus;
                    steer.x += pull.x * 4.5f;
                    steer.z += pull.y * 4.5f;
                }

                // Live WindSystem gentle aerodynamic drift!
                const glm::vec3 windDrift{windVelocity.x * 0.18f, 0.0f, windVelocity.z * 0.18f};
                const f32 prevYaw = b.yawRad;
                b.vel += steer * stepDt;
                const f32 spd = glm::length(b.vel);
                if (spd > 0.1f) {
                    const f32 clamped = std::clamp(spd, targetSpeed * 0.72f, targetSpeed * 1.25f);
                    b.vel = (b.vel / spd) * clamped;
                }
                b.pos += (b.vel + windDrift) * stepDt;

                // Strict terrain / water surface clearance
                const BirdSurfaceSample nextS = sampleSurface(b.pos.x, b.pos.z);
                const f32 minSafeY = (nextS.hasWater ? nextS.waterSurfaceY : nextS.groundY) + 1.15f;
                if (b.pos.y < minSafeY) {
                    b.pos.y = minSafeY;
                    b.vel.y = std::max(b.vel.y, 2.2f);
                }

                // Orientation: smooth yaw + climb/dive pitch + realistic aerodynamic bank roll into turns!
                const f32 horizSpd = std::hypot(b.vel.x, b.vel.z);
                if (horizSpd > 0.2f) {
                    const f32 targetYaw = std::atan2(b.vel.x, b.vel.z);
                    const f32 dYaw = wrapAngleRad(targetYaw - prevYaw);
                    b.yawRad = wrapAngleRad(prevYaw + dYaw * std::min(1.0f, stepDt * 6.5f));
                    const f32 yawRate = dYaw / std::max(stepDt, 1e-3f);
                    const f32 targetBank = std::clamp(-yawRate * 0.42f, -0.68f, 0.68f);
                    b.bankRollRad += (targetBank - b.bankRollRad) * std::min(1.0f, stepDt * 5.0f);
                    const f32 targetPitch = std::clamp(-std::atan2(b.vel.y, horizSpd), -0.50f, 0.45f);
                    b.pitchRad += (targetPitch - b.pitchRad) * std::min(1.0f, stepDt * 5.5f);
                }

                b.flapPhase += stepDt * (b.glidingNow ? (def.flapFreq * 0.22f) : def.flapFreq);
                if (b.flapPhase > 1000.0f) {
                    b.flapPhase = std::fmod(b.flapPhase, kTwoPi);
                }

                // Decide whether to seek a Tree Perch, Calm Water (Duck), or Ground Forage spot!
                if ((b.stateTimer <= 0.0f || shouldRoostNow) && b.state != BirdAIState::SwoopDive) {
                    if (def.canSwimWater && surf.hasWater && surf.waterDepth >= 0.40f && surf.flowSpeedMs <= 1.25f &&
                        surf.poolType != WaterPoolType::SulfideAcid && playerDistSq > fleeSq * 1.6f) {
                        b.state = BirdAIState::Landing;
                        b.landTarget = glm::vec3{b.pos.x, surf.waterSurfaceY + 0.04f, b.pos.z};
                        b.landingDestState = BirdAIState::WaterFloat;
                        b.perchTreeKey = 0U;
                        b.stateTimer = 5.5f;
                    } else if ((def.prefersTreePerch || shouldRoostNow) && !treePerches.empty()) {
                        const BirdTreePerch* bestP = nullptr;
                        f32 bestD = 32.0f * 32.0f;
                        for (const BirdTreePerch& tp : treePerches) {
                            if (tp.disturbed) continue;
                            const glm::vec3 dp = tp.pos - b.pos;
                            const f32 dSq = dp.x * dp.x + dp.z * dp.z;
                            const glm::vec3 tpPl = tp.pos - playerBodyPos;
                            if (dSq < bestD && glm::dot(tpPl, tpPl) > fleeSq * 1.5f) {
                                bestD = dSq;
                                bestP = &tp;
                            }
                        }
                        if (bestP) {
                            b.state = BirdAIState::Landing;
                            b.landTarget = bestP->pos;
                            b.perchTreeKey = bestP->treeKey;
                            b.landingDestState = shouldRoostNow ? BirdAIState::RoostSleep : BirdAIState::Perched;
                            b.stateTimer = 6.5f;
                        } else {
                            b.stateTimer = nextRange(6.0f, 14.0f);
                        }
                    } else if (def.canGroundForage && !surf.hasWater && !shouldRoostNow &&
                               surf.poolType != WaterPoolType::SulfideAcid && playerDistSq > fleeSq * 2.0f) {
                        b.state = BirdAIState::Landing;
                        b.landTarget = glm::vec3{b.pos.x, surf.groundY + 0.08f, b.pos.z};
                        b.perchTreeKey = 0U;
                        b.landingDestState = BirdAIState::GroundForage;
                        b.stateTimer = 5.5f;
                    } else {
                        b.stateTimer = nextRange(10.0f, 22.0f);
                    }
                }
                break;
            }

            case BirdAIState::Landing: {
                // Abort landing immediately if target tree gets chopped or player runs underneath!
                if (b.perchTreeKey != 0U) {
                    const BirdTreePerch* tp = findPerchByKey(treePerches, b.perchTreeKey);
                    if (!tp || tp->disturbed) {
                        triggerTakeoff(b, def, playerBodyPos);
                        break;
                    }
                }
                const glm::vec3 toTarget = b.landTarget - b.pos;
                const f32 dist = glm::length(toTarget);
                if (dist < 0.55f) {
                    b.pos = b.landTarget;
                    b.vel = glm::vec3{0.0f};
                    b.pitchRad = 0.0f;
                    b.bankRollRad = 0.0f;
                    b.state = b.landingDestState;
                    b.stateTimer = nextRange(8.0f, 22.0f);
                    break;
                }
                if (b.stateTimer <= 0.0f || startledByPlayer) {
                    triggerTakeoff(b, def, startleOrigin);
                    break;
                }
                const f32 approachSpd = std::clamp(dist * 1.4f, 2.2f, def.cruiseSpeed * 0.9f);
                const glm::vec3 desiredVel = (toTarget / dist) * approachSpd;
                b.vel += (desiredVel - b.vel) * std::min(1.0f, stepDt * 4.5f);
                b.pos += b.vel * stepDt;
                const f32 horiz = std::hypot(b.vel.x, b.vel.z);
                if (horiz > 0.1f) {
                    b.yawRad = std::atan2(b.vel.x, b.vel.z);
                    b.pitchRad = std::clamp(-std::atan2(b.vel.y, horiz), -0.45f, 0.45f);
                }
                b.bankRollRad *= std::exp(-5.0f * stepDt);
                b.glidingNow = false;
                b.flapPhase += stepDt * def.flapFreq * 1.25f;
                break;
            }
        }
    }
}

void BirdSystem::buildRenderBuckets(
    std::array<std::vector<BirdRenderInstance>, kBirdArchetypeCount>& outBuckets) const {
    for (auto& bucket : outBuckets) {
        bucket.clear();
    }
    for (const BirdEntityState& b : birds_) {
        const BirdSpeciesDef& def = birdSpeciesDef(b.species);
        const std::size_t archIdx = static_cast<std::size_t>(def.archetype);
        if (archIdx >= kBirdArchetypeCount) {
            continue;
        }
        // Map BirdAIState -> GPU postureMode (0=Flap, 1=Soar/Glide, 2=Perched/Folded, 3=Hop/Peck, 4=WaterFloat)
        f32 postureMode = 0.0f;
        switch (b.state) {
            case BirdAIState::Perched:
            case BirdAIState::RoostSleep:
                postureMode = 2.0f;
                break;
            case BirdAIState::GroundForage:
                postureMode = 3.0f;
                break;
            case BirdAIState::WaterFloat:
                postureMode = 4.0f;
                break;
            case BirdAIState::ThermalSoar:
            case BirdAIState::SwoopDive:
                postureMode = 1.0f;
                break;
            case BirdAIState::FlockCruise:
                postureMode = b.glidingNow ? 1.0f : 0.0f;
                break;
            case BirdAIState::Takeoff:
            case BirdAIState::Landing:
                postureMode = 0.0f;
                break;
        }
        outBuckets[archIdx].push_back(BirdRenderInstance{
            glm::vec4{b.pos, b.scale},
            glm::vec4{b.yawRad, b.pitchRad, b.bankRollRad, b.flapPhase},
            glm::vec4{
                static_cast<f32>(static_cast<u8>(b.species)),
                def.flapAmp,
                postureMode,
                def.shoulderX,
            },
        });
    }
}

BirdStateSummary BirdSystem::summarizeStates() const noexcept {
    BirdStateSummary s{};
    s.total = birds_.size();
    for (const BirdEntityState& b : birds_) {
        switch (b.state) {
            case BirdAIState::Perched:      ++s.perched; break;
            case BirdAIState::RoostSleep:   ++s.sleeping; break;
            case BirdAIState::GroundForage: ++s.ground; break;
            case BirdAIState::WaterFloat:   ++s.swimming; break;
            case BirdAIState::Takeoff:
            case BirdAIState::FlockCruise:
            case BirdAIState::ThermalSoar:
            case BirdAIState::SwoopDive:
            case BirdAIState::Landing:      ++s.flying; break;
        }
    }
    return s;
}

} // namespace voxel
