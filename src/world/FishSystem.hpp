#pragma once

#include "core/Types.hpp"
#include "world/RiverHydrology.hpp"

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <array>
#include <cstddef>
#include <functional>
#include <vector>

namespace voxel {

class SoundSystem;

enum class FishArchetype : u8 {
    Tiny = 0,         // fish_tiny.bbmodel (River Minnow, Silver Sardine, Pacific Mackerel, Abyssal Lanternfish)
    TinyFlat = 1,     // fish_tiny_flat.bbmodel (Swamp Bitterling, Coastal Damselfish, Clownfish, Royal Blue Tang, Yellow Butterflyfish)
    Medium = 2,       // fish_medium.bbmodel (Yellow Perch, Coastal Sea Bass, Red Snapper, Emerald Parrotfish, Golden Carp)
    Sleek = 3,        // fish_sleek.bbmodel (Rainbow Trout, River Salmon, Atlantic Cod)
    Catfish = 4,      // fish_catfish.bbmodel (Mire Catfish with barbels)
    Flat = 5,         // fish_flat.bbmodel (Sand Flounder seabed diamond)
    LargePelagic = 6, // fish_large_pelagic.bbmodel (Bluefin Tuna, Mahi-Mahi)
    LongPredator = 7, // fish_long.bbmodel (Great Barracuda, Northern Pike)
    Ray = 8,          // fish_ray.bbmodel (Spotted Eagle Ray wide gliding wings)
};

inline constexpr std::size_t kFishArchetypeCount = 9U;

enum class FishSpecies : u8 {
    // Freshwater (0..5)
    RiverMinnow = 0,
    SwampBitterling = 1,
    YellowPerch = 2,
    RainbowTrout = 3,
    RiverSalmon = 4,
    MireCatfish = 5,
    // Saltwater (6..11)
    SilverSardine = 6,
    CoastalDamselfish = 7,
    SandFlounder = 8,
    CoastalSeaBass = 9,
    AtlanticCod = 10,
    BluefinTuna = 11,
    // Expanded Saltwater (12..21)
    Clownfish = 12,
    RoyalBlueTang = 13,
    YellowButterflyfish = 14,
    RedSnapper = 15,
    EmeraldParrotfish = 16,
    PacificMackerel = 17,
    GreatBarracuda = 18,
    MahiMahi = 19,
    SpottedEagleRay = 20,
    AbyssalLanternfish = 21,
    // Expanded Freshwater (22..23)
    NorthernPike = 22,
    GoldenCarp = 23,
};

inline constexpr std::size_t kFishSpeciesCount = 24U;

struct FishSpeciesDef {
    FishSpecies id = FishSpecies::RiverMinnow;
    const char* name = "River Minnow";
    const char* textureFile = "river_minnow.png";
    FishArchetype archetype = FishArchetype::Tiny;
    bool isSaltwater = false;
    bool isFlatUndulate = false; // Vertical wave along spine (Flounder) instead of lateral X wag
    bool bottomHug = false;      // Cruises close to riverbed / sandy seafloor
    bool faceUpstream = false;   // Aligns into river currents (Trout / Salmon)
    f32 minDepth = 0.45f;
    f32 maxFlowSpeed = 3.5f;
    u8 schoolMin = 4U;
    u8 schoolMax = 10U;
    f32 scaleMin = 0.90f;
    f32 scaleMax = 1.15f;
    f32 cruiseSpeed = 1.15f;
    f32 fleeSpeed = 3.20f;
    f32 wagFreq = 9.0f;
    f32 wagAmp = 0.14f;
    f32 halfLengthMeters = 0.15f;
    f32 preferredDepthMin = 0.4f; // Preferred minimum depth below water surface (m)
    f32 preferredDepthMax = 6.5f; // Preferred maximum depth below water surface (m)
    u8 animMode = 0U;             // 0=lateral wag, 1=flounder vertical wave, 2=ray wing-flap, 3=bioluminescent lateral wag
};

[[nodiscard]] const char* fishArchetypeModelFile(FishArchetype arch) noexcept;
[[nodiscard]] const FishSpeciesDef& fishSpeciesDef(FishSpecies sp) noexcept;
[[nodiscard]] bool isSaltwaterBiome(BiomeId biome) noexcept;
[[nodiscard]] bool fishCanSpawnInHabitat(
    FishSpecies sp,
    BiomeId biome,
    f32 waterDepth,
    f32 flowSpeedMs,
    bool isRiver,
    WaterPoolType poolType = WaterPoolType::FreshWater) noexcept;

/// GPU-ready per-fish instance record (48 bytes, uploaded directly to instanced VBO on main thread).
struct FishRenderInstance {
    glm::vec4 worldPosScale{0.0f};      // xyz = world pos, w = uniform scale
    glm::vec4 yawPitchPhaseSpeed{0.0f}; // x = yawRad, y = pitchRad, z = wagPhase, w = wagSpeedMul
    glm::vec4 speciesWagFlags{0.0f};    // x = texLayer (0..23), y = wagAmp, z = animMode (0..3), w = halfLen
};

struct FishEntityState {
    u64 fishId = 0U;
    FishSpecies species = FishSpecies::RiverMinnow;
    u32 schoolId = 0U;
    glm::vec3 pos{0.0f};
    glm::vec3 vel{0.0f};
    f32 scale = 1.0f;
    f32 yawRad = 0.0f;
    f32 pitchRad = 0.0f;
    f32 wagPhase = 0.0f;
    f32 wagSpeedMul = 1.0f;
    f32 wanderTimer = 0.0f;
    f32 wanderTurn = 0.0f;
    f32 fleeTimer = 0.0f;
    f32 depthBias01 = 0.5f;
    bool hookedByPlayer = false;
    bool attractedToBobber = false;
    glm::vec3 attractTargetPos{0.0f};
};

/// Pure-CPU ecological fish spawner, Boids school simulator, and water-containment solver.
/// Strictly zero OpenGL/SDL dependencies.
class FishSystem {
public:
    using WaterQueryFn = std::function<WaterForceSample(f32 wx, f32 wz)>;
    using BiomeQueryFn = std::function<BiomeId(f32 wx, f32 wz)>;
    using SolidQueryFn = std::function<bool(i32 wx, i32 wy, i32 wz)>;

