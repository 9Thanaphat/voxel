#include "world/ContinentWorld.hpp"

#include "world/BiomeClassifier.hpp"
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
    f32 lakeDist = cont->sampleLakeDistLocal(lx, lz);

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
        f32 lBlended = lakeDist;
        if (blendX > 0.001f) {
            const auto nContX = getContinent(nx, cell.cz);
            const f32 nlx = wx - nContX->originWorldX();
            const f32 nlz = wz - nContX->originWorldZ();
            const DoubleGroundSample dgx = nContX->groundAtLocal(nlx, nlz);
            gBlended = gBlended + (dgx.ground - gBlended) * blendX;
            bBlended = bBlended + (dgx.bed - bBlended) * blendX;
            cBlended = cBlended + (nContX->sampleCoastSignedLocal(nlx, nlz) - cBlended) * blendX;
            lBlended = lBlended + (nContX->sampleLakeDistLocal(nlx, nlz) - lBlended) * blendX;
        }
        if (blendZ > 0.001f) {
            const auto nContZ = getContinent(cell.cx, nz);
            const f32 nlx = wx - nContZ->originWorldX();
            const f32 nlz = wz - nContZ->originWorldZ();
            const DoubleGroundSample dgz = nContZ->groundAtLocal(nlx, nlz);
            gBlended = gBlended + (dgz.ground - gBlended) * blendZ;
            bBlended = bBlended + (dgz.bed - bBlended) * blendZ;
            cBlended = cBlended + (nContZ->sampleCoastSignedLocal(nlx, nlz) - cBlended) * blendZ;
            lBlended = lBlended + (nContZ->sampleLakeDistLocal(nlx, nlz) - lBlended) * blendZ;
        }
        dg.ground = gBlended;
        dg.bed = bBlended;
        coastSigned = cBlended;
        lakeDist = lBlended;
    }

    // Continuous world-space planetary geology & coherent climate belts
    const PlanetaryClimateSample pc = samplePlanetaryField(wx, wz, wSeed);
    out.hardness = pc.hardness;
    out.glaciation = pc.glaciation;
    out.coastSignedM = coastSigned;
    out.contProxy = std::clamp(pc.plateCont * 1.15f, -0.85f, 0.85f);

    // World-space geological provinces (seam-free across continents, safely suppressed near spawn):
    // 1) Tectonic Stratovolcanoes & Calderas (Choice 1A — NEVER flat blobs stamped on meadows!)
    const VolcanicProvinceSample volcProv = evaluateVolcanicProvince(wx, wz, coastSigned, wSeed);
    out.volcanicWeight = volcProv.coreIntensity01;
    out.volcanic = volcProv.coreIntensity01;
    out.geothermal01 = volcProv.geothermal01;
    out.scorchFactor01 = volcProv.scorchFactor01;

    // 2) Multi-scale domain-warped Karst Limestone Basins & Coastal Chalk Cliffs (ZERO straight edges!)
    const f32 geoWarpX = erosionFbm2D(wx / 290.0f + 7.1f, wz / 290.0f - 14.3f, 2, wSeed ^ 0x9E011U) * 110.0f +
                         erosionFbm2D(wx / 68.0f  - 5.4f, wz / 68.0f  + 19.2f, 2, wSeed ^ 0x9E012U) * 28.0f;
    const f32 geoWarpZ = erosionFbm2D(wx / 290.0f - 21.8f, wz / 290.0f + 8.7f, 2, wSeed ^ 0x9E013U) * 110.0f +
                         erosionFbm2D(wx / 68.0f  + 15.6f, wz / 68.0f  - 11.9f, 2, wSeed ^ 0x9E014U) * 28.0f;
    const f32 gwx = wx + geoWarpX;
    const f32 gwz = wz + geoWarpZ;
    const f32 awayFromSpawn = erosionSmoothstep(900.0f, 2200.0f, std::hypot(wx, wz));
    const f32 karstField = erosionFbm2D(gwx / 4200.0f - 31.4f, gwz / 4200.0f + 9.3f, 3, wSeed ^ 0xCA2571U);
    const f32 chalkField = erosionFbm2D(gwx / 3800.0f + 5.9f,  gwz / 3800.0f + 41.2f, 2, wSeed ^ 0xC4A1C1U);
    out.karstWeight = awayFromSpawn * erosionSmoothstep(0.20f, 0.38f, karstField) *
                      erosionSmoothstep(0.46f, 0.58f, pc.rawTemp01) * erosionSmoothstep(0.46f, 0.60f, pc.rawMoist01);
    out.chalkWeight = erosionSmoothstep(0.14f, 0.34f, chalkField) *
                      (1.0f - erosionSmoothstep(42.0f, 92.0f, coastSigned)) *
                      erosionSmoothstep(-8.0f, 12.0f, coastSigned) *
                      erosionSmoothstep(0.24f, 0.34f, pc.rawTemp01) * (1.0f - erosionSmoothstep(0.62f, 0.74f, pc.rawTemp01));

    // Check lake & river proximity BEFORE fine detail (smooth Euclidean lakeDist + organic wobble -> ZERO 128m grid boxes!)
    const f32 lakeLvl = cont->sampleLakeSurfaceLocal(lx, lz);
    const f32 lakeZoneW = cont->sampleLakeZoneLocal(lx, lz);
    const f32 lakeWobble = erosionFbm2D(wx * 0.016f + 9.4f, wz * 0.016f - 17.2f, 2, wSeed ^ 0x1A6E01U) * 24.0f;
    // Strictly decays to 0.0 before the 128m lakeLvl support boundary (C1-smooth, ZERO square edges!)
    const f32 lakeProx = (1.0f - erosionSmoothstep(16.0f, 92.0f, lakeDist + lakeWobble)) *
                         erosionSmoothstep(0.0f, 0.28f, lakeZoneW);
    const std::optional<RiverHit> rHit = cont->nearestRiverLocal(lx, lz);

    f32 detailFade = 1.0f;
    if (std::isfinite(lakeLvl) && lakeProx > 0.001f) {
        const f32 lakeHeightFade = erosionSmoothstep(0.0f, 2.5f, dg.ground - lakeLvl);
        detailFade *= 1.0f - (1.0f - lakeHeightFade) * lakeProx;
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

        // High-altitude Alpine Arêtes, Pyramid Horns & Serrated Rock Ridges (consistent across Voxels & LOD!)
        const f32 alpineW = detailFade * erosionSmoothstep(72.0f, 165.0f, elevAboveSea) * (1.0f - aridMask * 0.75f);
        if (alpineW > 0.005f) {
            const f32 warpX = erosionFbm2D(wx * 0.0036f, wz * 0.0036f, 2, wSeed ^ 0xA19E01U) * 56.0f;
            const f32 warpZ = erosionFbm2D(wx * 0.0036f + 17.3f, wz * 0.0036f - 29.1f, 2, wSeed ^ 0xA19E02U) * 56.0f;
            const f32 rMajor = erosionRidged2D((wx + warpX) * 0.0046f, (wz + warpZ) * 0.0046f, 4, wSeed ^ 0xA19E03U);
            const f32 rSpire = erosionRidged2D(
                (wx - warpZ * 0.45f) * 0.0112f + 7.1f,
                (wz + warpX * 0.45f) * 0.0112f - 4.3f,
                3,
                wSeed ^ 0xA19E04U);
            const f32 rCrag = erosionRidged2D(wx * 0.027f + 11.4f, wz * 0.027f - 19.7f, 2, wSeed ^ 0xA19E05U);

            const f32 majorPeak = std::pow(rMajor, 1.75f) * 56.0f - 17.0f;
            const f32 spireCrag = (std::pow(rSpire, 1.85f) * 24.0f - 6.5f) * (0.45f + 0.55f * rMajor);
            const f32 microCrag = (rCrag - 0.44f) * 8.0f;
            const f32 hardBoost = 0.72f + 0.48f * pc.hardness;
            h += (majorPeak + spireCrag + microCrag) * alpineW * hardBoost;
        }

        if (aridMask > 0.02f) {
            const f32 duneW = aridMask * (1.0f - erosionSmoothstep(20.0f, 40.0f, elevAboveSea));
            const f32 canyonW = aridMask * erosionSmoothstep(22.0f, 42.0f, elevAboveSea);
            // Mirror-flat evaporite Salt Flats (Salar de Uyuni) inside warm dry basins!
            const f32 saltPanW = aridMask * erosionSmoothstep(0.16f, 0.34f, pc.weirdness) *
                                 (1.0f - erosionSmoothstep(12.0f, 26.0f, elevAboveSea));
            out.duneWeight = duneW * (1.0f - saltPanW);
            out.canyonWeight = canyonW;
            if (saltPanW > 0.02f) {
                const f32 panTarget = sea + 3.0f;
                h = h + (panTarget - h) * (saltPanW * detailFade * 0.90f);
            }
            if (out.duneWeight > 0.02f) {
                const f32 u = wx * 0.044f + wz * 0.024f +
                              erosionFbm2D(wx * 0.011f, wz * 0.011f, 2, wSeed ^ 0xD00EU) * 2.1f;
                const f32 duneWave = std::pow(0.5f + 0.5f * std::sin(u), 1.45f);
                h += (duneWave * 6.5f - 2.0f) * out.duneWeight * detailFade;
            }
            if (canyonW > 0.02f) {
                const f32 terraced = applyCleanMesaStep(h, 9.0f);
                h = h + (terraced - h) * (canyonW * detailFade * 0.80f);
            }
        }

        // Guilin / Ha Long Bay Limestone Karst Towers (steep rounded spires rising out of humid valleys!)
        if (out.karstWeight > 0.05f && elevAboveSea > 8.0f) {
            const f32 kR = erosionRidged2D(wx * 0.014f + 4.3f, wz * 0.014f - 8.1f, 3, wSeed ^ 0xCA2572U);
            const f32 tower = std::pow(std::max(0.0f, kR - 0.25f) / 0.75f, 2.0f) * 38.0f;
            h += tower * out.karstWeight * detailFade;
        }

        // White Cliffs of Dover: raised flat coastal chalk downs plunging down to the sea!
        if (out.chalkWeight > 0.15f && coastSigned > 4.0f && coastSigned < 78.0f) {
            const f32 cliffLift = erosionSmoothstep(4.0f, 18.0f, coastSigned) *
                                  (1.0f - erosionSmoothstep(48.0f, 78.0f, coastSigned)) * 18.0f;
            h += cliffLift * out.chalkWeight;
        }

        // Physically-Coupled Stratovolcano Cone, Caldera Bowl & Basalt Lava Ridges (Choice 1A!)
        if (volcProv.heightDeltaM > 0.05f || volcProv.coreIntensity01 > 0.05f) {
            const f32 vCrag = erosionRidged2D(wx * 0.014f - 12.0f, wz * 0.014f + 7.5f, 3, wSeed ^ 0x501CA2U);
            const f32 basaltCrags = (std::pow(vCrag, 1.65f) * 14.0f - 3.5f) * volcProv.coreIntensity01;
            h += (volcProv.heightDeltaM + basaltCrags) * detailFade;
        }
    }

    out.macroGroundY = h;
    f32 finalH = h;

    // 2. Water Resolution: Ocean -> Priority-Flood Spill Lakes -> Monotonic Meandering Rivers!
    WaterForceSample ws{};
    ws.waterSurfaceY = oceanSurfY;
    ws.carvedBedY = finalH;

    // 2a. Open Ocean & Coastal Shelf (matches voxel slab threshold sea + 0.10 so dry sand slabs never misclassify as Ocean/Mud!)
    const bool hasInlandLakeLvl = std::isfinite(lakeLvl) && (lakeLvl > sea + 0.25f);
    const bool isSeaWater = (dg.ground < sea + 0.10f && coastSigned < 48.0f && !hasInlandLakeLvl);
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
            const f32 heightFade = 1.0f - erosionSmoothstep(0.0f, 4.5f, distAbove);
            ws.riparianFactor = std::max(ws.riparianFactor, heightFade * lakeProx);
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
                        ws.foam = std::clamp((rHit->slope - 0.048f) * 8.0f + (1.0f - profile) * 0.08f + chuteFoam, 0.0f, 0.82f);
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

    // 36 Real-World Earth Biomes Classifier: Multi-Scale Domain Warping + 6D Multi-Axis Fitness + Top-2 Ecotone Blend!
    BiomeQueryInput bq{};
    bq.wx = wx;
    bq.wz = wz;
    bq.worldSeed = wSeed;
    bq.elevAboveSea = elevAboveSea;
    bq.coastSignedM = coastSigned;
    bq.rawTemp01 = pc.rawTemp01;
    bq.rawMoist01 = pc.rawMoist01;
    bq.lapseTemp01 = lapseTemp;
    bq.ripMoist01 = ripMoist;
    bq.forest01 = forestBase;
    bq.weirdness = pc.weirdness;
    bq.hasWater = ws.hasWater;
    bq.isInlandLake = ws.isInlandLake;
    bq.poolType = ws.poolType;
    bq.waterDepth = ws.depth;
    bq.riparianFactor = ws.riparianFactor;
    bq.lakeProx = lakeProx;
    bq.volcCore01 = volcProv.coreIntensity01;
    bq.geothermal01 = volcProv.geothermal01;
    bq.scorchFactor01 = volcProv.scorchFactor01;
    bq.karstWeight = out.karstWeight;
    bq.chalkWeight = out.chalkWeight;

    const BiomeClassification bc = classifyEarthBiome(bq);
    out.primaryBiome = bc.primaryBiome;
    out.secondaryBiome = bc.secondaryBiome;
    out.ecotoneBlend01 = bc.ecotoneBlend01;
    out.scorchFactor01 = bc.scorchFactor01;
    out.peatWeight = bc.peatWeight;
    if (bc.promoteHotSpringWater) {
        out.water.poolType = WaterPoolType::HotSpring;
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
