#include "world/ThermoSystem.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace voxel {

namespace {

constexpr f32 kTwoPi = 6.28318530718f;
constexpr f32 kFixedTickSec = 0.10f; // 10 Hz cellular thermodynamics update

struct BiomeClimateProfile {
    f32 baseTempC;     // Mean sea-level temperature (°C)
    f32 diurnalAmpC;   // Day-night thermal swing amplitude (°C)
};

[[nodiscard]] constexpr BiomeClimateProfile climateForBiome(BiomeId biome) noexcept {
    switch (biome) {
        case BiomeId::Desert:                 return {31.0f, 13.0f};
        case BiomeId::RedDesert:              return {33.5f, 13.5f};
        case BiomeId::SaltFlats:              return {29.5f, 14.5f};
        case BiomeId::DesertOasis:            return {26.5f,  9.0f};
        case BiomeId::VolcanicWasteland:      return {30.0f,  7.5f};
        case BiomeId::GeothermalSprings:      return {24.5f,  5.5f};
        case BiomeId::TropicalRainforest:     return {28.5f,  4.0f};
        case BiomeId::MangroveSwamp:          return {27.5f,  4.0f};
        case BiomeId::CoralReef:              return {25.5f,  3.0f};
        case BiomeId::BambooForest:           return {23.0f,  5.5f};
        case BiomeId::Badlands:               return {27.5f, 11.5f};
        case BiomeId::Savanna:                return {25.0f,  9.0f};
        case BiomeId::MediterraneanChaparral: return {23.5f,  7.5f};
        case BiomeId::Swamp:                  return {21.5f,  4.5f};
        case BiomeId::KarstPeaks:             return {20.5f,  5.5f};
        case BiomeId::FlowerValley:           return {19.5f,  6.5f};
        case BiomeId::CherryBlossomGrove:     return {17.5f,  6.0f};
        case BiomeId::Meadow:                 return {18.0f,  6.5f};
        case BiomeId::SteppePrairie:          return {17.0f,  8.5f};
        case BiomeId::TemperateForest:        return {16.5f,  5.5f};
        case BiomeId::BirchForest:            return {13.5f,  6.0f};
        case BiomeId::ChalkCliffs:            return {15.0f,  4.5f};
        case BiomeId::AutumnForest:           return {12.5f,  6.0f};
        case BiomeId::RedwoodForest:          return {13.5f,  4.5f};
        case BiomeId::Ocean:                  return {15.5f,  3.5f};
        case BiomeId::DeepOcean:              return {13.5f,  2.5f};
        case BiomeId::Beach:                  return {19.0f,  4.5f};
        case BiomeId::Lake:                   return {16.0f,  4.0f};
        case BiomeId::RockyCoast:             return {14.0f,  4.5f};
        case BiomeId::HighlandMoor:           return {10.5f,  6.5f};
        case BiomeId::Taiga:                  return { 5.0f,  7.0f};
        case BiomeId::AlpineTundra:           return {-2.0f,  8.0f};
        case BiomeId::PolarTundra:            return {-6.5f,  6.5f};
        case BiomeId::FrozenOcean:            return {-9.0f,  4.0f};
        case BiomeId::SnowPeaks:              return {-12.5f, 8.5f};
        case BiomeId::GlacierIceSheet:        return {-17.5f, 7.0f};
    }
    return {18.0f, 6.5f};
}

[[nodiscard]] inline f32 smoothstepF(f32 e0, f32 e1, f32 x) noexcept {
    if (std::abs(e1 - e0) < 1e-6f) {
        return (x >= e1) ? 1.0f : 0.0f;
    }
    const f32 t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

} // namespace

ThermoSystem::ThermoSystem()
    : currTemp_(kGridVolume, 18.0f),
      nextTemp_(kGridVolume, 18.0f),
      blockCache_(kGridVolume, BlockId::Air),
      outdoorMask_(kGridVolume, 1U) {}

f32 ThermoSystem::sampleAmbientTempC(
    const glm::vec3& worldPos,
    BiomeId biome,
    f32 timeOfDay01,
    f32 sunElev,
    f32 groundY,
    bool hasWater,
    f32 seasonTempOffsetC) noexcept {
    const BiomeClimateProfile prof = climateForBiome(biome);

    // 1. Environmental lapse rate: cooler at higher altitude (-0.08 °C/m above sea level)
    const f32 altitudeAboveSea = std::max(0.0f, worldPos.y);
    const f32 lapseCooling = altitudeAboveSea * 0.08f;

    // 2. Diurnal solar wave with thermal lag (peak ~14:30 at timeOfDay01 = 0.354, min ~05:30)
    const f32 diurnalWave = std::sin((timeOfDay01 - 0.104f) * kTwoPi);
    const f32 solarDirectBonus = std::max(0.0f, sunElev) * 2.2f;

    // Tropical/geothermal/arid zones experience gentler seasonal swings than temperate/boreal biomes
    const f32 seasonLatScale =
        (biome == BiomeId::TropicalRainforest || biome == BiomeId::MangroveSwamp ||
         biome == BiomeId::CoralReef || biome == BiomeId::GeothermalSprings)
            ? 0.25f
            : ((biome == BiomeId::Desert || biome == BiomeId::RedDesert ||
                biome == BiomeId::SaltFlats || biome == BiomeId::Savanna) ? 0.55f : 1.0f);
    f32 outdoorTemp = prof.baseTempC + seasonTempOffsetC * seasonLatScale - lapseCooling +
                      diurnalWave * prof.diurnalAmpC + solarDirectBonus;

    // 3. Evaporative / water-body moderation near rivers, lakes, and oceans
    if (hasWater && worldPos.y < groundY + 12.0f) {
        const f32 waterMod = 0.25f * (1.0f - smoothstepF(0.0f, 12.0f, std::max(0.0f, worldPos.y - groundY)));
        outdoorTemp = outdoorTemp + (14.5f - outdoorTemp) * waterMod;
    }

    // 4. Underground geothermal stabilization (caves stay near ~12°C, insulated from surface extremes)
    const f32 depthBelowSurface = groundY - worldPos.y;
    if (depthBelowSurface > 2.0f) {
        const f32 caveBlend = smoothstepF(2.0f, 14.0f, depthBelowSurface);
        constexpr f32 kGeothermalCaveTempC = 12.0f;
        outdoorTemp = outdoorTemp + (kGeothermalCaveTempC - outdoorTemp) * caveBlend;
    }

    return outdoorTemp;
}

f32 ThermoSystem::computeFeelsLikeC(f32 airTempC, f32 localWindSpeedMs) noexcept {
    // Wind chill when air is cool/cold (< 18°C) and wind is noticeable (> 1.3 m/s)
    if (airTempC < 18.0f && localWindSpeedMs > 1.3f) {
        const f32 vKmh = localWindSpeedMs * 3.6f;
        const f32 vPow = std::pow(vKmh, 0.16f);
        const f32 chillC = 13.12f + 0.6215f * airTempC - 11.37f * vPow + 0.3965f * airTempC * vPow;
        // Blend smoothly between 10°C and 18°C so there is no step discontinuity
        const f32 chillWeight = 1.0f - smoothstepF(10.0f, 18.0f, airTempC);
        return airTempC + (std::min(chillC, airTempC) - airTempC) * chillWeight;
    }
    return airTempC;
}

const char* ThermoSystem::comfortLabelForTemp(f32 feelsLikeC) noexcept {
    if (feelsLikeC <= -10.0f) return "FRIGID";
    if (feelsLikeC <=   0.0f) return "FREEZING";
    if (feelsLikeC <=   9.0f) return "COLD";
    if (feelsLikeC <=  15.0f) return "COOL";
    if (feelsLikeC <=  24.0f) return "MILD";
    if (feelsLikeC <=  31.0f) return "WARM";
    if (feelsLikeC <=  39.0f) return "HOT";
    return "SCORCHING";
}

void ThermoSystem::addEmitter(const HeatEmitter& emitter) {
    for (HeatEmitter& existing : emitters_) {
        if (existing.blockPos == emitter.blockPos) {
            existing = emitter;
            return;
        }
    }
    emitters_.push_back(emitter);
}

void ThermoSystem::removeEmitterAt(const glm::ivec3& pos) noexcept {
    std::erase_if(emitters_, [&](const HeatEmitter& em) noexcept { return em.blockPos == pos; });
}

void ThermoSystem::recenterGrid(
    const glm::vec3& focusPos,
    f32 timeOfDay01,
    f32 sunElev,
    const BiomeQueryFn& biomeFn,
    const HeightQueryFn& heightFn,
    f32 seasonTempOffsetC) {
    // Snap grid origin in 8-block steps so cellular temps persist smoothly as the player moves!
    constexpr i32 kSnap = 8;
    const i32 targetOx = floorDiv(static_cast<i32>(std::floor(focusPos.x)) - kGridX / 2, kSnap) * kSnap;
    const i32 targetOy = floorDiv(static_cast<i32>(std::floor(focusPos.y)) - kGridY / 2, kSnap) * kSnap;
    const i32 targetOz = floorDiv(static_cast<i32>(std::floor(focusPos.z)) - kGridZ / 2, kSnap) * kSnap;
    const glm::ivec3 newOrigin{targetOx, targetOy, targetOz};

    if (initialized_ && newOrigin == origin_) {
        return;
    }

    // Pre-sample column ground height & biome across the 48x48 footprint (only 2,304 calls on recenter!)
    std::vector<f32> colGround(static_cast<std::size_t>(kGridX * kGridZ), 0.0f);
    std::vector<BiomeId> colBiome(static_cast<std::size_t>(kGridX * kGridZ), BiomeId::Meadow);
    for (i32 lz = 0; lz < kGridZ; ++lz) {
        const f32 wz = static_cast<f32>(newOrigin.z + lz) + 0.5f;
        for (i32 lx = 0; lx < kGridX; ++lx) {
            const f32 wx = static_cast<f32>(newOrigin.x + lx) + 0.5f;
            const std::size_t cIdx = static_cast<std::size_t>(lx + lz * kGridX);
            colGround[cIdx] = heightFn ? heightFn(wx, wz) : 0.0f;
            colBiome[cIdx] = biomeFn ? biomeFn(wx, wz) : BiomeId::Meadow;
        }
    }

    const glm::ivec3 delta = newOrigin - origin_;
    for (i32 ly = 0; ly < kGridY; ++ly) {
        const i32 oldLy = ly + delta.y;
        const f32 wy = static_cast<f32>(newOrigin.y + ly) + 0.5f;
        for (i32 lz = 0; lz < kGridZ; ++lz) {
            const i32 oldLz = lz + delta.z;
            const f32 wz = static_cast<f32>(newOrigin.z + lz) + 0.5f;
            for (i32 lx = 0; lx < kGridX; ++lx) {
                const i32 oldLx = lx + delta.x;
                const std::size_t dstIdx = cellIndex(lx, ly, lz);
                if (initialized_ &&
                    oldLx >= 0 && oldLx < kGridX &&
                    oldLy >= 0 && oldLy < kGridY &&
                    oldLz >= 0 && oldLz < kGridZ) {
                    nextTemp_[dstIdx] = currTemp_[cellIndex(oldLx, oldLy, oldLz)];
                } else {
                    const std::size_t cIdx = static_cast<std::size_t>(lx + lz * kGridX);
                    nextTemp_[dstIdx] = sampleAmbientTempC(
                        glm::vec3{static_cast<f32>(newOrigin.x + lx) + 0.5f, wy, wz},
                        colBiome[cIdx],
                        timeOfDay01,
                        sunElev,
                        colGround[cIdx],
                        false,
                        seasonTempOffsetC);
                }
            }
        }
    }

    currTemp_.swap(nextTemp_);
    origin_ = newOrigin;
    initialized_ = true;
}

void ThermoSystem::tickSolver(
    f32 timeOfDay01,
    f32 sunElev,
    const WindSample& localWind,
    const BiomeQueryFn& biomeFn,
    const HeightQueryFn& heightFn,
    const BlockQueryFn& blockFn,
    f32 seasonTempOffsetC) {
    // 1. Refresh voxel block cache & top-down outdoor sky-visibility mask
    std::vector<f32> colGround(static_cast<std::size_t>(kGridX * kGridZ), 0.0f);
    std::vector<BiomeId> colBiome(static_cast<std::size_t>(kGridX * kGridZ), BiomeId::Meadow);

    for (i32 lz = 0; lz < kGridZ; ++lz) {
        const i32 wz = origin_.z + lz;
        for (i32 lx = 0; lx < kGridX; ++lx) {
            const i32 wx = origin_.x + lx;
            const std::size_t cIdx = static_cast<std::size_t>(lx + lz * kGridX);
            colGround[cIdx] = heightFn ? heightFn(static_cast<f32>(wx) + 0.5f, static_cast<f32>(wz) + 0.5f) : 0.0f;
            colBiome[cIdx] = biomeFn ? biomeFn(static_cast<f32>(wx) + 0.5f, static_cast<f32>(wz) + 0.5f) : BiomeId::Meadow;

            bool skyOpen = true;
            for (i32 ly = kGridY - 1; ly >= 0; --ly) {
                const std::size_t idx = cellIndex(lx, ly, lz);
                const BlockId b = blockFn ? blockFn(wx, origin_.y + ly, wz) : BlockId::Air;
                blockCache_[idx] = b;
                if (isSolidBlock(b)) {
                    skyOpen = false;
                }
                outdoorMask_[idx] = skyOpen ? 1U : 0U;
            }
        }
    }

    // Wind advection vector components (downwind flow direction)
    const f32 windSpeed = localWind.localSpeedMs;
    const f32 flowX = localWind.globalFlowDirXZ.x;
    const f32 flowZ = localWind.globalFlowDirXZ.y;
    const i32 upwindStepX = (flowX >= 0.0f) ? -1 : 1;
    const i32 upwindStepZ = (flowZ >= 0.0f) ? -1 : 1;
    const f32 absFlowX = std::abs(flowX);
    const f32 absFlowZ = std::abs(flowZ);
    const f32 flowWeightNorm = std::max(absFlowX + absFlowZ, 1e-4f);
    const f32 wxFrac = absFlowX / flowWeightNorm;
    const f32 wzFrac = absFlowZ / flowWeightNorm;
    const f32 advectAlpha = std::clamp(windSpeed * 0.028f, 0.0f, 0.36f);
    const f32 outdoorRelax = std::clamp(0.018f + windSpeed * 0.007f, 0.018f, 0.14f);

    // 2. 3D Cellular Thermodynamics Update (Conduction + Buoyancy + Wind Advection + Cold Sinks)
    for (i32 ly = 0; ly < kGridY; ++ly) {
        const f32 wy = static_cast<f32>(origin_.y + ly) + 0.5f;
        for (i32 lz = 0; lz < kGridZ; ++lz) {
            const f32 wz = static_cast<f32>(origin_.z + lz) + 0.5f;
            for (i32 lx = 0; lx < kGridX; ++lx) {
                const std::size_t idx = cellIndex(lx, ly, lz);
                const std::size_t cIdx = static_cast<std::size_t>(lx + lz * kGridX);
                const f32 tCurr = currTemp_[idx];
                const ThermalMaterial mat = materialForBlock(blockCache_[idx]);

                // Boundary shell stays anchored to smooth macro ambient temperature
                if (lx == 0 || lx == kGridX - 1 ||
                    ly == 0 || ly == kGridY - 1 ||
                    lz == 0 || lz == kGridZ - 1) {
                    const f32 tAmb = sampleAmbientTempC(
                        glm::vec3{static_cast<f32>(origin_.x + lx) + 0.5f, wy, wz},
                        colBiome[cIdx],
                        timeOfDay01,
                        sunElev,
                        colGround[cIdx],
                        false,
                        seasonTempOffsetC);
                    nextTemp_[idx] = tCurr + (tAmb - tCurr) * 0.35f;
                    continue;
                }

                // 6-neighbor Fourier conduction
                f32 flux = 0.0f;
                const auto addNeighborFlux = [&](i32 nx, i32 ny, i32 nz) noexcept {
                    const std::size_t nIdx = cellIndex(nx, ny, nz);
                    const ThermalMaterial nMat = materialForBlock(blockCache_[nIdx]);
                    const f32 kPair = std::min(mat.conductivity, nMat.conductivity);
                    flux += (currTemp_[nIdx] - tCurr) * kPair;
                };

                addNeighborFlux(lx - 1, ly, lz);
                addNeighborFlux(lx + 1, ly, lz);
                addNeighborFlux(lx, ly - 1, lz);
                addNeighborFlux(lx, ly + 1, lz);
                addNeighborFlux(lx, ly, lz - 1);
                addNeighborFlux(lx, ly, lz + 1);

                // Thermal Buoyancy (Natural Convection: warm air rises +Y, strictly CFL-safe!)
                if (mat.isAir) {
                    const std::size_t belowIdx = cellIndex(lx, ly - 1, lz);
                    const std::size_t aboveIdx = cellIndex(lx, ly + 1, lz);
                    const ThermalMaterial belowMat = materialForBlock(blockCache_[belowIdx]);
                    const ThermalMaterial aboveMat = materialForBlock(blockCache_[aboveIdx]);

                    if (belowMat.isAir && currTemp_[belowIdx] > tCurr) {
                        flux += (currTemp_[belowIdx] - tCurr) * 0.22f;
                    }
                    if (aboveMat.isAir && tCurr > currTemp_[aboveIdx]) {
                        flux -= (tCurr - currTemp_[aboveIdx]) * 0.12f;
                    }
                }

                // Apply scaled thermal flux (divided by heatCapacity for solid thermal inertia)
                f32 tNew = tCurr + flux / mat.heatCapacity;

                // Wind Advection & Outdoor Atmospheric Mixing (Air cells only)
                if (mat.isAir) {
                    bool isWindExposed = (outdoorMask_[idx] != 0U);
                    // Also check upwind wall shelter (1..4 blocks) so open-top walled courtyards/chimneys block wind!
                    if (isWindExposed && advectAlpha > 1e-4f) {
                        for (i32 step = 1; step <= 4; ++step) {
                            const i32 ux = lx + static_cast<i32>(std::lround(-flowX * static_cast<f32>(step)));
                            const i32 uz = lz + static_cast<i32>(std::lround(-flowZ * static_cast<f32>(step)));
                            if (ux < 0 || ux >= kGridX || uz < 0 || uz >= kGridZ) {
                                break;
                            }
                            if (isSolidBlock(blockCache_[cellIndex(ux, ly, uz)])) {
                                isWindExposed = false;
                                break;
                            }
                        }
                    }

                    if (isWindExposed && advectAlpha > 1e-4f) {
                        const std::size_t upXIdx = cellIndex(lx + upwindStepX, ly, lz);
                        const std::size_t upZIdx = cellIndex(lx, ly, lz + upwindStepZ);
                        f32 upwindT = tCurr;
                        f32 wSum = 0.0f;
                        f32 tSum = 0.0f;
                        if (materialForBlock(blockCache_[upXIdx]).isAir) {
                            tSum += currTemp_[upXIdx] * wxFrac;
                            wSum += wxFrac;
                        }
                        if (materialForBlock(blockCache_[upZIdx]).isAir) {
                            tSum += currTemp_[upZIdx] * wzFrac;
                            wSum += wzFrac;
                        }
                        if (wSum > 1e-4f) {
                            upwindT = tSum / wSum;
                            tNew = tNew + (upwindT - tNew) * advectAlpha;
                        }
                    }

                    // Outdoor wind-exposed air relaxes toward ambient; enclosed/walled rooms retain warmth realistically (~24-38°C)
                    const f32 tAmb = sampleAmbientTempC(
                        glm::vec3{static_cast<f32>(origin_.x + lx) + 0.5f, wy, wz},
                        colBiome[cIdx],
                        timeOfDay01,
                        sunElev,
                        colGround[cIdx],
                        false,
                        seasonTempOffsetC);
                    const f32 relax = isWindExposed ? outdoorRelax : 0.0085f;
                    tNew = tNew + (tAmb - tNew) * relax;
                } else if (mat.isFixedSink) {
                    // Snow / Ice gently maintain cold sink temperature
                    tNew = tNew + (mat.fixedTempC - tNew) * 0.25f;
                }

                nextTemp_[idx] = std::clamp(tNew, -60.0f, 400.0f);
            }
        }
    }

    // 3. Apply active Heat Emitters (Voxel-averaged 1m^3 campfire core ~195°C -> ~110°C at +1m, ~45°C at 1m side, ~27°C at 2m)
    for (const HeatEmitter& em : emitters_) {
        const i32 lx = em.blockPos.x - origin_.x;
        const i32 ly = em.blockPos.y - origin_.y;
        const i32 lz = em.blockPos.z - origin_.z;
        if (lx < 1 || lx >= kGridX - 1 ||
            ly < 1 || ly >= kGridY - 1 ||
            lz < 1 || lz >= kGridZ - 1) {
            continue;
        }
        const std::size_t centerIdx = cellIndex(lx, ly, lz);
        nextTemp_[centerIdx] = nextTemp_[centerIdx] + (em.targetTempC - nextTemp_[centerIdx]) * em.strength;
        // Convective flame plume directly above (+1m -> ~80-130°C)
        const std::size_t aboveIdx = cellIndex(lx, ly + 1, lz);
        if (materialForBlock(blockCache_[aboveIdx]).isAir) {
            const f32 aboveTarget = std::min(120.0f, em.targetTempC * 0.65f);
            nextTemp_[aboveIdx] =
                nextTemp_[aboveIdx] + (aboveTarget - nextTemp_[aboveIdx]) * (em.strength * 0.45f);
        }
    }

    currTemp_.swap(nextTemp_);
}

void ThermoSystem::step(
    f32 dt,
    const glm::vec3& focusPos,
    f32 timeOfDay01,
    f32 sunElev,
    const WindSample& localWind,
    const BiomeQueryFn& biomeFn,
    const HeightQueryFn& heightFn,
    const BlockQueryFn& blockFn,
    f32 seasonTempOffsetC) {
    recenterGrid(focusPos, timeOfDay01, sunElev, biomeFn, heightFn, seasonTempOffsetC);

    tickAccumSec_ += std::clamp(dt, 0.0f, 0.25f);
    int stepsRun = 0;
    while (tickAccumSec_ >= kFixedTickSec && stepsRun < 2) {
        tickAccumSec_ -= kFixedTickSec;
        tickSolver(timeOfDay01, sunElev, localWind, biomeFn, heightFn, blockFn, seasonTempOffsetC);
        ++stepsRun;
    }
}

f32 ThermoSystem::sampleGridTempC(const glm::vec3& worldPos, f32 fallbackC) const noexcept {
    if (!initialized_) {
        return fallbackC;
    }
    const f32 fx = worldPos.x - static_cast<f32>(origin_.x) - 0.5f;
    const f32 fy = worldPos.y - static_cast<f32>(origin_.y) - 0.5f;
    const f32 fz = worldPos.z - static_cast<f32>(origin_.z) - 0.5f;

    if (fx < 0.0f || fy < 0.0f || fz < 0.0f ||
        fx >= static_cast<f32>(kGridX - 1) ||
        fy >= static_cast<f32>(kGridY - 1) ||
        fz >= static_cast<f32>(kGridZ - 1)) {
        return fallbackC;
    }

    const i32 x0 = static_cast<i32>(std::floor(fx));
    const i32 y0 = static_cast<i32>(std::floor(fy));
    const i32 z0 = static_cast<i32>(std::floor(fz));
    const f32 tx = fx - static_cast<f32>(x0);
    const f32 ty = fy - static_cast<f32>(y0);
    const f32 tz = fz - static_cast<f32>(z0);

    const auto at = [&](i32 x, i32 y, i32 z) noexcept { return currTemp_[cellIndex(x, y, z)]; };
    const f32 c000 = at(x0, y0, z0);
    const f32 c100 = at(x0 + 1, y0, z0);
    const f32 c010 = at(x0, y0 + 1, z0);
    const f32 c110 = at(x0 + 1, y0 + 1, z0);
    const f32 c001 = at(x0, y0, z0 + 1);
    const f32 c101 = at(x0 + 1, y0, z0 + 1);
    const f32 c011 = at(x0, y0 + 1, z0 + 1);
    const f32 c111 = at(x0 + 1, y0 + 1, z0 + 1);

    const f32 c00 = c000 + (c100 - c000) * tx;
    const f32 c10 = c010 + (c110 - c010) * tx;
    const f32 c01 = c001 + (c101 - c001) * tx;
    const f32 c11 = c011 + (c111 - c011) * tx;
    const f32 c0 = c00 + (c10 - c00) * ty;
    const f32 c1 = c01 + (c11 - c01) * ty;
    return c0 + (c1 - c0) * tz;
}

ThermoSample ThermoSystem::sampleAt(
    const glm::vec3& worldPos,
    BiomeId biome,
    f32 timeOfDay01,
    f32 sunElev,
    f32 groundY,
    bool hasWater,
    f32 localWindSpeedMs,
    f32 seasonTempOffsetC) const noexcept {
    ThermoSample out{};
    out.ambientTempC = sampleAmbientTempC(worldPos, biome, timeOfDay01, sunElev, groundY, hasWater, seasonTempOffsetC);
    out.airTempC = sampleGridTempC(worldPos, out.ambientTempC);
    out.heatDeltaC = out.airTempC - out.ambientTempC;
    out.feelsLikeC = computeFeelsLikeC(out.airTempC, localWindSpeedMs);
    out.comfortLabel = comfortLabelForTemp(out.feelsLikeC);
    return out;
}

} // namespace voxel
