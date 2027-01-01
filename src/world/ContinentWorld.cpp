#include "world/ContinentWorld.hpp"

#include "world/ErosionGrid.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace voxel {

namespace {

[[nodiscard]] inline f32 clamp01(f32 v) noexcept {
    return std::clamp(v, 0.0f, 1.0f);
}

[[nodiscard]] inline f32 applyCleanMesaStep(f32 h, f32 stepM) noexcept {
    const f32 s = h / stepM;
    const f32 fl = std::floor(s);
    const f32 fr = s - fl;
    return (fl + erosionSmoothstep(0.62f, 0.94f, fr)) * stepM;
}

} // namespace

ContinentWorld::ContinentWorld(i32 worldSeed, f32 seaLevelY)
    : worldSeed_(worldSeed), seaLevelY_(seaLevelY) {}

ContinentCellKey ContinentWorld::worldToContinentCell(f32 wx, f32 wz) noexcept {
    const i32 cx = static_cast<i32>(std::floor((wx + 0.5f * kContinentCoreM) / kContinentCoreM));
    const i32 cz = static_cast<i32>(std::floor((wz + 0.5f * kContinentCoreM) / kContinentCoreM));
    return ContinentCellKey{cx, cz};
}

glm::vec2 ContinentWorld::continentOriginWorld(i32 cx, i32 cz) noexcept {
    const f32 centerX = static_cast<f32>(cx) * kContinentCoreM;
    const f32 centerZ = static_cast<f32>(cz) * kContinentCoreM;
    return glm::vec2{centerX - 0.5f * kContinentSizeM, centerZ - 0.5f * kContinentSizeM};
}

std::shared_ptr<const SimulatedContinent> ContinentWorld::ensureSpawnContinent(
    const SimulatedContinent::ProgressFn& progress) const {
    return getContinent(0, 0, progress);
}

std::shared_ptr<const SimulatedContinent> ContinentWorld::getContinent(
    i32 cx,
    i32 cz,
    const SimulatedContinent::ProgressFn& progress) const {
    const ContinentCellKey key{cx, cz};
    {
        std::unique_lock lock(cacheMutex_);
        while (true) {
            if (const auto it = cache_.find(key); it != cache_.end()) {
                it->second.lastUsed = ++accessCounter_;
                return it->second.continent;
            }
            if (!inFlight_.contains(key)) {
                inFlight_.insert(key);
                break;
            }
            buildCv_.wait(lock);
        }
    }

    const glm::vec2 origin = continentOriginWorld(cx, cz);
    ContinentBuildConfig cfg{};
    cfg.worldSeed = static_cast<u32>(worldSeed_);
    cfg.seed = erosionHashU32(cx, cz, cfg.worldSeed ^ 0x5A17C0DEU);
    cfg.cellX = cx;
    cfg.cellZ = cz;
    cfg.originWorldX = origin.x;
    cfg.originWorldZ = origin.y;
    cfg.gridN = kContinentGridN;
    cfg.padCells = kContinentPadCells;
    cfg.cellBlocks = kContinentCellM;
    cfg.seaLevelY = seaLevelY_;
    cfg.isSpawnContinent = (cx == 0 && cz == 0);

    std::shared_ptr<const SimulatedContinent> built = SimulatedContinent::build(cfg, progress);
    {
        std::scoped_lock lock(cacheMutex_);
        inFlight_.erase(key);
        if (cache_.size() >= kMaxCachedContinents) {
            auto oldest = cache_.begin();
            for (auto it = cache_.begin(); it != cache_.end(); ++it) {
                if (it->second.lastUsed < oldest->second.lastUsed) {
                    oldest = it;
                }
            }
            cache_.erase(oldest);
        }
        cache_[key] = CacheEntry{built, ++accessCounter_};
    }
    buildCv_.notify_all();
    return built;
}

