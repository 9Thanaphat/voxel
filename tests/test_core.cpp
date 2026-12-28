#include "core/Types.hpp"
#include "world/Chunk.hpp"
#include "world/ChunkMesher.hpp"
#include "world/ChunkWorld.hpp"
#include "world/GrassSystem.hpp"
#include "world/LodWorld.hpp"
#include "world/RiverHydrology.hpp"
#include "world/SoilSystem.hpp"
#include "world/TerrainGenerator.hpp"
#include "world/ThermoSystem.hpp"
#include "world/TreeSystem.hpp"
#include "world/WaterMesher.hpp"
#include "world/WindSystem.hpp"

#include <glm/geometric.hpp>

#include <cstdio>
#include <cstring>
#include <memory>

namespace {

int gFailures = 0;

void check(bool cond, const char* expr, int line) {
    if (!cond) {
        std::fprintf(stderr, "[FAIL] line %d: %s\n", line, expr);
        ++gFailures;
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

} // namespace

int main() {
    using namespace voxel;

    CHECK(kChunkSize == 16);
    CHECK(kChunkVolume == 4096);
    CHECK(floorDiv(-1, 16) == -1);
    CHECK(floorDiv(-16, 16) == -1);
    CHECK(floorDiv(-17, 16) == -2);

    // 1. Single-block cubic chunk emits 6 faces (24 verts, 36 indices)
    auto single = std::make_shared<Chunk>();
    single->set(4, 5, 6, BlockId::Grass);
    single->recomputeSolidCount();
    const ChunkMeshData singleMesh = buildChunkMesh(*single);
    CHECK(singleMesh.vertices.size() == 24U);
    CHECK(singleMesh.indices.size() == 36U);

    // 2. Neighbor face culling across a 3D cubic chunk boundary (+X seam)
    auto leftChunk = std::make_shared<Chunk>();
    auto rightChunk = std::make_shared<Chunk>();
    leftChunk->set(15, 4, 4, BlockId::Stone);
    leftChunk->recomputeSolidCount();
    rightChunk->set(0, 4, 4, BlockId::Stone);
    rightChunk->recomputeSolidCount();
    ChunkNeighbors nb{};
    nb.faces[4] = rightChunk; // +X neighbor
    const ChunkMeshData seamMesh = buildChunkMesh(*leftChunk, ChunkCoord{0, 0, 0}, nb);
    CHECK(seamMesh.indices.size() == 30U); // 5 faces instead of 6!

    // 3. Pure 3D Cubic TerrainGenerator + 2D SurfaceColumn sky-chunk skip
    TerrainGenerator gen{};
    const SurfaceColumn col = gen.generateSurfaceColumn(ColumnCoord{0, 0});
    CHECK(col.maxSurfaceY >= col.minSurfaceY);
    const auto skyChunk = gen.generateCubicChunk(ChunkCoord{0, 100, 0}, col);
    CHECK(skyChunk == nullptr); // Pure sky chunk allocates 0 RAM!

    const i32 surfaceCy = floorDiv(col.maxSurfaceY, kChunkSize);
    const auto surfChunk = gen.generateCubicChunk(ChunkCoord{0, surfaceCy, 0}, col);
    CHECK(surfChunk != nullptr);
    const ChunkMeshData surfMesh = buildChunkMesh(*surfChunk, ChunkCoord{0, surfaceCy, 0}, {}, &col);
    CHECK(!surfMesh.empty());
    for (const u32 idx : surfMesh.indices) {
        CHECK(idx < surfMesh.vertices.size());
    }

    // 4. Multi-tier distant LOD tile mesher (LOD 1, 2, 3)
    for (const i32 level : {1, 2, 3}) {
        const LodMeshData lodMesh = buildLodTileMesh(gen, LodTileKey{level, 1, -1});
        CHECK(!lodMesh.empty());
        CHECK(lodMesh.indices.size() % 3U == 0U);
        CHECK(lodMesh.boundsMax.x > lodMesh.boundsMin.x);
        CHECK(lodMesh.boundsMax.z > lodMesh.boundsMin.z);
        for (const u32 idx : lodMesh.indices) {
            CHECK(idx < lodMesh.vertices.size());
        }
    }

    // 5. Universal half-slab support + slab-aware culling & terrain generation
    CHECK(isSlab(makeSlab(BlockId::Grass)));
    CHECK(isSlab(makeSlab(BlockId::Stone)));
    CHECK(baseBlock(makeSlab(BlockId::Stone)) == BlockId::Stone);
    CHECK(blockTopHeight(makeSlab(BlockId::Grass)) == 0.5f);
    CHECK(blockTopHeight(BlockId::Grass) == 1.0f);
    CHECK(!isSlab(makeSlab(BlockId::Air)));

    // Full block at (2, 2, 2) beside a slab at (3, 2, 2):
    // - Slab's -X face is culled by the full block (5 faces = 30 indices)
    // - Full block's +X face stays visible above the slab (6 faces = 36 indices) -> total 66 indices!
    auto slabPair = std::make_shared<Chunk>();
    slabPair->set(2, 2, 2, BlockId::Grass);
    slabPair->set(3, 2, 2, makeSlab(BlockId::Grass));
    slabPair->recomputeSolidCount();
    const ChunkMeshData slabPairMesh = buildChunkMesh(*slabPair);
    CHECK(slabPairMesh.indices.size() == 66U);

    // Terrain generator must produce at least some 0.5m surface slabs across a 16x16 column
    bool foundSlab = false;
    for (const u8 s : col.surfaceIsSlab) {
        if (s != 0U) {
            foundSlab = true;
            break;
        }
    }
    CHECK(foundSlab);

    // 6. Procedural 3D Tree skeleton generation (Oak & Pine)
    const TreeSkeleton oakSkel = buildDynamicTreeSkeleton(TreeSpecies::Oak, 42U, 1.0f, 1.0f);
    CHECK(!oakSkel.branches.empty());
    CHECK(!oakSkel.foliage.empty());
    const TreeSkeleton pineSkel = buildDynamicTreeSkeleton(TreeSpecies::Pine, 99U, 1.0f, 1.1f);
    CHECK(!pineSkel.branches.empty());
    CHECK(!pineSkel.foliage.empty());

    // 7. Macro D8 River Hydrology + Water Force + WaterMesher tests
    const auto riverReg = gen.hydrology()->getOrBuildRegion(RegionCoord{0, 0});
    CHECK(riverReg != nullptr);
    CHECK(!riverReg->segments.empty());
    for (const RiverSegment& seg : riverReg->segments) {
        CHECK(seg.end.y <= seg.start.y + 1e-3f); // Monotonic downhill flow!
        CHECK(seg.dischargeQ > 0.0f);
        CHECK(seg.speedMs > 0.0f);
        CHECK(seg.hydraulicPowerKw > 0.0f);
    }
    const RiverSegment& sampleSeg = riverReg->segments.front();
    const glm::vec3 mid = (sampleSeg.start + sampleSeg.end) * 0.5f;
    const WaterForceSample ws = gen.sampleWaterForce(mid.x, mid.z);
    CHECK(ws.hasWater);
    CHECK(ws.isRiver);
    CHECK(ws.dischargeQ > 0.0f);
    CHECK(ws.hydraulicPowerKw > 0.0f);
    CHECK(glm::length(ws.flowVelocity) > 0.5f);

    const ColumnCoord riverColCoord{
        floorDiv(static_cast<i32>(std::floor(mid.x)), kChunkSize),
        floorDiv(static_cast<i32>(std::floor(mid.z)), kChunkSize),
    };
    const SurfaceColumn riverCol = gen.generateSurfaceColumn(riverColCoord);
    const WaterMeshData waterMesh = buildColumnWaterMesh(riverCol);
    CHECK(!waterMesh.empty());
    for (const u32 idx : waterMesh.indices) {
        CHECK(idx < waterMesh.vertices.size());
    }

    // 8. 1-block & 2-block GrassSystem + Aquatic Plants (Cattails, Reeds, Seagrass, LilyPads) tests
    std::size_t shortGrassCount = 0;
    std::size_t tallGrassCount = 0;
    std::size_t aquaticPlantCount = 0;
    for (i32 gz = -4; gz <= 4; ++gz) {
        for (i32 gx = -4; gx <= 4; ++gx) {
            const SurfaceColumn gCol = gen.generateSurfaceColumn(ColumnCoord{gx, gz});
            const ColumnGrassResult gRes = generateColumnGrass(1337, gCol, 0);
            for (const GrassInstanceData& gi : gRes.instances) {
                const f32 h = gi.heightYawVar.x;
                const i32 layer = static_cast<i32>(std::lround(gi.heightYawVar.z));
                const i32 lx = std::clamp(static_cast<i32>(std::floor(gi.posAndScale.x)) - gx * kChunkSize, 0, kChunkSize - 1);
                const i32 lz = std::clamp(static_cast<i32>(std::floor(gi.posAndScale.z)) - gz * kChunkSize, 0, kChunkSize - 1);
                const std::size_t cIdx = SurfaceColumn::indexOf(lx, lz);
                if (layer >= 4) {
                    ++aquaticPlantCount;
                    if (layer == 6 && gCol.hasWater[cIdx] != 0U) {
                        // Submerged seagrass must stay below water surface
                        CHECK(gi.posAndScale.y + h <= gCol.waterSurfaceY[cIdx] + 0.15f);
                    }
                } else {
                    if (h < 1.2f) ++shortGrassCount;
                    else if (h >= 1.4f) ++tallGrassCount;
                    CHECK(gCol.hasWater[cIdx] == 0U);
                }
            }
            aquaticPlantCount += gRes.lilyPads.size();
        }
    }
    CHECK(shortGrassCount > 0U);
    CHECK(tallGrassCount > 0U);
    CHECK(aquaticPlantCount > 0U);

    // 9. Next-Gen 16-Biome diversity, flat plains + colossal eroded mountains, Smart Scenic Spawn & all 30 BlockIds
    std::array<bool, kBiomeCount> seenBiomes{};
    i32 maxPeakY = -100;
    int flatPlainSamples = 0;
    for (i32 bz = -6000; bz <= 6000; bz += 500) {
        for (i32 bx = -6000; bx <= 6000; bx += 500) {
            const BiomeId b = gen.sampleBiomeAt(static_cast<f32>(bx), static_cast<f32>(bz));
            seenBiomes[static_cast<std::size_t>(b)] = true;
            const i32 sy = gen.sampleSurfaceHeight(bx, bz);
            maxPeakY = std::max(maxPeakY, sy);
            if (sy >= 1 && sy <= 14) {
                ++flatPlainSamples;
            }
        }
    }
    int distinctBiomes = 0;
    for (const bool seen : seenBiomes) {
        if (seen) ++distinctBiomes;
    }
    CHECK(distinctBiomes >= 8);
    CHECK(flatPlainSamples > 10);
    CHECK(maxPeakY >= 100);

    // Smart Scenic Spawn must select a finite, non-submerged panorama position
    const ScenicSpawn scenic = gen.findScenicSpawn();
    const WaterForceSample spawnWs = gen.sampleWaterForce(scenic.cameraPos.x, scenic.cameraPos.z);
    CHECK(!spawnWs.hasWater);
    CHECK(scenic.cameraPos.y > static_cast<f32>(gen.sampleSurfaceHeight(
        static_cast<i32>(std::floor(scenic.cameraPos.x)),
        static_cast<i32>(std::floor(scenic.cameraPos.z)))));

    // Continuous watercolor grass tint bounds check
    for (i32 lz = 0; lz < kChunkSize; lz += 4) {
        for (i32 lx = 0; lx < kChunkSize; lx += 4) {
            const glm::vec3 t = col.grassTintAt(lx, lz);
            CHECK(t.r >= 0.0f && t.r <= 1.0f);
            CHECK(t.g >= 0.0f && t.g <= 1.0f);
            CHECK(t.b >= 0.0f && t.b <= 1.0f);
        }
    }

    Chunk allBlocksChunk;
    for (u8 id = 1U; id <= kMaxBlockId; ++id) {
        allBlocksChunk.set(static_cast<i32>(id % 16U), 2, static_cast<i32>(id / 16U) * 2, static_cast<BlockId>(id));
    }
    allBlocksChunk.recomputeSolidCount();
    const ChunkMeshData allBlocksMesh = buildChunkMesh(allBlocksChunk, ChunkCoord{0, 0, 0});
    CHECK(!allBlocksMesh.empty());
    for (const ChunkVertex& v : allBlocksMesh.vertices) {
        CHECK(v.uv.x >= 0.0f && v.uv.x <= 1.0f);
        CHECK(v.uv.y >= 0.0f && v.uv.y <= 1.0f);
    }

    // 10. Block names & shape-aware heights (all 30 blocks: full block = 1.0m, slab = 0.5m)
    for (u8 id = 1U; id <= kMaxBlockId; ++id) {
        const BlockId b = static_cast<BlockId>(id);
        CHECK(blockName(b)[0] != '\0');
        CHECK(blockTopHeight(b) == 1.0f);
        CHECK(blockTopHeight(makeSlab(b)) == 0.5f);
    }

    // 11. Dynamic WindSystem: open flat plains, leeward mountain wind-shadow, exposed peak & cave shelter
    {
        WindConfig wCfg{};
        wCfg.baseBearingFromDeg = 270.0f; // Pure West (-X) wind blowing East (+X)
        wCfg.bearingDriftAmpDeg = 0.0f;
        wCfg.baseSpeedMs = 10.0f;
        wCfg.gustAmpMs = 0.0f;
        const WindSystem windSys{wCfg};

        const auto flatHeight = [](f32, f32) noexcept { return 0.0f; };
        const WindSample openSample = windSys.sampleAt(glm::vec3{0.0f, 15.0f, 0.0f}, 0.0f, flatHeight);
        CHECK(std::strcmp(openSample.compassFrom, "W") == 0);
        CHECK(openSample.shelterFactor < 0.05f);
        CHECK(openSample.localSpeedMs > openSample.globalSpeedMs * 0.90f);

        // Standing leeward (East) behind a 120m mountain wall upwind (West: x < -20)
        const auto mountainWall = [](f32 wx, f32) noexcept { return (wx <= -20.0f) ? 120.0f : 0.0f; };
        const WindSample leeSample = windSys.sampleAt(glm::vec3{0.0f, 15.0f, 0.0f}, 0.0f, mountainWall);
        CHECK(leeSample.terrainShelter >= 0.65f);
        CHECK(leeSample.shelterFactor >= 0.65f);
        CHECK(leeSample.localSpeedMs < leeSample.globalSpeedMs * 0.40f);
        CHECK(std::strcmp(leeSample.exposureLabel, "SHELTERED") == 0);

        // High exposed mountain peak (Y = 180m, flat terrain upwind)
        const WindSample peakSample = windSys.sampleAt(glm::vec3{0.0f, 180.0f, 0.0f}, 0.0f, flatHeight);
        CHECK(peakSample.shelterFactor < 0.05f);
        CHECK(peakSample.localSpeedMs > peakSample.globalSpeedMs * 1.25f);

        // Inside a cave (solid ceiling overhead)
        const auto caveRoof = [](i32, i32 wy, i32) noexcept { return wy >= 17; };
        const WindSample caveSample = windSys.sampleAt(glm::vec3{0.0f, 15.0f, 0.0f}, 0.0f, flatHeight, caveRoof);
        CHECK(caveSample.shelterFactor >= 0.85f);
        CHECK(std::strcmp(caveSample.exposureLabel, "CAVE") == 0);
    }

    // 12. Dynamic Temperature & 3D Air-Block Thermodynamics (Lapse Rate, Wind Chill, Buoyancy, Insulation, Wind Advection)
    {
        // A. Macro climate: Desert > SnowPeaks, Altitude Lapse Rate, Wind Chill
        const f32 desertNoon = ThermoSystem::sampleAmbientTempC({0.0f, 10.0f, 0.0f}, BiomeId::Desert, 0.35f, 0.85f, 5.0f, false);
        const f32 peakNoon = ThermoSystem::sampleAmbientTempC({0.0f, 200.0f, 0.0f}, BiomeId::SnowPeaks, 0.35f, 0.85f, 195.0f, false);
        CHECK(desertNoon > peakNoon + 35.0f);

        const f32 seaMeadow = ThermoSystem::sampleAmbientTempC({0.0f, 0.0f, 0.0f}, BiomeId::Meadow, 0.25f, 0.7f, 0.0f, false);
        const f32 highMeadow = ThermoSystem::sampleAmbientTempC({0.0f, 200.0f, 0.0f}, BiomeId::Meadow, 0.25f, 0.7f, 200.0f, false);
        CHECK(seaMeadow - highMeadow > 12.0f);

        const f32 feelsColdWind = ThermoSystem::computeFeelsLikeC(5.0f, 12.0f);
        CHECK(feelsColdWind < 2.0f);

        // B. 3D Air-Block Buoyancy & Realistic Campfire Profile (420°C core, ~100°C at +1m, ~35-50°C at 1m side)
        ThermoSystem thermo;
        WindSample calmWind{};
        calmWind.localSpeedMs = 0.0f;
        calmWind.globalFlowDirXZ = glm::vec2{1.0f, 0.0f};
        const auto flatBiome = [](f32, f32) noexcept { return BiomeId::Meadow; };
        const auto flatGround = [](f32, f32) noexcept { return 0.0f; };
        const auto openAir = [](i32, i32, i32) noexcept { return BlockId::Air; };

        thermo.addEmitter(HeatEmitter{glm::ivec3{0, 10, 0}, 170.0f, 0.85f});
        for (int s = 0; s < 35; ++s) {
            thermo.step(0.1f, glm::vec3{0.0f, 10.0f, 0.0f}, 0.25f, 0.5f, calmWind, flatBiome, flatGround, openAir);
        }
        const f32 tempAbove = thermo.sampleGridTempC(glm::vec3{0.5f, 14.5f, 0.5f}, 18.0f);
        const f32 tempBelow = thermo.sampleGridTempC(glm::vec3{0.5f, 6.5f, 0.5f}, 18.0f);
        const f32 tempSide1m = thermo.sampleGridTempC(glm::vec3{1.5f, 10.5f, 0.5f}, 18.0f);
        const f32 tempSide5m = thermo.sampleGridTempC(glm::vec3{5.5f, 10.5f, 0.5f}, 18.0f);
        CHECK(tempAbove > tempBelow + 4.0f);
        CHECK(tempSide1m >= 32.0f && tempSide1m <= 60.0f);
        CHECK(tempSide5m < tempSide1m - 12.0f);

        // C. Wall Insulation (Stone wall at x = 2 blocks heat compared to open air at x = -3)
        ThermoSystem wallThermo;
        const auto stoneWall = [](i32 wx, i32, i32) noexcept {
            return (wx == 2) ? BlockId::Stone : BlockId::Air;
        };
        wallThermo.addEmitter(HeatEmitter{glm::ivec3{0, 10, 0}, 170.0f, 0.85f});
        for (int s = 0; s < 30; ++s) {
            wallThermo.step(0.1f, glm::vec3{0.0f, 10.0f, 0.0f}, 0.25f, 0.5f, calmWind, flatBiome, flatGround, stoneWall);
        }
        const f32 behindWall = wallThermo.sampleGridTempC(glm::vec3{3.5f, 10.5f, 0.5f}, 18.0f);
        const f32 openSide = wallThermo.sampleGridTempC(glm::vec3{-2.5f, 10.5f, 0.5f}, 18.0f);
        CHECK(openSide > behindWall + 2.0f);

        // D. Wind Advection (strong Eastward +X wind pushes heat plume downwind to +X vs upwind -X!)
        ThermoSystem windThermo;
        WindSample strongEastWind{};
        strongEastWind.localSpeedMs = 12.0f;
        strongEastWind.globalFlowDirXZ = glm::vec2{1.0f, 0.0f};
        windThermo.addEmitter(HeatEmitter{glm::ivec3{0, 10, 0}, 170.0f, 0.85f});
        for (int s = 0; s < 30; ++s) {
            windThermo.step(0.1f, glm::vec3{0.0f, 10.0f, 0.0f}, 0.25f, 0.5f, strongEastWind, flatBiome, flatGround, openAir);
        }
        const f32 downwindT = windThermo.sampleGridTempC(glm::vec3{4.5f, 11.5f, 0.5f}, 18.0f);
        const f32 upwindT = windThermo.sampleGridTempC(glm::vec3{-3.5f, 11.5f, 0.5f}, 18.0f);
        CHECK(downwindT > upwindT + 4.0f);
    }

    // 13. Thread-safe ChunkWorld::setBlock (Place, Slab, Raycast Pick, Break & Boundary Remesh)
    {
        ChunkWorldConfig cwCfg{};
        cwCfg.workerThreads = 1;
        ChunkWorld world{cwCfg};

        std::vector<CompletedChunkMesh> meshes;
        // Place a full Stone block at (15, 40, 5) — right on the +X chunk boundary!
        CHECK(world.setBlock(15, 40, 5, BlockId::Stone, meshes));
        CHECK(world.getBlock(15, 40, 5) == BlockId::Stone);
        CHECK(!meshes.empty());
        CHECK(!meshes.front().mesh.empty());

        // Place an adjacent Granite Slab in the neighbor chunk at (16, 40, 5) -> triggers BOTH chunks to remesh!
        meshes.clear();
        const BlockId graniteSlab = makeSlab(BlockId::Granite);
        CHECK(world.setBlock(16, 40, 5, graniteSlab, meshes));
        CHECK(world.getBlock(16, 40, 5) == graniteSlab);
        CHECK(meshes.size() == 2U); // Edited chunk (1,2,0) + touched boundary neighbor (0,2,0)!

        // Raycast pick from above onto the Granite Slab must return exact slab BlockId & 0.5m height AABB
        const auto slabHit = world.raycastBlock(glm::vec3{16.5f, 43.0f, 5.5f}, glm::vec3{0.0f, -1.0f, 0.0f}, 8.0f);
        CHECK(slabHit.has_value());
        if (slabHit.has_value()) {
            CHECK(slabHit->block == graniteSlab);
            CHECK(slabHit->blockPos == glm::ivec3(16, 40, 5));
            CHECK(slabHit->boxMin.y == 40.0f);
            CHECK(slabHit->boxMax.y == 40.5f);
        }

        // Top Slab [0.5..1.0] placement & raycast AABB check
        const BlockId stoneTopSlab = makeTopSlab(BlockId::Stone);
        CHECK(isSlab(stoneTopSlab) && isTopSlab(stoneTopSlab) && !isBottomSlab(stoneTopSlab));
        CHECK(blockMinHeight(stoneTopSlab) == 0.5f && blockTopHeight(stoneTopSlab) == 1.0f);
        meshes.clear();
        CHECK(world.setBlock(18, 40, 5, stoneTopSlab, meshes));
        const auto topSlabHit = world.raycastBlock(glm::vec3{18.5f, 38.0f, 5.5f}, glm::vec3{0.0f, 1.0f, 0.0f}, 8.0f);
        CHECK(topSlabHit.has_value());
        if (topSlabHit.has_value()) {
            CHECK(topSlabHit->block == stoneTopSlab);
            CHECK(topSlabHit->boxMin.y == 40.5f);
            CHECK(topSlabHit->boxMax.y == 41.0f);
        }

        // Break the Granite Slab -> returns Air and removes empty chunk cleanly
        meshes.clear();
        CHECK(world.setBlock(16, 40, 5, BlockId::Air, meshes));
        CHECK(world.getBlock(16, 40, 5) == BlockId::Air);
        CHECK(meshes.size() == 2U); // Empty mesh for (1,2,0) + remesh for boundary neighbor (0,2,0)
    }

    // 14. 2-Tier Sparse Soil Chemistry (NPK + pH): Natural baselines, 4-byte encoding, sparse overrides & cleanup
    {
        CHECK(sizeof(CompactSoilData) == 4U);
        CHECK(isSoilBlock(BlockId::Grass));
        CHECK(isSoilBlock(makeSlab(BlockId::Mud)));
        CHECK(isSoilBlock(makeTopSlab(BlockId::Podzol)));
        CHECK(!isSoilBlock(BlockId::Stone));
        CHECK(!isSoilBlock(BlockId::Air));

        const CompactSoilData enc = SoilSystem::encode(73.0f, 44.0f, 81.0f, 6.35f);
        const SoilData dec = SoilSystem::decode(enc, true);
        CHECK(dec.nitrogen == 73.0f);
        CHECK(dec.phosphorus == 44.0f);
        CHECK(dec.potassium == 81.0f);
        CHECK(std::abs(dec.ph - 6.35f) <= 0.026f);

        SoilSystem soil;
        const SoilData podzol = soil.getSoil(10, 5, 10, BlockId::Podzol, BiomeId::Taiga, false);
        const SoilData clay = soil.getSoil(10, 5, 10, BlockId::Clay, BiomeId::Meadow, false);
        const SoilData litter = soil.getSoil(10, 5, 10, BlockId::ForestLitter, BiomeId::TemperateForest, true);
        const SoilData sand = soil.getSoil(10, 5, 10, BlockId::Sand, BiomeId::Desert, false);
        CHECK(podzol.ph < 5.5f);
        CHECK(clay.ph > 6.8f);
        CHECK(litter.nitrogen > sand.nitrogen + 40.0f);
        CHECK(soil.modifiedCount() == 0U);

        // Sparse override persists only at the amended voxel and clears cleanly
        const SoilData amended = soil.applyAmendment(
            glm::ivec3{10, 5, 10}, BlockId::Sand, BiomeId::Desert, false, 30.0f, 20.0f, 15.0f, -1.0f);
        CHECK(amended.isModified);
        CHECK(soil.modifiedCount() == 1U);
        const SoilData reread = soil.getSoil(10, 5, 10, BlockId::Sand, BiomeId::Desert, false);
        CHECK(reread.isModified);
        CHECK(reread.nitrogen > sand.nitrogen + 25.0f);
        const SoilData neighbor = soil.getSoil(11, 5, 10, BlockId::Sand, BiomeId::Desert, false);
        CHECK(!neighbor.isModified);

        soil.clearSoilAt(glm::ivec3{10, 5, 10});
        CHECK(soil.modifiedCount() == 0U);
    }

    if (gFailures > 0) {
        std::fprintf(stderr, "Tests FAILED: %d assertion(s) failed.\n", gFailures);
        return 1;
    }
    std::printf(
        "All voxel_core_tests passed (surface cubic chunk cy=%d: %zu verts, %zu tris).\n",
        surfaceCy,
        surfMesh.vertices.size(),
        surfMesh.indices.size() / 3U);
    return 0;
}
