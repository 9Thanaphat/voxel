#pragma once

#include "core/Types.hpp"
#include "world/RiverHydrology.hpp"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <array>
#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace voxel {

class SoundSystem;

enum class BirdArchetype : u8 {
    Songbird = 0,  // bird_songbird.bbmodel (Robin, Blue Jay, Cardinal, Savanna Sparrow)
    Corvid = 1,    // bird_corvid.bbmodel (Northern Raven, River Kingfisher)
    Raptor = 2,    // bird_raptor.bbmodel (Golden Eagle, Red-Tailed Hawk)
    Seabird = 3,   // bird_seabird.bbmodel (Coastal Seagull, Wandering Albatross)
    Waterfowl = 4, // bird_waterfowl.bbmodel (Mallard Duck)
    Owl = 5,       // bird_owl.bbmodel (Great Horned Owl)
};

inline constexpr std::size_t kBirdArchetypeCount = 6U;

enum class BirdSpecies : u8 {
    ForestRobin = 0,
    BlueJay = 1,
    CrimsonCardinal = 2,
    SavannaSparrow = 3,
    NorthernRaven = 4,
    RiverKingfisher = 5,
    GoldenEagle = 6,
    RedTailedHawk = 7,
    CoastalSeagull = 8,
    WanderingAlbatross = 9,
    MallardDuck = 10,
    GreatHornedOwl = 11,
};

inline constexpr std::size_t kBirdSpeciesCount = 12U;

enum class BirdGuild : u8 {
    Songbird = 0,   // Tree perching, ground hopping/pecking, flap-glide woodland flocks, diurnal
    Corvid = 1,     // Sturdy high-perch / ground scavengers, heavier wingbeats
    StreamDarter = 2, // River Kingfisher: perches near streams & darts low over water
    ThermalRaptor = 3, // Golden Eagle & Red-Tailed Hawk: high thermal soaring + periodic stoops
    Seabird = 4,    // Seagull (coastal + beach rest) & Albatross (dynamic ocean soaring)
    Waterfowl = 5,  // Mallard Duck: floats & paddles on calm lakes/swamps/rivers, V-flock takeoff
    NocturnalOwl = 6, // Great Horned Owl: sleeps in canopies by day, glides silently at night!
};

enum class BirdAIState : u8 {
    Perched = 0,      // Resting on real TreeEntity canopy/branch or cliff ledge
    RoostSleep = 1,   // Asleep in tree canopy (diurnal at night, owl by day)
    GroundForage = 2, // Hopping & pecking on grass/meadow/beach sand
    WaterFloat = 3,   // Mallard Duck floating & paddling on calm water surface
    Takeoff = 4,      // Rapid steep wing-flapping climb from perch/ground/water
    FlockCruise = 5,  // 3D Boids flocking + flap-and-glide flight + bank roll
    ThermalSoar = 6,  // Wide banked thermal gliding on live wind currents
    SwoopDive = 7,    // Kingfisher low stream skim or Raptor hunting stoop
    Landing = 8,      // Controlled descent onto chosen tree perch, shore, or calm water
};

struct BirdSpeciesDef {
    BirdSpecies id = BirdSpecies::ForestRobin;
    const char* name = "FOREST ROBIN";
    const char* slug = "forest-robin";
    const char* textureFile = "forest_robin.png";
    BirdArchetype archetype = BirdArchetype::Songbird;
    BirdGuild guild = BirdGuild::Songbird;
    bool isNocturnal = false;
    bool canSwimWater = false;
    bool canGroundForage = true;
    bool prefersTreePerch = true;
    bool oceanOnly = false;
    u8 flockMin = 2U;
    u8 flockMax = 5U;
    f32 scaleMin = 0.85f;
    f32 scaleMax = 1.15f;
    f32 cruiseSpeed = 8.5f;
    f32 minAltAboveGround = 4.0f;
    f32 maxAltAboveGround = 22.0f;
    f32 flapFreq = 13.0f;
    f32 flapAmp = 0.78f;
    f32 shoulderX = 0.078f; // Exact shoulder hinge X in meters (matches Blockbench model!)
    f32 halfSpanMeters = 0.42f;
    f32 fleeRadius = 7.5f;
    f32 hearingSensitivity = 1.0f;
};

[[nodiscard]] const char* birdArchetypeModelFile(BirdArchetype arch) noexcept;
[[nodiscard]] const BirdSpeciesDef& birdSpeciesDef(BirdSpecies sp) noexcept;
[[nodiscard]] std::optional<BirdSpecies> findBirdSpeciesByToken(std::string_view token) noexcept;
[[nodiscard]] bool birdCanSpawnInHabitat(
    BirdSpecies sp,
    BiomeId biome,
    bool hasWater,
    f32 waterDepth,
    f32 flowSpeedMs,
    WaterPoolType poolType,
    f32 groundY) noexcept;