ContinentColumnSample ContinentWorld::sampleColumn(
    f32 wx,
    f32 wz,
    bool includeGullyDetail) const {
    ContinentColumnSample out{};
    const u32 wSeed = static_cast<u32>(worldSeed_);
    const ContinentCellKey cell = worldToContinentCell(wx, wz);
    const auto cont = getContinent(cell.cx, cell.cz);
    const f32 sea = cont->seaLevelY();
    const f32 oceanSurfY = cont->oceanSurfaceY();
    const f32 lx = wx - cont->originWorldX();
    const f32 lz = wz - cont->originWorldZ();

    // Primary overlapping tile ground & hydrology sample
    DoubleGroundSample dg = cont->groundAtLocal(lx, lz);
    f32 coastSigned = cont->sampleCoastSignedLocal(lx, lz);

    // Seamless C1 Cross-Tile Blend within `kSeamBlendM` of any 16.384 km core border:
    // Adjacent tiles simulated this exact point inside their 4.096 km overlap apron, so blending
    // welds connected continents across tile boundaries with ZERO cliff seams and ZERO forced oceans!
    const f32 coreCenterX = static_cast<f32>(cell.cx) * kContinentCoreM;
    const f32 coreCenterZ = static_cast<f32>(cell.cz) * kContinentCoreM;
    const f32 relX = wx - coreCenterX; // [-8192 .. +8192]
    const f32 relZ = wz - coreCenterZ;
    const f32 halfCore = 0.5f * kContinentCoreM;
    const f32 distEdgeX = halfCore - std::abs(relX);
    const f32 distEdgeZ = halfCore - std::abs(relZ);
    const f32 blendX = (distEdgeX < kSeamBlendM)
        ? (0.5f * (1.0f - erosionSmoothstep(0.0f, kSeamBlendM, distEdgeX)))
        : 0.0f;
    const f32 blendZ = (distEdgeZ < kSeamBlendM)
        ? (0.5f * (1.0f - erosionSmoothstep(0.0f, kSeamBlendM, distEdgeZ)))
        : 0.0f;

    if (blendX > 0.001f || blendZ > 0.001f) {
        const i32 nx = cell.cx + ((relX >= 0.0f) ? 1 : -1);
        const i32 nz = cell.cz + ((relZ >= 0.0f) ? 1 : -1);
        f32 gBlended = dg.ground;
        f32 bBlended = dg.bed;
        f32 cBlended = coastSigned;
        if (blendX > 0.001f) {
            const auto nContX = getContinent(nx, cell.cz);
            const f32 nlx = wx - nContX->originWorldX();
            const f32 nlz = wz - nContX->originWorldZ();
            const DoubleGroundSample dgx = nContX->groundAtLocal(nlx, nlz);
            gBlended = gBlended + (dgx.ground - gBlended) * blendX;
            bBlended = bBlended + (dgx.bed - bBlended) * blendX;
            cBlended = cBlended + (nContX->sampleCoastSignedLocal(nlx, nlz) - cBlended) * blendX;
        }
        if (blendZ > 0.001f) {
            const auto nContZ = getContinent(cell.cx, nz);
            const f32 nlx = wx - nContZ->originWorldX();
            const f32 nlz = wz - nContZ->originWorldZ();
            const DoubleGroundSample dgz = nContZ->groundAtLocal(nlx, nlz);
            gBlended = gBlended + (dgz.ground - gBlended) * blendZ;
            bBlended = bBlended + (dgz.bed - bBlended) * blendZ;
            cBlended = cBlended + (nContZ->sampleCoastSignedLocal(nlx, nlz) - cBlended) * blendZ;
        }
        dg.ground = gBlended;
        dg.bed = bBlended;
        coastSigned = cBlended;
    }

    // Continuous world-space planetary geology & coherent climate belts
    const PlanetaryClimateSample pc = samplePlanetaryField(wx, wz, wSeed);
    out.hardness = pc.hardness;
    out.volcanic = 0.0f;
    out.glaciation = pc.glaciation;
    out.coastSignedM = coastSigned;
    out.contProxy = std::clamp(pc.plateCont * 1.15f, -0.85f, 0.85f);

    // Check lake & river proximity BEFORE fine detail (detail fades cleanly near water!)
    const f32 lakeLvl = cont->sampleLakeSurfaceLocal(lx, lz);
    const bool nearLake = std::isfinite(dg.shore) || std::isfinite(lakeLvl);
    const std::optional<RiverHit> rHit = cont->nearestRiverLocal(lx, lz);

    f32 detailFade = 1.0f;
    if (nearLake) {
        detailFade *= erosionSmoothstep(0.0f, 2.5f, dg.ground - (std::isfinite(lakeLvl) ? lakeLvl : sea));
    }
    if (rHit.has_value()) {
        const f32 edge = 0.5f * rHit->width + rHit->bank;
        detailFade *= erosionSmoothstep(edge, edge + SimulatedContinent::kRiverFadeMeters, rHit->dist);
    }
    detailFade *= erosionSmoothstep(2.0f, 28.0f, coastSigned);

    // 1. Base continuous continent height + fine micro-roughness + 8m dendritic gully detail
    f32 h = dg.ground;
    if (detailFade > 0.005f) {
        const f32 elevAboveSea = std::max(0.0f, h - sea);
        const f32 roughAmp = (0.42f + 0.020f * std::min(elevAboveSea, 180.0f)) * (0.65f + 0.50f * pc.hardness);
        const f32 microN =
            erosionFbm2D(wx * 0.026f, wz * 0.026f, 3, wSeed ^ 0x9991U) * roughAmp +
            erosionFbm2D(wx * 0.090f, wz * 0.090f, 2, wSeed ^ 0x9992U) * (roughAmp * 0.24f);
        h += microN * detailFade;

        if (includeGullyDetail && elevAboveSea > 14.0f) {
            const f32 gullyDelta = gullyCache_.sampleGullyDelta(*cont, lx, lz);
            const f32 gullyWeight = detailFade * erosionSmoothstep(14.0f, 44.0f, elevAboveSea);
            h += gullyDelta * gullyWeight;
        }

        // Natural arid landform shaping (ONLY inside genuine hot/dry Desert & Badlands climate zones —
        // ZERO wormy Karst walls!)
        const f32 aridMask = erosionSmoothstep(0.58f, 0.70f, pc.rawTemp01) *
                             (1.0f - erosionSmoothstep(0.22f, 0.36f, pc.rawMoist01));
        if (aridMask > 0.02f) {
            const f32 duneW = aridMask * (1.0f - erosionSmoothstep(20.0f, 40.0f, elevAboveSea));
            const f32 canyonW = aridMask * erosionSmoothstep(22.0f, 42.0f, elevAboveSea);
            out.duneWeight = duneW;
            out.canyonWeight = canyonW;
            if (duneW > 0.02f) {
                const f32 u = wx * 0.044f + wz * 0.024f +
                              erosionFbm2D(wx * 0.011f, wz * 0.011f, 2, wSeed ^ 0xD00EU) * 2.1f;
                const f32 duneWave = std::pow(0.5f + 0.5f * std::sin(u), 1.45f);
                h += (duneWave * 6.5f - 2.0f) * duneW * detailFade;
            }
            if (canyonW > 0.02f) {
                const f32 terraced = applyCleanMesaStep(h, 9.0f);
                h = h + (terraced - h) * (canyonW * detailFade * 0.80f);
            }
        }
    }

    out.macroGroundY = h;
    f32 finalH = h;

    // 2. Water Resolution: Ocean -> Priority-Flood Spill Lakes -> Monotonic Meandering Rivers!
    WaterForceSample ws{};
    ws.waterSurfaceY = oceanSurfY;
    ws.carvedBedY = finalH;

    // 2a. Open Ocean & Coastal Shelf (matches voxel slab threshold sea + 0.10 so dry sand slabs never misclassify as Ocean/Mud!)
    const bool isSeaWater = (dg.ground < sea + 0.10f && coastSigned < 48.0f && !std::isfinite(lakeLvl));
    if (isSeaWater) {
        finalH = std::min(finalH, dg.bed);
        ws.hasWater = true;
        ws.waterSurfaceY = oceanSurfY;
        ws.carvedBedY = finalH;
        ws.depth = std::max(0.15f, oceanSurfY - finalH);
        ws.poolType = WaterPoolType::SaltWater;
        ws.riparianFactor = erosionSmoothstep(-48.0f, 0.0f, coastSigned);
        out.macroGroundY = dg.bed;
    }

    // 2b. Priority-Flood Spill-Level Inland & Glacial Lakes (Double-Surface Shore -> ZERO spills!)
    if (!ws.hasWater && std::isfinite(lakeLvl)) {
        const f32 shoreCheck = std::isfinite(dg.shore) ? dg.shore : dg.ground;
        if (shoreCheck < lakeLvl - 0.05f) {
            finalH = std::min(dg.bed, lakeLvl - 0.35f);
            ws.hasWater = true;
            ws.isInlandLake = true;
            ws.isPerchedLake = (lakeLvl > sea + 16.0f);
            ws.waterSurfaceY = lakeLvl;
            ws.carvedBedY = finalH;
            ws.depth = std::max(0.35f, lakeLvl - finalH);
            ws.bankBlend = 1.0f;
            ws.riparianFactor = 1.0f;
            ws.poolType = WaterPoolType::FreshWater;
        } else {
            const f32 distAbove = shoreCheck - lakeLvl;
            ws.riparianFactor = std::max(ws.riparianFactor, 1.0f - erosionSmoothstep(0.0f, 4.5f, distAbove));
        }
    }

    // 2c. Monotonic Meandering Rivers (`carveRiver` rule: ONLY cuts downward — NEVER raises levees!)
    if (rHit.has_value()) {
        const f32 halfW = 0.5f * rHit->width;
        const f32 outerEdge = halfW + rHit->bank;
        if (rHit->dist < outerEdge) {
            const f32 rSurf = std::max(rHit->surfaceY, oceanSurfY);
            if (rHit->dist <= halfW) {
                const f32 u = rHit->dist / std::max(0.5f, halfW);
                const f32 profile = std::max(0.0f, 1.0f - u * u);
                const f32 targetBed = rSurf - std::max(0.45f, rHit->depth * (0.28f + 0.72f * profile));
                finalH = std::min(finalH, targetBed);
                const f32 dNow = rSurf - finalH;
                if (dNow > 0.12f) {
                    const bool replaceWithRiver = !ws.hasWater ||
                        (ws.poolType == WaterPoolType::FreshWater && rSurf >= ws.waterSurfaceY - 0.35f);
                    if (replaceWithRiver) {
                        // Smoothly slope the river surface down into an existing lower lake/swamp across the channel edge
                        // instead of creating a hard 1-block vertical step where a river meets a lake!
                        f32 effSurf = rSurf;
                        f32 chuteFoam = 0.0f;
                        if (ws.hasWater && ws.isInlandLake && rSurf > ws.waterSurfaceY + 0.05f) {
                            const f32 edgeRamp = erosionSmoothstep(0.18f, 1.0f, u);
                            effSurf = rSurf + (ws.waterSurfaceY - rSurf) * edgeRamp;
                            chuteFoam = std::clamp((rSurf - ws.waterSurfaceY) * 0.25f * (1.0f - std::abs(edgeRamp - 0.5f) * 2.0f), 0.0f, 0.45f);
                        }
                        const f32 effDepth = std::max(0.15f, effSurf - finalH);
                        ws.hasWater = true;
                        ws.isRiver = true;
                        ws.isStream = (rHit->width < 7.0f);
                        ws.waterSurfaceY = effSurf;
                        ws.carvedBedY = finalH;
                        ws.depth = effDepth;
                        ws.bankBlend = 1.0f;
                        ws.riparianFactor = 1.0f;
                        ws.channelWidth = rHit->width;
                        ws.poolType = (coastSigned < 12.0f && effSurf <= oceanSurfY + 0.15f)
                            ? WaterPoolType::SaltWater
                            : WaterPoolType::FreshWater;

                        const f32 speedMs = std::clamp(
                            0.45f + std::sqrt(std::max(0.0005f, rHit->slope)) * 18.0f * std::pow(effDepth, 0.35f),
                            0.35f,
                            5.5f);
                        ws.flowVelocity = glm::vec3{rHit->flowDirXZ.x * speedMs, 0.0f, rHit->flowDirXZ.y * speedMs};
                        ws.dischargeQ = std::max(0.5f, rHit->flowKm2 * 6.5f);
                        ws.hydraulicPowerKw = ws.dischargeQ * speedMs * speedMs * 0.45f;
                        ws.foam = std::clamp((rHit->slope - 0.025f) * 14.0f + (1.0f - profile) * 0.18f + chuteFoam, 0.0f, 0.90f);
                        ws.isWaterfall = (rHit->slope > 0.18f);
                        ws.isPlungePool = (rHit->slope > 0.12f && effDepth > 1.4f);
                    }
                }
            } else {
                const f32 bT = (rHit->dist - halfW) / std::max(0.5f, rHit->bank);
                const f32 sT = bT * bT * (3.0f - 2.0f * bT);
                const f32 bankTarget = rSurf + 0.45f + (finalH - (rSurf + 0.45f)) * sT;
                if (finalH > bankTarget) {
                    const f32 cutAmt = finalH - bankTarget;
                    finalH = bankTarget;
                    ws.gorgeWallFactor = std::max(ws.gorgeWallFactor, erosionSmoothstep(4.5f, 22.0f, cutAmt) * (1.0f - sT));
                }
                ws.bankBlend = std::max(ws.bankBlend, 1.0f - sT);
                ws.riparianFactor = std::max(ws.riparianFactor, 1.0f - sT);
                ws.pointBarFactor = (rHit->width > 10.0f) ? ((1.0f - sT) * (1.0f - ws.gorgeWallFactor) * 0.65f) : 0.0f;
                ws.channelWidth = rHit->width;
            }
        }
    }

    // 3. Coherent World-Space Climate + Vertical Mountain Zonation Biome Classifier
    //    (Zero straight Voronoi borders, zero hot-desert-next-to-glacier, smooth natural ecotones!)
    const f32 elevAboveSea = std::max(0.0f, finalH - sea);
    const f32 lapseTemp = clamp01(pc.rawTemp01 - std::max(0.0f, elevAboveSea - 24.0f) * 0.0028f);
    const f32 ripMoist = clamp01(pc.rawMoist01 + ws.riparianFactor * 0.24f - elevAboveSea * 0.0004f);
    const f32 gladeN = erosionFbm2D(wx * 0.0042f, wz * 0.0042f, 2, wSeed ^ 0xF023U);
    const f32 forestBase = clamp01((0.52f * ripMoist + 0.48f * (gladeN * 0.5f + 0.5f)) *
                                   (1.0f - erosionSmoothstep(105.0f, 175.0f, elevAboveSea)));

    out.temp01 = lapseTemp;
    out.moist01 = ripMoist;
    out.forest01 = forestBase;
    out.weirdness = pc.weirdness;
    out.finalGroundY = finalH;
    ws.carvedBedY = finalH;
    out.water = ws;

    // Gentle organic ecotone border wobble (~50-80m coves so biome boundaries never look ruler-straight)
    const f32 bWobbleA = erosionFbm2D(wx * 0.014f, wz * 0.014f, 2, wSeed ^ 0xB10E1U) * 0.038f;
    const f32 bWobbleB = erosionFbm2D(wx * 0.014f + 51.2f, wz * 0.014f - 33.8f, 2, wSeed ^ 0xB10E2U) * 0.038f;
    const f32 tB = clamp01(lapseTemp + bWobbleA);
    const f32 mB = clamp01(ripMoist + bWobbleB);
    const f32 fB = clamp01(forestBase + bWobbleB * 1.1f);
    const f32 wB = pc.weirdness + bWobbleA * 1.4f;
    const f32 snowElev = elevAboveSea + bWobbleA * 260.0f;

    const bool isInlandSwamp = (coastSigned > 42.0f && elevAboveSea <= 10.5f && mB > 0.67f && tB > 0.34f);
    // Realistic latitude/climate-dependent snowline: cold zones snow at ~128m, hot arid peaks stay rock up to ~250m!
    const f32 climateSnowLine = 128.0f + std::max(0.0f, pc.rawTemp01 - 0.35f) * 280.0f;

    if (ws.hasWater && ws.poolType == WaterPoolType::SaltWater) {
        out.primaryBiome = (ws.depth > 28.0f || coastSigned < -220.0f) ? BiomeId::DeepOcean : BiomeId::Ocean;
    } else if (ws.hasWater && ws.isInlandLake) {
        out.primaryBiome = isInlandSwamp ? BiomeId::Swamp : BiomeId::Lake;
    } else if (snowElev >= climateSnowLine || (snowElev >= 112.0f && tB < 0.24f)) {
        out.primaryBiome = BiomeId::SnowPeaks;
    } else if (snowElev >= climateSnowLine - 58.0f && tB < 0.42f) {
        out.primaryBiome = BiomeId::AlpineTundra;
    } else if (!ws.hasWater && coastSigned < 52.0f && elevAboveSea > 7.0f &&
               (tB < 0.38f || wB > 0.24f)) {
        out.primaryBiome = BiomeId::RockyCoast;
    } else if (!ws.hasWater && coastSigned < 46.0f && elevAboveSea <= 2.8f) {
        out.primaryBiome = BiomeId::Beach;
    } else if (tB > 0.60f && mB < 0.33f) {
        out.primaryBiome = (elevAboveSea > 24.0f) ? BiomeId::Badlands : BiomeId::Desert;
    } else if (isInlandSwamp) {
        out.primaryBiome = BiomeId::Swamp;
        out.peatWeight = erosionSmoothstep(0.64f, 0.78f, mB);
    } else if (tB > 0.56f && mB < 0.45f) {
        out.primaryBiome = BiomeId::Savanna;
    } else if (elevAboveSea >= 46.0f && elevAboveSea < 108.0f && mB < 0.48f && fB < 0.48f) {
        out.primaryBiome = BiomeId::HighlandMoor;
    } else if (tB < 0.34f || elevAboveSea >= 74.0f) {
        out.primaryBiome = BiomeId::Taiga;
    } else if (mB > 0.60f && fB > 0.38f) {
        out.primaryBiome = BiomeId::RedwoodForest;
    } else if (wB < -0.18f && tB < 0.56f && mB > 0.36f && fB > 0.34f) {
        out.primaryBiome = BiomeId::AutumnForest;
    } else if (wB > 0.20f && tB >= 0.35f && tB <= 0.64f && mB >= 0.40f && elevAboveSea < 62.0f) {
        out.primaryBiome = BiomeId::FlowerValley;
    } else if (fB > 0.46f) {
        out.primaryBiome = BiomeId::TemperateForest;
    } else {
        out.primaryBiome = BiomeId::Meadow;
    }

    return out;
}

