#pragma once

#include "core/Types.hpp"

namespace voxel {

/// Physically-coupled Tectonic Stratovolcano, Caldera & Geothermal Foothill sample at world `(wx, wz)`.
struct VolcanicProvinceSample {
    f32 heightDeltaM = 0.0f;    // Stratovolcano cone + radial lava ridges + recessed caldera crater (m)
    f32 coreIntensity01 = 0.0f; // 0..1 volcanic basalt/ash core (cone, caldera rim & upper lava flows)
    f32 geothermal01 = 0.0f;    // 0..1 foothill & caldera hot-spring valley affinity
    f32 scorchFactor01 = 0.0f;  // 0..1 wide ash-fall & scorched buffer (gradually thins & chars nearby forests)
    f32 calderaFloor01 = 0.0f;  // 0..1 inside the sunken volcanic crater bowl
};

/// Input parameters for continuous 6D Multi-Axis Earth Biome classification.
struct BiomeQueryInput {
    f32 wx = 0.0f;
    f32 wz = 0.0f;
    u32 worldSeed = 1337U;

    f32 elevAboveSea = 0.0f;
    f32 coastSignedM = 0.0f;
    f32 rawTemp01 = 0.5f;
    f32 rawMoist01 = 0.5f;
    f32 lapseTemp01 = 0.5f;
    f32 ripMoist01 = 0.5f;
    f32 forest01 = 0.4f;
    f32 weirdness = 0.0f;

    bool hasWater = false;
    bool isInlandLake = false;
    WaterPoolType poolType = WaterPoolType::FreshWater;
    f32 waterDepth = 0.0f;
    f32 riparianFactor = 0.0f;
    f32 lakeProx = 0.0f;

    f32 volcCore01 = 0.0f;
    f32 geothermal01 = 0.0f;
    f32 scorchFactor01 = 0.0f;
    f32 karstWeight = 0.0f;
    f32 chalkWeight = 0.0f;
};

/// Continuous Top-2 Biome Classification result with soft ecotone blend weight.
struct BiomeClassification {
    BiomeId primaryBiome = BiomeId::Ocean;
    BiomeId secondaryBiome = BiomeId::Ocean;
    f32 ecotoneBlend01 = 0.0f; // 0.0 = pure primary interior, up to 0.5 = exact ecotone border
    f32 scorchFactor01 = 0.0f; // Passed-through ash-fall / scorch gradient [0..1]
    f32 peatWeight = 0.0f;
    bool promoteHotSpringWater = false;
};

/// Evaluates deterministic tectonic Stratovolcano & Caldera complexes coupled to continental mountain/rift belts.
/// Zero random flat blobs on coastal plains or oceans; every volcanic wasteland sits on a real sculpted volcano
/// surrounded by radial basalt lava tongues, geothermal foothills, and a wide scorched/ash-fall forest buffer.
[[nodiscard]] VolcanicProvinceSample evaluateVolcanicProvince(
    f32 wx,
    f32 wz,
    f32 coastSignedM,
    u32 worldSeed) noexcept;

/// Multi-scale domain-warped 6D Multi-Axis Biome Fitness Classifier for all 36 Earth biomes.
/// Outputs `(primaryBiome, secondaryBiome, ecotoneBlend01)` with wide 70-120m organic ecotones and ZERO straight seams.
[[nodiscard]] BiomeClassification classifyEarthBiome(const BiomeQueryInput& in) noexcept;

} // namespace voxel
