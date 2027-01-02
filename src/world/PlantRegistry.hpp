#pragma once

#include "core/Types.hpp"
#include "world/GroundPropSystem.hpp"

#include <glm/vec3.hpp>

#include <cstddef>
#include <span>

namespace voxel {

enum class FloraCategory : u8 {
    Grass = 0,
    Wildflower,
    Fern,
    Herb,
    Rosette,
    Broadleaf,
    BerryBush,
    Cactus,
    Mushroom,
    WoodyShrub,
    AgaveRosette,
    WildCrop,
};

enum class FloraTier : u8 {
    Tier1Card = 0,   // Instanced 2D/2.5D card in u_GrassArray (layers 32..95)
    Tier2Prop3D = 1, // Instanced 3D Blockbench .bbmodel in GroundPropSystem
};

enum class FloraShaderMode : u8 {
    NormalGrass = 0, // waterFlow.z = 0.0
    Flower      = 1, // waterFlow.z = -1.0 (withers softly in Winter frost)
    HardyEvergreen = 2, // waterFlow.z = -2.0 (ferns/heather/lichen stay resilient in cold)
    Bioluminescent = 3, // waterFlow.z = -3.0 (glows softly at night!)
};

enum class FloraSubstrate : u8 {
    FertileSoil = 0, // Grass, Dirt, Podzol, ForestLitter, HeatherGrass, Mud, AlluvialSilt
    AridSand    = 1, // Sand, RedSand, DryDirt, Terracotta, Sandstone, RedSandstone
    RockyCliff  = 2, // Stone, Limestone, Chalk, Granite, Slate, Gravel, MossyStone, Grass
    Volcanic    = 3, // VolcanicAsh, BasaltScoria, Basalt, Travertine, SulfurCrust, Grass
    Saline      = 4, // SaltCrust, Sand, Clay, Mud
    AlpineCold  = 5, // Snow, HeatherGrass, Gravel, Granite, Grass, Ice
};

struct FloraSpeciesDef {
    u16 id = 0U;
    const char* nameEn = "";
    const char* nameTh = "";
    FloraCategory category = FloraCategory::Grass;
    FloraTier tier = FloraTier::Tier1Card;
    FloraShaderMode shaderMode = FloraShaderMode::NormalGrass;
    FloraSubstrate substrate = FloraSubstrate::FertileSoil;
    i32 visualSlot = 32; // texLayer [32..95] for Tier1Card, or static_cast<i32>(GroundPropKind) for Tier2Prop3D
    glm::vec3 tintRgb{1.0f};
    f32 heightMin = 0.65f;
    f32 heightMax = 1.15f;
    f32 widthMin = 0.85f;
    f32 widthMax = 1.18f;
    u64 biomeMask = 0ULL; // Bitmask of BiomeId (0..35)
    f32 spawnWeight = 1.0f;
    f32 glowStrength = 0.0f; // >0 for night bioluminescent fungi
    f32 foodRestore = 0.0f;  // Hunger points restored when foraged via [F] (0 = non-edible / decorative / fiber)
    bool forageable = false; // True for Tier-2 berries, mushrooms, wild crops, herbs
    bool nearTreeBoost = false; // Mushrooms & shade fungi cluster near tree bases and humid soil
};

inline constexpr std::size_t kTerrestrialFloraCount = 134U;

/// Full static catalog of all 134 real-world terrestrial flora species (0..133).
[[nodiscard]] std::span<const FloraSpeciesDef> allTerrestrialFlora() noexcept;

/// Direct O(1) species lookup by index (returns nullptr if out of bounds).
[[nodiscard]] const FloraSpeciesDef* findTerrestrialFlora(u16 id) noexcept;

/// Pre-indexed O(1) list of Tier-1 (u_GrassArray) or Tier-2 (3D GroundProp) species native to `biome`.
[[nodiscard]] std::span<const u16> biomeFloraCandidates(BiomeId biome, FloraTier tier) noexcept;

/// Checks whether a ground block matches the species' natural substrate.
[[nodiscard]] bool blockSupportsFloraSubstrate(BlockId surfaceBlock, FloraSubstrate sub) noexcept;

/// Human-readable category label for Target Inspector / /flora_stats.
[[nodiscard]] const char* floraCategoryName(FloraCategory cat) noexcept;

struct FloraGrowthTraits {
    f32 regrowDays = 5.5f;        // In-game days from harvest back to Ripe (mushrooms 2.5x faster in rain!)
    bool regrowsInPlace = true;   // True: bush/cactus stays alive bare after harvest; False: mushroom/crop regrows from sprout
    bool evergreenHardy = false;  // True: desert/arctic/tropical/fern resists Winter dormancy
    bool usesUvFruitSplit = true; // True: u>=0.5 holds 3D berries/blossoms/grain; False: mushrooms use full-UV tint + scale
    bool rainAccelerated = false; // True: mushrooms accelerate 2.5x during/after rain
};

/// Derives biological growth, regrowth & seasonal hardiness traits for any terrestrial species.
[[nodiscard]] FloraGrowthTraits floraGrowthTraits(const FloraSpeciesDef& def) noexcept;

} // namespace voxel
