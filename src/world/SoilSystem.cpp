#include "world/SoilSystem.hpp"

#include <algorithm>
#include <cmath>

namespace voxel {

namespace {

constexpr f32 kMinPh = 3.5f;
constexpr f32 kMaxPh = 9.5f;
constexpr f32 kPhStep = 0.025f;

struct SoilBaseline {
    f32 n;
    f32 p;
    f32 k;
    f32 ph;
    f32 moisture;
};

[[nodiscard]] constexpr SoilBaseline baselineForBlock(BlockId rawId) noexcept {
    switch (baseBlock(rawId)) {
        case BlockId::ForestLitter: return {78.0f, 56.0f, 62.0f, 5.8f, 62.0f};
        case BlockId::Mud:          return {74.0f, 68.0f, 72.0f, 6.6f, 84.0f};
        case BlockId::Farmland:     return {66.0f, 56.0f, 60.0f, 6.5f, 58.0f};
        case BlockId::Grass:        return {64.0f, 54.0f, 58.0f, 6.5f, 50.0f};
        case BlockId::Dirt:         return {60.0f, 52.0f, 56.0f, 6.5f, 46.0f};
        case BlockId::Clay:         return {42.0f, 52.0f, 78.0f, 7.3f, 70.0f};
        case BlockId::Podzol:       return {48.0f, 34.0f, 40.0f, 4.6f, 58.0f};
        case BlockId::HeatherGrass: return {40.0f, 28.0f, 35.0f, 4.5f, 60.0f};
        case BlockId::Subsoil:      return {24.0f, 58.0f, 66.0f, 6.9f, 42.0f};
        case BlockId::DryDirt:      return {22.0f, 34.0f, 48.0f, 7.8f, 18.0f};
        case BlockId::Sand:         return {10.0f, 16.0f, 22.0f, 8.0f, 14.0f};
        case BlockId::RedSand:      return {12.0f, 20.0f, 26.0f, 7.7f, 12.0f};
        default:                    return {50.0f, 50.0f, 50.0f, 6.5f, 45.0f};
    }
}

[[nodiscard]] inline u32 hashCoord(i32 x, i32 y, i32 z, u32 salt) noexcept {
    u32 h = static_cast<u32>(x) * 374761393U +
            static_cast<u32>(y) * 668265263U +
            static_cast<u32>(z) * 2147483647U +
            salt * 1274126177U;
    h = (h ^ (h >> 13U)) * 1274126177U;
    return h ^ (h >> 16U);
}

[[nodiscard]] inline f32 signedUnitNoise(i32 x, i32 y, i32 z, u32 salt) noexcept {
    const f32 u = static_cast<f32>(hashCoord(x, y, z, salt) & 0xFFFFU) / 65535.0f;
    return u * 2.0f - 1.0f; // [-1 .. +1]
}

} // namespace

CompactSoilData SoilSystem::encode(f32 n, f32 p, f32 k, f32 ph, f32 moisture) noexcept {
    const f32 cN = std::clamp(n, 0.0f, 100.0f);
    const f32 cP = std::clamp(p, 0.0f, 100.0f);
    const f32 cK = std::clamp(k, 0.0f, 100.0f);
    const f32 cPh = std::clamp(ph, kMinPh, kMaxPh);
    const f32 cM = std::clamp(moisture, 0.0f, 100.0f);
    const f32 phUnits = std::clamp(std::round((cPh - kMinPh) / kPhStep), 0.0f, 240.0f);
    return CompactSoilData{
        static_cast<u8>(std::lround(cN)),
        static_cast<u8>(std::lround(cP)),
        static_cast<u8>(std::lround(cK)),
        static_cast<u8>(phUnits),
        static_cast<u8>(std::lround(cM)),
    };
}

SoilData SoilSystem::decode(const CompactSoilData& compact, bool modified) noexcept {
    const f32 n = static_cast<f32>(std::min<u8>(compact.n, 100U));
    const f32 p = static_cast<f32>(std::min<u8>(compact.p, 100U));
    const f32 k = static_cast<f32>(std::min<u8>(compact.k, 100U));
    const f32 ph = std::clamp(kMinPh + static_cast<f32>(compact.phEncoded) * kPhStep, kMinPh, kMaxPh);
    const f32 moist = static_cast<f32>(std::min<u8>(compact.moisture, 100U));
    return SoilData{
        n,
        p,
        k,
        ph,
        moist,
        modified,
        fertilityLabelFor(n, p, k),
        phLabelFor(ph),
        moistureLabelFor(moist),
    };
}

const char* SoilSystem::fertilityLabelFor(f32 n, f32 p, f32 k) noexcept {
    const f32 avg = (n + p + k) / 3.0f;
    if (avg >= 72.0f) return "RICH";
    if (avg >= 52.0f) return "FERTILE";
    if (avg >= 30.0f) return "MODERATE";
    return "POOR";
}

const char* SoilSystem::phLabelFor(f32 ph) noexcept {
    if (ph < 5.5f) return "ACIDIC";
    if (ph > 7.5f) return "ALKALINE";
    return "NEUTRAL";
}

const char* SoilSystem::moistureLabelFor(f32 moisture) noexcept {
    if (moisture >= 78.0f) return "WET";
    if (moisture >= 52.0f) return "DAMP";
    if (moisture >= 26.0f) return "MOIST";
    return "DRY";
}

SoilData SoilSystem::sampleNaturalSoil(
    i32 wx,
    i32 wy,
    i32 wz,
    BlockId blockId,
    BiomeId biome,
    bool nearWater,
    f32 rainWetness01,
    bool skyExposed) noexcept {
    const SoilBaseline base = baselineForBlock(blockId);

    f32 n = base.n;
    f32 p = base.p;
    f32 k = base.k;
    f32 ph = base.ph;
    f32 moist = base.moisture;

    // Regional biome ecological shift
    switch (biome) {
        case BiomeId::FlowerValley:
        case BiomeId::CherryBlossomGrove:
            n += 8.0f; p += 7.0f; k += 5.0f; moist += 8.0f;
            break;
        case BiomeId::TropicalRainforest:
        case BiomeId::BambooForest:
        case BiomeId::KarstPeaks:
            n += 12.0f; p += 8.0f; k += 8.0f; ph -= 0.3f; moist += 22.0f;
            break;
        case BiomeId::Swamp:
        case BiomeId::MangroveSwamp:
            n += 10.0f; p += 5.0f; ph -= 0.4f; moist += 26.0f;
            break;
        case BiomeId::DesertOasis:
            n += 10.0f; p += 8.0f; moist += 28.0f;
            break;
        case BiomeId::RedwoodForest:
        case BiomeId::Taiga:
        case BiomeId::BirchForest:
            ph -= 0.35f; moist += 10.0f;
            break;
        case BiomeId::Desert:
        case BiomeId::RedDesert:
        case BiomeId::Badlands:
        case BiomeId::SaltFlats:
        case BiomeId::Beach:
            n -= 8.0f; p -= 4.0f; ph += 0.45f; moist -= 28.0f;
            break;
        case BiomeId::Savanna:
        case BiomeId::MediterraneanChaparral:
        case BiomeId::SteppePrairie:
            n -= 5.0f; ph += 0.25f; moist -= 18.0f;
            break;
        case BiomeId::HighlandMoor:
        case BiomeId::AlpineTundra:
        case BiomeId::PolarTundra:
            n -= 6.0f; ph -= 0.45f; moist += 12.0f;
            break;
        case BiomeId::VolcanicWasteland:
        case BiomeId::GeothermalSprings:
            p += 12.0f; k += 14.0f; ph -= 0.65f; moist -= 10.0f;
            break;
        default:
            break;
    }

    // Alluvial riverbank / lakeshore / canal moisture & fertility bonus
    if (nearWater) {
        n += 9.0f;
        p += 8.0f;
        k += 6.0f;
        moist += 32.0f;
    }

    // Live rain hydration on open-sky soil (sheltered indoor / cave soil stays dry!)
    if (skyExposed && rainWetness01 > 0.005f &&
        biome != BiomeId::Desert && biome != BiomeId::RedDesert &&
        biome != BiomeId::Badlands && biome != BiomeId::SaltFlats) {
        moist += 42.0f * std::clamp(rainWetness01, 0.0f, 1.0f);
    }

    // Coarse 8-block patch + fine per-block micro variation for natural soil heterogeneity
    const i32 px = floorDiv(wx, 8);
    const i32 pz = floorDiv(wz, 8);
    n += signedUnitNoise(px, 0, pz, 1U) * 7.0f + signedUnitNoise(wx, wy, wz, 5U) * 3.0f;
    p += signedUnitNoise(px, 0, pz, 2U) * 7.0f + signedUnitNoise(wx, wy, wz, 6U) * 3.0f;
    k += signedUnitNoise(px, 0, pz, 3U) * 7.0f + signedUnitNoise(wx, wy, wz, 7U) * 3.0f;
    ph += signedUnitNoise(px, 0, pz, 4U) * 0.30f + signedUnitNoise(wx, wy, wz, 8U) * 0.12f;
    moist += signedUnitNoise(px, 0, pz, 9U) * 8.0f + signedUnitNoise(wx, wy, wz, 10U) * 3.0f;

    const CompactSoilData encoded = encode(n, p, k, ph, moist);
    return decode(encoded, false);
}

SoilData SoilSystem::getSoil(
    i32 wx,
    i32 wy,
    i32 wz,
    BlockId blockId,
    BiomeId biome,
    bool nearWater,
    bool skyExposed) const noexcept {
    const glm::ivec3 pos{wx, wy, wz};
    if (const auto it = overrides_.find(pos); it != overrides_.end()) {
        SoilData d = decode(it->second, true);
        if (skyExposed && rainWetness01_ > 0.005f &&
            biome != BiomeId::Desert && biome != BiomeId::Badlands) {
            d.moisture = std::min(100.0f, d.moisture + 24.0f * rainWetness01_);
            d.moistureLabel = moistureLabelFor(d.moisture);
        }
        return d;
    }
    return sampleNaturalSoil(wx, wy, wz, blockId, biome, nearWater, rainWetness01_, skyExposed);
}

void SoilSystem::setSoil(const glm::ivec3& pos, f32 n, f32 p, f32 k, f32 ph, f32 moisture) {
    overrides_[pos] = encode(n, p, k, ph, moisture);
}

SoilData SoilSystem::applyAmendment(
    const glm::ivec3& pos,
    BlockId blockId,
    BiomeId biome,
    bool nearWater,
    f32 deltaN,
    f32 deltaP,
    f32 deltaK,
    f32 deltaPh,
    f32 deltaMoisture) {
    const SoilData cur = getSoil(pos.x, pos.y, pos.z, blockId, biome, nearWater);
    const CompactSoilData next = encode(
        cur.nitrogen + deltaN,
        cur.phosphorus + deltaP,
        cur.potassium + deltaK,
        cur.ph + deltaPh,
        cur.moisture + deltaMoisture);
    overrides_[pos] = next;
    return decode(next, true);
}

void SoilSystem::clearSoilAt(const glm::ivec3& pos) noexcept {
    overrides_.erase(pos);
}

} // namespace voxel