    static constexpr std::size_t kMaxActiveFish = 360U;

    FishSystem() = default;

    void clear() noexcept;

    /// Advances all schools, spawns nearby biome-matched schools (biased into the forward ocean view!),
    /// despawns distant fish in 3D, and enforces strict underwater containment.
    void update(
        f32 dt,
        const glm::vec3& focusPos,
        const glm::vec3& playerBodyPos,
        bool playerInWater,
        const WaterQueryFn& sampleWater,
        const BiomeQueryFn& sampleBiome,
        const SolidQueryFn& isSolidBlock,
        const glm::vec3& focusForward = glm::vec3{0.0f, 0.0f, -1.0f},
        const SoundSystem* soundSystem = nullptr);

    /// Populates archetype-bucketed GPU render instances for instanced draw calls.
    void buildRenderBuckets(
        std::array<std::vector<FishRenderInstance>, kFishArchetypeCount>& outBuckets) const;

    [[nodiscard]] std::size_t fishCount() const noexcept { return fish_.size(); }
    [[nodiscard]] const std::vector<FishEntityState>& fish() const noexcept { return fish_; }

    /// Spawns a specific school at (wx, wz) if water is present (useful for testing & verification).
    bool trySpawnSchoolAt(
        FishSpecies sp,
        f32 wx,
        f32 wz,
        const WaterQueryFn& sampleWater,
        const SolidQueryFn& isSolidBlock,
        f32 focusY = 0.0f);

    /// Finds the nearest free fish within `maxRadius` of `bobberPos` and marks it curious/attracted.
    /// Returns its unique fishId (0 if none nearby).
    [[nodiscard]] u64 attractNearestFishToBobber(
        const glm::vec3& bobberPos,
        f32 maxRadius) noexcept;

    /// Fallback when sight-fishing waits too long: spawns 1 biome- & depth-matched fish ~3.5m
    /// away from the bobber and directs it toward the bobber. Returns its fishId (0 if no valid water).
    [[nodiscard]] u64 spawnAttractedFallbackFish(
        const glm::vec3& bobberPos,
        const WaterQueryFn& sampleWater,
        const BiomeQueryFn& sampleBiome,
        const SolidQueryFn& isSolidBlock);

    [[nodiscard]] FishEntityState* findFishById(u64 fishId) noexcept;
    [[nodiscard]] const FishEntityState* findFishById(u64 fishId) const noexcept;
    void setFishAttractTarget(u64 fishId, const glm::vec3& targetPos) noexcept;
    void setFishHooked(u64 fishId, bool hooked) noexcept;
    void releaseFish(u64 fishId, const glm::vec3& fleeAwayFrom) noexcept;
    bool removeFishById(u64 fishId) noexcept;

private:
    [[nodiscard]] f32 nextFloat01() noexcept;
    [[nodiscard]] f32 nextRange(f32 lo, f32 hi) noexcept;

    std::vector<FishEntityState> fish_;
    u64 rngState_ = 0x73696668A5C391D7ULL;
    u64 nextFishId_ = 1ULL;
    u32 nextSchoolId_ = 1U;
    f32 spawnAccumSec_ = 0.0f;
};

} // namespace voxel
