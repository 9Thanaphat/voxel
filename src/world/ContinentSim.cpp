#include "world/ContinentSim.hpp"

#include "world/ErosionGrid.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>
#include <queue>
#include <thread>

namespace voxel {

namespace {

constexpr f32 kTwoPi = 6.28318530717958647692f;

[[nodiscard]] inline f32 lerpF(f32 a, f32 b, f32 t) noexcept {
    return a + (b - a) * t;
}

[[nodiscard]] inline f32 riverSurfaceMargin(f32 depthM) noexcept {
    return 0.50f + 0.50f * depthM;
}

/// Evaluates warped Power Diagram coordinates for organic wandering region borders.
[[nodiscard]] glm::vec2 warpRegionCoord(f32 lx, f32 lz, u32 seed) noexcept {
    constexpr f32 kWarpScale = 1.0f / 720.0f;
    constexpr f32 kWarpAmp = 175.0f;
    const f32 wx = lx + erosionFbm2D(lx * kWarpScale + 3.7f, lz * kWarpScale - 1.9f, 3, seed ^ 0x51A1U) * kWarpAmp;
    const f32 wz = lz + erosionFbm2D(lx * kWarpScale - 8.3f, lz * kWarpScale + 5.1f, 3, seed ^ 0x9C27U) * kWarpAmp;
    return glm::vec2{wx, wz};
}

[[nodiscard]] RegionBlend computeRegionBlend(
    const std::vector<ContinentRegion>& regions,
    f32 lx,
    f32 lz,
    f32 blendBandMeters,
    u32 seed) noexcept {
    RegionBlend out{};
    if (regions.empty()) {
        return out;
    }
    if (regions.size() == 1U) {
        out.regionIdx[0] = 0U;
        out.weight[0] = 1.0f;
        out.count = 1U;
        return out;
    }
    const glm::vec2 wp = warpRegionCoord(lx, lz, seed);
    f32 bestVal = std::numeric_limits<f32>::max();
    std::size_t bestIdx = 0U;
    std::array<f32, 16> scores{};
    const std::size_t rCount = std::min<std::size_t>(regions.size(), scores.size());
    for (std::size_t k = 0U; k < rCount; ++k) {
        const f32 dx = wp.x - regions[k].siteLocal.x;
        const f32 dz = wp.y - regions[k].siteLocal.y;
        const f32 pDist = dx * dx + dz * dz - regions[k].powerWeight;
        scores[k] = pDist;
        if (pDist < bestVal) {
            bestVal = pDist;
            bestIdx = k;
        }
    }

    // Distance-band smooth blending across power-diagram borders (zero hard biome seams!)
    const f32 band = std::max(64.0f, blendBandMeters);
    const f32 bestR = std::sqrt(std::max(0.0f, bestVal + 4.0e6f));
    f32 wSum = 0.0f;
    for (std::size_t k = 0U; k < rCount; ++k) {
        const f32 rK = std::sqrt(std::max(0.0f, scores[k] + 4.0e6f));
        const f32 gap = std::max(0.0f, rK - bestR);
        if (gap < band) {
            const f32 t = 1.0f - (gap / band);
            const f32 w = t * t * (3.0f - 2.0f * t);
            if (w > 1e-4f) {
                if (out.count < RegionBlend::kMaxEntries) {
                    out.regionIdx[out.count] = static_cast<u16>(k);
                    out.weight[out.count] = w;
                    ++out.count;
                } else {
                    // Replace smallest stored entry if stronger
                    std::size_t minSlot = 0U;
                    for (std::size_t s = 1U; s < RegionBlend::kMaxEntries; ++s) {
                        if (out.weight[s] < out.weight[minSlot]) {
                            minSlot = s;
                        }
                    }
                    if (w > out.weight[minSlot]) {
                        out.regionIdx[minSlot] = static_cast<u16>(k);
                        out.weight[minSlot] = w;
                    }
                }
            }
        }
    }
    if (out.count == 0U) {
        out.regionIdx[0] = static_cast<u16>(bestIdx);
        out.weight[0] = 1.0f;
        out.count = 1U;
        return out;
    }
    for (std::size_t i = 0U; i < out.count; ++i) {
        wSum += out.weight[i];
    }
    const f32 invSum = (wSum > 1e-6f) ? (1.0f / wSum) : 1.0f;
    for (std::size_t i = 0U; i < out.count; ++i) {
        out.weight[i] *= invSum;
    }
    return out;
}

} // namespace

PlanetaryClimateSample samplePlanetaryField(f32 wx, f32 wz, u32 worldSeed) noexcept {
    PlanetaryClimateSample out{};

    // 1. Large-scale tectonic domain warp (~5.2 km sweeps) creates curved Earth-like coastlines,
    //    peninsulas, isthmuses & sweeping mountain arcs with ZERO grid symmetry!
    const f32 warpX = erosionFbm2D(wx / 14000.0f, wz / 14000.0f, 3, worldSeed ^ 0x51A7E01U) * 5200.0f;
    const f32 warpZ = erosionFbm2D(wx / 14000.0f + 41.3f, wz / 14000.0f - 23.7f, 3, worldSeed ^ 0x51A7E02U) * 5200.0f;
    const f32 qx = wx + warpX;
    const f32 qz = wz + warpZ;

    // 2. Planetary-scale Connected Continents (~16-32 km connected supercontinents + deep oceans/gulfs)
    //    ~56-64% connected landmasses with real coastlines, bays & straits — NEVER isolated polka-dot islands!
    const f32 plateMacro = erosionFbm2D(qx / 16500.0f, qz / 16500.0f, 4, worldSeed ^ 0x51A7E11U);
    const f32 plateMed   = erosionFbm2D(qx / 6200.0f + 17.3f, qz / 6200.0f - 11.1f, 3, worldSeed ^ 0x51A7E12U);
    const f32 plateFine  = erosionFbm2D(wx / 2000.0f, wz / 2000.0f, 2, worldSeed ^ 0x51A7E13U);
    const f32 rSpawnSq = (wx * wx + wz * wz) / (4200.0f * 4200.0f);
    const f32 spawnLandBias = 0.18f * std::exp(-rSpawnSq);
    out.plateCont = plateMacro * 0.68f + plateMed * 0.26f + plateFine * 0.08f + 0.03f + spawnLandBias;

    // 3. Folded Tectonic Mountain Belts & Broad Lowland River Basins
    //    Anisotropic strike ridges carve dramatic ~260-420m Alpine chains separated by lush 5-25m river plains!
    const f32 mBelt = erosionFbm2D(qx / 11500.0f - 9.4f, qz / 11500.0f + 6.2f, 3, worldSeed ^ 0x7EC7001U);
    const f32 beltMask = erosionSmoothstep(-0.14f, 0.36f, mBelt);
    const f32 strikeX = (qx * 0.84f + qz * 0.54f) / 10500.0f;
    const f32 strikeZ = (-qx * 0.54f + qz * 0.84f) / 4600.0f;
    const f32 spineA = erosionRidged2D(strikeX, strikeZ, 4, worldSeed ^ 0x7EC7002U);
    const f32 spineB = erosionRidged2D(qx / 6400.0f + 5.1f, qz / 6400.0f - 8.3f, 3, worldSeed ^ 0x7EC7003U);
    const f32 mountainSpine = std::pow(std::clamp(spineA * 0.62f + spineB * 0.38f, 0.0f, 1.0f), 1.25f);
    // Guarantee an iconic multi-peak Alpine spine rises within 1.5-3.2 km of spawn (shaped by ridges, NOT a round cone!)
    const f32 sx = (wx - 1900.0f) / 2600.0f;
    const f32 sz = (wz + 1600.0f) / 1800.0f;
    const f32 spawnRangeBoost = 0.62f * std::exp(-(sx * sx + sz * sz));

    out.reliefScale = std::clamp(0.10f + 0.90f * std::max(beltMask, spawnRangeBoost), 0.10f, 1.0f);
    out.uplift01 = std::clamp(
        mountainSpine * out.reliefScale + spawnRangeBoost * 0.42f * std::pow(spineA, 1.35f),
        0.0f,
        1.0f);

    // 4. Lithological rock hardness (controls differential erosion & cliff sharpness)
    const f32 lithN = erosionFbm2D(wx / 3800.0f, wz / 3800.0f, 3, worldSeed ^ 0x4A2D001U);
    out.hardness = std::clamp(0.48f + 0.36f * lithN + 0.18f * out.uplift01, 0.12f, 0.95f);

    // 5. Coherent World-Space Macro Climate Belts (~10.5 km temp, ~9.2 km moisture -> rich global climate diversity
    //    from Polar Ice Sheets to Tropical Rainforests & Coral Reefs with ZERO abrupt borders!)
    const f32 tN = erosionFbm2D(qx / 10500.0f + 3.7f, qz / 10500.0f - 14.2f, 3, worldSeed ^ 0xC11A001U);
    const f32 mN = erosionFbm2D(qx / 9200.0f - 19.1f, qz / 9200.0f + 8.5f, 3, worldSeed ^ 0xC11A002U);
    const f32 wN = erosionFbm2D(qx / 5600.0f + 27.4f, qz / 5600.0f + 11.8f, 3, worldSeed ^ 0xC11A003U);
    const f32 spawnClimW = std::exp(-(wx * wx + wz * wz) / (4400.0f * 4400.0f));
    const f32 rawTemp = std::clamp(0.50f + 1.05f * tN, 0.02f, 0.98f);
    const f32 rawMoist = std::clamp(0.50f + 1.00f * mN, 0.02f, 0.98f);
    out.rawTemp01 = rawTemp + (0.48f - rawTemp) * (spawnClimW * 0.55f);
    out.rawMoist01 = rawMoist + (0.54f - rawMoist) * (spawnClimW * 0.50f);
    out.weirdness = std::clamp(wN * 1.65f, -1.0f, 1.0f);

    // 6. Glaciation (cold zones & high mountain ranges) + annual precipitation
    const f32 coldZone = 1.0f - erosionSmoothstep(0.24f, 0.44f, out.rawTemp01);
    out.glaciation = std::clamp(
        std::max(coldZone * 0.78f, out.uplift01 * 0.85f * (1.0f - erosionSmoothstep(0.45f, 0.68f, out.rawTemp01))),
        0.0f,
        0.92f);
    out.precipMm = std::clamp(220.0f + out.rawMoist01 * 1550.0f + out.uplift01 * 240.0f, 180.0f, 1950.0f);
    return out;
}

std::shared_ptr<const SimulatedContinent> SimulatedContinent::build(
    const ContinentBuildConfig& cfg,
    const ProgressFn& progress) {
    auto cont = std::make_shared<SimulatedContinent>();
    cont->seed_ = cfg.seed;
    cont->worldSeed_ = cfg.worldSeed;
    cont->n_ = std::clamp<std::size_t>(cfg.gridN, 64U, 384U);
    cont->padCells_ = std::min<std::size_t>(cfg.padCells, cont->n_ / 4U);
    cont->cell_ = std::max(8.0f, cfg.cellBlocks);
    cont->sea_ = std::round(cfg.seaLevelY);
    cont->originX_ = cfg.originWorldX;
    cont->originZ_ = cfg.originWorldZ;

    const std::size_t n = cont->n_;
    const std::size_t len = n * n;
    const f32 cell = cont->cell_;
    const f32 size = static_cast<f32>(n) * cell;
    const f32 sea = cont->sea_;
    const u32 seed = cont->seed_;
    const u32 wSeed = cont->worldSeed_;
    const f32 cellKm2 = (cell / 1000.0f) * (cell / 1000.0f);

    if (progress) {
        progress("SIMULATING CONTINENTAL PLATES...", "EVALUATING WORLD-SPACE TECTONICS & CLIMATE BELTS", 0.12f);
    }

    // -----------------------------------------------------------------------
    // Phase 1: World-Space Continuous Plates, Tectonic Uplift & Climate
    //          (ZERO artificial island borders — landmasses connect seamlessly!)
    // -----------------------------------------------------------------------
    std::vector<u8> maskSea(len, 1U);
    std::vector<u8> fixedDrain(len, 0U);
    std::vector<f32> uplift(len, 0.0f);
    std::vector<f32> erodibility(len, 0.04f);
    std::vector<f32> plateContGrid(len, 0.0f);
    cont->hardness_.assign(len, 0.5f);
    cont->volcanic_.assign(len, 0.0f);
    cont->glaciation_.assign(len, 0.0f);
    cont->precipMm_.assign(len, 1100.0f);

    std::size_t landCount = 0U;
    for (std::size_t z = 0U; z < n; ++z) {
        const f32 wz = cont->originZ_ + (static_cast<f32>(z) + 0.5f) * cell;
        for (std::size_t x = 0U; x < n; ++x) {
            const std::size_t i = z * n + x;
            const f32 wx = cont->originX_ + (static_cast<f32>(x) + 0.5f) * cell;
            const PlanetaryClimateSample pc = samplePlanetaryField(wx, wz, wSeed);
            plateContGrid[i] = pc.plateCont;
            const bool isOcean = (pc.plateCont < 0.0f);
            maskSea[i] = isOcean ? 1U : 0U;
            // Open drainage outlets: real ocean OR outer 1-cell rim of the 4km overlap apron
            const bool isOuterRim = (x == 0U || z == 0U || x + 1U == n || z + 1U == n);
            fixedDrain[i] = (isOcean || isOuterRim) ? 1U : 0U;

            cont->hardness_[i] = pc.hardness;
            cont->glaciation_[i] = pc.glaciation;
            cont->precipMm_[i] = pc.precipMm;
            erodibility[i] = 0.040f * std::exp2((0.5f - pc.hardness) * 1.9f);
            if (!isOcean) {
                ++landCount;
                const f32 coastTaper = erosionSmoothstep(0.0f, 0.14f, pc.plateCont);
                const f32 plainUplift = 0.22f + 0.42f * pc.reliefScale;
                const f32 mountainUplift = 14.5f * std::pow(pc.uplift01, 1.50f);
                uplift[i] = coastTaper * (plainUplift + mountainUplift);
            }
        }
    }

    // Representative climate metadata regions (for API/stats compatibility)
    cont->regions_.clear();
    cont->regions_.reserve(6U);
    constexpr std::array<std::size_t, 6U> kMetaRecipes = {1U, 2U, 0U, 4U, 5U, 9U};
    for (std::size_t k = 0U; k < kMetaRecipes.size(); ++k) {
        const f32 ang = static_cast<f32>(k) * (kTwoPi / 6.0f);
        ContinentRegion reg{};
        reg.id = static_cast<u32>(k + 1U);
        reg.recipeIndex = kMetaRecipes[k];
        reg.siteLocal = glm::vec2{size * (0.5f + 0.28f * std::cos(ang)), size * (0.5f + 0.28f * std::sin(ang))};
        reg.powerWeight = 0.0f;
        cont->regions_.push_back(reg);
    }
    cont->blendBandMeters_ = 640.0f;
    cont->owner_.assign(len, 0U);

    // -----------------------------------------------------------------------
    // Phase 2: Unified Physical Fluvial Erosion (Braun & Willett 2013 O(n) + Implicit Diffusion)
    //          Fixed global physical scaling -> overlapping tiles converge identically with ZERO seams!
    // -----------------------------------------------------------------------
    if (progress) {
        progress("SIMULATING FLUVIAL EROSION...", "RUNNING BRAUN-WILLETT STREAM POWER & GLACIATION", 0.34f);
    }
    std::vector<f32> h(len, 0.0f);
    const std::vector<f32> toSeaInit = distanceFromMask(maskSea, n);

    for (std::size_t i = 0U; i < len; ++i) {
        if (maskSea[i] == 0U) {
            const f32 wx = cont->originX_ + (static_cast<f32>(i % n) + 0.5f) * cell;
            const f32 wz = cont->originZ_ + (static_cast<f32>(i / n) + 0.5f) * cell;
            const f32 rough = erosionFbm2D(wx / 1400.0f, wz / 1400.0f, 3, wSeed ^ 0xA11C0004U);
            h[i] = std::max(0.5f, 1.5f + uplift[i] * 2.4f + rough * 3.0f);
        }
    }

    // Lower hillslope diffusion on uplifted crystalline rock keeps Alpine ridges & horns razor-sharp
    std::vector<f32> alpha(len, 0.14f);
    for (std::size_t i = 0U; i < len; ++i) {
        const f32 ridgeSharp = erosionSmoothstep(2.0f, 9.0f, uplift[i]);
        alpha[i] = 0.14f - 0.070f * ridgeSharp;
    }
    std::vector<f32> area(len, 1.0f);
    constexpr u32 kErosionSteps = 38U;
    for (u32 step = 0U; step < kErosionSteps; ++step) {
        const PriorityFloodResult fl = priorityFlood(h, n, fixedDrain, 1e-4f);
        h = fl.filled;
        const ReceiversResult rr = computeReceiversD8(h, n, fixedDrain, true, wSeed ^ step);
        std::fill(area.begin(), area.end(), 1.0f);
        for (auto it = fl.order.rbegin(); it != fl.order.rend(); ++it) {
            const std::size_t c = static_cast<std::size_t>(*it);
            const std::size_t r = static_cast<std::size_t>(rr.recv[c]);
            if (r != c) {
                area[r] += area[c];
            }
        }
        for (const u32 cU : fl.order) {
            const std::size_t c = static_cast<std::size_t>(cU);
            if (fixedDrain[c] != 0U) {
                continue;
            }
            const std::size_t r = static_cast<std::size_t>(rr.recv[c]);
            if (r == c) {
                h[c] += uplift[c];
                continue;
            }
            const f32 k = erodibility[c] * std::pow(area[c], 0.44f) / rr.dist[c];
            h[c] = (h[c] + uplift[c] + k * h[r]) / (1.0f + k);
        }
        diffuseImplicit(h, n, fixedDrain, alpha);
    }

    // -----------------------------------------------------------------------
    // Phase 3: Glaciation (U-Shaped Valleys & Ribbon-Lake Basins) + Sea Bathymetry
    // -----------------------------------------------------------------------
    if (progress) {
        progress("SCULPTING GLACIAL VALLEYS...", "CARVING U-VALLEYS, CIRQUES & COASTAL SHELVES", 0.58f);
    }
    cont->lowland_.assign(len, sea);
    cont->height_.assign(len, sea);
    for (std::size_t i = 0U; i < len; ++i) {
        if (maskSea[i] != 0U) {
            // 100% world-space continuous ocean bathymetry (shelf -> continental slope -> abyssal plains & ridges)
            // Identical across all overlapping tiles -> ZERO cliff seams anywhere in Deep Ocean!
            const f32 wx = cont->originX_ + (static_cast<f32>(i % n) + 0.5f) * cell;
            const f32 wz = cont->originZ_ + (static_cast<f32>(i / n) + 0.5f) * cell;
            const f32 seaMag = std::max(0.0f, -plateContGrid[i]);
            const f32 shelfT = erosionSmoothstep(0.0f, 0.14f, seaMag);
            const f32 slopeT = erosionSmoothstep(0.10f, 0.36f, seaMag);
            const f32 abyssN = erosionFbm2D(wx / 2400.0f, wz / 2400.0f, 3, wSeed ^ 0x5EA8ED1U);
            const f32 ridgeN = erosionRidged2D(wx / 4200.0f + 9.2f, wz / 4200.0f - 4.7f, 3, wSeed ^ 0x5EA8ED2U);
            const f32 abyssRelief = (abyssN * 9.5f + (ridgeN - 0.5f) * 14.0f) * slopeT;
            const f32 depthM = std::clamp(1.2f + shelfT * 13.5f + slopeT * 48.0f - abyssRelief, 1.0f, 78.0f);
            cont->height_[i] = sea - depthM;
        } else {
            const f32 dSea = std::isfinite(toSeaInit[i]) ? toSeaInit[i] : 1000.0f;
            const f32 coastTaper = erosionSmoothstep(0.0f, 3.0f, dSea);
            cont->lowland_[i] = sea + 1.0f + 9.0f * erosionSmoothstep(0.0f, 18.0f, dSea);
            // Logarithmic soft-knee above 215m NEVER flattens into a horizontal tabletop plateau!
            const f32 rawH = std::max(0.0f, h[i]);
            const f32 shapedH = (rawH <= 215.0f)
                ? rawH
                : (215.0f + 125.0f * std::log1p((rawH - 215.0f) / 125.0f));
            cont->height_[i] = sea + 1.2f + shapedH * (0.25f + 0.75f * coastTaper);
        }
    }

    // Glacial U-valley widening & scoured lake basins (naturally filled by Phase 4 Priority-Flood!)
    if (landCount > 0U) {
        const std::vector<f32> smooth = boxBlur2Pass(cont->height_, n, 2U);
        for (std::size_t i = 0U; i < len; ++i) {
            if (maskSea[i] != 0U) continue;
            const f32 g = cont->glaciation_[i];
            const f32 wx = cont->originX_ + (static_cast<f32>(i % n) + 0.5f) * cell;
            const f32 wz = cont->originZ_ + (static_cast<f32>(i / n) + 0.5f) * cell;
            f32 y = cont->height_[i];
            if (g > 0.12f) {
                const f32 d = y - smooth[i];
                if (d < 0.0f) {
                    const f32 dv = 10.0f + std::max(0.0f, smooth[i]) * 0.14f;
                    const f32 t = std::min(1.0f, -d / dv);
                    const f32 ex = 1.0f / (1.0f + 1.5f * g);
                    y = smooth[i] - dv * (t + (std::pow(t, ex) - t) * erosionSmoothstep(0.05f, 0.35f, t));
                }
                const f32 scourN = std::max(0.0f, erosionFbm2D(wx / 1100.0f, wz / 1100.0f, 3, wSeed ^ 0xA11C0005U) + 0.06f);
                const f32 valleyW = erosionSmoothstep(2.5f, 6.0f, std::log(std::max(1.0f, area[i])));
                y -= scourN * (6.0f + 10.0f * valleyW) * g;
            }
            const f32 moistPocket = erosionSmoothstep(620.0f, 980.0f, cont->precipMm_[i]);
            const f32 pocket = erosionFbm2D(wx / 950.0f + 12.1f, wz / 950.0f - 8.4f, 2, wSeed ^ 0xA11C0008U);
            if (moistPocket > 0.05f && toSeaInit[i] > 3.5f && y < sea + 55.0f && pocket < -0.17f) {
                y -= erosionSmoothstep(-0.17f, -0.54f, pocket) * 10.5f * moistPocket;
            }
            cont->height_[i] = std::max(sea + 0.8f, y);
        }
    }

    cont->ocean_ = maskSea;

    // -----------------------------------------------------------------------
    // Phase 4: Continental Hydrology (Priority-Flood Lakes + Rims + Double-Surface Shore)
    // -----------------------------------------------------------------------
    if (progress) {
        progress("FILLING LAKES & ROUTING RIVERS...", "RUNNING BARNES PRIORITY-FLOOD & HYDRAULIC GEOMETRY", 0.74f);
    }
    const PriorityFloodResult lakeFlood = priorityFlood(cont->height_, n, fixedDrain, 0.0f);
    cont->lake_.assign(len, std::numeric_limits<f32>::quiet_NaN());
    std::vector<f32> isLakeFloat(len, 0.0f);
    std::size_t lakeCellCount = 0U;
    for (std::size_t i = 0U; i < len; ++i) {
        if (fixedDrain[i] != 0U) continue;
        const f32 depth = lakeFlood.filled[i] - cont->height_[i];
        if (depth > 0.75f) {
            cont->lake_[i] = lakeFlood.filled[i];
            isLakeFloat[i] = 1.0f;
            ++lakeCellCount;
        }
    }

    // Protective 2-cell rim (+1m above lake water) so interpolated ground holds every lake cleanly!
    {
        std::vector<f32> rim = cont->height_;
        const i64 r = static_cast<i64>(kLakeRimRings);
        for (std::size_t c = 0U; c < len; ++c) {
            const f32 lvl = cont->lake_[c];
            if (!std::isfinite(lvl)) continue;
            const i64 cx = static_cast<i64>(c % n);
            const i64 cz = static_cast<i64>(c / n);
            for (i64 zz = std::max<i64>(0, cz - r); zz <= std::min<i64>(static_cast<i64>(n) - 1, cz + r); ++zz) {
                for (i64 xx = std::max<i64>(0, cx - r); xx <= std::min<i64>(static_cast<i64>(n) - 1, cx + r); ++xx) {
                    const std::size_t j = static_cast<std::size_t>(zz) * n + static_cast<std::size_t>(xx);
                    if (cont->ocean_[j] == 0U && !std::isfinite(cont->lake_[j])) {
                        rim[j] = std::max(rim[j], lvl + 1.0f);
                    }
                }
            }
        }
        cont->height_ = std::move(rim);
    }

    // Double-surface `shore` (lake cells lifted to lvl - 1.0m) + `lakeZone` mask for seamless shorelines!
    cont->shore_.resize(len);
    for (std::size_t i = 0U; i < len; ++i) {
        cont->shore_[i] = std::isfinite(cont->lake_[i])
            ? std::max(cont->height_[i], cont->lake_[i] - 1.0f)
            : cont->height_[i];
    }
    cont->lakeZone_ = maxFilterSeparable(isLakeFloat, n, kLakeRimRings);

    // Rain-weighted downhill drainage accumulation over the finished terrain
    const PriorityFloodResult routed = priorityFlood(cont->height_, n, fixedDrain, 1e-3f);
    const ReceiversResult rDrain = computeReceiversD8(routed.filled, n, fixedDrain, false, 0U);
    cont->flowKm2_.resize(len);
    for (std::size_t i = 0U; i < len; ++i) {
        cont->flowKm2_[i] = cellKm2 * std::max(0.05f, cont->precipMm_[i] / 1000.0f);
    }
    for (auto it = routed.order.rbegin(); it != routed.order.rend(); ++it) {
        const std::size_t c = static_cast<std::size_t>(*it);
        const std::size_t r = static_cast<std::size_t>(rDrain.recv[c]);
        if (r != c) {
            cont->flowKm2_[r] += cont->flowKm2_[c];
        }
    }

    // -----------------------------------------------------------------------
    // Phase 5: Monotonic Meandering River Network + CSR Spatial Index
    // -----------------------------------------------------------------------
    cont->river_.assign(len, 0U);
    f32 largestCatchment = 0.0f;
    const f32 riverThresholdKm2 = std::max(0.46f, cellKm2 * 28.0f);
    for (std::size_t i = 0U; i < len; ++i) {
        if (fixedDrain[i] != 0U) continue;
        largestCatchment = std::max(largestCatchment, cont->flowKm2_[i]);
        if (cont->flowKm2_[i] >= riverThresholdKm2) {
            cont->river_[i] = 1U;
        }
    }

    // Identify main upstream stem per cell for smooth node relaxation
    constexpr u32 kNoStem = std::numeric_limits<u32>::max();
    std::vector<u32> mainStem(len, kNoStem);
    std::vector<f32> bestInFlow(len, 0.0f);
    for (std::size_t c = 0U; c < len; ++c) {
        const std::size_t r = static_cast<std::size_t>(rDrain.recv[c]);
        if (cont->river_[c] != 0U && r != c && cont->flowKm2_[c] > bestInFlow[r]) {
            bestInFlow[r] = cont->flowKm2_[c];
            mainStem[r] = static_cast<u32>(c);
        }
    }

    // Jittered & 2-pass smoothed node coordinates (eliminates 45/90 deg grid lines!)
    std::vector<f32> px(len, 0.0f);
    std::vector<f32> pz(len, 0.0f);
    for (std::size_t i = 0U; i < len; ++i) {
        const i32 gx = static_cast<i32>(i % n);
        const i32 gz = static_cast<i32>(i / n);
        const f32 jx = (cont->ocean_[i] != 0U) ? 0.0f : (erosionHash01(gx, gz, seed ^ 0xB0U) - 0.5f);
        const f32 jz = (cont->ocean_[i] != 0U) ? 0.0f : (erosionHash01(gx, gz, seed ^ 0xB1U) - 0.5f);
        px[i] = (static_cast<f32>(gx) + 0.5f + 0.5f * jx) * cell;
        pz[i] = (static_cast<f32>(gz) + 0.5f + 0.5f * jz) * cell;
    }
    for (int pass = 0; pass < 2; ++pass) {
        const std::vector<f32> ox = px;
        const std::vector<f32> oz = pz;
        for (std::size_t c = 0U; c < len; ++c) {
            const std::size_t r = static_cast<std::size_t>(rDrain.recv[c]);
            if (cont->river_[c] == 0U || r == c) continue;
            f32 sx = 0.50f * ox[c] + 0.25f * ox[r];
            f32 sz = 0.50f * oz[c] + 0.25f * oz[r];
            f32 ws = 0.75f;
            if (mainStem[c] != kNoStem) {
                const std::size_t up = static_cast<std::size_t>(mainStem[c]);
                sx += 0.25f * ox[up];
                sz += 0.25f * oz[up];
                ws += 0.25f;
            }
            px[c] = sx / ws;
            pz[c] = sz / ws;
        }
    }

    // Hydraulic channel width & depth (Leopold & Maddock 1953)
    std::vector<f32> rWidth(len, 2.0f);
    std::vector<f32> rDepth(len, 1.0f);
    for (std::size_t i = 0U; i < len; ++i) {
        const f32 q = std::max(0.01f, cont->flowKm2_[i]);
        rWidth[i] = std::clamp(1.8f + 5.8f * std::pow(q, 0.54f), 2.2f, 68.0f);
        rDepth[i] = std::clamp(0.85f + 0.64f * std::pow(q, 0.36f), 0.75f, 11.0f);
    }

    // Floor level (never drop below downstream lake or sea)
    std::vector<f32> floorLvl(len, sea);
    for (const u32 cU : routed.order) {
        const std::size_t c = static_cast<std::size_t>(cU);
        const std::size_t r = static_cast<std::size_t>(rDrain.recv[c]);
        if (r != c) {
            floorLvl[c] = std::isfinite(cont->lake_[r]) ? cont->lake_[r] : floorLvl[r];
        }
    }

    // Strictly monotonic downhill node surfaces (upstream -> downstream clamp!)
    std::vector<f32> surf(len, std::numeric_limits<f32>::quiet_NaN());
    for (std::size_t c = 0U; c < len; ++c) {
        if (cont->river_[c] == 0U) continue;
        const f32 gHere = cont->groundAtLocal(px[c], pz[c]).ground;
        const f32 s0 = std::isfinite(cont->lake_[c])
            ? cont->lake_[c]
            : (std::min(cont->height_[c], gHere) - riverSurfaceMargin(rDepth[c]));
        surf[c] = std::max({s0, floorLvl[c], sea});
    }
    for (auto it = routed.order.rbegin(); it != routed.order.rend(); ++it) {
        const std::size_t c = static_cast<std::size_t>(*it);
        const std::size_t r = static_cast<std::size_t>(rDrain.recv[c]);
        if (cont->river_[c] != 0U && r != c && cont->river_[r] != 0U) {
            surf[r] = std::min(surf[r], surf[c]);
        }
    }

    // Meander amplitude, wavelength (~11W) & downstream-accumulated phase (continuous across confluences!)
    std::vector<glm::vec2> mDir(len, glm::vec2{1.0f, 0.0f});
    std::vector<f32> mAmp(len, 0.0f);
    std::vector<f32> mWave(len, 48.0f);
    for (std::size_t c = 0U; c < len; ++c) {
        const std::size_t r = static_cast<std::size_t>(rDrain.recv[c]);
        if (cont->river_[c] == 0U || r == c) continue;
        const f32 dx = px[r] - px[c];
        const f32 dz = pz[r] - pz[c];
        const f32 segLen = std::max(1e-3f, std::hypot(dx, dz));
        mDir[c] = glm::vec2{dx / segLen, dz / segLen};
        mWave[c] = std::max(48.0f, 11.0f * rWidth[c]);
        const f32 nextS = (cont->river_[r] != 0U) ? surf[r] : sea;
        const f32 grad = std::max(0.0f, surf[c] - nextS) / segLen;
        const f32 flat = 1.0f - erosionSmoothstep(0.002f, 0.016f, grad);
        if (!std::isfinite(cont->lake_[c])) {
            const PhysicalBiomeRecipe& rec = biomeRecipe(cont->regions_[cont->owner_[c]].recipeIndex);
            mAmp[c] = rec.meanderStrength * flat * std::min(0.75f * cell, 2.8f * rWidth[c] + 5.0f);
        }
    }
    std::vector<f32> mPhase(len, 0.0f);
    for (const u32 cU : routed.order) {
        const std::size_t c = static_cast<std::size_t>(cU);
        const std::size_t r = static_cast<std::size_t>(rDrain.recv[c]);
        if (cont->river_[c] != 0U && r != c) {
            const f32 segLen = std::hypot(px[r] - px[c], pz[r] - pz[c]);
            const f32 jit = 0.72f + 0.56f * erosionHash01(static_cast<i32>(c), 7, seed ^ 0x3EAU);
            mPhase[c] = mPhase[r] + kTwoPi * (segLen / mWave[c]) * jit;
        }
    }

    // Trace ground-following subdivided courses & emit strictly downhill RiverSegments
    cont->segs_.clear();
    cont->segs_.reserve(len / 4U);
    for (auto it = routed.order.rbegin(); it != routed.order.rend(); ++it) {
        const std::size_t c = static_cast<std::size_t>(*it);
        const std::size_t r = static_cast<std::size_t>(rDrain.recv[c]);
        if (cont->river_[c] == 0U || r == c) continue;
        if (std::isfinite(cont->lake_[c]) && (std::isfinite(cont->lake_[r]) || cont->ocean_[r] != 0U)) {
            continue; // Fully submerged inside a lake
        }

        const glm::vec2 dc = mDir[c];
        const glm::vec2 dr = (cont->river_[r] != 0U && rDrain.recv[r] != static_cast<u32>(r)) ? mDir[r] : dc;
        const f32 ac = mAmp[c];
        const f32 ar = (cont->river_[r] != 0U) ? mAmp[r] : 0.0f;
        const f32 phc = mPhase[c];
        const f32 phr = (cont->river_[r] != 0U) ? mPhase[r] : phc;
        const bool isMain = (cont->river_[r] != 0U && mainStem[r] == static_cast<u32>(c));
        const f32 wa = rWidth[c];
        const f32 wb = isMain ? rWidth[r] : rWidth[c];
        const f32 da = rDepth[c];
        const f32 db = isMain ? rDepth[r] : rDepth[c];
        const f32 fa = ac * 0.65f;
        const f32 fb = ar * 0.65f;

        auto evalPoint = [&](f32 t) noexcept -> glm::vec2 {
            const f32 bx = lerpF(px[c], px[r], t);
            const f32 bz = lerpF(pz[c], pz[r], t);
            const f32 dx = lerpF(dc.x, dr.x, t);
            const f32 dz = lerpF(dc.y, dr.y, t);
            const f32 dl = std::max(1e-3f, std::hypot(dx, dz));
            const f32 off = lerpF(ac, ar, t) * std::sin(lerpF(phc, phr, t));
            return glm::vec2{bx - (dz / dl) * off, bz + (dx / dl) * off};
        };

        const f32 segLen = std::hypot(px[r] - px[c], pz[r] - pz[c]);
        const f32 bend = erosionSmoothstep(0.5f, 6.0f, std::max(ac, ar));
        const i32 kBend = static_cast<i32>(std::ceil(segLen * 7.0f * bend / std::max(24.0f, mWave[c])));
        const glm::vec2 midP = evalPoint(0.5f);
        const f32 sEnd = (cont->river_[r] != 0U) ? surf[r] : sea;
        const bool sags = cont->groundAtLocal(midP.x, midP.y).ground - riverSurfaceMargin(0.5f * (da + db)) < 0.5f * (surf[c] + sEnd);
        const i32 kGround = (sags || cont->ocean_[r] != 0U) ? static_cast<i32>(std::ceil(segLen / 12.0f)) : 1;
        const i32 kSub = std::clamp(std::max(kBend, kGround), 1, 14);
        const f32 floorC = std::max(floorLvl[c], sea);

        glm::vec2 prevP = evalPoint(0.0f);
        f32 prevS = std::max(surf[c], sea);
        f32 prevT = 0.0f;
        for (i32 j = 1; j <= kSub; ++j) {
            const f32 t = static_cast<f32>(j) / static_cast<f32>(kSub);
            const glm::vec2 curP = evalPoint(t);
            const f32 dCur = lerpF(da, db, t);
            const f32 gCur = cont->groundAtLocal(curP.x, curP.y).ground;
            const f32 targetS = (j == kSub)
                ? sEnd
                : std::min(lerpF(surf[c], sEnd, t), gCur - riverSurfaceMargin(dCur));
            // Strictly monotonic downhill guarantee: curS <= prevS AND curS >= floorC!
            const f32 curS = std::clamp(std::min(prevS, targetS), floorC, prevS);

            RiverSegment seg{};
            seg.ax = prevP.x;
            seg.az = prevP.y;
            seg.bx = curP.x;
            seg.bz = curP.y;
            seg.sa = prevS;
            seg.sb = curS;
            seg.wa = lerpF(wa, wb, prevT);
            seg.wb = lerpF(wa, wb, t);
            seg.da = lerpF(da, db, prevT);
            seg.db = dCur;
            seg.fa = lerpF(fa, fb, prevT);
            seg.fb = lerpF(fa, fb, t);
            seg.flowKm2 = cont->flowKm2_[c];
            cont->segs_.push_back(seg);

            prevP = curP;
            prevS = curS;
            prevT = t;

            // Stop smoothly once the river reaches sea level at the coast!
            if (cont->ocean_[r] != 0U && gCur <= sea + 0.25f) {
                break;
            }
        }
        if (cont->river_[r] != 0U) {
            surf[r] = std::min(surf[r], prevS);
        }
    }

    // Build compact CSR spatial cell index for O(1) nearestRiverLocal() queries!
    {
        const i32 nI = static_cast<i32>(n);
        std::vector<u32> counts(len, 0U);
        auto visitSegCells = [&](const RiverSegment& s, auto&& fn) {
            const f32 maxW = std::max(s.wa, s.wb);
            const f32 reach = 0.5f * maxW + std::max(riverBankWidth(maxW), std::max(s.fa, s.fb)) + kRiverFadeMeters;
            const i32 minCx = std::clamp(static_cast<i32>(std::floor((std::min(s.ax, s.bx) - reach) / cell)), 0, nI - 1);
            const i32 maxCx = std::clamp(static_cast<i32>(std::floor((std::max(s.ax, s.bx) + reach) / cell)), 0, nI - 1);
            const i32 minCz = std::clamp(static_cast<i32>(std::floor((std::min(s.az, s.bz) - reach) / cell)), 0, nI - 1);
            const i32 maxCz = std::clamp(static_cast<i32>(std::floor((std::max(s.az, s.bz) + reach) / cell)), 0, nI - 1);
            for (i32 cz = minCz; cz <= maxCz; ++cz) {
                for (i32 cx = minCx; cx <= maxCx; ++cx) {
                    fn(static_cast<std::size_t>(cz) * n + static_cast<std::size_t>(cx));
                }
            }
        };
        for (const RiverSegment& s : cont->segs_) {
            visitSegCells(s, [&](std::size_t ci) noexcept { ++counts[ci]; });
        }
        cont->segStart_.assign(len + 1U, 0U);
        for (std::size_t i = 0U; i < len; ++i) {
            cont->segStart_[i + 1U] = cont->segStart_[i] + counts[i];
        }
        cont->segItems_.resize(cont->segStart_[len]);
        std::vector<u32> cursor = cont->segStart_;
        for (std::size_t si = 0U; si < cont->segs_.size(); ++si) {
            visitSegCells(cont->segs_[si], [&](std::size_t ci) noexcept {
                cont->segItems_[cursor[ci]++] = static_cast<u32>(si);
            });
        }
    }

    // -----------------------------------------------------------------------
    // Phase 6: Derived Coastal, Slope, River Distance & Scenic Spawn Focus
    // -----------------------------------------------------------------------
    if (progress) {
        progress("FINALIZING CONTINENT FIELDS...", "COMPUTING COASTLINES, SLOPES & SCENIC FOCUS", 0.94f);
    }
    const std::vector<f32> toSeaFinal = distanceFromMask(cont->ocean_, n);
    std::vector<u8> landFinal(len, 0U);
    std::size_t landFinalCount = 0U;
    f32 maxY = sea;
    for (std::size_t i = 0U; i < len; ++i) {
        if (cont->ocean_[i] == 0U) {
            landFinal[i] = 1U;
            ++landFinalCount;
            maxY = std::max(maxY, cont->height_[i]);
        }
    }
    const std::vector<f32> toLandFinal = distanceFromMask(landFinal, n);
    const std::vector<f32> toRiver = distanceFromMask(cont->river_, n);
    std::vector<u8> lakeMask(len, 0U);
    for (std::size_t i = 0U; i < len; ++i) {
        if (std::isfinite(cont->lake_[i])) {
            lakeMask[i] = 1U;
        }
    }
    const std::vector<f32> toLake = distanceFromMask(lakeMask, n);

    cont->coastDist_.resize(len);
    cont->coastSigned_.resize(len);
    cont->riverDist_.resize(len);
    cont->lakeDist_.resize(len);
    cont->slope_.resize(len);

    for (std::size_t z = 0U; z < n; ++z) {
        for (std::size_t x = 0U; x < n; ++x) {
            const std::size_t i = z * n + x;
            const f32 dToSea = std::isfinite(toSeaFinal[i]) ? std::min(toSeaFinal[i] * cell, 10000.0f) : 10000.0f;
            const f32 dToLand = std::isfinite(toLandFinal[i]) ? std::min(toLandFinal[i] * cell, 10000.0f) : 10000.0f;
            cont->coastDist_[i] = dToSea;
            cont->coastSigned_[i] = (cont->ocean_[i] == 0U) ? dToSea : (-dToLand);
            cont->riverDist_[i] = std::isfinite(toRiver[i]) ? std::min(toRiver[i] * cell, 10000.0f) : 10000.0f;
            cont->lakeDist_[i] = std::isfinite(toLake[i]) ? std::min(toLake[i] * cell, 10000.0f) : 10000.0f;

            const std::size_t xm = (x > 0U) ? (x - 1U) : x;
            const std::size_t xp = (x + 1U < n) ? (x + 1U) : x;
            const std::size_t zm = (z > 0U) ? (z - 1U) : z;
            const std::size_t zp = (z + 1U < n) ? (z + 1U) : z;
            const f32 gx = (cont->height_[z * n + xp] - cont->height_[z * n + xm]) / (2.0f * cell);
            const f32 gz = (cont->height_[zp * n + x] - cont->height_[zm * n + x]) / (2.0f * cell);
            cont->slope_[i] = std::hypot(gx, gz);
        }
    }

    // Pick a breathtaking scenic focus inside the core tile: walkable temperate valley beside a major river!
    f32 bestFocusScore = -1e30f;
    glm::vec2 bestFocus{size * 0.5f, size * 0.5f};
    const std::size_t padMin = std::min(cont->padCells_, n / 4U);
    const std::size_t padMax = n - padMin;
    for (std::size_t z = padMin; z < padMax; ++z) {
        for (std::size_t x = padMin; x < padMax; ++x) {
            const std::size_t i = z * n + x;
            if (cont->ocean_[i] != 0U || std::isfinite(cont->lake_[i])) continue;
            const f32 hRel = cont->height_[i] - sea;
            if (hRel < 4.0f || hRel > 55.0f || cont->slope_[i] > 0.24f) continue;
            if (cont->coastDist_[i] < 160.0f) continue;
            const f32 lx = (static_cast<f32>(x) + 0.5f) * cell;
            const f32 lz = (static_cast<f32>(z) + 0.5f) * cell;
            const PlanetaryClimateSample pc = samplePlanetaryField(cont->originX_ + lx, cont->originZ_ + lz, wSeed);
            f32 sc = 0.0f;
            if (pc.rawTemp01 >= 0.36f && pc.rawTemp01 <= 0.72f && pc.rawMoist01 >= 0.35f && pc.rawMoist01 <= 0.78f) {
                sc += 40.0f;
            }
            // Close to a real river (16..110m from centerline -> scenic riverbank!)
            if (cont->riverDist_[i] >= 16.0f && cont->riverDist_[i] <= 110.0f) {
                sc += 35.0f - std::abs(cont->riverDist_[i] - 48.0f) * 0.35f;
            }
            // Prefer fertile valleys near major navigable trunk rivers
            f32 localMaxFlow = cont->flowKm2_[i];
            for (i32 oz = -3; oz <= 3; ++oz) {
                for (i32 ox = -3; ox <= 3; ++ox) {
                    const std::size_t nx = static_cast<std::size_t>(std::clamp(static_cast<i32>(x) + ox, 0, static_cast<i32>(n) - 1));
                    const std::size_t nz = static_cast<std::size_t>(std::clamp(static_cast<i32>(z) + oz, 0, static_cast<i32>(n) - 1));
                    localMaxFlow = std::max(localMaxFlow, cont->flowKm2_[nz * n + nx]);
                }
            }
            if (localMaxFlow >= 5.5f) {
                sc += std::min(55.0f, localMaxFlow * 3.2f);
            }
            const f32 distFromCenter = std::hypot(lx - size * 0.5f, lz - size * 0.5f);
            sc -= distFromCenter * 0.008f;
            if (sc > bestFocusScore) {
                bestFocusScore = sc;
                bestFocus = glm::vec2{lx, lz};
            }
        }
    }
    cont->focusLocal_ = bestFocus;

    cont->stats_.gridN = n;
    cont->stats_.cellBlocks = cell;
    cont->stats_.maxHeightY = maxY;
    cont->stats_.landFraction = static_cast<f32>(landFinalCount) / static_cast<f32>(len);
    cont->stats_.lakeCellCount = lakeCellCount;
    cont->stats_.riverSegmentCount = cont->segs_.size();
    cont->stats_.largestCatchmentKm2 = largestCatchment;

    if (progress) {
        progress("CONTINENT READY", "EROSION, LAKES & RIVER NETWORK COMPLETE", 1.0f);
    }
    return cont;
}

RegionBlend SimulatedContinent::blendRegionsLocal(f32 lx, f32 lz) const noexcept {
    return computeRegionBlend(regions_, lx, lz, blendBandMeters_, seed_);
}

u16 SimulatedContinent::primaryRegionLocal(f32 lx, f32 lz) const noexcept {
    const RegionBlend bl = computeRegionBlend(regions_, lx, lz, blendBandMeters_, seed_);
    return (bl.count > 0U) ? bl.regionIdx[0] : 0U;
}

DoubleGroundSample SimulatedContinent::groundAtGrid(f32 gx, f32 gz) const noexcept {
    const f32 bed = sampleGridBicubic(height_, n_, gx, gz);
    if (sampleGridBilinear(lakeZone_, n_, gx, gz) <= 0.0f) {
        return DoubleGroundSample{bed, bed, std::numeric_limits<f32>::quiet_NaN()};
    }
    const f32 s = sampleGridBicubic(shore_, n_, gx, gz);
    return DoubleGroundSample{std::max(bed, s), bed, s};
}

DoubleGroundSample SimulatedContinent::groundAtLocal(f32 lx, f32 lz) const noexcept {
    return groundAtGrid(lx / cell_ - 0.5f, lz / cell_ - 0.5f);
}

std::optional<RiverHit> SimulatedContinent::nearestRiverLocal(f32 lx, f32 lz) const noexcept {
    const i32 cx = static_cast<i32>(std::floor(lx / cell_));
    const i32 cz = static_cast<i32>(std::floor(lz / cell_));
    const i32 nI = static_cast<i32>(n_);
    if (cx < 0 || cz < 0 || cx >= nI || cz >= nI) {
        return std::nullopt;
    }
    const std::size_t ci = static_cast<std::size_t>(cz) * n_ + static_cast<std::size_t>(cx);
    const u32 beg = segStart_[ci];
    const u32 end = segStart_[ci + 1U];
    if (beg >= end) {
        return std::nullopt;
    }

    f32 bestScore = std::numeric_limits<f32>::max();
    std::optional<RiverHit> bestHit;
    for (u32 idx = beg; idx < end; ++idx) {
        const RiverSegment& s = segs_[segItems_[idx]];
        const f32 dx = s.bx - s.ax;
        const f32 dz = s.bz - s.az;
        const f32 l2 = dx * dx + dz * dz;
        const f32 t = (l2 > 1e-6f) ? std::clamp(((lx - s.ax) * dx + (lz - s.az) * dz) / l2, 0.0f, 1.0f) : 0.0f;
        const f32 qx = s.ax + t * dx - lx;
        const f32 qz = s.az + t * dz - lz;
        const f32 d = std::hypot(qx, qz);
        const f32 width = lerpF(s.wa, s.wb, t);
        const f32 bank = std::max(riverBankWidth(width), lerpF(s.fa, s.fb, t));
        if (d >= 0.5f * width + bank + kRiverFadeMeters) {
            continue;
        }
        const f32 score = d - 0.5f * width;
        if (score < bestScore) {
            bestScore = score;
            const f32 segLen = std::max(1.0f, std::sqrt(l2));
            RiverHit hit{};
            hit.dist = d;
            hit.width = width;
            hit.bank = bank;
            hit.surfaceY = lerpF(s.sa, s.sb, t);
            hit.depth = lerpF(s.da, s.db, t);
            hit.flowKm2 = s.flowKm2;
            hit.slope = std::max(0.0f, s.sa - s.sb) / segLen;
            hit.flowDirXZ = glm::vec2{dx / segLen, dz / segLen};
            bestHit = hit;
        }
    }
    return bestHit;
}

f32 SimulatedContinent::sampleLakeSurfaceLocal(f32 lx, f32 lz) const noexcept {
    const f32 gx = lx / cell_ - 0.5f;
    const f32 gz = lz / cell_ - 0.5f;
    const i32 x0 = static_cast<i32>(std::floor(gx));
    const i32 z0 = static_cast<i32>(std::floor(gz));
    const i32 nI = static_cast<i32>(n_);
    // Nearest/max finite lake level across the 2x2 neighborhood (never blends NaN with valid lake Y!)
    f32 bestLvl = std::numeric_limits<f32>::quiet_NaN();
    for (i32 dz = 0; dz <= 1; ++dz) {
        for (i32 dx = 0; dx <= 1; ++dx) {
            const i32 cx = std::clamp(x0 + dx, 0, nI - 1);
            const i32 cz = std::clamp(z0 + dz, 0, nI - 1);
            const f32 lvl = lake_[static_cast<std::size_t>(cz) * n_ + static_cast<std::size_t>(cx)];
            if (std::isfinite(lvl)) {
                bestLvl = std::isfinite(bestLvl) ? std::max(bestLvl, lvl) : lvl;
            }
        }
    }
    return bestLvl;
}

f32 SimulatedContinent::sampleLakeDistLocal(f32 lx, f32 lz) const noexcept {
    return sampleGridBilinear(lakeDist_, n_, lx / cell_ - 0.5f, lz / cell_ - 0.5f);
}

f32 SimulatedContinent::sampleLakeZoneLocal(f32 lx, f32 lz) const noexcept {
    return sampleGridBilinear(lakeZone_, n_, lx / cell_ - 0.5f, lz / cell_ - 0.5f);
}

f32 SimulatedContinent::sampleCoastSignedLocal(f32 lx, f32 lz) const noexcept {
    return sampleGridBilinear(coastSigned_, n_, lx / cell_ - 0.5f, lz / cell_ - 0.5f);
}

f32 SimulatedContinent::sampleRiverDistLocal(f32 lx, f32 lz) const noexcept {
    return sampleGridBilinear(riverDist_, n_, lx / cell_ - 0.5f, lz / cell_ - 0.5f);
}

f32 SimulatedContinent::sampleHardnessLocal(f32 lx, f32 lz) const noexcept {
    return sampleGridBilinear(hardness_, n_, lx / cell_ - 0.5f, lz / cell_ - 0.5f);
}

f32 SimulatedContinent::sampleVolcanicLocal(f32 lx, f32 lz) const noexcept {
    return sampleGridBilinear(volcanic_, n_, lx / cell_ - 0.5f, lz / cell_ - 0.5f);
}

f32 SimulatedContinent::sampleGlaciationLocal(f32 lx, f32 lz) const noexcept {
    return sampleGridBilinear(glaciation_, n_, lx / cell_ - 0.5f, lz / cell_ - 0.5f);
}

f32 SimulatedContinent::samplePrecipMmLocal(f32 lx, f32 lz) const noexcept {
    return sampleGridBilinear(precipMm_, n_, lx / cell_ - 0.5f, lz / cell_ - 0.5f);
}

f32 SimulatedContinent::sampleFlowKm2Local(f32 lx, f32 lz) const noexcept {
    return sampleGridBilinear(flowKm2_, n_, lx / cell_ - 0.5f, lz / cell_ - 0.5f);
}

f32 SimulatedContinent::sampleLandformWeightLocal(LandformKind lf, f32 lx, f32 lz) const noexcept {
    const std::size_t idx = static_cast<std::size_t>(lf);
    if (idx >= kLandformKindCount || landformW_[idx].empty()) {
        return 0.0f;
    }
    return sampleGridBilinear(landformW_[idx], n_, lx / cell_ - 0.5f, lz / cell_ - 0.5f);
}

} // namespace voxel