/// Snapshot of one live TreeEntity canopy perch near the player (passed each tick from App).
struct BirdTreePerch {
    u64 treeKey = 0U;
    glm::vec3 pos{0.0f};      // World-space perch point on outer upper canopy/branch
    f32 canopyRadius = 2.0f;
    bool disturbed = false;   // True when tree is being chopped (shakeTimer > 0) or falling!
};

/// Terrain & hydrology query result for BirdSystem (pure CPU, O(1) from cached SurfaceColumn).
struct BirdSurfaceSample {
    f32 groundY = 0.0f;
    BiomeId biome = BiomeId::Meadow;
    bool hasWater = false;
    f32 waterSurfaceY = 0.0f;
    f32 waterDepth = 0.0f;
    f32 flowSpeedMs = 0.0f;
    bool isRiver = false;
    WaterPoolType poolType = WaterPoolType::FreshWater;
};

/// GPU-ready per-bird instance record (48 bytes = 3x vec4, uploaded directly to instanced VBO).
struct BirdRenderInstance {
    glm::vec4 worldPosScale{0.0f};       // xyz = world pos, w = uniform scale
    glm::vec4 yawPitchRollPhase{0.0f};   // x = yawRad, y = pitchRad, z = bankRollRad, w = flapPhase
    glm::vec4 speciesPostureFlags{0.0f}; // x = texLayer (0..11), y = flapAmp, z = postureMode (0..4), w = shoulderX
};

struct BirdEntityState {
    u64 birdId = 0U;
    BirdSpecies species = BirdSpecies::ForestRobin;
    u32 flockId = 0U;
    BirdAIState state = BirdAIState::FlockCruise;
    glm::vec3 pos{0.0f};
    glm::vec3 vel{0.0f};
    f32 scale = 1.0f;
    f32 yawRad = 0.0f;
    f32 pitchRad = 0.0f;
    f32 bankRollRad = 0.0f;
    f32 flapPhase = 0.0f;
    f32 stateTimer = 0.0f;
    f32 glideCycleTimer = 0.0f;
    bool glidingNow = false;
    f32 swoopCooldown = 18.0f;
    f32 hopTimer = 0.0f;
    f32 targetAltOffset = 12.0f;
    f32 thermalSign = 1.0f;
    glm::vec3 thermalCenter{0.0f};
    f32 thermalRadius = 22.0f;
    u64 perchTreeKey = 0U;
    glm::vec3 landTarget{0.0f};
    BirdAIState landingDestState = BirdAIState::Perched;
};

struct BirdStateSummary {
    std::size_t total = 0U;
    std::size_t flying = 0U;
    std::size_t perched = 0U;
    std::size_t ground = 0U;
    std::size_t swimming = 0U;
    std::size_t sleeping = 0U;
};

/// Pure-CPU ecological bird spawner, 8-state behavioral AI FSM, 3D Boids flock simulator,
/// tree-perching & chop-startle system, wind-thermal soarer, and waterfowl solver.
/// Strictly zero OpenGL/SDL dependencies.
class BirdSystem {
public:
    using SurfaceQueryFn = std::function<BirdSurfaceSample(f32 wx, f32 wz)>;

    static constexpr std::size_t kMaxActiveBirds = 120U;

    BirdSystem() = default;

    void clear() noexcept;

    void update(
        f32 dt,
        const glm::vec3& focusPos,
        const glm::vec3& focusForward,
        const glm::vec3& playerBodyPos,
        const glm::vec3& windVelocity,
        f32 nightVisibility01,
        const SurfaceQueryFn& sampleSurface,
        std::span<const BirdTreePerch> treePerches,
        const SoundSystem* soundSystem = nullptr);

    void buildRenderBuckets(
        std::array<std::vector<BirdRenderInstance>, kBirdArchetypeCount>& outBuckets) const;

    /// Spawns a flock of a specific species at/near `originPos` (used by `/summon bird` and unit tests).
    bool trySpawnFlockAt(
        BirdSpecies sp,
        const glm::vec3& originPos,
        f32 nightVisibility01,
        const SurfaceQueryFn& sampleSurface,
        std::span<const BirdTreePerch> treePerches,
        std::optional<BirdAIState> forcedState = std::nullopt,
        u64 forcedPerchTreeKey = 0U);

    [[nodiscard]] std::size_t birdCount() const noexcept { return birds_.size(); }
    [[nodiscard]] const std::vector<BirdEntityState>& birds() const noexcept { return birds_; }
    [[nodiscard]] BirdStateSummary summarizeStates() const noexcept;

private:
    [[nodiscard]] f32 nextFloat01() noexcept;
    [[nodiscard]] f32 nextRange(f32 lo, f32 hi) noexcept;

    std::vector<BirdEntityState> birds_;
    u64 rngState_ = 0x7A4B19C2E83155D9ULL;
    u64 nextBirdId_ = 1ULL;
    u32 nextFlockId_ = 1U;
    f32 spawnAccumSec_ = 0.0f;
};

} // namespace voxel