f32 ContinentWorld::sampleFastMacroHeight(f32 wx, f32 wz) const {
    const ContinentCellKey cell = worldToContinentCell(wx, wz);
    const auto cont = getContinent(cell.cx, cell.cz);
    f32 g = cont->groundAtLocal(wx - cont->originWorldX(), wz - cont->originWorldZ()).ground;

    const f32 relX = wx - static_cast<f32>(cell.cx) * kContinentCoreM;
    const f32 relZ = wz - static_cast<f32>(cell.cz) * kContinentCoreM;
    const f32 halfCore = 0.5f * kContinentCoreM;
    const f32 distEdgeX = halfCore - std::abs(relX);
    const f32 distEdgeZ = halfCore - std::abs(relZ);
    if (distEdgeX < kSeamBlendM) {
        const f32 bx = 0.5f * (1.0f - erosionSmoothstep(0.0f, kSeamBlendM, distEdgeX));
        const i32 nx = cell.cx + ((relX >= 0.0f) ? 1 : -1);
        const auto nc = getContinent(nx, cell.cz);
        g += (nc->groundAtLocal(wx - nc->originWorldX(), wz - nc->originWorldZ()).ground - g) * bx;
    }
    if (distEdgeZ < kSeamBlendM) {
        const f32 bz = 0.5f * (1.0f - erosionSmoothstep(0.0f, kSeamBlendM, distEdgeZ));
        const i32 nz = cell.cz + ((relZ >= 0.0f) ? 1 : -1);
        const auto nc = getContinent(cell.cx, nz);
        g += (nc->groundAtLocal(wx - nc->originWorldX(), wz - nc->originWorldZ()).ground - g) * bz;
    }
    return g;
}

} // namespace voxel
