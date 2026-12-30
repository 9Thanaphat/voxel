#include "core/Crafting.hpp"
#include "core/ToolItem.hpp"
#include "core/Types.hpp"
#include "gfx/BbModel.hpp"
#include "world/Blueprint.hpp"
#include "world/Chunk.hpp"
#include "world/ChunkMesher.hpp"
#include "world/ChunkWorld.hpp"
#include "world/CropSystem.hpp"
#include "world/DynamicWaterSystem.hpp"
#include "world/GrassSystem.hpp"
#include "world/GroundPropSystem.hpp"
#include "world/ProceduralStructure.hpp"
#include "world/Schematic.hpp"
#include "world/LodWorld.hpp"
#include "world/RiverHydrology.hpp"
#include "world/SoilSystem.hpp"
#include "world/TerrainGenerator.hpp"
#include "world/ThermoSystem.hpp"
#include "world/TreeSystem.hpp"
#include "world/VoronoiFracture.hpp"
#include "world/WaterMesher.hpp"
#include "world/WindSystem.hpp"
#include "world/WorldStorage.hpp"
#include "world/MeleeCombat.hpp"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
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

    // 7. Macro D8 River Hydrology + Water Force + WaterMesher tests (on continental spawn region!)
    const ScenicSpawn testSpawn = gen.findScenicSpawn();
    const RegionCoord spawnRegCoord{
        floorDiv(static_cast<i32>(std::floor(testSpawn.cameraPos.x)), kRiverRegionSize),
        floorDiv(static_cast<i32>(std::floor(testSpawn.cameraPos.z)), kRiverRegionSize),
    };
    const auto riverReg = gen.hydrology()->getOrBuildRegion(spawnRegCoord);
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
    const WaterForceSample directWs = riverReg->sampleRiverAt(mid.x, mid.z, mid.y + 4.0f);
    CHECK(directWs.hasWater);
    CHECK(directWs.isRiver);
    CHECK(directWs.dischargeQ > 0.0f);
    CHECK(directWs.hydraulicPowerKw > 0.0f);
    CHECK(glm::length(directWs.flowVelocity) > 0.5f);

    // Also verify end-to-end meander-warped sampleWaterForce + WaterMesher on a live river point
    glm::vec3 liveRiverPt = mid;
    WaterForceSample ws{};
    for (const RiverSegment& seg : riverReg->segments) {
        const glm::vec3 p = (seg.start + seg.end) * 0.5f;
        const WaterForceSample cand = gen.sampleWaterForce(p.x, p.z);
        if (cand.hasWater && cand.isRiver && cand.dischargeQ > 0.0f) {
            liveRiverPt = p;
            ws = cand;
            break;
        }
    }
    CHECK(ws.hasWater);
    CHECK(ws.isRiver);
    CHECK(ws.dischargeQ > 0.0f);
    CHECK(ws.hydraulicPowerKw > 0.0f);
    CHECK(glm::length(ws.flowVelocity) > 0.5f);

    const ColumnCoord riverColCoord{
        floorDiv(static_cast<i32>(std::floor(liveRiverPt.x)), kChunkSize),
        floorDiv(static_cast<i32>(std::floor(liveRiverPt.z)), kChunkSize),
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
        const f32 expectedTop = isTilledFarmland(b) ? 0.94f : (isScaffold(b) ? 0.96f : 1.0f);
        CHECK(blockTopHeight(b) == expectedTop);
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
        CHECK(sizeof(CompactSoilData) == 5U);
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

    // 15. Hybrid Local Dynamic 3D Voxel Water (canal inflow, 3D waterfall drop, damming/draining & meshing)
    {
        DynamicWaterSystem dw;
        bool damPlaced = false;
        // Synthetic canal: macro ocean at x <= 0 (surface Y = 0.35), dug 1-wide trench at x = 1..5, y = 0, z = 0,
        // and a 3-block vertical pit at x = 5, y = -1..-3, z = 0!
        auto sampleBlock = [&](i32 x, i32 y, i32 z) noexcept -> BlockId {
            if (x <= 0 && y >= 0) return BlockId::Air;
            if (damPlaced && x == 1 && y == 0 && z == 0) return BlockId::Dirt;
            if (z == 0 && y == 0 && x >= 1 && x <= 5) return BlockId::Air;
            if (z == 0 && x == 5 && y >= -3 && y <= -1) return BlockId::Air;
            return BlockId::Stone;
        };
        auto sampleMacro = [](f32 wx, f32 /*wz*/) noexcept -> WaterForceSample {
            WaterForceSample s{};
            if (wx < 1.0f) {
                s.hasWater = true;
                s.waterSurfaceY = 0.35f;
                s.depth = 4.0f;
            }
            return s;
        };

        dw.onBlockBroken(glm::ivec3{1, 0, 0}, sampleBlock, sampleMacro);
        for (int i = 0; i < 20; ++i) {
            dw.step(0.15f, sampleBlock, sampleMacro, 0);
        }
        CHECK(dw.levelAt(glm::ivec3{1, 0, 0}) == 8U);
        CHECK(dw.levelAt(glm::ivec3{5, 0, 0}) == 8U);   // Canal fills all the way to x=5!
        CHECK(dw.levelAt(glm::ivec3{5, -3, 0}) == 8U);  // 3D waterfall drops straight into pit!

        const WaterMeshData dMesh = dw.buildMesh(sampleBlock);
        CHECK(!dMesh.empty());
        CHECK(dw.sampleWaterAt(glm::vec3{3.5f, 0.2f, 0.5f}).hasWater);

        // Dam the canal mouth at (1, 0, 0) -> downstream canal & pit must drain cleanly to 0!
        damPlaced = true;
        dw.onBlockPlaced(glm::ivec3{1, 0, 0});
        for (int i = 0; i < 80; ++i) {
            dw.step(0.15f, sampleBlock, sampleMacro, 0);
        }
        CHECK(dw.activeCellCount() == 0U);
    }

    // 16. Schematic Capture, Save (.vschem) & Load round-trip (preserving Full Blocks & Top/Bottom Slabs!)
    {
        auto samplePad = [](i32 x, i32 y, i32 z) noexcept -> BlockId {
            if (x == 5 && y == 1 && z == 7) return BlockId::Stone;
            if (x == 6 && y == 1 && z == 7) return makeSlab(BlockId::OakLog);
            if (x == 6 && y == 2 && z == 8) return makeTopSlab(BlockId::Limestone);
            return BlockId::Air;
        };
        const SchematicData cap = captureSchematicRegion(glm::ivec3{0, 1, 0}, glm::ivec3{10, 5, 10}, samplePad, "test_hut");
        CHECK(cap.sizeX == 2);
        CHECK(cap.sizeY == 2);
        CHECK(cap.sizeZ == 2);
        CHECK(cap.voxels.size() == 3U);

        const std::filesystem::path tmpPath = std::filesystem::temp_directory_path() / "voxel_test_hut.vschem";
        CHECK(saveSchematicFile(tmpPath, cap));
        const auto loaded = loadSchematicFile(tmpPath);
        CHECK(loaded.has_value());
        CHECK(loaded->voxels.size() == 3U);
        CHECK(loaded->voxels[0].block == BlockId::Stone);
        CHECK(loaded->voxels[1].block == makeSlab(BlockId::OakLog));
        CHECK(loaded->voxels[2].block == makeTopSlab(BlockId::Limestone));
        std::error_code ec;
        std::filesystem::remove(tmpPath, ec);
    }

    if (gFailures > 0) {
        std::fprintf(stderr, "Tests FAILED: %d assertion(s) failed.\n", gFailures);
        return 1;
    }
    // -----------------------------------------------------------------------
    // 17) Procedural Structure Generation 4-Pass Pipeline & Undo/Redo History
    // -----------------------------------------------------------------------
    {
        std::unordered_map<glm::ivec3, BlockId, Ivec3Hash> mockWorld;
        auto getBlock = [&](i32 x, i32 y, i32 z) noexcept -> BlockId {
            if (const auto it = mockWorld.find(glm::ivec3{x, y, z}); it != mockWorld.end()) {
                return it->second;
            }
            return (y <= 0) ? BlockId::Stone : BlockId::Air;
        };
        auto setBlock = [&](i32 x, i32 y, i32 z, BlockId b) -> bool {
            mockWorld[glm::ivec3{x, y, z}] = b;
            return true;
        };

        ProceduralStructurePipeline pipeline{};
        StructureRuleSet rules{};
        ZoneStroke stroke{};
        stroke.strokeId = 42ULL;
        stroke.kind = StructureKind::MedievalCastle;
        stroke.startCorner = glm::ivec3{12, 4, 2};
        stroke.endCorner = glm::ivec3{24, 4, 14};

        const std::vector<VoxelEdit> editsA = pipeline.generate(stroke, rules, 9001ULL, getBlock);
        const std::vector<VoxelEdit> editsB = pipeline.generate(stroke, rules, 9001ULL, getBlock);
        if (editsA.empty() || editsA.size() != editsB.size()) {
            std::fprintf(stderr, "Test 17 failed: deterministic castle generation mismatch\n");
            return 1;
        }

        bool hasPierAtY1 = false;
        bool hasMerlonTop = false;
        const auto& pal = rules.palette;
        for (std::size_t i = 0; i < editsA.size(); ++i) {
            if (editsA[i].pos != editsB[i].pos || editsA[i].block != editsB[i].block) {
                std::fprintf(stderr, "Test 17 failed: non-deterministic edit at index %zu\n", i);
                return 1;
            }
            const BlockId base = baseBlock(editsA[i].block);
            if (base != BlockId::Air) {
                const bool allowed = (base == pal.stoneDark || base == pal.stoneMid || base == pal.stoneCracked || base == pal.stoneLight ||
                                      base == pal.woodDark || base == pal.woodLight ||
                                      base == pal.roof || base == pal.moss);
                if (!allowed) {
                    std::fprintf(stderr, "Test 17 failed: block %s violated constrained palette\n", blockName(base));
                    return 1;
                }
            }
            if (editsA[i].pos.y == 1 && isSolidBlock(editsA[i].block)) {
                hasPierAtY1 = true;
            }
            if (editsA[i].pos.y == 4 + rules.castle.wallHeight + 1 && isSolidBlock(editsA[i].block)) {
                hasMerlonTop = true;
            }
        }
        if (!hasPierAtY1 || !hasMerlonTop) {
            std::fprintf(stderr, "Test 17 failed: missing piers (%d) or merlons (%d)\n",
                         static_cast<int>(hasPierAtY1), static_cast<int>(hasMerlonTop));
            return 1;
        }

        StructureHistory history{};
        const std::size_t applied = history.commitStroke(stroke, editsA, getBlock, setBlock);
        if (applied == 0U || !history.canUndo() || history.canRedo()) {
            std::fprintf(stderr, "Test 17 failed: commitStroke state invalid\n");
            return 1;
        }
        const std::size_t undone = history.undo(setBlock);
        if (undone != applied || history.canUndo() || !history.canRedo()) {
            std::fprintf(stderr, "Test 17 failed: undo state invalid\n");
            return 1;
        }
        for (const VoxelEdit& e : editsA) {
            if (e.pos.y > 0 && getBlock(e.pos.x, e.pos.y, e.pos.z) != BlockId::Air) {
                std::fprintf(stderr, "Test 17 failed: undo left dirty voxel at (%d,%d,%d)\n", e.pos.x, e.pos.y, e.pos.z);
                return 1;
            }
        }
        const std::size_t redone = history.redo(setBlock);
        if (redone != applied || !history.canUndo() || history.canRedo()) {
            std::fprintf(stderr, "Test 17 failed: redo state invalid\n");
            return 1;
        }
    }

    // -----------------------------------------------------------------------
    // 18) Top-Down Polyline/Polygon Uniform-Thickness Castle & Courtyard
    // -----------------------------------------------------------------------
    {
        std::unordered_map<glm::ivec3, BlockId, Ivec3Hash> mockWorld;
        auto getBlock = [&](i32 x, i32 y, i32 z) noexcept -> BlockId {
            if (const auto it = mockWorld.find(glm::ivec3{x, y, z}); it != mockWorld.end()) {
                return it->second;
            }
            return (y <= 0) ? BlockId::Stone : BlockId::Air;
        };

        ProceduralStructurePipeline pipeline{};
        StructureRuleSet rules{};
        ZoneStroke poly{};
        poly.strokeId = 77ULL;
        poly.kind = StructureKind::MedievalCastle;
        // 5-node pentagonal fortress with diagonal walls + closed courtyard
        poly.waypoints = {
            glm::ivec3{4, 1, 4},
            glm::ivec3{18, 1, 4},
            glm::ivec3{20, 1, 14},
            glm::ivec3{11, 1, 20},
            glm::ivec3{3, 1, 14},
        };
        poly.closedLoop = true;

        const std::vector<VoxelEdit> edits = pipeline.generate(poly, rules, 4242ULL, getBlock);
        if (edits.size() < 400U) {
            std::fprintf(stderr, "Test 18 failed: polygon castle generated too few edits (%zu)\n", edits.size());
            return 1;
        }
        bool hasGateOpening = false;
        bool hasCourtyardPaving = false;
        const auto& pal = rules.palette;
        for (const VoxelEdit& e : edits) {
            const BlockId base = baseBlock(e.block);
            if (base == BlockId::Air) {
                hasGateOpening = true;
            } else {
                const bool allowed = (base == pal.stoneDark || base == pal.stoneMid || base == pal.stoneCracked || base == pal.stoneLight ||
                                      base == pal.woodDark || base == pal.woodLight ||
                                      base == pal.roof || base == pal.moss);
                if (!allowed) {
                    std::fprintf(stderr, "Test 18 failed: block %s violated constrained palette\n", blockName(base));
                    return 1;
                }
            }
            if (e.pos.y == 1 && isSlab(e.block)) {
                hasCourtyardPaving = true;
            }
        }
        if (!hasGateOpening || !hasCourtyardPaving) {
            std::fprintf(stderr, "Test 18 failed: missing gate (%d) or courtyard paving (%d)\n",
                         static_cast<int>(hasGateOpening), static_cast<int>(hasCourtyardPaving));
            return 1;
        }
    }

    // -----------------------------------------------------------------------
    // 19) Soil Moisture & 10-Stage Rice Crop Growth System
    // -----------------------------------------------------------------------
    {
        SoilSystem soilSys{};
        const SoilData drySand = soilSys.getSoil(0, 1, 0, BlockId::Sand, BiomeId::Desert, false);
        const SoilData wetFarm = soilSys.getSoil(5, 1, 5, BlockId::Farmland, BiomeId::Meadow, true);
        if (drySand.moisture >= 30.0f || wetFarm.moisture < 70.0f) {
            std::fprintf(stderr, "Test 19 failed: unexpected moisture dry=%.1f wet=%.1f\n",
                         drySand.moisture, wetFarm.moisture);
            return 1;
        }

        CropSystem crops{};
        const glm::ivec3 farmPos{5, 1, 5};
        if (!crops.plantRice(farmPos) || crops.plantRice(farmPos)) {
            std::fprintf(stderr, "Test 19 failed: plantRice duplicate check failed\n");
            return 1;
        }

        auto blockFn = [&](i32 x, i32 y, i32 z) noexcept -> BlockId {
            return (x == farmPos.x && y == farmPos.y && z == farmPos.z) ? BlockId::Farmland : BlockId::Air;
        };
        auto biomeFn = [](f32, f32) noexcept -> BiomeId { return BiomeId::Meadow; };
        auto nearWaterFn = [](i32, i32, i32) noexcept -> bool { return true; };
        auto tempFn = [](const glm::vec3&) noexcept -> f32 { return 25.0f; };

        // Simulate irrigated warm daytime growth -> should reach Stage 9 (MATURE)
        for (int tick = 0; tick < 600; ++tick) {
            crops.step(0.25f, 0.7f, soilSys, blockFn, biomeFn, nearWaterFn, tempFn);
        }
        const CropInstance* grown = crops.findAt(farmPos);
        if (!grown || grown->stage != kRiceStageCount - 1U) {
            std::fprintf(stderr, "Test 19 failed: rice did not reach Stage 9 MATURE (stage=%u)\n",
                         grown ? static_cast<unsigned>(grown->stage) : 99U);
            return 1;
        }

        std::vector<ShardVertex> cropVerts;
        crops.appendRenderVertices(cropVerts, 1.5f, {1.0f, 0.0f}, 6.0f);
        if (cropVerts.empty()) {
            std::fprintf(stderr, "Test 19 failed: appendRenderVertices produced no geometry\n");
            return 1;
        }
        const auto hit = crops.raycast({5.5f, 2.8f, 5.5f}, {0.0f, -1.0f, 0.0f}, 4.0f);
        if (!hit.has_value() || hit->stage != 9U) {
            std::fprintf(stderr, "Test 19 failed: crop raycast missed mature rice\n");
            return 1;
        }
    }

    // -----------------------------------------------------------------------
    // 20) Flint Tools (Knife/Axe only) & Shared Metal/Alloy Tool Catalog
    // -----------------------------------------------------------------------
    {
        const std::vector<HotbarItem> catalog = buildAllCreativeItems();
        std::size_t flintCount = 0U;
        std::size_t metalToolCount = 0U;
        for (const HotbarItem& item : catalog) {
            if (item.isTool()) {
                if (isFlintOnlyTool(item.tool)) {
                    ++flintCount;
                    CHECK(item.metal == MetalType::Flint);
                } else {
                    ++metalToolCount;
                    CHECK(isMetalTool(item.tool));
                }
                CHECK(!item.displayName().empty());
            }
        }
        CHECK(flintCount == 2U); // ONLY Flint Knife & Flint Axe
        CHECK(metalToolCount == kMetalToolKinds.size() * kAllMetals.size()); // 5 tools x 7 metals = 35
        CHECK(HotbarItem::fromTool(ToolKind::FlintKnife, MetalType::Steel).displayName() == "FLINT KNIFE");
        CHECK(HotbarItem::fromTool(ToolKind::MetalHoe, MetalType::TinBronze).displayName() == "TIN BRONZE HOE");
        CHECK(HotbarItem::fromTool(ToolKind::MetalSword, MetalType::Steel).displayName() == "STEEL SWORD");
    }

    // -----------------------------------------------------------------------
    // 21) Procedural Phase 2 — Tool #2 Terraced Farmland + Live Rice Crops
    // -----------------------------------------------------------------------
    {
        std::unordered_map<glm::ivec3, BlockId, Ivec3Hash> mockWorld;
        auto getBlock = [&](i32 x, i32 y, i32 z) noexcept -> BlockId {
            if (const auto it = mockWorld.find(glm::ivec3{x, y, z}); it != mockWorld.end()) {
                return it->second;
            }
            return (y <= 0) ? BlockId::Stone : BlockId::Air;
        };
        auto setBlock = [&](i32 x, i32 y, i32 z, BlockId b) -> bool {
            mockWorld[glm::ivec3{x, y, z}] = b;
            return true;
        };

        ProceduralStructurePipeline pipeline{};
        StructureRuleSet rules{};
        ZoneStroke farm{};
        farm.strokeId = 201ULL;
        farm.kind = StructureKind::Farmland;
        farm.startCorner = glm::ivec3{2, 4, 2}; // Floating at y=4 -> must build terraced retaining walls down to y=1!
        farm.endCorner = glm::ivec3{16, 4, 16};

        const StructureBakeOutput outA = pipeline.generateOutput(farm, rules, 7777ULL, getBlock);
        const StructureBakeOutput outB = pipeline.generateOutput(farm, rules, 7777ULL, getBlock);
        CHECK(!outA.voxels.empty());
        CHECK(outA.voxels.size() == outB.voxels.size());
        CHECK(outA.crops.size() >= 30U); // Must emit live 10-stage Rice crops!

        bool hasRetainingPier = false;
        bool hasFarmlandBlock = false;
        for (const VoxelEdit& e : outA.voxels) {
            if (e.pos.y == 1 && isSolidBlock(e.block)) hasRetainingPier = true;
            if (baseBlock(e.block) == BlockId::Farmland) hasFarmlandBlock = true;
        }
        CHECK(hasRetainingPier);
        CHECK(hasFarmlandBlock);

        // Verify full side-effect commit + undo + redo
        CropSystem crops{};
        StructureHistory hist{};
        const std::size_t applied = hist.commitOutput(
            farm,
            outA,
            getBlock,
            setBlock,
            [&](const std::vector<CropSpawnIntent>& cs, const std::vector<PropSpawnIntent>&) {
                for (const auto& c : cs) (void)crops.plantRice(c.soilPos, c.initialStage);
            });
        CHECK(applied > 0U);
        CHECK(crops.count() == outA.crops.size());

        const std::size_t reverted = hist.undo(
            setBlock,
            [&](const std::vector<CropSpawnIntent>& cs, const std::vector<PropSpawnIntent>&) {
                for (const auto& c : cs) (void)crops.removeAt(c.soilPos);
            });
        CHECK(reverted == applied);
        CHECK(crops.count() == 0U);
    }

    // -----------------------------------------------------------------------
    // 22) Procedural Phase 2 — Tool #3 Medieval Village + Reroll + Delete
    // -----------------------------------------------------------------------
    {
        std::unordered_map<glm::ivec3, BlockId, Ivec3Hash> mockWorld;
        auto getBlock = [&](i32 x, i32 y, i32 z) noexcept -> BlockId {
            if (const auto it = mockWorld.find(glm::ivec3{x, y, z}); it != mockWorld.end()) {
                return it->second;
            }
            return (y <= 0) ? BlockId::Stone : BlockId::Air;
        };
        auto setBlock = [&](i32 x, i32 y, i32 z, BlockId b) -> bool {
            mockWorld[glm::ivec3{x, y, z}] = b;
            return true;
        };

        ProceduralStructurePipeline pipeline{};
        StructureRuleSet rules{};
        ZoneStroke vil{};
        vil.strokeId = 301ULL;
        vil.kind = StructureKind::MedievalVillage;
        vil.startCorner = glm::ivec3{0, 1, 0};
        vil.endCorner = glm::ivec3{30, 1, 28};

        const StructureBakeOutput out = pipeline.generateOutput(vil, rules, 8888ULL, getBlock);
        CHECK(out.voxels.size() >= 800U); // Road spine + plaza well + multiple Tudor cottages!
        CHECK(!out.props.empty());        // Village square campfire / firewood piles!

        bool hasRoof = false;
        bool hasLimestone = false;
        for (const VoxelEdit& e : out.voxels) {
            const BlockId b = baseBlock(e.block);
            if (b == BlockId::Basalt || b == BlockId::PinePlanks || b == BlockId::OchreTerracotta) hasRoof = true;
            if (b == BlockId::Limestone) hasLimestone = true;
        }
        CHECK(hasRoof);
        CHECK(hasLimestone);

        StructureHistory hist{};
        const std::size_t applied = hist.commitOutput(vil, out, getBlock, setBlock);
        CHECK(applied > 0U);
        const std::size_t removed = hist.removeStrokeAt(0U, setBlock);
        CHECK(removed == applied);
        CHECK(hist.activeStrokes().empty());
        CHECK(hist.canRedo());
    }

    // -----------------------------------------------------------------------
    // 23) Automatic World-Gen Settlement Planner (Zero Manual Dragging!)
    // -----------------------------------------------------------------------
    {
        auto flatMeadowH = [](i32, i32) noexcept -> i32 { return 12; };
        auto meadowBiome = [](f32, f32) noexcept -> BiomeId { return BiomeId::Meadow; };
        auto dryLand = [](f32, f32) noexcept -> bool { return false; };

        const auto plansA = planWorldSettlementsInRegion(0, 0, 1337ULL, flatMeadowH, meadowBiome, dryLand);
        const auto plansB = planWorldSettlementsInRegion(0, 0, 1337ULL, flatMeadowH, meadowBiome, dryLand);
        CHECK(!plansA.empty());
        CHECK(plansA.size() == plansB.size());
        CHECK(plansA[0].anchorPos == plansB[0].anchorPos);
        CHECK(!plansA[0].strokes.empty());

        // Must reject ocean regions cleanly!
        auto oceanBiome = [](f32, f32) noexcept -> BiomeId { return BiomeId::DeepOcean; };
        const auto oceanPlans = planWorldSettlementsInRegion(0, 0, 1337ULL, flatMeadowH, oceanBiome, dryLand);
        CHECK(oceanPlans.empty());
    }

    // -----------------------------------------------------------------------
    // 24) Architectural Shapes: Wall (Centered) & Vertical Slab (N/S/W/E)
    // -----------------------------------------------------------------------
    {
        const BlockId wallX = makeWall(BlockId::StoneBrick, false);
        const BlockId wallZ = makeWall(BlockId::StoneBrick, true);
        const BlockId vsN   = makeVertSlab(BlockId::OakPlanks, BlockShape::VertSlabNorth);
        const BlockId vsS   = makeVertSlab(BlockId::OakPlanks, BlockShape::VertSlabSouth);
        const BlockId vsW   = makeVertSlab(BlockId::OakPlanks, BlockShape::VertSlabWest);
        const BlockId vsE   = makeVertSlab(BlockId::OakPlanks, BlockShape::VertSlabEast);

        CHECK(isWall(wallX) && isWall(wallZ) && !isSlab(wallX) && !isFullBlock(wallX));
        CHECK(isVertSlab(vsN) && isVertSlab(vsS) && isVertSlab(vsW) && isVertSlab(vsE));
        CHECK(baseBlock(wallX) == BlockId::StoneBrick);
        CHECK(baseBlock(vsE) == BlockId::OakPlanks);
        CHECK(!isWall(makeWall(BlockId::Air, false)));
        CHECK(!isVertSlab(makeVertSlab(BlockId::Air, BlockShape::VertSlabEast)));

        // Canonical item normalization for Hotbar break/pick ("ทุบแล้วได้ตามที่วาง")
        CHECK(canonicalItemBlock(wallZ) == wallX);
        CHECK(canonicalItemBlock(vsE) == vsN);
        CHECK(canonicalItemBlock(makeTopSlab(BlockId::Stone)) == makeSlab(BlockId::Stone));
        CHECK(canonicalItemBlock(BlockId::Stone) == BlockId::Stone);
        CHECK(HotbarItem::fromBlock(wallX).displayName() == "STONE BRICK WALL");
        CHECK(HotbarItem::fromBlock(vsN).displayName() == "OAK PLANKS VERT SLAB");

        // Radial mode index round-trip (0=Full, 1=Slab, 2=Wall, 3=VertSlab, 4=Stair, 5=Roof)
        for (i32 m = 0; m < kPlacementModeCount; ++m) {
            const BlockId shaped = makeBlockForPlacementMode(BlockId::StoneBrick, m);
            CHECK(blockPlacementModeIndex(shaped) == m);
            CHECK(baseBlock(shaped) == BlockId::StoneBrick);
        }

        // Exact local AABB geometry verification
        const BlockLocalBounds bWX = blockLocalBounds(wallX);
        CHECK(bWX.minX == 0.0f && bWX.maxX == 1.0f && bWX.minZ == 0.25f && bWX.maxZ == 0.75f);
        const BlockLocalBounds bWZ = blockLocalBounds(wallZ);
        CHECK(bWZ.minX == 0.25f && bWZ.maxX == 0.75f && bWZ.minZ == 0.0f && bWZ.maxZ == 1.0f);
        const BlockLocalBounds bVN = blockLocalBounds(vsN);
        CHECK(bVN.minZ == 0.0f && bVN.maxZ == 0.5f);
        const BlockLocalBounds bVS = blockLocalBounds(vsS);
        CHECK(bVS.minZ == 0.5f && bVS.maxZ == 1.0f);
        const BlockLocalBounds bVW = blockLocalBounds(vsW);
        CHECK(bVW.minX == 0.0f && bVW.maxX == 0.5f);
        const BlockLocalBounds bVE = blockLocalBounds(vsE);
        CHECK(bVE.minX == 0.5f && bVE.maxX == 1.0f);

        // Meshing & internal seam culling verification (2 touching WallX must cull internal end-caps!)
        auto singleWall = std::make_shared<Chunk>();
        singleWall->set(4, 4, 4, wallX);
        singleWall->recomputeSolidCount();
        const ChunkMeshData singleWallMesh = buildChunkMesh(*singleWall, ChunkCoord{0, 0, 0}, ChunkNeighbors{}, nullptr);
        CHECK(singleWallMesh.vertices.size() == 24U); // 6 visible faces * 4 verts
        for (const ChunkVertex& v : singleWallMesh.vertices) {
            CHECK(v.pos.x >= 4.0f - 1e-4f && v.pos.x <= 5.0f + 1e-4f);
            CHECK(v.pos.z >= 4.25f - 1e-4f && v.pos.z <= 4.75f + 1e-4f);
            CHECK(v.uv.x >= 0.0f && v.uv.x <= 1.0f && v.uv.y >= 0.0f && v.uv.y <= 1.0f);
        }

        auto pairedWall = std::make_shared<Chunk>();
        pairedWall->set(4, 4, 4, wallX);
        pairedWall->set(5, 4, 4, wallX);
        pairedWall->recomputeSolidCount();
        const ChunkMeshData pairedMesh = buildChunkMesh(*pairedWall, ChunkCoord{0, 0, 0}, ChunkNeighbors{}, nullptr);
        CHECK(pairedMesh.vertices.size() == 40U); // 10 faces (2 internal end-caps culled!)

        auto vertSlabPair = std::make_shared<Chunk>();
        vertSlabPair->set(4, 4, 4, vsN);
        vertSlabPair->set(5, 4, 4, vsN);
        vertSlabPair->set(4, 4, 3, vsS); // Kisses vsN cleanly on z=4 boundary!
        vertSlabPair->recomputeSolidCount();
        const ChunkMeshData vsMesh = buildChunkMesh(*vertSlabPair, ChunkCoord{0, 0, 0}, ChunkNeighbors{}, nullptr);
        CHECK(vsMesh.vertices.size() == 56U); // 3*6 - 4 internal kissing faces = 14 faces * 4 verts!

        // Exact-shape Voronoi fracture bounds check
        std::vector<VoronoiShard> wallShards;
        spawnVoronoiBlockFracture(glm::ivec3{2, 3, 4}, wallX, 12345U, wallShards);
        CHECK(!wallShards.empty());
        for (const VoronoiShard& sh : wallShards) {
            CHECK(sh.pos.z >= 4.24f && sh.pos.z <= 4.76f);
        }

        // Schematic 16-bit save/load round-trip + legacy 8-bit slab auto-migration!
        const std::filesystem::path shapePath = std::filesystem::temp_directory_path() / "voxel_test_shapes.vschem";
        SchematicData sd{};
        sd.name = "shapes";
        sd.sizeX = 4; sd.sizeY = 2; sd.sizeZ = 4;
        sd.voxels = {
            {0, 0, 0, wallX},
            {1, 0, 0, wallZ},
            {2, 0, 0, vsE},
            {3, 0, 0, makeTopSlab(BlockId::Limestone)},
        };
        CHECK(saveSchematicFile(shapePath, sd));
        const auto loadedShapes = loadSchematicFile(shapePath);
        CHECK(loadedShapes.has_value());
        if (loadedShapes.has_value()) {
            CHECK(loadedShapes->voxels.size() == 4U);
            CHECK(loadedShapes->voxels[0].block == wallX);
            CHECK(loadedShapes->voxels[1].block == wallZ);
            CHECK(loadedShapes->voxels[2].block == vsE);
            CHECK(loadedShapes->voxels[3].block == makeTopSlab(BlockId::Limestone));
        }

        // Legacy 8-bit .vschem slab compatibility (0x86 = bottom Stone slab, 0xC6 = top Stone slab)
        const std::filesystem::path legacyPath = std::filesystem::temp_directory_path() / "voxel_test_legacy.vschem";
        {
            std::ofstream out(legacyPath, std::ios::binary | std::ios::trunc);
            out << "VSCHEM 1 3 1 1 3\n"
                << "0 0 0 6\n"
                << "1 0 0 134\n"
                << "2 0 0 198\n";
        }
        const auto loadedLegacy = loadSchematicFile(legacyPath);
        CHECK(loadedLegacy.has_value());
        if (loadedLegacy.has_value()) {
            CHECK(loadedLegacy->voxels.size() == 3U);
            CHECK(loadedLegacy->voxels[0].block == BlockId::Stone);
            CHECK(loadedLegacy->voxels[1].block == makeSlab(BlockId::Stone));
            CHECK(loadedLegacy->voxels[2].block == makeTopSlab(BlockId::Stone));
        }
        std::error_code ec;
        std::filesystem::remove(shapePath, ec);
        std::filesystem::remove(legacyPath, ec);

        // -------------------------------------------------------------------
        // 25) Wall Auto-Corner L-Join + Stair + 45-deg Pitched Roof + Corners
        // -------------------------------------------------------------------
        // Wall L-Corner (South + East): corner block MUST have zero north/west stub (< 0.25)!
        const BlockBoxList lBoxes = resolveWallBoxes(wallZ, BlockId::Air, wallZ, BlockId::Air, wallX);
        CHECK(lBoxes.count == 3U); // Core + South arm + East arm
        for (u8 i = 0U; i < lBoxes.count; ++i) {
            CHECK(lBoxes.boxes[i].minX >= 0.25f - 1e-4f);
            CHECK(lBoxes.boxes[i].minZ >= 0.25f - 1e-4f);
        }
        auto lCornerChunk = std::make_shared<Chunk>();
        lCornerChunk->set(4, 4, 4, wallZ); // Corner
        lCornerChunk->set(4, 4, 5, wallZ); // South arm neighbor
        lCornerChunk->set(5, 4, 4, wallX); // East arm neighbor
        lCornerChunk->recomputeSolidCount();
        const ChunkMeshData lCornerMesh = buildChunkMesh(*lCornerChunk, ChunkCoord{0, 0, 0}, ChunkNeighbors{}, nullptr);
        CHECK(!lCornerMesh.vertices.empty());
        for (const ChunkVertex& v : lCornerMesh.vertices) {
            // Nothing in the L-corner may protrude past x < 4.25 or z < 4.25!
            CHECK(v.pos.x >= 4.25f - 1e-4f);
            CHECK(v.pos.z >= 4.25f - 1e-4f);
            CHECK(v.uv.x >= 0.0f && v.uv.x <= 1.0f && v.uv.y >= 0.0f && v.uv.y <= 1.0f);
        }

        // Stairs (Normal, Top, Auto Outer/Inner Corners)
        const BlockId stN = makeStair(BlockId::OakPlanks, BlockShape::StairNorth);
        const BlockId stW = makeStair(BlockId::OakPlanks, BlockShape::StairWest);
        const BlockId stTopE = makeStair(BlockId::OakPlanks, BlockShape::StairTopEast);
        CHECK(isStair(stN) && isBottomStair(stN) && !isTopStair(stN));
        CHECK(isStair(stTopE) && isTopStair(stTopE));
        CHECK(canonicalItemBlock(stTopE) == stN);
        CHECK(HotbarItem::fromBlock(stN).displayName() == "OAK PLANKS STAIR");
        CHECK(resolveDirectionalCorner(stN, stW, BlockId::Air, BlockId::Air, BlockId::Air) == CornerKind::OuterLeft);
        CHECK(resolveDirectionalCorner(stN, BlockId::Air, stW, BlockId::Air, BlockId::Air) == CornerKind::InnerLeft);

        auto stairChunk = std::make_shared<Chunk>();
        stairChunk->set(4, 4, 4, stN);
        stairChunk->set(4, 4, 3, stW);
        stairChunk->set(6, 4, 4, stTopE);
        stairChunk->recomputeSolidCount();
        const ChunkMeshData stairMesh = buildChunkMesh(*stairChunk, ChunkCoord{0, 0, 0}, ChunkNeighbors{}, nullptr);
        CHECK(!stairMesh.vertices.empty());
        for (const ChunkVertex& v : stairMesh.vertices) {
            CHECK(v.uv.x >= 0.0f && v.uv.x <= 1.0f && v.uv.y >= 0.0f && v.uv.y <= 1.0f);
        }

        // 45-deg Pitched Roof (Straight, Outer Hip Corner, Inner Valley Corner, Sloped Normals & Voronoi!)
        const BlockId rfN = makeRoof(BlockId::Basalt, BlockShape::RoofNorth);
        const BlockId rfW = makeRoof(BlockId::Basalt, BlockShape::RoofWest);
        const BlockId rfE = makeRoof(BlockId::Basalt, BlockShape::RoofEast);
        CHECK(isRoof(rfN) && baseBlock(rfN) == BlockId::Basalt);
        CHECK(canonicalItemBlock(rfE) == rfN);
        CHECK(HotbarItem::fromBlock(rfN).displayName() == "BASALT ROOF");
        CHECK(std::abs(roofSurfaceY(BlockShape::RoofNorth, CornerKind::Straight, 0.5f, 0.0f) - 1.0f) < 1e-4f);
        CHECK(std::abs(roofSurfaceY(BlockShape::RoofNorth, CornerKind::Straight, 0.5f, 0.5f) - 0.5f) < 1e-4f);
        CHECK(std::abs(roofSurfaceY(BlockShape::RoofNorth, CornerKind::Straight, 0.5f, 1.0f) - 0.0f) < 1e-4f);
        CHECK(resolveDirectionalCorner(rfN, rfW, BlockId::Air, BlockId::Air, BlockId::Air) == CornerKind::OuterLeft);
        CHECK(resolveDirectionalCorner(rfN, BlockId::Air, rfE, BlockId::Air, BlockId::Air) == CornerKind::InnerRight);

        auto roofChunk = std::make_shared<Chunk>();
        roofChunk->set(4, 4, 4, rfN); // OuterLeft Hip corner (meets rfW at back!)
        roofChunk->set(4, 4, 3, rfW);
        roofChunk->set(6, 4, 4, rfN); // Straight roof
        roofChunk->set(8, 4, 4, rfN); // InnerRight Valley corner (meets rfE at front!)
        roofChunk->set(8, 4, 5, rfE);
        roofChunk->recomputeSolidCount();
        const ChunkMeshData roofMesh = buildChunkMesh(*roofChunk, ChunkCoord{0, 0, 0}, ChunkNeighbors{}, nullptr);
        CHECK(!roofMesh.vertices.empty());
        bool foundSlopedNormal = false;
        for (const ChunkVertex& v : roofMesh.vertices) {
            if (v.normal.y > 0.65f && v.normal.y < 0.76f) {
                foundSlopedNormal = true;
            }
            CHECK(v.uv.x >= 0.0f && v.uv.x <= 1.0f && v.uv.y >= 0.0f && v.uv.y <= 1.0f);
        }
        CHECK(foundSlopedNormal);

        std::vector<VoronoiShard> roofShards;
        spawnVoronoiBlockFracture(glm::ivec3{4, 4, 4}, rfN, 54321U, roofShards);
        CHECK(!roofShards.empty());

        // -------------------------------------------------------------------
        // 26) Architectural Pillar + Seamless Wall-Pillar-Wall Auto-Bridging
        // -------------------------------------------------------------------
        const BlockId pil = makePillar(BlockId::StoneBrick);
        CHECK(isPillar(pil) && baseBlock(pil) == BlockId::StoneBrick);
        CHECK(canonicalItemBlock(pil) == pil);
        CHECK(HotbarItem::fromBlock(pil).displayName() == "STONE BRICK PILLAR");
        CHECK(wallConnectsToNeighbor(pil, 1, 0) && wallConnectsToNeighbor(pil, 0, -1));

        // Standalone Pillar = 1 centered 0.75m square column
        const BlockBoxList soloPil = resolvePillarBoxes(BlockId::Air, BlockId::Air, BlockId::Air, BlockId::Air);
        CHECK(soloPil.count == 1U);
        CHECK(soloPil.boxes[0].minX == 0.125f && soloPil.boxes[0].maxX == 0.875f);

        // Pillar placed between 2 Walls (West & East) sprouts seamless W & E connector arms!
        const BlockBoxList bridgePil = resolvePillarBoxes(BlockId::Air, BlockId::Air, wallX, wallX);
        CHECK(bridgePil.count == 3U); // Core + West arm + East arm
        CHECK(bridgePil.boxes[1].minX == 0.0f && bridgePil.boxes[1].maxX == 0.125f);
        CHECK(bridgePil.boxes[2].minX == 0.875f && bridgePil.boxes[2].maxX == 1.0f);

        // Mesh Wall - Pillar - Wall row and verify valid UVs & seamless bridging
        auto pilChunk = std::make_shared<Chunk>();
        pilChunk->set(3, 4, 4, wallX);
        pilChunk->set(4, 4, 4, pil);
        pilChunk->set(5, 4, 4, wallX);
        pilChunk->recomputeSolidCount();
        const ChunkMeshData pilMesh = buildChunkMesh(*pilChunk, ChunkCoord{0, 0, 0}, ChunkNeighbors{}, nullptr);
        CHECK(!pilMesh.vertices.empty());
        for (const ChunkVertex& v : pilMesh.vertices) {
            CHECK(v.uv.x >= 0.0f && v.uv.x <= 1.0f && v.uv.y >= 0.0f && v.uv.y <= 1.0f);
        }

        // -------------------------------------------------------------------
        // 27) Two-Handed Axe Wood Chop (axe_chop) & Normal Strike (axe_attack)
        // -------------------------------------------------------------------
#ifdef VOXEL_ASSETS_DIR
        {
            const std::filesystem::path playerModelPath = std::filesystem::path(VOXEL_ASSETS_DIR) / "models" / "player.bbmodel";
            CHECK(std::filesystem::exists(playerModelPath));
            const BbModelData pm = loadBbModel(playerModelPath);
            CHECK(!pm.bones.empty());
            CHECK(pm.findAnimation("axe_chop") != nullptr);
            CHECK(pm.findAnimation("axe_attack") != nullptr);

            const i32 rArmIdx = pm.findBone("arm_lower_r");
            const i32 lArmIdx = pm.findBone("arm_lower_l");
            const i32 torsoIdx = pm.findBone("torso");
            CHECK(rArmIdx >= 0 && lArmIdx >= 0 && torsoIdx >= 0);

            std::vector<glm::mat4> matsWindup, matsStrike, matsAttack;
            BbPoseInput pWind{};
            pWind.actionAnim = PlayerActionAnim::AxeChop;
            pWind.swingProgress01 = 0.436f; // Peak two-handed wind-up
            evaluateBbPose(pm, pWind, matsWindup);

            BbPoseInput pStrike{};
            pStrike.actionAnim = PlayerActionAnim::AxeChop;
            pStrike.swingProgress01 = 0.590f; // Peak horizontal-diagonal impact
            evaluateBbPose(pm, pStrike, matsStrike);

            BbPoseInput pAtk{};
            pAtk.actionAnim = PlayerActionAnim::AxeAttack;
            pAtk.swingProgress01 = 0.524f; // Normal overhead-diagonal cleave
            evaluateBbPose(pm, pAtk, matsAttack);

            const glm::vec3 rPalmWind = glm::vec3(matsWindup[static_cast<std::size_t>(rArmIdx)] * glm::vec4(0.0f, -0.28f, -0.05f, 1.0f));
            const glm::vec3 rPalmStrike = glm::vec3(matsStrike[static_cast<std::size_t>(rArmIdx)] * glm::vec4(0.0f, -0.28f, -0.05f, 1.0f));
            const glm::vec3 lPalmStrike = glm::vec3(matsStrike[static_cast<std::size_t>(lArmIdx)] * glm::vec4(0.0f, -0.28f, -0.05f, 1.0f));
            const glm::vec3 rPalmAtk = glm::vec3(matsAttack[static_cast<std::size_t>(rArmIdx)] * glm::vec4(0.0f, -0.28f, -0.05f, 1.0f));

            // Wind-up pulls right hand strongly right (+X) and high (+Y); Strike whips across to left (-X) and forward (-Z)!
            CHECK(rPalmWind.x > 0.25f);
            CHECK(rPalmWind.y > rPalmStrike.y + 0.20f);
            CHECK(rPalmStrike.x < 0.0f);
            // Two-handed grip: left hand stays tightly close to right hand during chop impact!
            CHECK(glm::length(lPalmStrike - rPalmStrike) < 0.22f);
            // Normal attack cleave produces a distinct pose from the two-handed wood chop
            CHECK(glm::length(rPalmAtk - rPalmStrike) > 0.05f);
        }
#endif

        // -------------------------------------------------------------------
        // 28) Axe-Tier Tree Felling (3-5 Chops by Axe Material) & Trunk Raycast
        // -------------------------------------------------------------------
        CHECK(axeChopsToFell(MetalType::Flint) == 5U);
        CHECK(axeChopsToFell(MetalType::Copper) == 4U);
        CHECK(axeChopsToFell(MetalType::TinBronze) == 4U);
        CHECK(axeChopsToFell(MetalType::Iron) == 3U);
        CHECK(axeChopsToFell(MetalType::Steel) == 3U);

        const auto trunkHit = raycastTreeTrunk(
            glm::vec3{0.0f, 1.2f, 3.0f},
            glm::vec3{0.0f, 0.0f, -1.0f},
            7.5f,
            glm::vec3{0.0f, 0.0f, 0.0f},
            0.35f,
            4.0f);
        CHECK(trunkHit.has_value());
        if (trunkHit.has_value()) {
            CHECK(std::abs(trunkHit->distance - 2.65f) < 0.05f);
            CHECK(std::abs(trunkHit->point.y - 1.2f) < 0.05f);
        }
        const auto trunkMiss = raycastTreeTrunk(
            glm::vec3{2.0f, 1.2f, 3.0f},
            glm::vec3{0.0f, 0.0f, -1.0f},
            7.5f,
            glm::vec3{0.0f, 0.0f, 0.0f},
            0.35f,
            4.0f);
        CHECK(!trunkMiss.has_value());

        // -------------------------------------------------------------------
        // 29) All 10 Tree-Species Log Blocks (Types, Blueprint, Creative, Atlas UVs & Firewood Textures)
        // -------------------------------------------------------------------
        const std::array<BlockId, 10> allSpeciesLogs{{
            BlockId::OakLog,
            BlockId::PineLog,
            BlockId::BirchLog,
            BlockId::MapleLog,
            BlockId::SakuraLog,
            BlockId::AcaciaLog,
            BlockId::WillowLog,
            BlockId::RedwoodLog,
            BlockId::CypressLog,
            BlockId::DeadwoodLog,
        }};
        const std::vector<HotbarItem> creativeAll = buildAllCreativeItems();
        for (const BlockId logId : allSpeciesLogs) {
            CHECK(isLogBlock(logId));
            CHECK(isLogBlock(makeSlab(logId)));
            CHECK(matchesMaterialCategory(logId, MaterialCategory::Log));
            CHECK(!matchesMaterialCategory(logId, MaterialCategory::Stone));
            CHECK(std::string(blockName(logId)).find("LOG") != std::string::npos);
            const bool inCreative = std::any_of(
                creativeAll.begin(),
                creativeAll.end(),
                [&](const HotbarItem& item) noexcept {
                    return item.isBlock() && item.block == logId;
                });
            CHECK(inCreative);
        }
        CHECK(!isLogBlock(BlockId::Stone));
        CHECK(!isLogBlock(BlockId::OakPlanks));

        // Mesh a chunk containing all 7 new species logs and verify UVs stay in [0..1]
        {
            Chunk logChunk{};
            for (std::size_t i = 3U; i < allSpeciesLogs.size(); ++i) {
                logChunk.set(static_cast<i32>(i), 4, 4, allSpeciesLogs[i]);
            }
            const ChunkMeshData logMesh = buildChunkMesh(logChunk, ChunkCoord{0, 0, 0});
            CHECK(!logMesh.vertices.empty());
            for (const ChunkVertex& v : logMesh.vertices) {
                CHECK(v.uv.x >= 0.0f && v.uv.x <= 1.0f);
                CHECK(v.uv.y >= 0.0f && v.uv.y <= 1.0f);
            }
        }

#ifdef VOXEL_ASSETS_DIR
        {
            const std::filesystem::path modelsDir = std::filesystem::path(VOXEL_ASSETS_DIR) / "models";
            const std::array<const char*, 10> expectedTex{{
                "firewood_oak.png",
                "firewood_pine.png",
                "firewood_birch.png",
                "firewood_maple.png",
                "firewood_sakura.png",
                "firewood_acacia.png",
                "firewood_willow.png",
                "firewood_redwood.png",
                "firewood_cypress.png",
                "firewood_deadwood.png",
            }};
            for (const char* texFile : expectedTex) {
                CHECK(std::filesystem::exists(modelsDir / texFile));
            }

            // ---------------------------------------------------------------
            // 30) All 7 Blockbench Tool Models (.bbmodel + .png textures)
            // ---------------------------------------------------------------
            const std::filesystem::path toolsDir = modelsDir / "tools";
            const std::array<const char*, 7> expectedTools{{
                "flint_knife",
                "flint_axe",
                "metal_axe",
                "metal_pickaxe",
                "metal_shovel",
                "metal_hoe",
                "metal_sword",
            }};
            for (const char* toolBase : expectedTools) {
                const std::filesystem::path bbPath = toolsDir / (std::string(toolBase) + ".bbmodel");
                const std::filesystem::path pngPath = toolsDir / (std::string(toolBase) + ".png");
                CHECK(std::filesystem::exists(bbPath));
                CHECK(std::filesystem::exists(pngPath));
                const BbModelData tm = loadBbModel(bbPath);
                const i32 hIdx = tm.findBone("handle");
                const i32 bIdx = tm.findBone("blade");
                CHECK(hIdx >= 0 && bIdx >= 0);
                if (hIdx >= 0 && bIdx >= 0) {
                    const BbBone& hBone = tm.bones[static_cast<std::size_t>(hIdx)];
                    const BbBone& bBone = tm.bones[static_cast<std::size_t>(bIdx)];
                    CHECK(!hBone.vertices.empty() && !hBone.indices.empty());
                    CHECK(!bBone.vertices.empty() && !bBone.indices.empty());
                    for (const BbVertex& v : hBone.vertices) {
                        CHECK(v.uv.x >= 0.0f && v.uv.x <= 1.0f);
                        CHECK(v.uv.y >= 0.0f && v.uv.y <= 1.0f);
                    }
                    for (const BbVertex& v : bBone.vertices) {
                        CHECK(v.uv.x >= 0.0f && v.uv.x <= 1.0f);
                        CHECK(v.uv.y >= 0.0f && v.uv.y <= 1.0f);
                    }
                }
            }

            // ---------------------------------------------------------------
            // 31) Pickaxe Overhead Mining Animation (FK) & 3-5 Hit Tier Durability
            // ---------------------------------------------------------------
            CHECK(pickaxeHitsToBreak(MetalType::Copper) == 5U);
            CHECK(pickaxeHitsToBreak(MetalType::TinBronze) == 4U);
            CHECK(pickaxeHitsToBreak(MetalType::BismuthBronze) == 4U);
            CHECK(pickaxeHitsToBreak(MetalType::BlackBronze) == 4U);
            CHECK(pickaxeHitsToBreak(MetalType::Iron) == 3U);
            CHECK(pickaxeHitsToBreak(MetalType::MeteoriticIron) == 3U);
            CHECK(pickaxeHitsToBreak(MetalType::Steel) == 3U);

            std::vector<VoronoiShard> chipShards;
            spawnVoronoiChipBurst(glm::ivec3{4, 8, 4}, glm::ivec3{0, 1, 0}, BlockId::Stone, 12345U, 5U, chipShards);
            CHECK(chipShards.size() == 5U);
            for (const VoronoiShard& sh : chipShards) {
                CHECK(!sh.localVerts.empty());
                CHECK(sh.vel.y > 0.5f);
            }

            // Minecraft-style 10-Stage Pixelated Block Breaking Crack Overlay
            std::vector<ShardVertex> carvedLight, carvedHeavy;
            buildCarvedVoronoiBlockMesh(glm::ivec3{4, 8, 4}, glm::ivec3{0, 1, 0}, BlockId::Stone, 0.25f, carvedLight);
            buildCarvedVoronoiBlockMesh(glm::ivec3{4, 8, 4}, glm::ivec3{0, 1, 0}, BlockId::Stone, 0.85f, carvedHeavy);
            CHECK(!carvedLight.empty());
            CHECK(!carvedHeavy.empty());
            CHECK(carvedHeavy.size() > carvedLight.size()); // More Minecraft crack pixels at higher damage!
            for (const ShardVertex& v : carvedHeavy) {
                CHECK(v.uv.x >= 0.0f && v.uv.x <= 1.0f);
                CHECK(v.uv.y >= 0.0f && v.uv.y <= 1.0f);
            }

            // ChunkMesher skipWorldBlock cleanly hides the carved voxel & exposes neighbor faces
            {
                Chunk c{};
                c.set(5, 5, 5, BlockId::Stone);
                c.set(6, 5, 5, BlockId::Stone);
                const ChunkMeshData intactMesh = buildChunkMesh(c, ChunkCoord{0, 0, 0});
                const ChunkMeshData skippedMesh = buildChunkMesh(c, ChunkCoord{0, 0, 0}, {}, nullptr, glm::ivec3{5, 5, 5});
                CHECK(!intactMesh.vertices.empty());
                CHECK(!skippedMesh.vertices.empty());
                CHECK(skippedMesh.indices.size() < intactMesh.indices.size());
            }

            const std::filesystem::path playerBbPath = modelsDir / "player.bbmodel";
            if (std::filesystem::exists(playerBbPath)) {
                const BbModelData pm2 = loadBbModel(playerBbPath);
                CHECK(pm2.findAnimation("pickaxe_mine") != nullptr);
                const i32 rIdx = pm2.findBone("arm_lower_r");
                const i32 lIdx = pm2.findBone("arm_lower_l");
                CHECK(rIdx >= 0 && lIdx >= 0);

                std::vector<glm::mat4> matsPickWind, matsPickHit;
                BbPoseInput pkWind{};
                pkWind.actionAnim = PlayerActionAnim::PickaxeMine;
                pkWind.swingProgress01 = 0.421f; // Peak overhead wind-up (0.32s / 0.76s)
                evaluateBbPose(pm2, pkWind, matsPickWind);

                BbPoseInput pkHit{};
                pkHit.actionAnim = PlayerActionAnim::PickaxeMine;
                pkHit.swingProgress01 = 0.566f; // Overhead strike impact (0.43s / 0.76s)
                evaluateBbPose(pm2, pkHit, matsPickHit);

                const glm::vec3 rPalmW = glm::vec3(matsPickWind[static_cast<std::size_t>(rIdx)] * glm::vec4(0.0f, -0.28f, -0.05f, 1.0f));
                const glm::vec3 lPalmW = glm::vec3(matsPickWind[static_cast<std::size_t>(lIdx)] * glm::vec4(0.0f, -0.28f, -0.05f, 1.0f));
                const glm::vec3 rPalmH = glm::vec3(matsPickHit[static_cast<std::size_t>(rIdx)] * glm::vec4(0.0f, -0.28f, -0.05f, 1.0f));
                const glm::vec3 lPalmH = glm::vec3(matsPickHit[static_cast<std::size_t>(lIdx)] * glm::vec4(0.0f, -0.28f, -0.05f, 1.0f));

                // Wind-up raises hands high overhead (> 0.55m higher than strike impact!)
                CHECK(rPalmW.y > rPalmH.y + 0.55f);
                // Two-handed shaft grip stays tightly paired at both overhead wind-up and impact!
                CHECK(glm::length(lPalmW - rPalmW) < 0.20f);
                CHECK(glm::length(lPalmH - rPalmH) < 0.24f);

                // -----------------------------------------------------------
                // 32) Shovel Dig, Hoe Till & Knife Cattail-Cutting Animations (FK)
                // -----------------------------------------------------------
                CHECK(shovelHitsToBreak(MetalType::Copper) == 3U);
                CHECK(shovelHitsToBreak(MetalType::TinBronze) == 2U);
                CHECK(shovelHitsToBreak(MetalType::BismuthBronze) == 2U);
                CHECK(shovelHitsToBreak(MetalType::BlackBronze) == 2U);
                CHECK(shovelHitsToBreak(MetalType::Iron) == 1U);
                CHECK(shovelHitsToBreak(MetalType::MeteoriticIron) == 1U);
                CHECK(shovelHitsToBreak(MetalType::Steel) == 1U);

                CHECK(pm2.findAnimation("shovel_dig") != nullptr);
                CHECK(pm2.findAnimation("hoe_till") != nullptr);
                CHECK(pm2.findAnimation("knife_cut") != nullptr);

                auto evalPalms = [&](PlayerActionAnim anim, f32 p01) {
                    std::vector<glm::mat4> ms;
                    BbPoseInput pi{};
                    pi.actionAnim = anim;
                    pi.swingProgress01 = p01;
                    evaluateBbPose(pm2, pi, ms);
                    const glm::vec3 rp = glm::vec3(ms[static_cast<std::size_t>(rIdx)] * glm::vec4(0.0f, -0.28f, -0.05f, 1.0f));
                    const glm::vec3 lp = glm::vec3(ms[static_cast<std::size_t>(lIdx)] * glm::vec4(0.0f, -0.28f, -0.05f, 1.0f));
                    return std::pair<glm::vec3, glm::vec3>{rp, lp};
                };

                // Shovel: plunge low (p=0.500) -> lever lift & side-flick dump high-right (p=0.750)
                const auto [shPlungeR, shPlungeL] = evalPalms(PlayerActionAnim::ShovelDig, 0.500f);
                const auto [shFlickR, shFlickL] = evalPalms(PlayerActionAnim::ShovelDig, 0.750f);
                CHECK(shFlickR.y > shPlungeR.y + 0.25f);
                CHECK(glm::length(shFlickL - shFlickR) < 0.22f);
                CHECK(glm::length(shPlungeL - shPlungeR) < 0.24f);

                // Hoe: medium raise (p=0.313) -> chop down (p=0.516) -> pull-back furrow drag (p=0.719)
                const auto [hoeRaiseR, hoeRaiseL] = evalPalms(PlayerActionAnim::HoeTill, 0.313f);
                const auto [hoeChopR, hoeChopL] = evalPalms(PlayerActionAnim::HoeTill, 0.516f);
                const auto [hoePullR, hoePullL] = evalPalms(PlayerActionAnim::HoeTill, 0.719f);
                CHECK(hoeRaiseR.y > hoeChopR.y + 0.35f);
                CHECK(hoePullR.z > hoeChopR.z + 0.12f); // Pulls back toward player body along +Z!
                CHECK(glm::length(hoeRaiseL - hoeRaiseR) < 0.20f);
                CHECK(glm::length(hoePullL - hoePullR) < 0.20f);

                // Knife: left hand grabs cattail bundle forward (-Z), right hand slices right (+X) -> left (-X)!
                const auto [knReadyR, knReadyL] = evalPalms(PlayerActionAnim::KnifeCut, 0.288f);
                const auto [knSliceR, knSliceL] = evalPalms(PlayerActionAnim::KnifeCut, 0.538f);
                CHECK(knReadyL.z < -0.35f);
                CHECK(knSliceL.z < -0.32f);
                CHECK(knReadyR.x > 0.20f);
                CHECK(knSliceR.x < 0.0f);
                CHECK(knReadyR.x - knSliceR.x > 0.30f);
            }
        }
#endif
    }

    // -----------------------------------------------------------
    // 33) Sculpted 3D Farmland Ridges, Recessed Rim & Neighbor Culling
    // -----------------------------------------------------------
    {
        CHECK(isTilledFarmland(BlockId::Farmland));
        CHECK(!isTilledFarmland(makeSlab(BlockId::Farmland)));
        const BlockLocalBounds fb = blockLocalBounds(BlockId::Farmland);
        CHECK(fb.maxY > 0.90f && fb.maxY < 0.98f);

        Chunk farmChunk;
        farmChunk.set(4, 4, 4, BlockId::Farmland);
        const ChunkMeshData farmMesh = buildChunkMesh(farmChunk, {0, 0, 0});
        f32 minTopY = 10.0f;
        f32 maxTopY = -10.0f;
        u32 slopedNormalCount = 0U;
        for (const auto& v : farmMesh.vertices) {
            if (v.normal.y > 0.20f) {
                minTopY = std::min(minTopY, v.pos.y - 4.0f);
                maxTopY = std::max(maxTopY, v.pos.y - 4.0f);
                if (std::abs(v.normal.z) > 0.35f) {
                    ++slopedNormalCount;
                }
            }
        }
        // Must exhibit real 3D furrow relief (trough ~0.84m up to ridge/clod >0.95m) + tilted ridge normals!
        CHECK(minTopY <= 0.85f);
        CHECK(maxTopY >= 0.95f);
        CHECK(maxTopY - minTopY >= 0.10f);
        CHECK(slopedNormalCount >= 32U);

        // Adjacent Grass next to Farmland must expose its side rim (not culled), while Dirt below IS culled!
        Chunk adjChunk;
        adjChunk.set(4, 4, 4, BlockId::Farmland);
        adjChunk.set(5, 4, 4, BlockId::Grass);
        adjChunk.set(4, 3, 4, BlockId::Dirt);
        const ChunkMeshData adjMesh = buildChunkMesh(adjChunk, {0, 0, 0});
        bool foundGrassRimFace = false;
        bool foundHiddenDirtTop = false;
        for (const auto& v : adjMesh.vertices) {
            // Grass -X face at x=5.0 facing Farmland at x=4
            if (v.normal.x < -0.9f && std::abs(v.pos.x - 5.0f) < 1e-3f && v.pos.y > 4.95f) {
                foundGrassRimFace = true;
            }
            // Dirt +Y face at y=4.0 directly under Farmland should be culled!
            if (v.normal.y > 0.9f && std::abs(v.pos.y - 4.0f) < 1e-3f &&
                v.pos.x >= 4.0f - 1e-3f && v.pos.x <= 5.0f + 1e-3f &&
                v.pos.z >= 4.0f - 1e-3f && v.pos.z <= 5.0f + 1e-3f) {
                foundHiddenDirtTop = true;
            }
        }
        CHECK(foundGrassRimFace);
        CHECK(!foundHiddenDirtTop);
    }

    // -----------------------------------------------------------
    // 34) Modular Medieval Scaffolding (.bbmodel + Dynamic 6-Way Connected Meshing)
    // -----------------------------------------------------------
    {
        CHECK(isScaffold(BlockId::Scaffold));
        CHECK(blockTopHeight(BlockId::Scaffold) == 0.96f);

        // Solo scaffold on ground: no upper guardrails (maxY <= 1.07m = corner pole tips)
        Chunk soloC;
        soloC.set(4, 3, 4, BlockId::Grass);
        soloC.set(4, 4, 4, BlockId::Scaffold);
        const ChunkMeshData soloM = buildChunkMesh(soloC, {0, 0, 0});
        f32 soloMaxY = 0.0f;
        bool grassUnderVisible = false;
        for (const auto& v : soloM.vertices) {
            soloMaxY = std::max(soloMaxY, v.pos.y - 4.0f);
            if (v.normal.y > 0.9f && std::abs(v.pos.y - 4.0f) < 1e-3f) {
                grassUnderVisible = true;
            }
        }
        CHECK(soloM.vertices.size() > 200U);
        CHECK(soloMaxY > 1.02f && soloMaxY < 1.12f); // Corner post tips ~17/16m, no guardrails on solo block
        CHECK(grassUnderVisible);                     // Open scaffold legs NEVER cull ground underneath!

        // Connected 2-block horizontal walkway along X: sprouts outer guardrails, auto-orients deck sticks along X
        // continuously to x=5.0 seam, and connects perimeter rails seamlessly!
        Chunk pairC;
        pairC.set(4, 3, 4, BlockId::Grass);
        pairC.set(5, 3, 4, BlockId::Grass);
        pairC.set(4, 4, 4, BlockId::Scaffold);
        pairC.set(5, 4, 4, BlockId::Scaffold);
        const ChunkMeshData pairM = buildChunkMesh(pairC, {0, 0, 0});
        f32 pairMaxY = 0.0f;
        bool hasContinuousSeamX = false;
        for (const auto& v : pairM.vertices) {
            pairMaxY = std::max(pairMaxY, v.pos.y - 4.0f);
            if (std::abs(v.pos.x - 5.0f) < 1e-3f && v.pos.y > 4.82f && v.pos.y < 4.95f) {
                hasContinuousSeamX = true;
            }
        }
        CHECK(pairMaxY > 1.35f);
        CHECK(hasContinuousSeamX);

        // Stacked 2-high tower + cantilevered overhang block at (5,5,4):
        // lower block drops guardrails, upper block sprouts guardrails, overhang trims dangling ground legs!
        Chunk towerC;
        towerC.set(4, 3, 4, BlockId::Grass);
        towerC.set(4, 4, 4, BlockId::Scaffold);
        towerC.set(4, 5, 4, BlockId::Scaffold);
        towerC.set(5, 5, 4, BlockId::Scaffold);
        const ChunkMeshData towerM = buildChunkMesh(towerC, {0, 0, 0});
        f32 towerMaxY = 0.0f;
        bool overhangHasDanglingFoot = false;
        for (const auto& v : towerM.vertices) {
            towerMaxY = std::max(towerMaxY, v.pos.y - 5.0f);
            if (v.pos.x > 5.05f && v.pos.y < 5.20f) {
                overhangHasDanglingFoot = true;
            }
        }
        CHECK(towerMaxY > 1.35f);
        CHECK(!overhangHasDanglingFoot);

#ifdef VOXEL_ASSETS_DIR
        const std::filesystem::path scaffBb =
            std::filesystem::path(VOXEL_ASSETS_DIR) / "models" / "blocks" / "medieval_scaffold.bbmodel";
        if (std::filesystem::exists(scaffBb)) {
            const BbModelData sm = loadBbModel(scaffBb);
            CHECK(sm.bones.size() >= 17U);
            CHECK(sm.findBone("deck") >= 0);
            CHECK(sm.findBone("post_nw") >= 0);
            CHECK(sm.findBone("brace_n") >= 0);
            CHECK(sm.findBone("guard_n") >= 0);
        }
#endif
    }

    // -----------------------------------------------------------
    // 35) Single Player WorldStorage, Survival Hotbar Stacking & Sparse Block Persistence
    // -----------------------------------------------------------
    {
        CHECK(std::strcmp(gameModeName(GameMode::Survival), "SURVIVAL") == 0);
        CHECK(std::strcmp(gameModeName(GameMode::Creative), "CREATIVE") == 0);

        // HotbarItem stack counts, maxStackSize & sameItemKind
        const HotbarItem dirt1 = HotbarItem::fromBlock(BlockId::Dirt, 1U);
        const HotbarItem dirt12 = HotbarItem::fromBlock(BlockId::Dirt, 12U);
        const HotbarItem dirtSlab = HotbarItem::fromBlock(makeSlab(BlockId::Dirt), 3U);
        const HotbarItem flintKnife = HotbarItem::fromTool(ToolKind::FlintKnife, MetalType::Flint);
        CHECK(dirt1.isBlock() && dirt1.count == 1U && dirt1.maxStackSize() == 64U);
        CHECK(dirt1.sameItemKind(dirt12));
        CHECK(dirt1.sameItemKind(dirtSlab)); // Slab & full block share base material stack!
        CHECK(!dirt1.sameItemKind(flintKnife));
        CHECK(flintKnife.isTool() && flintKnife.count == 1U && flintKnife.maxStackSize() == 1U);

        // Deterministic seed parsing & hashing
        CHECK(parseOrHashSeed("123456", 99) == 123456);
        CHECK(parseOrHashSeed("", 777) == 777);
        CHECK(parseOrHashSeed("MedievalRealm", 1) == parseOrHashSeed("MedievalRealm", 2));
        CHECK(parseOrHashSeed("MedievalRealm", 1) != parseOrHashSeed("AnotherRealm", 1));

        // WorldStorage CRUD + Sparse Delta round-trip in isolated temp dir
        const std::filesystem::path tmpRoot =
            std::filesystem::temp_directory_path() / "voxel_world_storage_unit_test";
        std::error_code ec;
        std::filesystem::remove_all(tmpRoot, ec);

        const auto w1Opt = createWorldRecord(tmpRoot, "Survival Frontier", GameMode::Survival, false, 424242);
        CHECK(w1Opt.has_value());
        WorldMetadata w1 = w1Opt.value_or(WorldMetadata{});
        CHECK(!w1.id.empty());
        CHECK(w1.mode == GameMode::Survival);
        CHECK(!w1.flatLand);
        CHECK(w1.seed == 424242);

        const auto w2Opt = createWorldRecord(
            tmpRoot, "Creative Flat", GameMode::Creative, true, parseOrHashSeed("castle-test", 1));
        CHECK(w2Opt.has_value());
        WorldMetadata w2 = w2Opt.value_or(WorldMetadata{});
        CHECK(w2.id != w1.id);
        CHECK(w2.mode == GameMode::Creative);
        CHECK(w2.flatLand);

        // Save modified state (player pos, vitals, stacked hotbar, edited blocks, campfire, log pile, crop, felled tree)
        w1.hasSavedPlayer = true;
        w1.playerPos = glm::vec3{12.5f, 34.0f, -8.25f};
        w1.yawDeg = 115.0f;
        w1.pitchDeg = -12.5f;
        w1.timeOfDay01 = 0.625f;
        w1.health = 72.5f;
        w1.hunger = 64.0f;
        w1.hotbar[0] = HotbarItem::fromBlock(BlockId::OakLog, 17U);
        w1.hotbar[1] = HotbarItem::fromTool(ToolKind::MetalPickaxe, MetalType::Iron);
        w1.selectedSlot = 1U;

        WorldEditDelta delta{};
        delta.blocks.push_back(SavedBlockEdit{3, 18, -4, BlockId::StoneBrick});
        delta.blocks.push_back(SavedBlockEdit{4, 18, -4, BlockId::Scaffold});
        delta.campfires.push_back(SavedCampfire{glm::ivec3{5, 18, -4}, glm::vec3{5.5f, 18.0f, -3.5f}, 0.75f, true, 0.8f, 0.2f});
        delta.logPiles.push_back(SavedLogPile{glm::ivec3{6, 18, -4}, glm::vec3{6.5f, 18.0f, -3.5f}, 2U, 7U, true});
        delta.crops.push_back(SavedCrop{glm::ivec3{7, 17, -4}, 5U, 0.45f});
        delta.felledTreeKeys.push_back(99887766ULL);

        CHECK(saveWorldState(tmpRoot, w1, delta));

        const std::vector<WorldMetadata> listed = listSavedWorlds(tmpRoot);
        CHECK(listed.size() == 2U);

        const std::optional<WorldMetadata> reloadedMeta = loadWorldMetadata(tmpRoot, w1.id);
        CHECK(reloadedMeta.has_value());
        if (reloadedMeta.has_value()) {
            CHECK(reloadedMeta->name == "Survival Frontier");
            CHECK(reloadedMeta->mode == GameMode::Survival);
            CHECK(reloadedMeta->seed == 424242);
            CHECK(reloadedMeta->hasSavedPlayer);
            CHECK(std::abs(reloadedMeta->playerPos.x - 12.5f) < 1e-3f);
            CHECK(std::abs(reloadedMeta->health - 72.5f) < 1e-3f);
            CHECK(std::abs(reloadedMeta->hunger - 64.0f) < 1e-3f);
            CHECK(reloadedMeta->hotbar[0].isBlock() && reloadedMeta->hotbar[0].block == BlockId::OakLog && reloadedMeta->hotbar[0].count == 17U);
            CHECK(reloadedMeta->hotbar[1].isTool() && reloadedMeta->hotbar[1].tool == ToolKind::MetalPickaxe && reloadedMeta->hotbar[1].metal == MetalType::Iron);
            CHECK(reloadedMeta->selectedSlot == 1U);
        }

        const WorldEditDelta reloadedDelta = loadWorldEdits(tmpRoot, w1.id);
        CHECK(reloadedDelta.blocks.size() == 2U);
        CHECK(reloadedDelta.campfires.size() == 1U && reloadedDelta.campfires[0].lit);
        CHECK(reloadedDelta.logPiles.size() == 1U && reloadedDelta.logPiles[0].count == 7U);
        CHECK(reloadedDelta.crops.size() == 1U && reloadedDelta.crops[0].stage == 5U);
        CHECK(reloadedDelta.felledTreeKeys.size() == 1U && reloadedDelta.felledTreeKeys[0] == 99887766ULL);

        // ChunkWorld sparse block edit load/export round-trip
        ChunkWorldConfig cwCfg{};
        cwCfg.horizontalRadius = 1;
        cwCfg.terrain.flatLand = true;
        ChunkWorld cw{cwCfg};
        cw.loadBlockEdits(reloadedDelta.blocks);
        const auto exported = cw.exportBlockEdits();
        CHECK(exported.size() == 2U);

        // CropSystem restore round-trip
        CropSystem cropSys;
        cropSys.restoreCrop(glm::ivec3{7, 17, -4}, 5U, 0.45f);
        CHECK(cropSys.count() == 1U);
        CHECK(cropSys.findAt(glm::ivec3{7, 17, -4}) != nullptr);
        CHECK(cropSys.findAt(glm::ivec3{7, 17, -4})->stage == 5U);

        // Delete world
        CHECK(deleteSavedWorld(tmpRoot, w2.id));
        CHECK(listSavedWorlds(tmpRoot).size() == 1U);
        std::filesystem::remove_all(tmpRoot, ec);
    }

    // -----------------------------------------------------------
    // 36) Multi-Variant Ground Cobblestone & Under-Tree Stick Spawning + Blockbench Assets
    // -----------------------------------------------------------
    {
        // Resource items stack up to 64 and keep distinct kinds
        const HotbarItem cobble = HotbarItem::fromResource(ToolKind::Cobblestone, 8U);
        const HotbarItem flint = HotbarItem::fromResource(ToolKind::Flint, 5U);
        const HotbarItem stick = HotbarItem::fromResource(ToolKind::Stick, 14U);
        CHECK(cobble.isResource() && !cobble.isTool() && cobble.maxStackSize() == 64U);
        CHECK(flint.isResource() && !flint.isTool() && flint.maxStackSize() == 64U);
        CHECK(stick.isResource() && !stick.isTool() && stick.maxStackSize() == 64U);
        CHECK(cobble.sameItemKind(HotbarItem::fromResource(ToolKind::Cobblestone, 1U)));
        CHECK(flint.sameItemKind(HotbarItem::fromResource(ToolKind::Flint, 1U)));
        CHECK(!cobble.sameItemKind(stick) && !cobble.sameItemKind(flint));
        CHECK(cobble.displayName() == "COBBLESTONE");
        CHECK(flint.displayName() == "FLINT");
        CHECK(stick.displayName() == "STICK");

        // Survival hand-mining rules: hard stone requires Pickaxe (0), earth takes 6 hits, leaves 2, wood 7
        CHECK(survivalBareHandHitsToBreak(BlockId::Stone) == 0U);
        CHECK(survivalBareHandHitsToBreak(BlockId::DeepStone) == 0U);
        CHECK(survivalBareHandHitsToBreak(BlockId::Granite) == 0U);
        CHECK(survivalBareHandHitsToBreak(BlockId::StoneBrick) == 0U);
        CHECK(survivalBareHandHitsToBreak(BlockId::Dirt) == 6U);
        CHECK(survivalBareHandHitsToBreak(BlockId::Grass) == 6U);
        CHECK(survivalBareHandHitsToBreak(BlockId::Sand) == 6U);
        CHECK(survivalBareHandHitsToBreak(BlockId::OakLeaves) == 2U);
        CHECK(survivalBareHandHitsToBreak(BlockId::OakLog) == 7U);

        // Synthetic dry forest SurfaceColumn with 2 trees -> verify sticks under trees, cobbles & flint on terrain
        SurfaceColumn forestCol{};
        forestCol.coord = ColumnCoord{0, 0};
        forestCol.surfaceY.fill(18);
        forestCol.surfaceFloatY.fill(18.0f);
        forestCol.surfaceIsSlab.fill(0U);
        forestCol.slope.fill(0.20f);
        forestCol.hasWater.fill(0U);
        forestCol.biome.fill(BiomeId::RockyCoast);

        std::vector<TreeStickAnchor> anchors{
            TreeStickAnchor{makeTreeKey(5, 5), glm::vec3{5.5f, 19.0f, 5.5f}, 0.28f, 3.6f, glm::vec3{0.40f, 0.28f, 0.18f}},
            TreeStickAnchor{makeTreeKey(11, 10), glm::vec3{11.5f, 19.0f, 10.5f}, 0.30f, 3.8f, glm::vec3{0.55f, 0.50f, 0.44f}},
        };

        const ColumnGroundPropResult res = generateColumnGroundProps(1337U, forestCol, anchors, 0);
        u32 stickCount = 0U;
        u32 cobbleCount = 0U;
        u32 flintCount = 0U;
        u32 stickVariantMask = 0U;
        u32 cobbleVariantMask = 0U;
        bool allSticksUnderTrees = true;
        bool allOutsideTrunks = true;

        for (const GroundPropData& p : res.props) {
            CHECK(p.variant < kGroundPropVariants);
            CHECK(std::abs(p.worldPos.y - 19.0f) < 1e-3f);
            bool nearAnyTreeCanopy = false;
            for (const TreeStickAnchor& a : anchors) {
                const f32 dx = p.worldPos.x - a.basePos.x;
                const f32 dz = p.worldPos.z - a.basePos.z;
                const f32 d = std::sqrt(dx * dx + dz * dz);
                if (d < a.baseTrunkRadius + 0.30f) {
                    allOutsideTrunks = false;
                }
                if (d <= a.canopyRadius + 0.1f) {
                    nearAnyTreeCanopy = true;
                }
            }
            if (p.kind == GroundPropKind::Stick) {
                ++stickCount;
                stickVariantMask |= (1U << p.variant);
                if (!nearAnyTreeCanopy) {
                    allSticksUnderTrees = false;
                }
            } else if (p.kind == GroundPropKind::Flint) {
                ++flintCount;
            } else {
                ++cobbleCount;
                cobbleVariantMask |= (1U << p.variant);
            }
        }
        // Check across 4 adjacent columns to guarantee Flint spawns reliably across terrain
        for (i32 cz = 1; cz <= 3; ++cz) {
            forestCol.coord = ColumnCoord{0, cz};
            const ColumnGroundPropResult extra = generateColumnGroundProps(1337U, forestCol, {}, 0);
            for (const GroundPropData& p : extra.props) {
                if (p.kind == GroundPropKind::Flint) ++flintCount;
            }
        }
        CHECK(stickCount >= 4U);
        CHECK(cobbleCount >= 2U);
        CHECK(flintCount >= 2U);
        CHECK(allSticksUnderTrees);
        CHECK(allOutsideTrunks);
        CHECK(stickVariantMask != 0U && cobbleVariantMask != 0U);

#ifdef VOXEL_ASSETS_DIR
        const std::filesystem::path propsDir = std::filesystem::path(VOXEL_ASSETS_DIR) / "models" / "props";
        const std::filesystem::path cobbleBb = propsDir / "ground_cobble.bbmodel";
        const std::filesystem::path flintBb = propsDir / "ground_flint.bbmodel";
        const std::filesystem::path stickBb = propsDir / "ground_stick.bbmodel";
        if (std::filesystem::exists(cobbleBb)) {
            const BbModelData cm = loadBbModel(cobbleBb);
            for (u32 v = 0U; v < 4U; ++v) {
                const i32 bi = cm.findBone("cobble_" + std::to_string(v));
                CHECK(bi >= 0);
                if (bi >= 0) {
                    CHECK(!cm.bones[static_cast<std::size_t>(bi)].indices.empty());
                }
            }
            CHECK(std::filesystem::exists(propsDir / "ground_cobble.png"));
        }
        if (std::filesystem::exists(flintBb)) {
            const BbModelData fm = loadBbModel(flintBb);
            for (u32 v = 0U; v < 4U; ++v) {
                const i32 bi = fm.findBone("flint_" + std::to_string(v));
                CHECK(bi >= 0);
                if (bi >= 0) {
                    CHECK(!fm.bones[static_cast<std::size_t>(bi)].indices.empty());
                }
            }
            CHECK(std::filesystem::exists(propsDir / "ground_flint.png"));
        }
        if (std::filesystem::exists(stickBb)) {
            const BbModelData sm = loadBbModel(stickBb);
            for (u32 v = 0U; v < 4U; ++v) {
                const i32 bi = sm.findBone("stick_" + std::to_string(v));
                CHECK(bi >= 0);
                if (bi >= 0) {
                    CHECK(!sm.bones[static_cast<std::size_t>(bi)].indices.empty());
                }
            }
            CHECK(std::filesystem::exists(propsDir / "ground_stick.png"));
        }
#endif
    }

    // -----------------------------------------------------------
    // 37) Survival Crafting Recipes (2.0s Tools) & 27-Slot Backpack Persistence
    // -----------------------------------------------------------
    {
        CHECK(kSurvivalRecipes[0].output.tool == ToolKind::FlintKnife);
        CHECK(std::abs(kSurvivalRecipes[0].craftDurationSec - 2.0f) < 1e-4f);
        CHECK(kSurvivalRecipes[1].output.tool == ToolKind::FlintAxe);
        CHECK(std::abs(kSurvivalRecipes[1].craftDurationSec - 2.0f) < 1e-4f);

        std::array<HotbarItem, kHotbarSlotCount> hb{};
        std::array<HotbarItem, kBackpackSlotCount> bp{};
        CHECK(!canCraftRecipe(hb, bp, kSurvivalRecipes[0]));

        // Add 3 Flint (in backpack) + 2 Sticks (in hotbar) -> craft Flint Knife (1F+1S) then Flint Axe (2F+1S)
        bp[0] = HotbarItem::fromResource(ToolKind::Flint, 3U);
        hb[0] = HotbarItem::fromResource(ToolKind::Stick, 2U);
        CHECK(canCraftRecipe(hb, bp, kSurvivalRecipes[0]));
        CHECK(executeCraftRecipe(hb, bp, kSurvivalRecipes[0], 1U));
        CHECK(hb[1].isTool() && hb[1].tool == ToolKind::FlintKnife);
        CHECK(bp[0].count == 2U && hb[0].count == 1U);

        CHECK(canCraftRecipe(hb, bp, kSurvivalRecipes[1]));
        CHECK(executeCraftRecipe(hb, bp, kSurvivalRecipes[1], 2U));
        CHECK(hb[2].isTool() && hb[2].tool == ToolKind::FlintAxe);
        CHECK(bp[0].isEmpty() && hb[0].isEmpty());

        // Overflow from full hotbar goes cleanly into backpack
        for (HotbarItem& s : hb) {
            if (s.isEmpty()) s = HotbarItem::fromTool(ToolKind::FlintKnife, MetalType::Flint);
        }
        CHECK(addItemToSurvivalInventory(hb, bp, HotbarItem::fromResource(ToolKind::Cobblestone, 6U), 0U));
        CHECK(bp[0].isResource() && bp[0].tool == ToolKind::Cobblestone && bp[0].count == 6U);

        // WorldStorage backpack save/reload round-trip
        const std::filesystem::path tmpBp =
            std::filesystem::temp_directory_path() / "voxel_backpack_storage_test";
        std::error_code ec;
        std::filesystem::remove_all(tmpBp, ec);
        if (auto rec = createWorldRecord(tmpBp, "Craft Test", GameMode::Survival, false, 777); rec.has_value()) {
            rec->hotbar = hb;
            rec->backpack = bp;
            CHECK(saveWorldState(tmpBp, *rec, WorldEditDelta{}));
            const auto loaded = loadWorldMetadata(tmpBp, rec->id);
            CHECK(loaded.has_value());
            if (loaded.has_value()) {
                CHECK(loaded->backpack[0].isResource() && loaded->backpack[0].tool == ToolKind::Cobblestone && loaded->backpack[0].count == 6U);
                CHECK(loaded->hotbar[2].isTool() && loaded->hotbar[2].tool == ToolKind::FlintAxe);
            }
        }
        std::filesystem::remove_all(tmpBp, ec);
    }

    // -----------------------------------------------------------
    // 38) Movement Stance Animations (Sneak / Crouch / Prone) & FK Height Ordering
    // -----------------------------------------------------------
    {
#ifdef VOXEL_ASSETS_DIR
        const std::filesystem::path playerBb =
            std::filesystem::path(VOXEL_ASSETS_DIR) / "models" / "player.bbmodel";
        if (std::filesystem::exists(playerBb)) {
            const BbModelData pm = loadBbModel(playerBb);
            CHECK(pm.findAnimation("sneak_idle") != nullptr);
            CHECK(pm.findAnimation("sneak_walk") != nullptr);
            CHECK(pm.findAnimation("crouch_idle") != nullptr);
            CHECK(pm.findAnimation("crouch_walk") != nullptr);
            CHECK(pm.findAnimation("prone_idle") != nullptr);
            CHECK(pm.findAnimation("prone_crawl") != nullptr);

            const i32 headIdx = pm.findBone("head");
            CHECK(headIdx >= 0);
            if (headIdx >= 0) {
                auto sampleHeadY = [&](f32 sneakW, f32 crouchW, f32 proneW, f32 loco01) -> f32 {
                    BbPoseInput in{};
                    in.animTimeSec = 0.25f;
                    in.locomotionSpeed01 = loco01;
                    in.sneakBlend = sneakW;
                    in.crouchBlend = crouchW;
                    in.proneBlend = proneW;
                    std::vector<glm::mat4> mats;
                    evaluateBbPose(pm, in, mats);
                    CHECK(mats.size() == pm.bones.size());
                    const glm::vec4 headCenter =
                        mats[static_cast<std::size_t>(headIdx)] * glm::vec4{0.0f, 3.5f / 16.0f, 0.0f, 1.0f};
                    CHECK(std::isfinite(headCenter.x) && std::isfinite(headCenter.y) && std::isfinite(headCenter.z));
                    return headCenter.y;
                };
                const f32 standY  = sampleHeadY(0.0f, 0.0f, 0.0f, 0.0f);
                const f32 sneakY  = sampleHeadY(1.0f, 0.0f, 0.0f, 0.8f);
                const f32 crouchY = sampleHeadY(0.0f, 1.0f, 0.0f, 0.8f);
                const f32 proneY  = sampleHeadY(0.0f, 0.0f, 1.0f, 0.8f);
                CHECK(standY > sneakY + 0.05f);
                CHECK(sneakY > crouchY + 0.15f);
                CHECK(crouchY > proneY + 0.50f);
                CHECK(proneY > 0.15f && proneY < 0.62f);

                // Ensure right/left feet never cross centerline in Crouch or Prone crawl!
                const i32 lrIdx = pm.findBone("leg_lower_r");
                const i32 llIdx = pm.findBone("leg_lower_l");
                if (lrIdx >= 0 && llIdx >= 0) {
                    for (const f32 tSample : {0.0f, 0.25f, 0.50f, 0.75f}) {
                        BbPoseInput inP{};
                        inP.animTimeSec = tSample;
                        inP.locomotionSpeed01 = 1.0f;
                        inP.proneBlend = 1.0f;
                        std::vector<glm::mat4> matsP;
                        evaluateBbPose(pm, inP, matsP);
                        const glm::vec4 rFoot = matsP[static_cast<std::size_t>(lrIdx)] * glm::vec4{0.0f, -6.0f / 16.0f, 0.0f, 1.0f};
                        const glm::vec4 lFoot = matsP[static_cast<std::size_t>(llIdx)] * glm::vec4{0.0f, -6.0f / 16.0f, 0.0f, 1.0f};
                        CHECK(rFoot.x > 0.05f && lFoot.x < -0.05f);
                    }
                }
            }
        }
#endif
    }

    // -----------------------------------------------------------
    // 39) Data-Oriented Melee Combat FSM, Wall Clank & Cross-Era Defense Resolver
    // -----------------------------------------------------------
    {
#ifdef VOXEL_ASSETS_DIR
        const std::filesystem::path cfgPath =
            std::filesystem::path(VOXEL_ASSETS_DIR) / "config" / "melee_weapons.json";
        const MeleeConfigDatabase db = loadMeleeConfigDatabase(cfgPath);
#else
        const MeleeConfigDatabase db = makeDefaultMeleeConfigDatabase();
#endif
        const WeaponMeleeConfig* spear  = db.findWeapon("stone_spear");
        const WeaponMeleeConfig* axe    = db.findWeapon("battle_axe");
        const WeaponMeleeConfig* sword  = db.findWeapon("longsword");
        const WeaponMeleeConfig* hammer = db.findWeapon("warhammer");
        const ShieldConfig* woodShield  = db.findShield("wooden_shield");
        const ShieldConfig* ironShield  = db.findShield("iron_shield");
        CHECK(spear && axe && sword && hammer && woodShield && ironShield);
        if (spear && axe && sword && hammer && woodShield && ironShield) {
            CHECK(spear->weightTier == WeightTier::Light && spear->stab.canClank == false && spear->slash.canClank == true);
            CHECK(hammer->weightTier == WeightTier::Massive);
            CHECK(!woodShield->canBlockBullet && ironShield->canBlockBullet && ironShield->weightTier == WeightTier::Massive);

            // A) FSM Charge Slash -> Active Hit + Hitstop Freeze -> Recovery -> Buffered Stab (0.15s buffer)
            CombatRuntimeState st{};
            CombatWorldHooks hitHooks{};
            hitHooks.sweepSlashArc = [](f32, f32, f32) {
                return SweepHitQueryResult{false, true, 42ULL, 1.5f, glm::vec3{1.0f, 1.2f, -1.5f}};
            };
            hitHooks.sphereCastStab = [](f32, f32) {
                return SweepHitQueryResult{false, true, 42ULL, 2.2f, glm::vec3{0.0f, 1.2f, -2.2f}};
            };

            // Press & hold LMB for 0.80s -> builds HeavyCharged (chargeRatio >= heavyThreshold)
            (void)updateCombat(0.05f, CombatInput{true, true, false, false, false}, *sword, nullptr, hitHooks, st);
            CHECK(st.state == CombatState::Windup);
            for (int i = 0; i < 12; ++i) {
                (void)updateCombat(0.05f, CombatInput{true, false, false, false, false}, *sword, nullptr, hitHooks, st);
            }
            CHECK(st.state == CombatState::Windup && st.activeAttack == MeleeAttackKind::HeavyCharged && st.chargeRatio > 0.70f);

            // Release LMB -> enters Active -> next tick hits target & triggers Hitstop!
            const CombatStepEvents relEv = updateCombat(0.02f, CombatInput{false, false, true, false, false}, *sword, nullptr, hitHooks, st);
            CHECK(relEv.enteredActive && st.state == CombatState::Active);
            const CombatStepEvents hitEv = updateCombat(0.02f, CombatInput{}, *sword, nullptr, hitHooks, st);
            CHECK(hitEv.targetHit && hitEv.attackClass == AttackClass::HeavyCharged && hitEv.resolvedDamage > sword->slash.baseDamage);
            CHECK(st.hitstopTimerSec > 0.025f);

            // While in Hitstop, FSM timer must stay frozen!
            const f32 frozenTimer = st.stateTimerSec;
            (void)updateCombat(0.02f, CombatInput{}, *sword, nullptr, hitHooks, st);
            CHECK(std::abs(st.stateTimerSec - frozenTimer) < 1e-5f);

            // Advance past Hitstop + Active into Recovery, buffer a Stab 0.08s before Recovery ends
            for (int i = 0; i < 10; ++i) {
                (void)updateCombat(0.03f, CombatInput{}, *sword, nullptr, hitHooks, st);
                if (st.state == CombatState::Recovery) break;
            }
            CHECK(st.state == CombatState::Recovery);
            // Fast-forward close to end of Recovery and pulse Stab into Input Buffer
            st.stateTimerSec = st.stateDurationSec - 0.06f;
            (void)updateCombat(0.02f, CombatInput{false, false, false, true, false}, *sword, nullptr, hitHooks, st);
            CHECK(st.bufferedAction == BufferedCombatAction::Stab);
            const CombatStepEvents chainEv = updateCombat(0.05f, CombatInput{}, *sword, nullptr, hitHooks, st);
            CHECK(chainEv.enteredWindup && st.state == CombatState::Windup && st.activeAttack == MeleeAttackKind::Stab);

            // B) Mine-Tunnel Wall Clank Rule: Slash clanks on wall (0 dmg, 0.35s stun), Stab bypasses!
            CombatWorldHooks tunnelHooks{};
            tunnelHooks.sweepSlashArc = [](f32, f32, f32) {
                return SweepHitQueryResult{true, false, 0ULL, 0.7f, glm::vec3{0.6f, 1.3f, -0.5f}};
            };
            tunnelHooks.sphereCastStab = [](f32, f32) {
                return SweepHitQueryResult{false, true, 99ULL, 2.4f, glm::vec3{0.0f, 1.3f, -2.4f}};
            };
            CombatRuntimeState tunnelSt{};
            (void)updateCombat(0.02f, CombatInput{true, true, false, false, false}, *spear, nullptr, tunnelHooks, tunnelSt);
            (void)updateCombat(0.25f, CombatInput{false, false, true, false, false}, *spear, nullptr, tunnelHooks, tunnelSt);
            CHECK(tunnelSt.state == CombatState::Active);
            const CombatStepEvents clankEv = updateCombat(0.02f, CombatInput{}, *spear, nullptr, tunnelHooks, tunnelSt);
            CHECK(clankEv.wallClanked && clankEv.resolvedDamage == 0.0f && tunnelSt.state == CombatState::Clank);
            CHECK(std::abs(tunnelSt.stateDurationSec - 0.35f) < 1e-4f);

            // Same tunnel with Stab -> hits enemy cleanly without Clank!
            CombatRuntimeState stabSt{};
            (void)updateCombat(0.02f, CombatInput{false, false, false, true, false}, *spear, nullptr, tunnelHooks, stabSt);
            (void)updateCombat(0.20f, CombatInput{}, *spear, nullptr, tunnelHooks, stabSt);
            const CombatStepEvents stabHit = updateCombat(0.02f, CombatInput{}, *spear, nullptr, tunnelHooks, stabSt);
            CHECK(!stabHit.wallClanked && stabHit.targetHit && stabHit.resolvedDamage >= spear->stab.baseDamage);

            // C) Pure Logic Cross-Era Weight-Tier Defense Resolver Matrix
            // 1. Not facing attack -> always Hit
            {
                const DefenderGuardSnapshot def{true, 0.05f, 100.0f, sword, ironShield, ironShield->maxDurability, false};
                const DefenseOutcome o = resolveDefense({AttackClass::MeleeSlash, WeightTier::Light, 20.0f, 15.0f, false}, def);
                CHECK(o.result == DefenseResult::Hit && o.finalHpDamage == 20.0f);
            }
            // 2. Bare Longsword (Tier 1) Parry vs Medium Slash inside parry_window -> Parried + Staggers attacker
            {
                const DefenderGuardSnapshot def{true, 0.10f, 100.0f, sword, nullptr, 0.0f, false};
                const DefenseOutcome o = resolveDefense({AttackClass::MeleeSlash, WeightTier::Medium, 24.0f, 22.0f, true}, def);
                CHECK(o.result == DefenseResult::Parried && o.finalHpDamage == 0.0f && o.attackerStaggerSec > 0.5f);
            }
            // 3. Bare Longsword (Tier 1) vs HeavyCharged Warhammer (Tier 3) -> GuardBroken even inside parry window!
            {
                const DefenderGuardSnapshot def{true, 0.08f, 100.0f, sword, nullptr, 0.0f, false};
                const DefenseOutcome o = resolveDefense({AttackClass::HeavyCharged, WeightTier::Massive, 70.0f, 48.0f, true}, def);
                CHECK(o.result == DefenseResult::GuardBroken && o.finalHpDamage > 0.0f);
            }
            // 4. Wooden Shield vs Projectile (Arrow): Parry inside expanded window, Block after window, Bullet pierces!
            {
                const DefenderGuardSnapshot defParry{true, 0.24f, 100.0f, sword, woodShield, 120.0f, false};
                CHECK(resolveDefense({AttackClass::Projectile, WeightTier::Light, 18.0f, 15.0f, true}, defParry).result == DefenseResult::Parried);
                const DefenderGuardSnapshot defBlock{true, 0.60f, 100.0f, sword, woodShield, 120.0f, false};
                CHECK(resolveDefense({AttackClass::Projectile, WeightTier::Medium, 18.0f, 15.0f, true}, defBlock).result == DefenseResult::Blocked);
                CHECK(resolveDefense({AttackClass::Bullet, WeightTier::Heavy, 45.0f, 35.0f, true}, defBlock).result == DefenseResult::Hit);
            }
            // 5. Heavy Iron Shield (Tier 3) blocks Industrial Bullet, drains durability, shatters cleanly at 0!
            {
                CombatRuntimeState defState{};
                defState.state = CombatState::Block;
                defState.blockHeldSec = 0.50f;
                defState.stamina = 100.0f;
                defState.shieldDurability = 30.0f;
                // First bullet would exceed remaining 30 durability (40 * 1.3 = 52) -> shatters shield & GuardBroken!
                const DefenderGuardSnapshot snap{true, defState.blockHeldSec, defState.stamina, sword, ironShield, defState.shieldDurability, false};
                const DefenseOutcome oBreak = resolveDefense({AttackClass::Bullet, WeightTier::Heavy, 40.0f, 30.0f, true}, snap);
                CHECK(oBreak.shieldJustBroke && oBreak.result == DefenseResult::GuardBroken);
                applyDefenseOutcome(oBreak, *sword, defState, nullptr);
                CHECK(defState.shieldDurability == 0.0f && defState.shieldBrokenCooldownSec > 0.0f && defState.state == CombatState::Stagger);

                // Intact Iron Shield blocks Bullet cleanly!
                const DefenderGuardSnapshot snapFull{true, 0.05f, 100.0f, sword, ironShield, 320.0f, false};
                const DefenseOutcome oBullet = resolveDefense({AttackClass::Bullet, WeightTier::Heavy, 40.0f, 30.0f, true}, snapFull);
                CHECK(oBullet.result == DefenseResult::Blocked && oBullet.finalHpDamage == 0.0f && oBullet.shieldDurabilityDamage > 0.0f);
                // Explosion is NEVER parried even inside parry window!
                const DefenseOutcome oExp = resolveDefense({AttackClass::Explosion, WeightTier::Massive, 80.0f, 60.0f, true}, snapFull);
                CHECK(oExp.result == DefenseResult::ChipHit && oExp.finalHpDamage > 0.0f);
            }

            // D) Continuous Smooth Combat Pose Blender: zero snap across Windup -> Active (Hitstop freeze) -> Recovery -> Idle
            {
                CombatRuntimeState animSt{};
                CombatAnimPose pose{};
                animSt.state = CombatState::Windup;
                animSt.activeAttack = MeleeAttackKind::Slash;
                animSt.stateDurationSec = 0.22f;
                animSt.stateTimerSec = 0.20f;
                for (int i = 0; i < 8; ++i) {
                    updateCombatAnimPose(0.02f, animSt, 0.2f + 0.02f * static_cast<f32>(i), true, pose);
                }
                const f32 windupArmX = pose.armUpperR.x;
                CHECK(windupArmX > 60.0f && pose.blendWeight > 0.8f);

                // Enter Active + Hitstop -> pose must freeze identically while hitstopTimerSec > 0!
                animSt.state = CombatState::Active;
                animSt.stateDurationSec = 0.14f;
                animSt.stateTimerSec = 0.10f;
                updateCombatAnimPose(0.02f, animSt, 0.40f, true, pose);
                const glm::vec3 frozenArm = pose.armUpperR;
                animSt.hitstopTimerSec = 0.04f;
                updateCombatAnimPose(0.02f, animSt, 0.42f, true, pose);
                CHECK(std::abs(pose.armUpperR.x - frozenArm.x) < 1e-5f);

                // Enter Recovery -> holds follow-through smoothly without snapping straight back to windup/idle!
                animSt.hitstopTimerSec = 0.0f;
                animSt.state = CombatState::Recovery;
                animSt.stateDurationSec = 0.28f;
                animSt.stateTimerSec = 0.02f;
                const glm::vec3 beforeRec = pose.armUpperR;
                updateCombatAnimPose(0.016f, animSt, 0.50f, true, pose);
                CHECK(std::abs(pose.armUpperR.x - beforeRec.x) < 25.0f);
                CHECK(std::isfinite(pose.torsoRotDeg.y) && std::isfinite(pose.weaponPitchDeg));
            }
        }
    }

    // 40. Smart Auto-Holster Back-Slot Assignment Stability Test
    {
        std::array<HotbarItem, 9> slots{};
        BackHolsterAssignment bh{};

        // Empty hotbar -> neither back slot assigned
        bh = resolveSmartBackHolsterSlots(slots, bh);
        CHECK(bh.hotbarSlot[0] == BackHolsterAssignment::kNone);
        CHECK(bh.hotbarSlot[1] == BackHolsterAssignment::kNone);

        // Blocks & resources do not mount on back; Sword in slot 7 and Pickaxe in slot 8 DO!
        slots[0] = HotbarItem::fromBlock(BlockId::StoneBrick, 16U);
        slots[1] = HotbarItem::fromResource(ToolKind::Stick, 8U);
        slots[7] = HotbarItem::fromTool(ToolKind::MetalSword, MetalType::Iron);
        slots[8] = HotbarItem::fromTool(ToolKind::MetalPickaxe, MetalType::Copper);
        bh = resolveSmartBackHolsterSlots(slots, bh);
        CHECK(bh.hotbarSlot[0] == 7U && bh.hotbarSlot[1] == 8U);

        // Adding a 3rd tool (Axe in slot 2) must NOT displace existing stable shoulder slots 7 & 8!
        slots[2] = HotbarItem::fromTool(ToolKind::MetalAxe, MetalType::Steel);
        bh = resolveSmartBackHolsterSlots(slots, bh);
        CHECK(bh.hotbarSlot[0] == 7U && bh.hotbarSlot[1] == 8U);

        // Removing slot 7 -> slot 0 back holster smoothly adopts slot 2 (Axe) while slot 1 keeps slot 8 (Pickaxe)!
        slots[7] = HotbarItem{};
        bh = resolveSmartBackHolsterSlots(slots, bh);
        CHECK(bh.hotbarSlot[0] == 2U && bh.hotbarSlot[1] == 8U);
    }

    std::printf(
        "All voxel_core_tests passed (surface cubic chunk cy=%d: %zu verts, %zu tris).\n",
        surfaceCy,
        surfMesh.vertices.size(),
        surfMesh.indices.size() / 3U);
    return 0;
}
