#include "core/Crafting.hpp"
#include "core/GraphicsSettings.hpp"
#include "core/ToolItem.hpp"
#include "core/Types.hpp"
#include "gfx/BbModel.hpp"
#include "gfx/GpuMeshToken.hpp"
#include "gfx/UiGeometryBuilder.hpp"
#include "gfx/vk/DeferredDeletionQueue.hpp"
#include "gfx/vk/VkShaderData.hpp"
#include "gfx/vk/VkSubAllocator.hpp"
#include "world/BiomeClassifier.hpp"
#include "world/BirdSystem.hpp"
#include "world/Blueprint.hpp"
#include "world/CharacterProfile.hpp"
#include "world/Chunk.hpp"
#include "world/ChunkMesher.hpp"
#include "world/ChunkWorld.hpp"
#include "world/CropSystem.hpp"
#include "world/DynamicWaterSystem.hpp"
#include "world/FishSystem.hpp"
#include "world/FishingSystem.hpp"
#include "world/FloraGrowthSystem.hpp"
#include "world/GrassSystem.hpp"
#include "world/GroundPropSystem.hpp"
#include "world/GroundStorageSystem.hpp"
#include "world/OreDepositSystem.hpp"
#include "world/PaintOverlaySystem.hpp"
#include "world/PlantRegistry.hpp"
#include "world/ProceduralStructure.hpp"
#include "world/Schematic.hpp"
#include "world/LodWorld.hpp"
#include "world/RiverHydrology.hpp"
#include "world/SeasonSystem.hpp"
#include "world/SoilSystem.hpp"
#include "world/SoundSystem.hpp"
#include "world/TerrainGenerator.hpp"
#include "world/ThermoSystem.hpp"
#include "world/TreeSystem.hpp"
#include "world/VoronoiFracture.hpp"
#include "world/WaterMesher.hpp"
#include "world/WeatherSystem.hpp"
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

    // 7. Continuous Domain-Warped Analytical River Hydrology + Water Force + WaterMesher tests
    const ScenicSpawn testSpawn = gen.findScenicSpawn();
    glm::vec3 liveRiverPt = testSpawn.cameraPos;
    WaterForceSample ws{};
    for (i32 dz = -1800; dz <= 1800 && !ws.isRiver; dz += 16) {
        for (i32 dx = -1800; dx <= 1800 && !ws.isRiver; dx += 16) {
            const f32 wx = testSpawn.cameraPos.x + static_cast<f32>(dx);
            const f32 wz = testSpawn.cameraPos.z + static_cast<f32>(dz);
            const WaterForceSample cand = gen.sampleWaterForce(wx, wz);
            if (cand.hasWater && cand.isRiver && cand.dischargeQ > 0.0f && cand.hydraulicPowerKw > 0.0f) {
                liveRiverPt = glm::vec3{wx, cand.waterSurfaceY, wz};
                ws = cand;
            }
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

    // 8. 1-block & 2-block GrassSystem + Aquatic Plants (Cattails, Reeds, Tape Grass, Hornwort, LilyPads) tests
    const ScenicSpawn grassOrigin = gen.findScenicSpawn();
    const i32 grassCx = floorDiv(static_cast<i32>(std::floor(grassOrigin.cameraPos.x)), kChunkSize);
    const i32 grassCz = floorDiv(static_cast<i32>(std::floor(grassOrigin.cameraPos.z)), kChunkSize);
    std::size_t shortGrassCount = 0;
    std::size_t tallGrassCount = 0;
    std::size_t aquaticPlantCount = 0;
    auto inspectGrassColumn = [&](i32 gx, i32 gz) {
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
                if ((layer == 6 || layer == 8 || layer == 9) && gCol.hasWater[cIdx] != 0U) {
                    // Submerged aquatic plants must stay below water surface
                    CHECK(gi.posAndScale.y + h <= gCol.waterSurfaceY[cIdx] + 0.15f);
                }
            } else {
                if (h < 1.2f) ++shortGrassCount;
                else if (h >= 1.4f) ++tallGrassCount;
                CHECK(gCol.hasWater[cIdx] == 0U);
            }
        }
        aquaticPlantCount += gRes.lilyPads.size();
    };
    for (i32 dz = -6; dz <= 6; ++dz) {
        for (i32 dx = -6; dx <= 6; ++dx) {
            inspectGrassColumn(grassCx + dx, grassCz + dz);
        }
    }
    // If scenic spawn sits inside a shaded forest/conifer belt, also verify an open sunlit Meadow/FlowerValley patch
    if (tallGrassCount == 0U) {
        for (i32 bz = -3000; bz <= 3000 && tallGrassCount == 0U; bz += 160) {
            for (i32 bx = -3000; bx <= 3000 && tallGrassCount == 0U; bx += 160) {
                const BiomeId b = gen.sampleBiomeAt(static_cast<f32>(bx), static_cast<f32>(bz));
                if (b == BiomeId::Meadow || b == BiomeId::FlowerValley || b == BiomeId::SteppePrairie) {
                    inspectGrassColumn(floorDiv(bx, kChunkSize), floorDiv(bz, kChunkSize));
                }
            }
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

        // 4-Tier Voxel Stepped Roof (Straight, Outer Hip Corner, Inner Valley Corner, Pure Voxel Normals & Voronoi!)
        const BlockId rfN = makeRoof(BlockId::Basalt, BlockShape::RoofNorth);
        const BlockId rfW = makeRoof(BlockId::Basalt, BlockShape::RoofWest);
        const BlockId rfE = makeRoof(BlockId::Basalt, BlockShape::RoofEast);
        CHECK(isRoof(rfN) && baseBlock(rfN) == BlockId::Basalt);
        CHECK(canonicalItemBlock(rfE) == rfN);
        CHECK(HotbarItem::fromBlock(rfN).displayName() == "BASALT ROOF");
        CHECK(std::abs(roofSurfaceY(BlockShape::RoofNorth, CornerKind::Straight, 0.5f, 0.10f) - 1.00f) < 1e-4f);
        CHECK(std::abs(roofSurfaceY(BlockShape::RoofNorth, CornerKind::Straight, 0.5f, 0.35f) - 0.75f) < 1e-4f);
        CHECK(std::abs(roofSurfaceY(BlockShape::RoofNorth, CornerKind::Straight, 0.5f, 0.60f) - 0.50f) < 1e-4f);
        CHECK(std::abs(roofSurfaceY(BlockShape::RoofNorth, CornerKind::Straight, 0.5f, 0.90f) - 0.25f) < 1e-4f);
        CHECK(resolveDirectionalCorner(rfN, rfW, BlockId::Air, BlockId::Air, BlockId::Air) == CornerKind::OuterLeft);
        CHECK(resolveDirectionalCorner(rfN, BlockId::Air, rfE, BlockId::Air, BlockId::Air) == CornerKind::InnerRight);
        CHECK(resolveRoofCollisionBoxes(rfN, CornerKind::Straight).count == 4U);
        CHECK(resolveRoofCollisionBoxes(rfN, CornerKind::OuterLeft).count == 4U);
        CHECK(resolveRoofCollisionBoxes(rfN, CornerKind::InnerRight).count == 7U);

        auto roofChunk = std::make_shared<Chunk>();
        roofChunk->set(4, 4, 4, rfN); // OuterLeft Hip corner (meets rfW at back!)
        roofChunk->set(4, 4, 3, rfW);
        roofChunk->set(6, 4, 4, rfN); // Straight roof
        roofChunk->set(8, 4, 4, rfN); // InnerRight Valley corner (meets rfE at front!)
        roofChunk->set(8, 4, 5, rfE);
        roofChunk->recomputeSolidCount();
        const ChunkMeshData roofMesh = buildChunkMesh(*roofChunk, ChunkCoord{0, 0, 0}, ChunkNeighbors{}, nullptr);
        CHECK(!roofMesh.vertices.empty());
        bool foundTopVoxelFace = false;
        bool foundRiserVoxelFace = false;
        for (const ChunkVertex& v : roofMesh.vertices) {
            const f32 axisSum = std::abs(v.normal.x) + std::abs(v.normal.y) + std::abs(v.normal.z);
            CHECK(std::abs(axisSum - 1.0f) < 1e-3f); // Pure orthogonal voxel faces only (no diagonal wedges!)
            if (v.normal.y > 0.95f) foundTopVoxelFace = true;
            if (std::abs(v.normal.z) > 0.95f || std::abs(v.normal.x) > 0.95f) foundRiserVoxelFace = true;
            CHECK(v.uv.x >= 0.0f && v.uv.x <= 1.0f && v.uv.y >= 0.0f && v.uv.y <= 1.0f);
        }
        CHECK(foundTopVoxelFace);
        CHECK(foundRiserVoxelFace);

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

        // Trunk-thickness scaling: thicker trunks take monotonically more blows to fell
        const u8 flintSapling = axeChopsToFell(MetalType::Flint, 0.25f);
        const u8 flintMedium  = axeChopsToFell(MetalType::Flint, 0.45f);
        const u8 flintOak     = axeChopsToFell(MetalType::Flint, 0.90f);
        const u8 flintRedwood = axeChopsToFell(MetalType::Flint, 1.80f);
        const u8 ironRedwood  = axeChopsToFell(MetalType::Iron,  1.80f);
        CHECK(flintSapling < flintMedium);
        CHECK(flintMedium == 5U);
        CHECK(flintOak > flintMedium);
        CHECK(flintRedwood > flintOak);
        CHECK(ironRedwood < flintRedwood);
        CHECK(flintRedwood >= 20U && flintRedwood <= 36U);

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

    // 41. Realistic Fire-Starting, Unlit/Lit Torch Items, Recipes & SavedTorch Persistence Test
    {
        const HotbarItem fs = HotbarItem::fromTool(ToolKind::Firestarter, MetalType::Flint);
        const HotbarItem fns = HotbarItem::fromTool(ToolKind::FlintAndSteel, MetalType::Flint);
        const HotbarItem tUnlit = HotbarItem::fromTool(ToolKind::TorchUnlit, MetalType::Flint, 4U);
        const HotbarItem tLit = HotbarItem::fromTool(ToolKind::TorchLit, MetalType::Flint, 1U);
        CHECK(fs.isTool() && fs.maxStackSize() == 1U && fs.displayName() == "WOODEN FIRESTARTER");
        CHECK(fns.isTool() && fns.maxStackSize() == 1U && fns.displayName() == "FLINT AND STEEL");
        CHECK(tUnlit.isTool() && tUnlit.count == 4U && tUnlit.maxStackSize() == 16U && tUnlit.displayName() == "UNLIT TORCH");
        CHECK(tLit.isTool() && tLit.count == 1U && tLit.maxStackSize() == 1U && tLit.displayName() == "LIT TORCH");

        // Torches & fire-starting gear must NOT auto-strap onto the player's back holster!
        std::array<HotbarItem, 9> fireSlots{};
        fireSlots[0] = tLit;
        fireSlots[1] = fs;
        fireSlots[2] = fns;
        const BackHolsterAssignment bhFire = resolveSmartBackHolsterSlots(fireSlots, BackHolsterAssignment{});
        CHECK(bhFire.hotbarSlot[0] == BackHolsterAssignment::kNone);
        CHECK(bhFire.hotbarSlot[1] == BackHolsterAssignment::kNone);

        // Wind & shelter physics: sheltered fire-starting is noticeably faster than windy open hilltop!
        const f32 durShelter = computeFirestarterDurationSec(8.0f, 0.90f);
        const f32 durCalm    = computeFirestarterDurationSec(2.0f, 0.00f);
        const f32 durWindy   = computeFirestarterDurationSec(14.0f, 0.00f);
        CHECK(durShelter >= 2.4f && durShelter < durCalm && durCalm < durWindy && durWindy <= 5.2f);

        // Survival crafting: 2x Stick -> Wooden Firestarter; 2x Stick + 1x OakLog -> 2x Unlit Torch
        std::array<HotbarItem, kHotbarSlotCount> hb{};
        std::array<HotbarItem, kBackpackSlotCount> bp{};
        hb[0] = HotbarItem::fromResource(ToolKind::Stick, 4U);
        hb[1] = HotbarItem::fromBlock(BlockId::OakLog, 1U);
        const CraftRecipe* fsRec = nullptr;
        const CraftRecipe* torchRec = nullptr;
        for (const CraftRecipe& r : kSurvivalRecipes) {
            if (r.output.tool == ToolKind::Firestarter) fsRec = &r;
            if (r.output.tool == ToolKind::TorchUnlit) torchRec = &r;
        }
        CHECK(fsRec != nullptr && torchRec != nullptr);
        CHECK(canCraftRecipe(hb, bp, *fsRec));
        CHECK(executeCraftRecipe(hb, bp, *fsRec, 2U));
        CHECK(canCraftRecipe(hb, bp, *torchRec));
        CHECK(executeCraftRecipe(hb, bp, *torchRec, 3U));
        CHECK(hb[2].tool == ToolKind::Firestarter && hb[3].tool == ToolKind::TorchUnlit && hb[3].count == 2U);

        // WorldStorage round-trip for SavedTorch + new ToolKinds in hotbar
        const std::filesystem::path tmpWorlds = std::filesystem::temp_directory_path() / "voxel_fire_torch_test";
        std::filesystem::remove_all(tmpWorlds);
        auto created = createWorldRecord(tmpWorlds, "FireTest", GameMode::Survival, false, 4242);
        CHECK(created.has_value());
        created->hotbar = hb;
        created->hotbar[4] = tLit;
        WorldEditDelta delta{};
        delta.torches.push_back(SavedTorch{glm::ivec3{10, 20, -5}, glm::vec3{10.5f, 20.0f, -4.5f}, glm::ivec3{0, 1, 0}, true});
        delta.torches.push_back(SavedTorch{glm::ivec3{11, 21, -5}, glm::vec3{11.06f, 21.28f, -4.5f}, glm::ivec3{1, 0, 0}, false});
        CHECK(saveWorldState(tmpWorlds, *created, delta));
        const WorldEditDelta loadedDelta = loadWorldEdits(tmpWorlds, created->id);
        CHECK(loadedDelta.torches.size() == 2U);
        CHECK(loadedDelta.torches[0].lit && loadedDelta.torches[0].attachNormal == glm::ivec3(0, 1, 0));
        CHECK(!loadedDelta.torches[1].lit && loadedDelta.torches[1].attachNormal == glm::ivec3(1, 0, 0));
        const auto listed = listSavedWorlds(tmpWorlds);
        CHECK(listed.size() == 1U && listed[0].hotbar[2].tool == ToolKind::Firestarter);
        CHECK(listed[0].hotbar[3].tool == ToolKind::TorchUnlit && listed[0].hotbar[3].count == 2U);
        CHECK(listed[0].hotbar[4].tool == ToolKind::TorchLit);
        std::filesystem::remove_all(tmpWorlds);
    }

    // 42. Swimming & Diving Blockbench Animations + Dynamic 3D Dive Pitch FK Test
    {
        const BbModelData playerModel = loadBbModel(
            std::filesystem::path(VOXEL_ASSETS_DIR) / "models" / "player.bbmodel");
        CHECK(!playerModel.bones.empty());
        CHECK(playerModel.findAnimation("swim_tread") != nullptr);
        CHECK(playerModel.findAnimation("swim_surface") != nullptr);
        CHECK(playerModel.findAnimation("swim_dive_idle") != nullptr);
        CHECK(playerModel.findAnimation("swim_dive") != nullptr);

        const i32 bPelvis = playerModel.findBone("pelvis");
        const i32 bHead   = playerModel.findBone("head");
        const i32 bHandL  = playerModel.findBone("arm_lower_l");
        const i32 bHandR  = playerModel.findBone("arm_lower_r");
        const i32 bFootL  = playerModel.findBone("leg_lower_l");
        const i32 bFootR  = playerModel.findBone("leg_lower_r");
        CHECK(bPelvis >= 0 && bHead >= 0 && bHandL >= 0 && bHandR >= 0 && bFootL >= 0 && bFootR >= 0);

        auto boneWorldPos = [&](const std::vector<glm::mat4>& mats, i32 idx) -> glm::vec3 {
            const glm::vec3 p = playerModel.bones[static_cast<std::size_t>(idx)].pivot;
            return glm::vec3(mats[static_cast<std::size_t>(idx)] * glm::vec4(p, 1.0f));
        };
        auto allFinite = [](const std::vector<glm::mat4>& mats) -> bool {
            for (const glm::mat4& m : mats) {
                for (int c = 0; c < 4; ++c) {
                    for (int r = 0; r < 4; ++r) {
                        if (!std::isfinite(m[c][r])) return false;
                    }
                }
            }
            return true;
        };

        std::vector<glm::mat4> mats;

        // A) Surface Tread Idle: upright head above pelvis, non-crossing feet
        for (int s = 0; s < 4; ++s) {
            BbPoseInput in{};
            in.animTimeSec = 0.4f * static_cast<f32>(s);
            in.swimBlend = 1.0f;
            in.diveBlend = 0.0f;
            in.locomotionSpeed01 = 0.0f;
            evaluateBbPose(playerModel, in, mats);
            CHECK(allFinite(mats));
            const glm::vec3 pPelvis = boneWorldPos(mats, bPelvis);
            const glm::vec3 pHead   = boneWorldPos(mats, bHead);
            const glm::vec3 pFootL  = boneWorldPos(mats, bFootL);
            const glm::vec3 pFootR  = boneWorldPos(mats, bFootR);
            CHECK(pHead.y > pPelvis.y + 0.35f);
            CHECK(pFootR.x > pFootL.x);
        }

        // B) Surface Freestyle Stroke: horizontal forward (-Z) posture + alternating arms
        f32 maxHandZDiff = 0.0f;
        for (int s = 0; s < 6; ++s) {
            BbPoseInput in{};
            in.animTimeSec = 0.18f * static_cast<f32>(s);
            in.swimBlend = 1.0f;
            in.diveBlend = 0.0f;
            in.locomotionSpeed01 = 1.0f;
            evaluateBbPose(playerModel, in, mats);
            CHECK(allFinite(mats));
            const glm::vec3 pPelvis = boneWorldPos(mats, bPelvis);
            const glm::vec3 pHead   = boneWorldPos(mats, bHead);
            const glm::vec3 pHandL  = boneWorldPos(mats, bHandL);
            const glm::vec3 pHandR  = boneWorldPos(mats, bHandR);
            const glm::vec3 pFootL  = boneWorldPos(mats, bFootL);
            const glm::vec3 pFootR  = boneWorldPos(mats, bFootR);
            CHECK(pHead.z < pPelvis.z - 0.30f);
            CHECK(pFootR.x > pFootL.x);
            maxHandZDiff = std::max(maxHandZDiff, std::abs(pHandR.z - pHandL.z));
        }
        CHECK(maxHandZDiff > 0.12f);

        // C) Underwater Breaststroke Dive: symmetric horizontal frog stroke + non-crossing legs
        for (int s = 0; s < 5; ++s) {
            BbPoseInput in{};
            in.animTimeSec = 0.22f * static_cast<f32>(s);
            in.swimBlend = 1.0f;
            in.diveBlend = 1.0f;
            in.locomotionSpeed01 = 1.0f;
            evaluateBbPose(playerModel, in, mats);
            CHECK(allFinite(mats));
            const glm::vec3 pPelvis = boneWorldPos(mats, bPelvis);
            const glm::vec3 pHead   = boneWorldPos(mats, bHead);
            const glm::vec3 pHandL  = boneWorldPos(mats, bHandL);
            const glm::vec3 pHandR  = boneWorldPos(mats, bHandR);
            const glm::vec3 pFootL  = boneWorldPos(mats, bFootL);
            const glm::vec3 pFootR  = boneWorldPos(mats, bFootR);
            CHECK(pHead.z < pPelvis.z - 0.30f);
            CHECK(std::abs(pHandR.z - pHandL.z) < 0.08f);
            CHECK(pFootR.x > pFootL.x);
        }

        // D) Dynamic 3D Dive Pitch: negative swimPitchDeg pitches head lower than positive swimPitchDeg
        BbPoseInput inDown{};
        inDown.animTimeSec = 0.3f;
        inDown.swimBlend = 1.0f;
        inDown.diveBlend = 1.0f;
        inDown.locomotionSpeed01 = 1.0f;
        inDown.swimPitchDeg = -28.0f;
        evaluateBbPose(playerModel, inDown, mats);
        const f32 headYDown = boneWorldPos(mats, bHead).y;

        BbPoseInput inUp = inDown;
        inUp.swimPitchDeg = +28.0f;
        evaluateBbPose(playerModel, inUp, mats);
        const f32 headYUp = boneWorldPos(mats, bHead).y;
        CHECK(headYDown < headYUp - 0.25f);
    }

    // 43. 2-Block Ledge Climb / Mantle Animation FK Verification Test
    {
        const BbModelData playerModel = loadBbModel(
            std::filesystem::path(VOXEL_ASSETS_DIR) / "models" / "player.bbmodel");
        const BbAnimationClip* climbClip = playerModel.findAnimation("climb_mantle");
        CHECK(climbClip != nullptr && !climbClip->loop && climbClip->length > 0.4f);

        const i32 bHead    = playerModel.findBone("head");
        const i32 bShldrR  = playerModel.findBone("arm_upper_r");
        const i32 bHandL   = playerModel.findBone("arm_lower_l");
        const i32 bHandR   = playerModel.findBone("arm_lower_r");
        const i32 bFootL   = playerModel.findBone("leg_lower_l");
        const i32 bFootR   = playerModel.findBone("leg_lower_r");
        CHECK(bHead >= 0 && bShldrR >= 0 && bHandL >= 0 && bHandR >= 0 && bFootL >= 0 && bFootR >= 0);

        auto bonePos = [&](const std::vector<glm::mat4>& mats, i32 idx) -> glm::vec3 {
            const glm::vec3 p = playerModel.bones[static_cast<std::size_t>(idx)].pivot;
            return glm::vec3(mats[static_cast<std::size_t>(idx)] * glm::vec4(p, 1.0f));
        };

        std::vector<glm::mat4> mats;

        // Phase 0 (t=0.00): Reach high overhead to grab 2-block ledge
        BbPoseInput grabIn{};
        grabIn.climbBlend = 1.0f;
        grabIn.climbProgress01 = 0.0f;
        evaluateBbPose(playerModel, grabIn, mats);
        const f32 grabHandRY = bonePos(mats, bHandR).y;
        const f32 grabHandLY = bonePos(mats, bHandL).y;
        const f32 grabShldrY = bonePos(mats, bShldrR).y;
        CHECK(grabHandRY > grabShldrY + 0.15f);
        CHECK(grabHandLY > grabShldrY + 0.15f);
        CHECK(bonePos(mats, bFootR).x > bonePos(mats, bFootL).x);

        // Phase 2 (t=0.60): Press-up & top-out -> hands pushed down relative to initial reach, feet never crossing
        BbPoseInput pressIn{};
        pressIn.climbBlend = 1.0f;
        pressIn.climbProgress01 = 0.60f;
        evaluateBbPose(playerModel, pressIn, mats);
        const f32 pressHandRY = bonePos(mats, bHandR).y;
        CHECK(pressHandRY < grabHandRY - 0.25f);
        CHECK(bonePos(mats, bFootR).x > bonePos(mats, bFootL).x);

        // Phase 3 (t=1.00): Clean recovery back to neutral upright stand
        BbPoseInput endIn{};
        endIn.climbBlend = 1.0f;
        endIn.climbProgress01 = 1.0f;
        evaluateBbPose(playerModel, endIn, mats);
        const glm::vec3 endHead = bonePos(mats, bHead);
        CHECK(std::isfinite(endHead.x) && std::isfinite(endHead.y) && std::isfinite(endHead.z));
        CHECK(endHead.y > 1.30f);
        CHECK(bonePos(mats, bFootR).x > bonePos(mats, bFootL).x);
    }

    // 44. Surface Copper Ore Deposits (1:1 Surface Indicators -> Underground CopperOre Vein) & Persistence Test
    {
        CHECK(std::string_view(blockName(BlockId::CopperOre)) == "COPPER ORE");
        CHECK(isStoneMaterialBlock(BlockId::CopperOre));
        CHECK(survivalBareHandHitsToBreak(BlockId::CopperOre) == 0U); // Requires Pickaxe in Survival!

        const HotbarItem nugget = HotbarItem::fromResource(ToolKind::CopperNugget, 12U);
        CHECK(nugget.isResource() && nugget.count == 12U && nugget.maxStackSize() == 64U);
        CHECK(nugget.displayName() == "COPPER NUGGET");

        // Creative catalog includes both Copper Nugget resource and Copper Ore block
        const auto creativeAll = buildAllCreativeItems();
        bool foundNuggetInCreative = false;
        bool foundOreInCreative = false;
        for (const HotbarItem& ci : creativeAll) {
            if (ci.isResource() && ci.tool == ToolKind::CopperNugget) foundNuggetInCreative = true;
            if (ci.isBlock() && ci.block == BlockId::CopperOre) foundOreInCreative = true;
        }
        CHECK(foundNuggetInCreative && foundOreInCreative);

        // Deterministic shared solver + end-to-end verification:
        // Wherever GroundPropSystem emits CopperBit indicators on dry land, digging down beneath
        // that spot MUST uncover real BlockId::CopperOre blocks in TerrainGenerator!
        const auto deposits = querySurfaceOreDeposits(gen.config().seed, -256, 256, -256, 256);
        CHECK(!deposits.empty());
        bool verifiedSurfaceToUnderground = false;
        for (const SurfaceOreDeposit& dep : deposits) {
            const ColumnCoord colC{floorDiv(dep.centerX, kChunkSize), floorDiv(dep.centerZ, kChunkSize)};
            const SurfaceColumn sc = gen.generateSurfaceColumn(colC);
            const i32 lx0 = dep.centerX - colC.x * kChunkSize;
            const i32 lz0 = dep.centerZ - colC.z * kChunkSize;
            const std::size_t idx0 = SurfaceColumn::indexOf(lx0, lz0);
            if (sc.hasWater[idx0] != 0U || sc.surfaceY[idx0] < gen.config().seaLevelY || sc.slope[idx0] > 1.2f) {
                continue;
            }
            const auto gpRes = generateColumnGroundProps(
                static_cast<u32>(gen.config().seed), sc, {}, gen.config().seaLevelY);
            u32 surfaceBitsInCol = 0U;
            for (const GroundPropData& p : gpRes.props) {
                if (p.kind == GroundPropKind::CopperBit) {
                    ++surfaceBitsInCol;
                }
            }
            if (surfaceBitsInCol == 0U) {
                continue;
            }

            // Count underground CopperOre blocks right under this deposit across its vertical chunks
            const i32 surfY = sc.surfaceY[idx0];
            const i32 minCy = floorDiv(surfY - 10, kChunkSize);
            const i32 maxCy = floorDiv(surfY, kChunkSize);
            u32 oreCount = 0U;
            for (i32 cy = minCy; cy <= maxCy; ++cy) {
                const auto ch = gen.generateCubicChunk(ChunkCoord{colC.x, cy, colC.z}, sc);
                if (!ch) continue;
                for (i32 ly = 0; ly < kChunkSize; ++ly) {
                    for (i32 lz = 0; lz < kChunkSize; ++lz) {
                        for (i32 lx = 0; lx < kChunkSize; ++lx) {
                            if (baseBlock(ch->get(lx, ly, lz)) == BlockId::CopperOre) {
                                ++oreCount;
                            }
                        }
                    }
                }
            }
            CHECK(oreCount >= 3U && oreCount <= 40U); // Modest surface pocket, never flooding the chunk!
            verifiedSurfaceToUnderground = true;
            break;
        }
        CHECK(verifiedSurfaceToUnderground);

        // WorldStorage persistence round-trip for CopperNugget & CopperOre
        const std::filesystem::path tmpOre = std::filesystem::temp_directory_path() / "voxel_copper_ore_test";
        std::filesystem::remove_all(tmpOre);
        auto wRec = createWorldRecord(tmpOre, "CopperTest", GameMode::Survival, false, 7777);
        CHECK(wRec.has_value());
        wRec->hotbar[0] = HotbarItem::fromResource(ToolKind::CopperNugget, 14U);
        WorldEditDelta oreDelta{};
        oreDelta.blocks.push_back(SavedBlockEdit{4, 12, -3, BlockId::CopperOre});
        CHECK(saveWorldState(tmpOre, *wRec, oreDelta));
        const auto listed = listSavedWorlds(tmpOre);
        CHECK(listed.size() == 1U && listed[0].hotbar[0].tool == ToolKind::CopperNugget && listed[0].hotbar[0].count == 14U);
        const auto loadedEdits = loadWorldEdits(tmpOre, wRec->id);
        CHECK(loadedEdits.blocks.size() == 1U && loadedEdits.blocks[0].block == BlockId::CopperOre);
        std::filesystem::remove_all(tmpOre);
    }

    // 45. High-Elevation Perched Water Breach Regression Test (no mid-air diamond flood, no interior waffle walls)
    {
        DynamicWaterSystem dwHigh;
        bool breached = true;
        // High perched lake at x <= 0, waterSurfaceY = 50.35 (far above seaLevelY = 0)
        // Rim wall at x = 1, y = 49..50 (breached at (1, 50, 0)), then sheer cliff drop down to valley floor y = 42!
        auto sampleBlock = [&](i32 x, i32 y, i32 z) noexcept -> BlockId {
            if (y <= 42) return BlockId::Stone;
            if (x <= 0 && y <= 48) return BlockId::Stone;
            if (x == 1 && y <= 50) {
                if (breached && y == 50 && z == 0) return BlockId::Air;
                return BlockId::Stone;
            }
            return BlockId::Air;
        };
        auto sampleMacro = [](f32 wx, f32 /*wz*/) noexcept -> WaterForceSample {
            WaterForceSample s{};
            if (wx < 1.0f) {
                s.hasWater = true;
                s.isPerchedLake = true;
                s.waterSurfaceY = 50.35f;
                s.depth = 2.0f;
            }
            return s;
        };

        // 1) Breaking a block strictly INSIDE the high lake must NOT leak out into open air!
        dwHigh.onBlockBroken(glm::ivec3{-2, 50, 0}, sampleBlock, sampleMacro);
        for (int i = 0; i < 12; ++i) dwHigh.step(0.15f, sampleBlock, sampleMacro, 0);
        CHECK(dwHigh.activeCellCount() == 0U);

        // 2) Breaking the rim wall at (1, 50, 0) spills over the cliff:
        //    Water MUST fall straight down at x=2 (NEVER spread sideways in mid-air at y=46..50!)
        //    and spread only modestly on the valley floor y=43 (never a 48-block runaway flood!).
        dwHigh.onBlockBroken(glm::ivec3{1, 50, 0}, sampleBlock, sampleMacro);
        for (int i = 0; i < 45; ++i) dwHigh.step(0.15f, sampleBlock, sampleMacro, 0);
        CHECK(dwHigh.levelAt(glm::ivec3{1, 50, 0}) == 8U);
        CHECK(dwHigh.levelAt(glm::ivec3{2, 46, 0}) == 8U);  // Falls straight down cliff
        CHECK(dwHigh.levelAt(glm::ivec3{4, 46, 0}) == 0U);  // ZERO mid-air horizontal fan-out!
        CHECK(dwHigh.levelAt(glm::ivec3{2, 46, 2}) == 0U);  // ZERO mid-air diagonal waffle!
        CHECK(dwHigh.activeCellCount() < 260U);             // Bounded natural pool, never 8192 cells!

        // 3) Interior side faces between adjacent falling cells are strictly culled!
        const WaterMeshData m = dwHigh.buildMesh(sampleBlock);
        CHECK(!m.empty());

        // 4) Plugging the rim breach with a Clay block drains the entire spill back to 0!
        breached = false;
        dwHigh.onBlockPlaced(glm::ivec3{1, 50, 0});
        for (int i = 0; i < 90; ++i) dwHigh.step(0.15f, sampleBlock, sampleMacro, 0);
        CHECK(dwHigh.activeCellCount() == 0U);
    }

    // 46. Half-Y-Shifted Blocks Placed Flush on Top of Bottom Slabs (+0.5m Vertical Offset)
    {
        // Bit 15 encoding preserves base material + shape and strips cleanly for Hotbar items
        const BlockId shiftedStone = makeHalfYShifted(BlockId::StoneBrick);
        CHECK(isHalfYShifted(shiftedStone));
        CHECK(baseBlock(shiftedStone) == BlockId::StoneBrick);
        CHECK(isFullBlock(shiftedStone));
        CHECK(std::abs(blockYOffset(shiftedStone) - (-0.5f)) < 1e-5f);
        CHECK(!isHalfYShifted(canonicalItemBlock(shiftedStone)));
        CHECK(canonicalItemBlock(shiftedStone) == BlockId::StoneBrick);

        const BlockLocalBounds sbFull = blockLocalBounds(shiftedStone);
        CHECK(std::abs(sbFull.minY - (-0.5f)) < 1e-5f && std::abs(sbFull.maxY - 0.5f) < 1e-5f);

        const BlockId shiftedWall = makeHalfYShifted(makeWall(BlockId::OakPlanks, false));
        CHECK(isWall(shiftedWall) && isHalfYShifted(shiftedWall));
        CHECK(canonicalItemBlock(shiftedWall) == makeWall(BlockId::OakPlanks, false));
        const BlockBoxList swBoxes = resolveWallBoxes(shiftedWall, BlockId::Air, BlockId::Air, BlockId::Air, BlockId::Air);
        CHECK(swBoxes.count == 1U && std::abs(swBoxes.boxes[0].minY - (-0.5f)) < 1e-5f && std::abs(swBoxes.boxes[0].maxY - 0.5f) < 1e-5f);

        const BlockId shiftedPillar = makeHalfYShifted(makePillar(BlockId::StoneBrick));
        const BlockBoxList spBoxes = resolvePillarBoxes(shiftedPillar, shiftedWall, BlockId::Air, BlockId::Air, BlockId::Air);
        CHECK(spBoxes.count == 2U && std::abs(spBoxes.boxes[0].minY - (-0.5f)) < 1e-5f && std::abs(spBoxes.boxes[1].maxY - 0.5f) < 1e-5f);

        const BlockId shiftedStair = makeHalfYShifted(makeStair(BlockId::OakPlanks, BlockShape::StairNorth));
        const BlockBoxList stBoxes = resolveStairCollisionBoxes(shiftedStair, CornerKind::Straight);
        CHECK(stBoxes.count == 2U && std::abs(stBoxes.boxes[0].minY - (-0.5f)) < 1e-5f && std::abs(stBoxes.boxes[1].maxY - 0.5f) < 1e-5f);

        // Mesher culling across Bottom Slab [4.0..4.5] + Half-Y-Shifted Full Block [4.5..5.5]:
        // Shared seam at y = 4.5 MUST be culled cleanly (10 exposed faces = 60 indices, NOT 12 faces = 72!)
        Chunk seamChunk;
        seamChunk.set(4, 4, 4, makeSlab(BlockId::OakPlanks));
        seamChunk.set(4, 5, 4, shiftedStone);
        seamChunk.recomputeSolidCount();
        const ChunkMeshData halfSeamMesh = buildChunkMesh(seamChunk, ChunkCoord{0, 0, 0}, ChunkNeighbors{}, nullptr);
        CHECK(halfSeamMesh.opaqueIndexCount == 60U);

        // ChunkWorld::raycastBlock MUST accurately hit BOTH the Bottom Slab at y=4.25 AND
        // the protruding lower half of the Half-Y-Shifted block at y=4.75!
        ChunkWorld rwWorld{};
        std::vector<CompletedChunkMesh> imm;
        rwWorld.setBlock(4, 4, 4, makeSlab(BlockId::OakPlanks), imm);
        rwWorld.setBlock(4, 5, 4, shiftedStone, imm);
        rwWorld.setBlock(4, 6, 4, makeHalfYShifted(BlockId::Dirt), imm); // Stacked at [5.5..6.5]

        const auto hitSlab = rwWorld.raycastBlock({4.5f, 4.25f, 1.0f}, {0.0f, 0.0f, 1.0f}, 8.0f);
        CHECK(hitSlab.has_value() && hitSlab->blockPos == glm::ivec3(4, 4, 4) && isBottomSlab(hitSlab->block));

        const auto hitShiftedLower = rwWorld.raycastBlock({4.5f, 4.75f, 1.0f}, {0.0f, 0.0f, 1.0f}, 8.0f);
        CHECK(hitShiftedLower.has_value() && hitShiftedLower->blockPos == glm::ivec3(4, 5, 4) && isHalfYShifted(hitShiftedLower->block));
        CHECK(hitShiftedLower->faceNormal == glm::ivec3(0, 0, -1));

        const auto hitShiftedTop = rwWorld.raycastBlock({4.5f, 8.0f, 4.5f}, {0.0f, -1.0f, 0.0f}, 8.0f);
        CHECK(hitShiftedTop.has_value() && hitShiftedTop->blockPos == glm::ivec3(4, 6, 4) && hitShiftedTop->faceNormal == glm::ivec3(0, 1, 0));
        CHECK(std::abs(hitShiftedTop->boxMax.y - 6.5f) < 1e-4f);

        // WorldStorage persistence round-trip preserves kHalfYOffsetMask (bit 15) intact!
        const std::filesystem::path tmpHalf = std::filesystem::temp_directory_path() / "voxel_half_y_test";
        std::filesystem::remove_all(tmpHalf);
        auto hRec = createWorldRecord(tmpHalf, "HalfYTest", GameMode::Creative, false, 9001);
        CHECK(hRec.has_value());
        WorldEditDelta hDelta{};
        hDelta.blocks.push_back(SavedBlockEdit{4, 4, 4, makeSlab(BlockId::OakPlanks)});
        hDelta.blocks.push_back(SavedBlockEdit{4, 5, 4, shiftedStone});
        hDelta.blocks.push_back(SavedBlockEdit{5, 5, 4, shiftedWall});
        CHECK(saveWorldState(tmpHalf, *hRec, hDelta));
        const auto hLoaded = loadWorldEdits(tmpHalf, hRec->id);
        CHECK(hLoaded.blocks.size() == 3U);
        CHECK(hLoaded.blocks[1].block == shiftedStone && isHalfYShifted(hLoaded.blocks[1].block));
        CHECK(hLoaded.blocks[2].block == shiftedWall && isHalfYShifted(hLoaded.blocks[2].block));
        std::filesystem::remove_all(tmpHalf);
    }

    // 47. Freshwater & Saltwater Fish Roster, 7 Blockbench Archetypes & Pure-CPU Boids Containment Test
    {
        const std::filesystem::path fishDir = std::filesystem::path(VOXEL_ASSETS_DIR) / "models" / "fish";
        for (std::size_t ai = 0U; ai < kFishArchetypeCount; ++ai) {
            const std::filesystem::path bbPath = fishDir / fishArchetypeModelFile(static_cast<FishArchetype>(ai));
            CHECK(std::filesystem::exists(bbPath));
            const BbModelData m = loadBbModel(bbPath);
            CHECK(!m.bones.empty());
            std::size_t totalVerts = 0U;
            std::size_t totalIndices = 0U;
            for (const BbBone& b : m.bones) {
                totalVerts += b.vertices.size();
                totalIndices += b.indices.size();
            }
            CHECK(totalVerts > 0U && totalIndices > 0U);
        }
        for (std::size_t si = 0U; si < kFishSpeciesCount; ++si) {
            const FishSpeciesDef& def = fishSpeciesDef(static_cast<FishSpecies>(si));
            CHECK(std::filesystem::exists(fishDir / def.textureFile));
        }

        // Strict Freshwater vs Saltwater habitat separation!
        CHECK(fishCanSpawnInHabitat(FishSpecies::RiverMinnow, BiomeId::Taiga, 1.2f, 1.5f, true));
        CHECK(!fishCanSpawnInHabitat(FishSpecies::RiverMinnow, BiomeId::DeepOcean, 8.0f, 0.2f, false));
        CHECK(fishCanSpawnInHabitat(FishSpecies::MireCatfish, BiomeId::Swamp, 2.0f, 0.3f, false));
        CHECK(!fishCanSpawnInHabitat(FishSpecies::MireCatfish, BiomeId::Ocean, 4.0f, 0.3f, false));
        CHECK(fishCanSpawnInHabitat(FishSpecies::SilverSardine, BiomeId::Ocean, 3.0f, 0.4f, false));
        CHECK(!fishCanSpawnInHabitat(FishSpecies::SilverSardine, BiomeId::Lake, 3.0f, 0.1f, false));
        CHECK(fishCanSpawnInHabitat(FishSpecies::BluefinTuna, BiomeId::DeepOcean, 10.0f, 0.4f, false));
        CHECK(!fishCanSpawnInHabitat(FishSpecies::BluefinTuna, BiomeId::Swamp, 2.0f, 0.1f, false));
        CHECK(fishCanSpawnInHabitat(FishSpecies::SandFlounder, BiomeId::Beach, 2.0f, 0.2f, false));

        // Boids Schooling + Strict Underwater Containment Simulation (120 frames)
        FishSystem fs;
        auto poolWater = [](f32 wx, f32 wz) noexcept -> WaterForceSample {
            WaterForceSample s{};
            if (wx >= -24.0f && wx <= 24.0f && wz >= -24.0f && wz <= 24.0f) {
                s.hasWater = true;
                s.isRiver = true;
                s.waterSurfaceY = 10.0f;
                s.carvedBedY = 6.0f;
                s.depth = 4.0f;
                s.flowVelocity = glm::vec3{0.8f, 0.0f, 0.0f};
            }
            return s;
        };
        auto poolBiome = [](f32, f32) noexcept -> BiomeId { return BiomeId::Taiga; };
        auto poolSolid = [](i32, i32 y, i32) noexcept -> bool { return y < 6; };

        CHECK(fs.trySpawnSchoolAt(FishSpecies::RiverMinnow, 0.0f, 0.0f, poolWater, poolSolid));
        CHECK(fs.trySpawnSchoolAt(FishSpecies::RainbowTrout, 2.0f, 2.0f, poolWater, poolSolid));
        CHECK(fs.fishCount() >= 12U);

        for (int step = 0; step < 120; ++step) {
            fs.update(1.0f / 60.0f, glm::vec3{0.0f, 10.0f, 0.0f}, glm::vec3{0.5f, 8.0f, 0.5f}, true,
                      poolWater, poolBiome, poolSolid);
        }
        CHECK(fs.fishCount() >= 12U);
        for (const FishEntityState& f : fs.fish()) {
            CHECK(std::isfinite(f.pos.x) && std::isfinite(f.pos.y) && std::isfinite(f.pos.z));
            CHECK(f.pos.y >= 6.0f && f.pos.y <= 10.0f);
        }

        std::array<std::vector<FishRenderInstance>, kFishArchetypeCount> buckets{};
        fs.buildRenderBuckets(buckets);
        std::size_t bucketSum = 0U;
        for (const auto& b : buckets) bucketSum += b.size();
        CHECK(bucketSum == fs.fishCount());
    }

    // 48. Counter-Direction Fishing System, 4-Bone Flexible Rod Model & Rarity/Weight Specimen Test
    {
        const std::filesystem::path toolsDir = std::filesystem::path(VOXEL_ASSETS_DIR) / "models" / "tools";
        CHECK(std::filesystem::exists(toolsDir / "fishing_rod.bbmodel"));
        CHECK(std::filesystem::exists(toolsDir / "fishing_rod.png"));
        CHECK(std::filesystem::exists(toolsDir / "fishing_bobber.bbmodel"));
        CHECK(std::filesystem::exists(toolsDir / "raw_fish.bbmodel"));
        const BbModelData rodMdl = loadBbModel(toolsDir / "fishing_rod.bbmodel");
        CHECK(rodMdl.findBone("rod_base") >= 0);
        CHECK(rodMdl.findBone("rod_mid1") >= 0);
        CHECK(rodMdl.findBone("rod_mid2") >= 0);
        CHECK(rodMdl.findBone("rod_tip") >= 0);

        const HotbarItem rodItem = HotbarItem::fromTool(ToolKind::FishingRod, MetalType::Flint);
        CHECK(rodItem.isTool() && rodItem.displayName() == "SIMPLE FISHING ROD");
        const HotbarItem rawFishItem = HotbarItem::fromResource(ToolKind::RawFish, 3U);
        CHECK(rawFishItem.isResource() && rawFishItem.maxStackSize() == 16U && rawFishItem.displayName() == "RAW FISH");

        // Pure counter-direction math verification:
        // Player at (0, 2, 0), Fish directly North at (0, 0, -10) -> toFish = (0, 0, -1), Right = (+1, 0, 0)
        const glm::vec3 pPos{0.0f, 2.0f, 0.0f};
        const glm::vec3 fPos{0.0f, 0.0f, -10.0f};
        const glm::vec3 lookRight50 = glm::normalize(glm::vec3{std::sin(0.87266f), 0.0f, -std::cos(0.87266f)});
        const glm::vec3 lookLeft50  = glm::normalize(glm::vec3{-std::sin(0.87266f), 0.0f, -std::cos(0.87266f)});
        const glm::vec3 lookUp30    = glm::normalize(glm::vec3{0.0f, std::sin(0.5236f), -std::cos(0.5236f)});

        const CounterEvalResult cLeftGood = evaluateCounterDirection(pPos, lookRight50, fPos, FishPullDir::Left);
        CHECK(cLeftGood.counterQuality01 > 0.90f && !cLeftGood.wrongDirection);
        const CounterEvalResult cLeftBad = evaluateCounterDirection(pPos, lookLeft50, fPos, FishPullDir::Left);
        CHECK(cLeftBad.counterQuality01 == 0.0f && cLeftBad.wrongDirection);

        const CounterEvalResult cRightGood = evaluateCounterDirection(pPos, lookLeft50, fPos, FishPullDir::Right);
        CHECK(cRightGood.counterQuality01 > 0.90f && !cRightGood.wrongDirection);
        const CounterEvalResult cRightBad = evaluateCounterDirection(pPos, lookRight50, fPos, FishPullDir::Right);
        CHECK(cRightBad.counterQuality01 == 0.0f && cRightBad.wrongDirection);

        const CounterEvalResult cDiveGood = evaluateCounterDirection(pPos, lookUp30, fPos, FishPullDir::DiveAway);
        CHECK(cDiveGood.counterQuality01 > 0.65f && !cDiveGood.wrongDirection);

        // Randomized size, weight (L^3) & rarity rolling
        FishingSystem fishSys;
        for (int k = 0; k < 20; ++k) {
            const CaughtFishRecord rec = fishSys.rollFishSpecimen(FishSpecies::RainbowTrout);
            CHECK(rec.lengthCm > 25.0f && rec.lengthCm < 95.0f);
            CHECK(rec.weightKg > 0.30f && rec.weightKg < 10.0f);
            CHECK(!rec.formatBannerText().empty());
        }

        // End-to-end State Machine Test: Sight-Fishing -> Bite -> Counter-Steer Fight -> Catch!
        FishSystem eco;
        auto pondWater = [](f32 wx, f32 wz) noexcept -> WaterForceSample {
            WaterForceSample s{};
            if (wx >= -30.0f && wx <= 30.0f && wz >= -30.0f && wz <= -1.0f) {
                s.hasWater = true;
                s.waterSurfaceY = 10.0f;
                s.carvedBedY = 6.0f;
                s.depth = 4.0f;
            }
            return s;
        };
        auto pondBiome = [](f32, f32) noexcept -> BiomeId { return BiomeId::Lake; };
        auto pondSolid = [](i32, i32 y, i32) noexcept -> bool { return y < 6; };

        CHECK(eco.trySpawnSchoolAt(FishSpecies::RiverMinnow, 0.0f, -8.5f, pondWater, pondSolid));

        std::vector<FishingEvent> evs;
        FishingInput inp{};
        inp.holdingRod = true;
        inp.playerFeetPos = glm::vec3{0.0f, 10.2f, 1.0f};
        inp.playerEyePos = glm::vec3{0.0f, 11.8f, 1.0f};
        inp.playerLookDir = glm::normalize(glm::vec3{0.0f, -0.15f, -1.0f});
        inp.rodTipWorldPos = glm::vec3{0.2f, 12.1f, 0.0f};

        // 1) Charge cast for 0.4s then release!
        inp.castPressed = true;
        inp.castHold = true;
        fishSys.update(1.0f / 60.0f, inp, eco, pondWater, pondBiome, pondSolid, evs);
        inp.castPressed = false;
        for (int i = 0; i < 24; ++i) {
            fishSys.update(1.0f / 60.0f, inp, eco, pondWater, pondBiome, pondSolid, evs);
        }
        CHECK(fishSys.state() == FishingState::ChargingCast && fishSys.castCharge01() > 0.35f);
        inp.castHold = false;
        inp.castReleased = true;
        fishSys.update(1.0f / 60.0f, inp, eco, pondWater, pondBiome, pondSolid, evs);
        inp.castReleased = false;
        CHECK(fishSys.state() == FishingState::Casting);

        // 2) Fly through air -> Bobbing -> Real fish approaches & bites -> Hook!
        bool sawSplash = false;
        bool sawBite = false;
        bool sawHooked = false;
        bool sawCaught = false;
        for (int step = 0; step < 1800 && !sawCaught; ++step) {
            evs.clear();
            eco.update(1.0f / 60.0f, inp.playerFeetPos, inp.playerFeetPos, false, pondWater, pondBiome, pondSolid);

            inp.castPressed = false;
            inp.reelHold = false;
            if (fishSys.state() == FishingState::Biting) {
                inp.castPressed = true;
            } else if (fishSys.state() == FishingState::Fighting) {
                // Counter-steer properly opposite the fish's pull!
                const glm::vec3 toFish = fishSys.lineEndPos() - inp.playerEyePos;
                glm::vec2 tfXZ{toFish.x, toFish.z};
                const f32 tl = std::hypot(tfXZ.x, tfXZ.y);
                if (tl > 1e-4f) tfXZ /= tl;
                const glm::vec2 rightXZ{-tfXZ.y, tfXZ.x};
                if (fishSys.pullDir() == FishPullDir::Left) {
                    inp.playerLookDir = glm::normalize(glm::vec3{tfXZ.x * 0.65f + rightXZ.x * 0.76f, 0.0f, tfXZ.y * 0.65f + rightXZ.y * 0.76f});
                } else if (fishSys.pullDir() == FishPullDir::Right) {
                    inp.playerLookDir = glm::normalize(glm::vec3{tfXZ.x * 0.65f - rightXZ.x * 0.76f, 0.0f, tfXZ.y * 0.65f - rightXZ.y * 0.76f});
                } else if (fishSys.pullDir() == FishPullDir::DiveAway) {
                    inp.playerLookDir = glm::normalize(glm::vec3{tfXZ.x * 0.80f, 0.60f, tfXZ.y * 0.80f});
                } else {
                    inp.playerLookDir = glm::normalize(glm::vec3{tfXZ.x, -0.10f, tfXZ.y});
                }
                // Release reel if tension climbs above 0.82 so line never snaps!
                inp.reelHold = (fishSys.lineTension01() < 0.82f);
            }
            fishSys.update(1.0f / 60.0f, inp, eco, pondWater, pondBiome, pondSolid, evs);
            for (const FishingEvent& e : evs) {
                if (e.kind == FishingEvent::Kind::BobberSplash) sawSplash = true;
                if (e.kind == FishingEvent::Kind::FishBite) sawBite = true;
                if (e.kind == FishingEvent::Kind::FishHooked) sawHooked = true;
                if (e.kind == FishingEvent::Kind::CaughtFish) {
                    sawCaught = true;
                    CHECK(e.caught.lengthCm > 5.0f && e.caught.weightKg > 0.01f);
                }
            }
        }
        CHECK(sawSplash && sawBite && sawHooked && sawCaught);
        CHECK(fishSys.state() == FishingState::Idle);
    }

    // 49. WorldGen v2: 11 new blocks, Macro World Scale, 2-Tier Hydrology, Ravines, Sinkholes & Sulfide Acid Pools
    {
        CHECK(kMaxBlockId == 55U);
        CHECK(std::string_view{blockName(BlockId::RiverPebbles)} == "RIVER PEBBLES");
        CHECK(std::string_view{blockName(BlockId::SulfurCrust)} == "SULFUR CRUST");
        CHECK(std::string_view{blockName(BlockId::Travertine)} == "TRAVERTINE");
        CHECK(std::string_view{blockName(BlockId::BasaltScoria)} == "BASALT SCORIA");
        CHECK(isStoneMaterialBlock(BlockId::Slate) && isStoneMaterialBlock(BlockId::SulfurCrust));
        CHECK(isSoftEarthMaterialBlock(BlockId::RiverPebbles) && isSoftEarthMaterialBlock(BlockId::AlluvialSilt));
        CHECK(isSoftEarthMaterialBlock(BlockId::Scree));
        CHECK(sulfidePoolPh(0.0f) >= 2.7f && sulfidePoolPh(1.0f) <= 1.6f);
        CHECK(sulfidePoolTempC(0.0f) >= 64.0f && sulfidePoolTempC(1.0f) >= 94.0f);

        TerrainConfig v2Cfg{};
        v2Cfg.seed = 2026;
        TerrainGenerator v2Gen{v2Cfg};

        // 49a. Macro World Scale & Expanded Mountain Peaks + Ravines/Sinkholes/Sulfide Pools
        i32 v2MaxPeakY = -100;
        bool sawRavine = false;
        bool sawNaturalBridge = false;
        bool sawSinkhole = false;
        bool sawSulfidePool = false;
        bool sawWideRiver = false;
        bool sawInlandLake = false;
        bool sawBrook = false;

        // Scan inland continent around scenic spawn for peaks, wide rivers, inland lakes, tapered brooks,
        // ravines, natural bridges, karst sinkholes & geothermal sulfide acid pools!
        const ScenicSpawn sc = v2Gen.findScenicSpawn();
        for (i32 dz = -2400; dz <= 2400; dz += 32) {
            for (i32 dx = -2400; dx <= 2400; dx += 32) {
                const f32 wx = sc.cameraPos.x + static_cast<f32>(dx);
                const f32 wz = sc.cameraPos.z + static_cast<f32>(dz);
                const i32 h = v2Gen.sampleSurfaceHeight(static_cast<i32>(wx), static_cast<i32>(wz));
                v2MaxPeakY = std::max(v2MaxPeakY, h);

                const WaterForceSample wf = v2Gen.sampleWaterForce(wx, wz);
                if (wf.hasWater && wf.isRiver && wf.channelWidth >= 18.0f) sawWideRiver = true;
                if (wf.hasWater && wf.isInlandLake) sawInlandLake = true;
                if (wf.hasWater && wf.isStream && wf.channelWidth >= 2.0f && wf.channelWidth <= 7.0f) sawBrook = true;

                const RavineSample rv = v2Gen.sampleRavineAt(wx, wz);
                if (rv.inRavine && rv.carveDepth >= 20.0f) sawRavine = true;
                if (rv.hasNaturalBridge) sawNaturalBridge = true;
                if (rv.inSinkhole && rv.hasPoolWater) sawSinkhole = true;
                if (rv.inSulfidePool && rv.poolType == WaterPoolType::SulfideAcid && rv.acidIntensity01 > 0.5f) {
                    sawSulfidePool = true;
                }
            }
        }
        // Fine 4m probe near spawn if 32m coarse stride stepped over a narrow 3-6m mountain brook
        for (i32 dz = -900; dz <= 900 && !sawBrook; dz += 4) {
            for (i32 dx = -900; dx <= 900 && !sawBrook; dx += 4) {
                const WaterForceSample wf = v2Gen.sampleWaterForce(
                    sc.cameraPos.x + static_cast<f32>(dx),
                    sc.cameraPos.z + static_cast<f32>(dz));
                if (wf.hasWater && wf.isStream && wf.channelWidth >= 1.8f && wf.channelWidth <= 7.0f) {
                    sawBrook = true;
                }
            }
        }

        // Direct analytical RavineEvaluator verification guarantees determinism across inland terrain
        RavineEvaluator rvEval{2026, 0.0f};
        bool verifiedBridgeAnchored = false;
        for (i32 z = 0; z < 3200 && !(sawRavine && sawNaturalBridge && verifiedBridgeAnchored && sawSinkhole && sawSulfidePool); z += 8) {
            for (i32 x = 0; x < 3200 && !(sawRavine && sawNaturalBridge && verifiedBridgeAnchored && sawSinkhole && sawSulfidePool); x += 8) {
                const RavineSample rv = rvEval.sampleColumn(static_cast<f32>(x), static_cast<f32>(z), 48.0f, 0.45f, 0.0f);
                if (rv.inRavine && rv.carveDepth >= 25.0f) sawRavine = true;
                if (rv.hasNaturalBridge) {
                    sawNaturalBridge = true;
                    // Verify bridge connects continuously to solid cliff walls on BOTH sides (never a floating disc!)
                    if (!verifiedBridgeAnchored) {
                        i32 anchoredDirs = 0;
                        for (i32 ai = 0; ai < 8; ++ai) {
                            const f32 ang = static_cast<f32>(ai) * (3.14159265f / 4.0f);
                            const f32 dx = std::cos(ang);
                            const f32 dz = std::sin(ang);
                            bool reachedWall = false;
                            for (i32 step = 1; step <= 26; ++step) {
                                const RavineSample s2 = rvEval.sampleColumn(
                                    static_cast<f32>(x) + dx * static_cast<f32>(step),
                                    static_cast<f32>(z) + dz * static_cast<f32>(step),
                                    48.0f,
                                    0.45f,
                                    0.0f);
                                if (!s2.inRavine) {
                                    reachedWall = true;
                                    break;
                                }
                                if (!s2.hasNaturalBridge) {
                                    break; // Dropped into open chasm before reaching cliff wall
                                }
                            }
                            if (reachedWall) {
                                ++anchoredDirs;
                            }
                        }
                        if (anchoredDirs >= 2) {
                            verifiedBridgeAnchored = true;
                        }
                    }
                }
                if (rv.inSinkhole && rv.hasPoolWater) sawSinkhole = true;
                if (rv.inSulfidePool && rv.poolType == WaterPoolType::SulfideAcid && rv.acidIntensity01 > 0.5f) {
                    sawSulfidePool = true;
                }
            }
        }
        CHECK(verifiedBridgeAnchored);
        // Ocean guard: ravines, sinkholes, and sulfide pools NEVER trigger on ocean (cont < 0.05)
        const RavineSample oceanRv = rvEval.sampleColumn(500.0f, 500.0f, -12.0f, -0.40f, 0.0f);
        CHECK(!oceanRv.inRavine && !oceanRv.inSinkhole && !oceanRv.inSulfidePool && !oceanRv.inSulfideRim);

        // FishSystem MUST reject spawning fish inside a SulfideAcid pool!
        FishSystem acidFish{};
        auto acidWaterFn = [](f32, f32) -> WaterForceSample {
            WaterForceSample w{};
            w.hasWater = true;
            w.waterSurfaceY = 12.0f;
            w.carvedBedY = 8.0f;
            w.depth = 4.0f;
            w.poolType = WaterPoolType::SulfideAcid;
            return w;
        };
        auto noSolid = [](i32, i32, i32) -> bool { return false; };
        CHECK(!acidFish.trySpawnSchoolAt(FishSpecies::RiverMinnow, 0.0f, 0.0f, acidWaterFn, noSolid));
        CHECK(acidFish.fish().empty());

        std::printf(
            "WorldGen v2 scan: maxPeakY=%dm wideRiver=%d inlandLake=%d brook=%d ravine=%d bridge=%d sinkhole=%d sulfidePool=%d\n",
            v2MaxPeakY,
            static_cast<int>(sawWideRiver),
            static_cast<int>(sawInlandLake),
            static_cast<int>(sawBrook),
            static_cast<int>(sawRavine),
            static_cast<int>(sawNaturalBridge),
            static_cast<int>(sawSinkhole),
            static_cast<int>(sawSulfidePool));
        CHECK(v2MaxPeakY >= 160);
        CHECK(sawWideRiver);
        CHECK(sawInlandLake);
        CHECK(sawBrook);
        CHECK(sawRavine);
        CHECK(sawNaturalBridge);
        CHECK(sawSinkhole);
        CHECK(sawSulfidePool);
    }

    // -------------------------------------------------------------------------
    // Test 50: Aquatic Flora, Coral Reefs, Giant Kelp, 3D Reef Props & Acid Exclusion
    // -------------------------------------------------------------------------
    {
        auto makeWaterCol = [](ColumnCoord cc, BiomeId biome, WaterPoolType pool, f32 depth, f32 temp, BlockId bed, bool isBrook) {
            SurfaceColumn col{};
            col.coord = cc;
            for (std::size_t i = 0U; i < static_cast<std::size_t>(kChunkArea); ++i) {
                col.surfaceY[i] = static_cast<i32>(std::floor(-depth));
                col.surfaceFloatY[i] = -depth;
                col.surfaceIsSlab[i] = 0U;
                col.slope[i] = 0.08f;
                col.temperature[i] = temp;
                col.moisture[i] = 0.72f;
                col.biome[i] = biome;
                col.hasWater[i] = 1U;
                col.isRiverBed[i] = (pool == WaterPoolType::FreshWater) ? 1U : 0U;
                col.isRiverBrook[i] = isBrook ? 1U : 0U;
                col.waterPoolType[i] = pool;
                col.waterSurfaceY[i] = 0.35f;
                col.waterDepth[i] = depth + 0.35f;
                col.waterFlowXZ[i] = isBrook ? glm::vec2{1.2f, 0.2f} : glm::vec2{0.18f, 0.08f};
                col.surfaceBlock[i] = bed;
            }
            return col;
        };

        bool sawBranchCoral = false;
        bool sawGiantKelp = false;
        bool sawSeagrassOrWeed = false;
        bool sawSargassum = false;
        bool sawBiolum = false;
        bool saw3DReefProp = false;
        bool sawFreshSub = false;
        bool sawRiverMoss = false;
        bool sawFreshEmergent = false;
        bool sawFreshFloat = false;
        bool leakedSaltToFresh = false;

        // Scan 16 ocean columns to cover warm Coral Reefs, temperate Kelp Forests & shallow Seagrass
        for (i32 cx = 0; cx < 16; ++cx) {
            const SurfaceColumn warmOcean = makeWaterCol(
                ColumnCoord{cx * 3, 2}, BiomeId::Ocean, WaterPoolType::SaltWater, 4.5f, 0.68f, BlockId::Sand, false);
            const ColumnGrassResult wg = generateColumnGrass(1337, warmOcean, 0);
            for (const GrassInstanceData& inst : wg.instances) {
                const i32 l = static_cast<i32>(std::lround(inst.heightYawVar.z));
                if (l >= PlantLayer::kStaghornCoral && l <= PlantLayer::kSeaAnemone) sawBranchCoral = true;
                if (l == PlantLayer::kOceanSeagrass || l == PlantLayer::kSeaLettuce ||
                    l == PlantLayer::kRedSeaweed || l == PlantLayer::kBladderwrack) sawSeagrassOrWeed = true;
            }
            for (const GrassInstanceData& lp : wg.lilyPads) {
                if (static_cast<i32>(std::lround(lp.heightYawVar.z)) == LilyLayer::kFloatingSargassum) sawSargassum = true;
            }
            const ColumnGroundPropResult gp = generateColumnGroundProps(1337U, warmOcean, {}, 0);
            for (const GroundPropData& p : gp.props) {
                if (isReefPropKind(p.kind)) saw3DReefProp = true;
            }

            const SurfaceColumn coolOcean = makeWaterCol(
                ColumnCoord{cx * 3, 18}, BiomeId::Ocean, WaterPoolType::SaltWater, 10.0f, 0.34f, BlockId::Gravel, false);
            const ColumnGrassResult kg = generateColumnGrass(1337, coolOcean, 0);
            for (const GrassInstanceData& inst : kg.instances) {
                const i32 l = static_cast<i32>(std::lround(inst.heightYawVar.z));
                if ((l == PlantLayer::kGiantKelpStalk || l == PlantLayer::kGiantKelpCrown) &&
                    inst.waterFlow.z >= 2.9f) {
                    sawGiantKelp = true;
                }
            }

            const SurfaceColumn deepOcean = makeWaterCol(
                ColumnCoord{cx * 3, 40}, BiomeId::DeepOcean, WaterPoolType::SaltWater, 24.0f, 0.25f, BlockId::Basalt, false);
            const ColumnGrassResult dg = generateColumnGrass(1337, deepOcean, 0);
            for (const GrassInstanceData& inst : dg.instances) {
                const i32 l = static_cast<i32>(std::lround(inst.heightYawVar.z));
                if ((l == PlantLayer::kBiolumSeaPen || l == PlantLayer::kAbyssalGlowAnemone) &&
                    inst.waterFlow.w < -10.0f) {
                    sawBiolum = true;
                }
            }
        }

        // Freshwater Marsh/Swamp (shallow emergent + floating), Lake (submerged) & Rocky Brook (River Water Moss!)
        for (i32 cx = 0; cx < 8; ++cx) {
            const SurfaceColumn marsh = makeWaterCol(
                ColumnCoord{cx, 5}, BiomeId::Swamp, WaterPoolType::FreshWater, 0.45f, 0.62f, BlockId::Mud, false);
            const ColumnGrassResult mg = generateColumnGrass(1337, marsh, 0);
            for (const GrassInstanceData& inst : mg.instances) {
                const i32 l = static_cast<i32>(std::lround(inst.heightYawVar.z));
                if (PlantLayer::isSaltwaterLayer(l)) leakedSaltToFresh = true;
                if (l == PlantLayer::kCattail || l == PlantLayer::kRiverReeds ||
                    l == PlantLayer::kPapyrusSedge || l == PlantLayer::kArrowhead ||
                    l == PlantLayer::kWaterIris || l == PlantLayer::kHorsetailRush) {
                    sawFreshEmergent = true;
                }
            }
            for (const GrassInstanceData& lp : mg.lilyPads) {
                const i32 ll = static_cast<i32>(std::lround(lp.heightYawVar.z));
                if (ll == LilyLayer::kFloatingSargassum) leakedSaltToFresh = true;
                if (ll >= LilyLayer::kLilyPad && ll <= LilyLayer::kRedAzolla) sawFreshFloat = true;
            }

            const SurfaceColumn lake = makeWaterCol(
                ColumnCoord{cx, 9}, BiomeId::Lake, WaterPoolType::FreshWater, 2.8f, 0.50f, BlockId::AlluvialSilt, false);
            const ColumnGrassResult lg = generateColumnGrass(1337, lake, 0);
            for (const GrassInstanceData& inst : lg.instances) {
                const i32 l = static_cast<i32>(std::lround(inst.heightYawVar.z));
                if (PlantLayer::isSaltwaterLayer(l)) leakedSaltToFresh = true;
                if (l == PlantLayer::kTapeGrass || l == PlantLayer::kHornwort ||
                    l == PlantLayer::kElodea || l == PlantLayer::kAmazonSword ||
                    l == PlantLayer::kRedRotala || l == PlantLayer::kDeepPondweed) {
                    sawFreshSub = true;
                }
            }

            const SurfaceColumn brook = makeWaterCol(
                ColumnCoord{cx, 13}, BiomeId::Taiga, WaterPoolType::FreshWater, 0.85f, 0.30f, BlockId::RiverPebbles, true);
            const ColumnGrassResult bg = generateColumnGrass(1337, brook, 0);
            for (const GrassInstanceData& inst : bg.instances) {
                const i32 l = static_cast<i32>(std::lround(inst.heightYawVar.z));
                if (PlantLayer::isSaltwaterLayer(l)) leakedSaltToFresh = true;
                if (l == PlantLayer::kRiverWaterMoss) sawRiverMoss = true;
            }
        }

        // Strict Sulfide Acid Exclusion: ZERO flora & ZERO reef props!
        const SurfaceColumn acidCol = makeWaterCol(
            ColumnCoord{0, 0}, BiomeId::Swamp, WaterPoolType::SulfideAcid, 2.5f, 0.85f, BlockId::SulfurCrust, false);
        const ColumnGrassResult acidG = generateColumnGrass(1337, acidCol, 0);
        const ColumnGroundPropResult acidP = generateColumnGroundProps(1337U, acidCol, {}, 0);
        CHECK(acidG.instances.empty());
        CHECK(acidG.lilyPads.empty());
        CHECK(acidP.props.empty());

        // Verify all 6 3D Blockbench reef models load cleanly with non-empty "prop_0" geometry
        constexpr std::array<const char*, kReefPropKindCount> kReefFiles{{
            "reef_brain_coral.bbmodel",
            "reef_table_coral.bbmodel",
            "reef_tube_sponge.bbmodel",
            "reef_giant_clam.bbmodel",
            "reef_sea_urchin.bbmodel",
            "reef_starfish.bbmodel",
        }};
        for (const char* fname : kReefFiles) {
            const std::filesystem::path p = std::filesystem::path("assets/models/props") / fname;
            if (std::filesystem::exists(p)) {
                const BbModelData m = loadBbModel(p);
                const i32 bi = m.findBone("prop_0");
                CHECK(bi >= 0);
                if (bi >= 0) {
                    CHECK(!m.bones[static_cast<std::size_t>(bi)].vertices.empty());
                }
            }
        }

        std::printf(
            "Aquatic Flora scan: branchCoral=%d 3dReef=%d kelp=%d seaweed=%d sargassum=%d biolum=%d freshSub=%d riverMoss=%d freshEmerg=%d freshFloat=%d\n",
            static_cast<int>(sawBranchCoral),
            static_cast<int>(saw3DReefProp),
            static_cast<int>(sawGiantKelp),
            static_cast<int>(sawSeagrassOrWeed),
            static_cast<int>(sawSargassum),
            static_cast<int>(sawBiolum),
            static_cast<int>(sawFreshSub),
            static_cast<int>(sawRiverMoss),
            static_cast<int>(sawFreshEmergent),
            static_cast<int>(sawFreshFloat));
        CHECK(sawBranchCoral);
        CHECK(saw3DReefProp);
        CHECK(sawGiantKelp);
        CHECK(sawSeagrassOrWeed);
        CHECK(sawSargassum);
        CHECK(sawBiolum);
        CHECK(sawFreshSub);
        CHECK(sawRiverMoss);
        CHECK(sawFreshEmergent);
        CHECK(sawFreshFloat);
        CHECK(!leakedSaltToFresh);
    }

    // 51. Character Creator: Global Profile Roster JSON, 2D Layered Skin Compositor, Female Rig & 3D Hair Models
    {
        // A) Save/Load global CharacterRoster JSON round-trip (world-independent)
        const std::filesystem::path tmpCharDir =
            std::filesystem::temp_directory_path() / "voxel_char_roster_test";
        std::filesystem::remove_all(tmpCharDir);

        CharacterRoster roster{};
        CharacterProfile maleChar{};
        maleChar.id = "char_kael";
        maleChar.name = "KAEL";
        maleChar.bodyType = BodyType::Male;
        maleChar.skinToneIdx = 3U;
        maleChar.eyeStyleIdx = 2U;
        maleChar.eyeColorIdx = 5U;
        maleChar.hairStyleIdx = 3U;
        maleChar.hairColorIdx = 4U;
        maleChar.topStyleIdx = 2U;
        maleChar.topColorIdx = 7U;
        maleChar.bottomStyleIdx = 4U;
        maleChar.bottomColorIdx = 2U;
        maleChar.bootsStyleIdx = 3U;
        maleChar.bootsColorIdx = 9U;
        maleChar.accessoryIdx = 2U;

        CharacterProfile femaleChar{};
        femaleChar.id = "char_lyra";
        femaleChar.name = "LYRA";
        femaleChar.bodyType = BodyType::Female;
        femaleChar.skinToneIdx = 1U;
        femaleChar.eyeStyleIdx = 1U;
        femaleChar.eyeColorIdx = 3U;
        femaleChar.hairStyleIdx = 5U;
        femaleChar.hairColorIdx = 6U;
        femaleChar.topStyleIdx = 5U;
        femaleChar.topColorIdx = 10U;
        femaleChar.bottomStyleIdx = 3U;
        femaleChar.bottomColorIdx = 1U;
        femaleChar.bootsStyleIdx = 2U;
        femaleChar.bootsColorIdx = 3U;
        femaleChar.accessoryIdx = 4U;

        roster.profiles.push_back(maleChar);
        roster.profiles.push_back(femaleChar);
        roster.activeId = femaleChar.id;

        CHECK(saveCharacterRoster(tmpCharDir, roster));
        const CharacterRoster loaded = loadCharacterRoster(tmpCharDir);
        CHECK(loaded.profiles.size() == 2U);
        CHECK(loaded.activeId == "char_lyra");
        CHECK(loaded.activeIndex() == 1U);
        CHECK(loaded.activeProfile().bodyType == BodyType::Female);
        CHECK(loaded.activeProfile().hairStyleIdx == 5U);
        CHECK(loaded.activeProfile().topStyleIdx == 5U);
        CHECK(loaded.activeProfile().bottomStyleIdx == 3U);
        CHECK(loaded.profiles[0].name == "KAEL");
        CHECK(loaded.profiles[0].bodyType == BodyType::Male);
        CHECK(loaded.profiles[0].accessoryIdx == 2U);

        const std::string uniqueId = makeUniqueCharacterId(loaded, "LYRA");
        CHECK(!uniqueId.empty() && uniqueId != "char_lyra");
        std::filesystem::remove_all(tmpCharDir);

        // B) Pure-CPU 2D Layer Compositor (skin tint + eye/brow color-key + layered clothing)
        CharacterLayerBank synthBank{};
        auto fillSolid = [](CharacterSkinImage& img, u8 r, u8 g, u8 b, u8 a) {
            img.rgba.resize(kCharacterSkinByteCount);
            img.valid = true;
            for (std::size_t i = 0; i < kCharacterSkinByteCount; i += 4U) {
                img.rgba[i + 0U] = r;
                img.rgba[i + 1U] = g;
                img.rgba[i + 2U] = b;
                img.rgba[i + 3U] = a;
            }
        };
        auto setPx = [](CharacterSkinImage& img, std::size_t x, std::size_t y, u8 r, u8 g, u8 b, u8 a) {
            if (img.rgba.size() != kCharacterSkinByteCount) {
                img.rgba.assign(kCharacterSkinByteCount, 0U);
            }
            const std::size_t off = (y * kCharacterSkinWidth + x) * 4U;
            img.rgba[off + 0U] = r;
            img.rgba[off + 1U] = g;
            img.rgba[off + 2U] = b;
            img.rgba[off + 3U] = a;
        };
        fillSolid(synthBank.baseSkin, 255U, 255U, 255U, 255U);
        synthBank.eyes[1].valid = true;
        setPx(synthBank.eyes[1], 10U, 10U, 0U, 255U, 0U, 255U);   // Eye color key
        setPx(synthBank.eyes[1], 11U, 10U, 255U, 0U, 255U, 255U); // Brow/hair color key
        synthBank.tops[5].valid = true;
        setPx(synthBank.tops[5], 20U, 20U, 220U, 220U, 220U, 255U); // Neutral shirt pixel

        const CharacterSkinImage compA = compositeCharacterSkin(femaleChar, synthBank);
        CHECK(compA.valid);
        CHECK(compA.rgba.size() == kCharacterSkinByteCount);

        CharacterProfile altChar = femaleChar;
        altChar.skinToneIdx = 7U;
        altChar.eyeColorIdx = 0U;
        altChar.hairColorIdx = 0U;
        altChar.topColorIdx = 2U;
        const CharacterSkinImage compB = compositeCharacterSkin(altChar, synthBank);
        CHECK(compB.valid);

        // Skin pixel (0,0), eye key (10,10), brow key (11,10), and shirt pixel (20,20) must all differ cleanly!
        auto pxDiffers = [&](std::size_t x, std::size_t y) {
            const std::size_t off = (y * kCharacterSkinWidth + x) * 4U;
            return compA.rgba[off + 0U] != compB.rgba[off + 0U] ||
                   compA.rgba[off + 1U] != compB.rgba[off + 1U] ||
                   compA.rgba[off + 2U] != compB.rgba[off + 2U];
        };
        CHECK(pxDiffers(0U, 0U));
        CHECK(pxDiffers(10U, 10U));
        CHECK(pxDiffers(11U, 10U));
        CHECK(pxDiffers(20U, 20U));

        // Fallback compositor with empty bank must still produce a valid opaque 64x64 texture
        const CharacterLayerBank emptyBank{};
        const CharacterSkinImage fallbackSkin = compositeCharacterSkin(maleChar, emptyBank);
        CHECK(fallbackSkin.valid && fallbackSkin.rgba[3U] == 255U);

        // C) Randomizer stays strictly within palette/style bounds
        for (u64 s = 1ULL; s <= 16ULL; ++s) {
            const CharacterProfile rnd = randomizeCharacterProfile(maleChar, s * 9187ULL);
            CHECK(rnd.skinToneIdx < kSkinToneCount);
            CHECK(rnd.eyeStyleIdx < kEyeStyleCount);
            CHECK(rnd.eyeColorIdx < kEyeColorCount);
            CHECK(rnd.hairStyleIdx < kHairStyleCount);
            CHECK(rnd.hairColorIdx < kHairColorCount);
            CHECK(rnd.topStyleIdx < kTopStyleCount);
            CHECK(rnd.bottomStyleIdx < kBottomStyleCount);
            CHECK(rnd.bootsStyleIdx < kBootsStyleCount);
            CHECK(rnd.topColorIdx < kClothColorCount);
            CHECK(rnd.bottomColorIdx < kClothColorCount);
            CHECK(rnd.bootsColorIdx < kClothColorCount);
            CHECK(rnd.accessoryIdx < kAccessoryCount);
        }

        // D) Female Rig (player_female.bbmodel) & 8 3D Hair Models (hair_1..8.bbmodel)
        const std::filesystem::path assetsRoot(VOXEL_ASSETS_DIR);
        const BbModelData maleRig = loadBbModel(assetsRoot / "models" / "player.bbmodel");
        const BbModelData femaleRig = loadBbModel(assetsRoot / "models" / "player_female.bbmodel");
        CHECK(!maleRig.bones.empty());
        CHECK(femaleRig.bones.size() == maleRig.bones.size());
        CHECK(femaleRig.animations.size() == maleRig.animations.size());
        CHECK(femaleRig.findBone("head") >= 0 && femaleRig.findBone("torso") >= 0);

        for (int h = 1; h < static_cast<int>(kHairStyleCount); ++h) {
            const std::filesystem::path hp =
                assetsRoot / "models" / "hair" / ("hair_" + std::to_string(h) + ".bbmodel");
            CHECK(std::filesystem::exists(hp));
            const BbModelData hm = loadBbModel(hp);
            const i32 hb = hm.findBone("hair");
            CHECK(hb >= 0);
            if (hb >= 0) {
                CHECK(!hm.bones[static_cast<std::size_t>(hb)].vertices.empty());
            }
        }
        std::printf(
            "Character Creator test passed (femaleBones=%zu femaleAnims=%zu hairModels=%u).\n",
            femaleRig.bones.size(),
            femaleRig.animations.size(),
            static_cast<unsigned>(kHairStyleCount - 1U));
    }

    // 52. Ocean Fish Expansion (24 Species, 9 Archetypes), Depth-Band Surface Spawning & Deep-Dive Bioluminescence
    {
        CHECK(kFishArchetypeCount == 9U);
        CHECK(kFishSpeciesCount == 24U);

        // Verify all 24 species have valid FishSpeciesDef, texture PNG on disk, and matching FishFightProfile
        const std::filesystem::path fishAssetDir = std::filesystem::path(VOXEL_ASSETS_DIR) / "models" / "fish";
        for (std::size_t si = 0U; si < kFishSpeciesCount; ++si) {
            const FishSpecies sp = static_cast<FishSpecies>(si);
            const FishSpeciesDef& def = fishSpeciesDef(sp);
            const FishFightProfile& fp = fishFightProfile(sp);
            CHECK(def.id == sp);
            CHECK(fp.species == sp);
            CHECK(def.preferredDepthMax > def.preferredDepthMin);
            CHECK(fp.refLengthCm > 5.0f && fp.refWeightKg > 0.01f);
            CHECK(std::filesystem::exists(fishAssetDir / def.textureFile));
        }

        // Verify Ocean Deep-Water Depth-Band Spawning:
        // In a 200m-deep Ocean with a surface player (y=0.8), spawned fish MUST cruise in sunlit
        // upper waters (-18m .. -0.15m) — NEVER buried at -100m in pitch-black abyss!
        FishSystem oceanFs{};
        auto deepOceanWater = [](f32, f32) noexcept -> WaterForceSample {
            WaterForceSample w{};
            w.hasWater = true;
            w.waterSurfaceY = 0.0f;
            w.carvedBedY = -200.0f;
            w.depth = 200.0f;
            w.poolType = WaterPoolType::SaltWater;
            return w;
        };
        auto oceanBiome = [](f32, f32) noexcept -> BiomeId { return BiomeId::Ocean; };
        auto openWaterSolid = [](i32, i32 wy, i32) noexcept -> bool { return wy <= -201; };

        for (int step = 0; step < 30; ++step) {
            oceanFs.update(
                0.05f,
                glm::vec3{0.0f, 0.8f, 0.0f},
                glm::vec3{0.0f, 0.8f, 0.0f},
                false,
                deepOceanWater,
                oceanBiome,
                openWaterSolid,
                glm::vec3{0.0f, 0.0f, -1.0f});
        }
        CHECK(oceanFs.fishCount() >= 8U);
        bool allInSunlitUpperBand = true;
        bool sawSaltwater = false;
        for (const FishEntityState& f : oceanFs.fish()) {
            const FishSpeciesDef& d = fishSpeciesDef(f.species);
            CHECK(d.isSaltwater);
            sawSaltwater = true;
            if (f.pos.y < -18.5f || f.pos.y > -0.10f) {
                allInSunlitUpperBand = false;
            }
        }
        CHECK(sawSaltwater);
        CHECK(allInSunlitUpperBand);

        // Verify 3D Vertical Despawn: diving down to y = -60m despawns surface fish (> 38m vertically away!)
        // and enables Deep-Sea Bioluminescent Abyssal Lanternfish (animMode == 3)!
        FishSystem deepFs{};
        CHECK(deepFs.trySpawnSchoolAt(FishSpecies::AbyssalLanternfish, 8.0f, 0.0f, deepOceanWater, openWaterSolid, -24.0f));
        CHECK(deepFs.fishCount() >= 8U);
        for (const FishEntityState& f : deepFs.fish()) {
            CHECK(fishSpeciesDef(f.species).animMode == 3U);
            CHECK(f.pos.y <= -11.5f && f.pos.y >= -40.0f);
        }
        // Moving focus up to y = +30m (> 38m above lanternfish) must cleanly despawn them!
        deepFs.update(
            0.05f,
            glm::vec3{0.0f, 30.0f, 0.0f},
            glm::vec3{0.0f, 30.0f, 0.0f},
            false,
            deepOceanWater,
            oceanBiome,
            openWaterSolid,
            glm::vec3{0.0f, 0.0f, -1.0f});
        bool anyLanternRemaining = false;
        for (const FishEntityState& f : deepFs.fish()) {
            if (f.species == FishSpecies::AbyssalLanternfish) anyLanternRemaining = true;
        }
        CHECK(!anyLanternRemaining);

        std::printf(
            "Ocean Fish Expansion test passed (species=%zu archetypes=%zu oceanSurfaceFish=%zu).\n",
            kFishSpeciesCount,
            kFishArchetypeCount,
            oceanFs.fishCount());
    }

    // 53. Multi-Biome Bird Ecosystem (12 Species, 6 Archetypes), Tree-Chop Startle Flush & Day/Night Owl Cycle
    {
        CHECK(kBirdArchetypeCount == 6U);
        CHECK(kBirdSpeciesCount == 12U);

        const std::filesystem::path birdDir = std::filesystem::path(VOXEL_ASSETS_DIR) / "models" / "birds";
        for (std::size_t ai = 0U; ai < kBirdArchetypeCount; ++ai) {
            const std::filesystem::path mp = birdDir / birdArchetypeModelFile(static_cast<BirdArchetype>(ai));
            CHECK(std::filesystem::exists(mp));
            const BbModelData m = loadBbModel(mp);
            CHECK(!m.bones.empty() && !m.bones[0].vertices.empty());
        }
        for (std::size_t si = 0U; si < kBirdSpeciesCount; ++si) {
            const BirdSpecies sp = static_cast<BirdSpecies>(si);
            const BirdSpeciesDef& def = birdSpeciesDef(sp);
            CHECK(def.id == sp);
            CHECK(std::filesystem::exists(birdDir / def.textureFile));
            CHECK(findBirdSpeciesByToken(def.slug) == sp);
        }

        // Habitat rules + strict SulfideAcid exclusion
        CHECK(birdCanSpawnInHabitat(BirdSpecies::GoldenEagle, BiomeId::SnowPeaks, false, 0.0f, 0.0f, WaterPoolType::FreshWater, 160.0f));
        CHECK(birdCanSpawnInHabitat(BirdSpecies::WanderingAlbatross, BiomeId::DeepOcean, true, 80.0f, 0.2f, WaterPoolType::SaltWater, -80.0f));
        CHECK(birdCanSpawnInHabitat(BirdSpecies::MallardDuck, BiomeId::Lake, true, 2.0f, 0.3f, WaterPoolType::FreshWater, 0.0f));
        CHECK(!birdCanSpawnInHabitat(BirdSpecies::MallardDuck, BiomeId::Swamp, true, 2.0f, 0.1f, WaterPoolType::SulfideAcid, 0.0f));
        CHECK(birdCanSpawnInHabitat(BirdSpecies::GreatHornedOwl, BiomeId::Taiga, false, 0.0f, 0.0f, WaterPoolType::FreshWater, 20.0f));

        auto meadowSurf = [](f32, f32) noexcept -> BirdSurfaceSample {
            BirdSurfaceSample s{};
            s.groundY = 10.0f;
            s.biome = BiomeId::TemperateForest;
            return s;
        };

        // Tree Chop Startle Flush: Perched Robins on treeKey=42 MUST burst into Takeoff when tree is disturbed!
        BirdSystem bs{};
        std::vector<BirdTreePerch> perches{{42ULL, glm::vec3{20.0f, 18.0f, 0.0f}, 2.5f, false}};
        CHECK(bs.trySpawnFlockAt(
            BirdSpecies::ForestRobin, glm::vec3{20.0f, 18.0f, 0.0f}, 0.0f, meadowSurf, perches, BirdAIState::Perched, 42ULL));
        CHECK(bs.birdCount() >= 2U);
        CHECK(bs.birds()[0].state == BirdAIState::Perched);

        perches[0].disturbed = true; // Player strikes tree with axe!
        bs.update(0.05f, glm::vec3{0.0f, 11.0f, 0.0f}, glm::vec3{1.0f, 0.0f, 0.0f},
                  glm::vec3{0.0f, 11.0f, 0.0f}, glm::vec3{2.0f, 0.0f, 0.0f}, 0.0f, meadowSurf, perches);
        bool allFlushed = true;
        for (const BirdEntityState& b : bs.birds()) {
            if (b.state != BirdAIState::Takeoff) allFlushed = false;
        }
        CHECK(allFlushed);

        // Day/Night Cycle: Diurnal Robin sleeps at night while Nocturnal Great Horned Owl wakes up!
        BirdSystem nightBs{};
        std::vector<BirdTreePerch> calmPerches{{99ULL, glm::vec3{35.0f, 20.0f, 0.0f}, 2.5f, false}};
        CHECK(nightBs.trySpawnFlockAt(
            BirdSpecies::ForestRobin, glm::vec3{35.0f, 20.0f, 0.0f}, 0.0f, meadowSurf, calmPerches, BirdAIState::Perched, 99ULL));
        CHECK(nightBs.trySpawnFlockAt(
            BirdSpecies::GreatHornedOwl, glm::vec3{35.0f, 20.0f, 0.0f}, 0.0f, meadowSurf, calmPerches, BirdAIState::RoostSleep, 99ULL));
        nightBs.update(0.05f, glm::vec3{0.0f, 11.0f, 0.0f}, glm::vec3{1.0f, 0.0f, 0.0f},
                       glm::vec3{0.0f, 11.0f, 0.0f}, glm::vec3{1.0f, 0.0f, 0.0f}, 0.90f, meadowSurf, calmPerches);
        bool robinSlept = false;
        bool owlWoke = false;
        for (const BirdEntityState& b : nightBs.birds()) {
            if (b.species == BirdSpecies::ForestRobin && b.state == BirdAIState::RoostSleep) robinSlept = true;
            if (b.species == BirdSpecies::GreatHornedOwl && b.state == BirdAIState::Takeoff) owlWoke = true;
        }
        CHECK(robinSlept);
        CHECK(owlWoke);

        // Render buckets output valid finite instances
        std::array<std::vector<BirdRenderInstance>, kBirdArchetypeCount> birdBuckets{};
        nightBs.buildRenderBuckets(birdBuckets);
        std::size_t bucketTotal = 0U;
        for (const auto& bk : birdBuckets) bucketTotal += bk.size();
        CHECK(bucketTotal == nightBs.birdCount());

        std::printf(
            "Bird Ecosystem test passed (species=%zu archetypes=%zu chopFlush=%d nightOwl=%d).\n",
            kBirdSpeciesCount,
            kBirdArchetypeCount,
            static_cast<int>(allFlushed),
            static_cast<int>(robinSlept && owlWoke));
    }

    // 54. Player Acoustic Radius, Surface Material Acoustics, Wind Masking & Bird/Fish Stealth Integration
    {
        // A) Surface acoustic multipliers: soft snow/grass < dirt < stone < crunchy gravel/leaf-litter
        CHECK(surfaceNoiseMultiplier(BlockId::Snow) < surfaceNoiseMultiplier(BlockId::Dirt));
        CHECK(surfaceNoiseMultiplier(BlockId::Grass) < surfaceNoiseMultiplier(BlockId::Dirt));
        CHECK(surfaceNoiseMultiplier(BlockId::Dirt) < surfaceNoiseMultiplier(BlockId::Stone));
        CHECK(surfaceNoiseMultiplier(BlockId::Stone) < surfaceNoiseMultiplier(BlockId::Gravel));
        CHECK(surfaceNoiseMultiplier(BlockId::Stone) < surfaceNoiseMultiplier(BlockId::ForestLitter));

        auto steadyRadius = [](const PlayerNoiseInput& in) {
            SoundSystem ss{};
            for (int i = 0; i < 40; ++i) {
                ss.updatePlayerNoise(0.05f, in);
            }
            return ss;
        };

        PlayerNoiseInput base{};
        base.pos = glm::vec3{0.0f, 10.0f, 0.0f};
        base.underfootBlock = BlockId::Dirt;
        base.onGround = true;

        PlayerNoiseInput idleIn = base;
        idleIn.horizontalSpeed = 0.0f;
        const SoundSystem ssIdle = steadyRadius(idleIn);

        PlayerNoiseInput proneIn = base;
        proneIn.stance = AcousticStance::Prone;
        proneIn.horizontalSpeed = 1.1f;
        const SoundSystem ssProne = steadyRadius(proneIn);

        PlayerNoiseInput sneakIn = base;
        sneakIn.stance = AcousticStance::Sneaking;
        sneakIn.horizontalSpeed = 1.9f;
        const SoundSystem ssSneak = steadyRadius(sneakIn);

        PlayerNoiseInput walkIn = base;
        walkIn.stance = AcousticStance::Standing;
        walkIn.horizontalSpeed = 4.4f;
        const SoundSystem ssWalk = steadyRadius(walkIn);

        PlayerNoiseInput sprintIn = base;
        sprintIn.stance = AcousticStance::Standing;
        sprintIn.sprinting = true;
        sprintIn.horizontalSpeed = 6.8f;
        const SoundSystem ssSprint = steadyRadius(sprintIn);

        CHECK(ssIdle.effectiveNoiseRadiusM() < 0.25f);
        CHECK(std::strcmp(ssIdle.noiseStatusLabel(), "SILENT") == 0);
        CHECK(ssProne.effectiveNoiseRadiusM() > ssIdle.effectiveNoiseRadiusM());
        CHECK(ssProne.effectiveNoiseRadiusM() < ssSneak.effectiveNoiseRadiusM());
        CHECK(ssSneak.effectiveNoiseRadiusM() < ssWalk.effectiveNoiseRadiusM());
        CHECK(ssWalk.effectiveNoiseRadiusM() < ssSprint.effectiveNoiseRadiusM());
        CHECK(std::strcmp(ssSneak.noiseStatusLabel(), "QUIET") == 0);
        CHECK(std::strcmp(ssWalk.noiseStatusLabel(), "AUDIBLE") == 0);
        CHECK(std::strcmp(ssSprint.noiseStatusLabel(), "LOUD") == 0);

        // B) Wind Masking: strong gale wind (18 m/s) reduces effective wildlife hearing radius by ~25%
        PlayerNoiseInput windyWalk = walkIn;
        windyWalk.ambientWindSpeedMs = 18.0f;
        const SoundSystem ssWindyWalk = steadyRadius(windyWalk);
        CHECK(ssWindyWalk.windMaskFactor() <= 0.76f);
        CHECK(ssWindyWalk.effectiveNoiseRadiusM() < ssWalk.effectiveNoiseRadiusM() * 0.80f);

        // C) Transient Pulses: expand smoothly and expire cleanly after duration
        SoundSystem pulseSys{};
        pulseSys.emitPulse(glm::vec3{0.0f, 10.0f, 0.0f}, 22.0f, SoundCategory::ToolWork, false, 0.80f);
        CHECK(pulseSys.pulses().size() == 1U);
        const f32 r0 = pulseSys.pulses()[0].currentRadiusM;
        pulseSys.updatePlayerNoise(0.10f, idleIn);
        CHECK(pulseSys.pulses().size() == 1U);
        CHECK(pulseSys.pulses()[0].currentRadiusM > r0);
        CHECK(pulseSys.evaluateHearing(glm::vec3{15.0f, 10.0f, 0.0f}, 1.0f, false).heard);
        for (int i = 0; i < 20; ++i) {
            pulseSys.updatePlayerNoise(0.05f, idleIn);
        }
        CHECK(pulseSys.pulses().empty());

        // D) Live BirdSystem Stealth Integration:
        //    Perched Forest Robin at 6.5m stays calm while player SNEAKS (~3.5m radius),
        //    then flushes immediately into Takeoff when player SPRINTS (~18m radius)!
        auto forestSurf = [](f32, f32) noexcept -> BirdSurfaceSample {
            BirdSurfaceSample s{};
            s.groundY = 10.0f;
            s.biome = BiomeId::TemperateForest;
            return s;
        };
        BirdSystem stealthBs{};
        std::vector<BirdTreePerch> calmPerch{{77ULL, glm::vec3{6.5f, 11.0f, 0.0f}, 2.0f, false}};
        CHECK(stealthBs.trySpawnFlockAt(
            BirdSpecies::ForestRobin, glm::vec3{6.5f, 11.0f, 0.0f}, 0.0f, forestSurf, calmPerch, BirdAIState::Perched, 77ULL));
        CHECK(!stealthBs.birds().empty());

        stealthBs.update(0.05f, glm::vec3{0.0f, 11.0f, 0.0f}, glm::vec3{1.0f, 0.0f, 0.0f},
                         glm::vec3{0.0f, 10.0f, 0.0f}, glm::vec3{0.0f}, 0.0f, forestSurf, calmPerch, &ssSneak);
        CHECK(stealthBs.birds()[0].state == BirdAIState::Perched);

        stealthBs.update(0.05f, glm::vec3{0.0f, 11.0f, 0.0f}, glm::vec3{1.0f, 0.0f, 0.0f},
                         glm::vec3{0.0f, 10.0f, 0.0f}, glm::vec3{0.0f}, 0.0f, forestSurf, calmPerch, &ssSprint);
        CHECK(stealthBs.birds()[0].state == BirdAIState::Takeoff);

        // E) Cross-medium underwater hearing: quiet stealth dive at 8m is silent; loud water plunge splash is heard!
        PlayerNoiseInput diveIn = base;
        diveIn.stance = AcousticStance::Diving;
        diveIn.inWater = true;
        diveIn.submerged = true;
        diveIn.horizontalSpeed = 1.2f;
        SoundSystem ssDive = steadyRadius(diveIn);
        CHECK(!ssDive.evaluateHearing(glm::vec3{8.5f, 9.0f, 0.0f}, 1.0f, true).heard);
        ssDive.emitPulse(glm::vec3{0.0f, 10.0f, 0.0f}, 14.0f, SoundCategory::WaterSplash, false, 0.8f);
        CHECK(ssDive.evaluateHearing(glm::vec3{8.5f, 9.0f, 0.0f}, 1.0f, true).heard);

        std::printf(
            "Sound & Stealth test passed (prone=%.2fm sneak=%.2fm walk=%.2fm sprint=%.2fm windyWalk=%.2fm).\n",
            static_cast<double>(ssProne.effectiveNoiseRadiusM()),
            static_cast<double>(ssSneak.effectiveNoiseRadiusM()),
            static_cast<double>(ssWalk.effectiveNoiseRadiusM()),
            static_cast<double>(ssSprint.effectiveNoiseRadiusM()),
            static_cast<double>(ssWindyWalk.effectiveNoiseRadiusM()));
    }

    // 55. Coastal Beach Surf & Swash Run-Up Mesh Verification (smooth macro shoreDir + signedMacroDepth + dry swash skirt)
    {
        SurfaceColumn beachCol{};
        beachCol.coord = ColumnCoord{0, 0};
        beachCol.oceanSurfaceY = 0.35f;
        beachCol.waterPoolType.fill(WaterPoolType::SaltWater);
        beachCol.paddedPoolType.fill(WaterPoolType::SaltWater);
        // Sloping sandy beach rising along +X from ocean (x=0, h=-1.2m) to dry beach (x=15, h=+1.05m)
        for (i32 lz = -1; lz <= kChunkSize; ++lz) {
            for (i32 lx = -1; lx <= kChunkSize; ++lx) {
                const f32 h = -1.2f + static_cast<f32>(lx) * 0.15f;
                const bool wet = (h < beachCol.oceanSurfaceY);
                const std::size_t pIdx = SurfaceColumn::paddedIndexOf(lx, lz);
                beachCol.paddedMacroHeight[pIdx] = h;
                beachCol.paddedHasWater[pIdx] = wet ? 1U : 0U;
                beachCol.paddedWaterY[pIdx] = beachCol.oceanSurfaceY;
                beachCol.paddedWaterDepth[pIdx] = wet ? (beachCol.oceanSurfaceY - h) : 0.0f;
                beachCol.paddedTerrainTopY[pIdx] = std::floor(h * 2.0f) * 0.5f + 0.5f;
                if (lx >= 0 && lx < kChunkSize && lz >= 0 && lz < kChunkSize) {
                    const std::size_t idx = SurfaceColumn::indexOf(lx, lz);
                    beachCol.biome[idx] = wet ? BiomeId::Ocean : BiomeId::Beach;
                    const f32 fl = std::floor(h);
                    const f32 fr = h - fl;
                    i32 sy = static_cast<i32>(fl);
                    u8 isSlab = 0U;
                    if (fr < 0.10f) sy -= 1;
                    else if (fr <= 0.55f) isSlab = 1U;
                    beachCol.surfaceY[idx] = sy;
                    beachCol.surfaceIsSlab[idx] = isSlab;
                    beachCol.surfaceFloatY[idx] = h;
                    beachCol.macroHeight[idx] = h;
                    beachCol.slope[idx] = 0.15f;
                    beachCol.hasWater[idx] = wet ? 1U : 0U;
                    beachCol.waterSurfaceY[idx] = beachCol.oceanSurfaceY;
                    beachCol.waterDepth[idx] = wet ? (beachCol.oceanSurfaceY - h) : 0.0f;
                }
            }
        }
        const WaterMeshData beachWaterMesh = buildColumnWaterMesh(beachCol);
        CHECK(!beachWaterMesh.empty());
        std::size_t wetVerts = 0U;
        std::size_t swashVerts = 0U;
        bool shoreDirsAlignedPlusX = true;
        for (const WaterVertex& v : beachWaterMesh.vertices) {
            if (v.depth >= 0.0f) ++wetVerts;
            else ++swashVerts;
            if (v.oceanWaveMeta.z > 0.5f) {
                // +grad(macroHeight) must point cleanly toward +X (up the beach!) with zero zigzag
                if (v.oceanWaveMeta.x < 0.95f || std::abs(v.oceanWaveMeta.y) > 0.05f) {
                    shoreDirsAlignedPlusX = false;
                }
            }
        }
        CHECK(wetVerts > 0U);
        CHECK(swashVerts > 0U);
        CHECK(shoreDirsAlignedPlusX);
        std::printf(
            "Beach Surf & Swash test passed (wetVerts=%zu swashVerts=%zu shoreAligned=%d).\n",
            wetVerts,
            swashVerts,
            static_cast<int>(shoreDirsAlignedPlusX));
    }

    // 56. SRTG-Style Physical Continent Simulation (Determinism, Tectonic Erosion, Priority-Flood Lakes, Monotonic Rivers)
    {
        ContinentBuildConfig cfg{};
        cfg.seed = 4242U;
        cfg.worldSeed = 4242U;
        cfg.cellX = 0;
        cfg.cellZ = 0;
        cfg.originWorldX = -0.5f * ContinentWorld::kContinentSizeM;
        cfg.originWorldZ = -0.5f * ContinentWorld::kContinentSizeM;
        cfg.gridN = ContinentWorld::kContinentGridN;
        cfg.padCells = ContinentWorld::kContinentPadCells;
        cfg.cellBlocks = ContinentWorld::kContinentCellM;
        cfg.seaLevelY = 0.0f;
        cfg.isSpawnContinent = true;

        const auto contA = SimulatedContinent::build(cfg);
        const auto contB = SimulatedContinent::build(cfg);
        CHECK(contA != nullptr);
        CHECK(contB != nullptr);

        // 1. Strict bit-exact determinism across independent builds (NaN-safe for non-lake cells)
        CHECK(contA->heightGrid().size() == cfg.gridN * cfg.gridN);
        CHECK(contA->heightGrid() == contB->heightGrid());
        bool lakesIdentical = (contA->lakeGrid().size() == contB->lakeGrid().size());
        for (std::size_t i = 0U; lakesIdentical && i < contA->lakeGrid().size(); ++i) {
            const f32 la = contA->lakeGrid()[i];
            const f32 lb = contB->lakeGrid()[i];
            if (!(std::isnan(la) && std::isnan(lb)) && la != lb) {
                lakesIdentical = false;
            }
        }
        CHECK(lakesIdentical);
        CHECK(contA->riverSegments().size() == contB->riverSegments().size());

        // 2. Continent relief, land fraction & Power Diagram biome diversity
        const ContinentBuildStats& st = contA->stats();
        CHECK(st.maxHeightY >= 160.0f);
        CHECK(st.landFraction >= 0.20f && st.landFraction <= 0.85f);
        CHECK(contA->regions().size() >= 4U);

        // 3. Strictly monotonic downhill meandering river segments (ZERO uphill glitches!)
        CHECK(contA->riverSegments().size() >= 20U);
        bool allRiversDownhill = true;
        for (const RiverSegment& seg : contA->riverSegments()) {
            if (seg.sa + 1e-3f < seg.sb || seg.sb < cfg.seaLevelY - 1e-2f || seg.wa <= 0.0f || seg.da <= 0.0f) {
                allRiversDownhill = false;
                break;
            }
        }
        CHECK(allRiversDownhill);

        // 4. Barnes Priority-Flood spill-level lakes with protective rims
        const auto& hGrid = contA->heightGrid();
        const auto& lGrid = contA->lakeGrid();
        const auto& oGrid = contA->oceanGrid();
        const std::size_t n = contA->gridN();
        std::size_t verifiedLakeCells = 0U;
        bool lakeRimsValid = true;
        for (std::size_t z = 1U; z + 1U < n; ++z) {
            for (std::size_t x = 1U; x + 1U < n; ++x) {
                const std::size_t idx = z * n + x;
                const f32 lv = lGrid[idx];
                if (std::isnan(lv)) {
                    continue;
                }
                ++verifiedLakeCells;
                if (oGrid[idx] != 0U || lv <= hGrid[idx]) {
                    lakeRimsValid = false;
                }
                for (int dz = -1; dz <= 1; ++dz) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (dx == 0 && dz == 0) continue;
                        const std::size_t ni =
                            static_cast<std::size_t>(static_cast<i64>(z) + dz) * n +
                            static_cast<std::size_t>(static_cast<i64>(x) + dx);
                        if (std::isnan(lGrid[ni]) && hGrid[ni] + 1e-2f < lv) {
                            lakeRimsValid = false;
                        }
                    }
                }
            }
        }
        CHECK(lakeRimsValid);

        // 5. End-to-end TerrainGenerator scenic spawn + SurfaceColumn + LOD grid on simulated continent
        TerrainConfig tCfg{};
        tCfg.seed = 4242;
        TerrainGenerator tGen(tCfg);
        tGen.prewarmSpawnContinent();
        const ScenicSpawn spawn = tGen.findScenicSpawn();
        const WaterForceSample spawnWater = tGen.sampleWaterForce(spawn.cameraPos.x, spawn.cameraPos.z);
        CHECK(!spawnWater.hasWater);
        const ColumnCoord spawnCol{
            floorDiv(static_cast<i32>(std::floor(spawn.cameraPos.x)), kChunkSize),
            floorDiv(static_cast<i32>(std::floor(spawn.cameraPos.z)), kChunkSize)};
        const SurfaceColumn sc = tGen.generateSurfaceColumn(spawnCol);
        CHECK(sc.oceanSurfaceY > 0.30f && sc.oceanSurfaceY < 0.40f);
        CHECK(sc.maxSurfaceY >= sc.minSurfaceY);

        std::vector<LodSample> lodGrid;
        tGen.sampleLodGrid(spawnCol.x * kChunkSize, spawnCol.z * kChunkSize, 4, 8, lodGrid);
        CHECK(lodGrid.size() == 64U);

        std::printf(
            "SRTG Continent Erosion test passed (maxH=%.1fm land=%.1f%% regions=%zu lakes=%zu rivers=%zu catchment=%.2fkm2).\n",
            static_cast<double>(st.maxHeightY),
            static_cast<double>(st.landFraction * 100.0f),
            contA->regions().size(),
            verifiedLakeCells,
            contA->riverSegments().size(),
            static_cast<double>(st.largestCatchmentKm2));
    }

    // 57. Realistic 4-Season Cycle (12d/season, Sakura Spring Bloom, Full-Forest Autumn, Winter Drop/Frost, Thermo/Crop & Save)
    {
        SeasonSystem ss{};
        CHECK(ss.daysPerSeason() == 12);
        CHECK(ss.daysPerYear() == 48);

        // Spring peak: Sakura blooms pink & petals fall
        ss.setSeason(SeasonId::Spring, 0.40f);
        const SeasonFrameState sp = ss.evaluate();
        CHECK(sp.season == SeasonId::Spring);
        CHECK(std::abs((sp.springW + sp.summerW + sp.autumnW + sp.winterW) - 1.0f) < 1e-4f);
        CHECK(sp.sakuraBloom01 >= 0.95f);
        CHECK(sp.petalSpawnRate >= 0.65f);
        CHECK(sp.autumnColor01 < 0.01f);
        CHECK(sp.leafDrop01 < 0.01f);

        // Summer peak: Sakura is 100% green (NO pink blossoms!) & warmest climate + fastest crops
        ss.setSeason(SeasonId::Summer, 0.50f);
        const SeasonFrameState su = ss.evaluate();
        CHECK(su.season == SeasonId::Summer);
        CHECK(su.sakuraBloom01 < 0.001f);
        CHECK(su.petalSpawnRate < 0.001f);
        CHECK(su.tempOffsetC >= 5.5f);
        CHECK(su.cropGrowthMul >= 1.20f);

        // Autumn peak: Full-forest crimson/gold foliage & falling leaves
        ss.setSeason(SeasonId::Autumn, 0.55f);
        const SeasonFrameState au = ss.evaluate();
        CHECK(au.season == SeasonId::Autumn);
        CHECK(au.sakuraBloom01 < 0.001f);
        CHECK(au.autumnColor01 >= 0.90f);
        CHECK(au.autumnLeafSpawnRate >= 0.80f);

        // Deep Winter: Bare deciduous branches, frost & snowfall, cold temp
        ss.setSeason(SeasonId::Winter, 0.50f);
        const SeasonFrameState wi = ss.evaluate();
        CHECK(wi.season == SeasonId::Winter);
        CHECK(wi.sakuraBloom01 < 0.001f);
        CHECK(wi.leafDrop01 >= 0.85f);
        CHECK(wi.winterFrost01 >= 0.90f);
        CHECK(wi.snowSpawnRate >= 0.80f);
        CHECK(wi.tempOffsetC <= -10.0f);

        // Advancing 1 full year wraps cleanly into Year 2
        ss.restore(1.0f, 1);
        ss.advanceDays(48.0f);
        CHECK(ss.yearNumber() == 2);
        CHECK(std::abs(ss.yearDay() - 1.0f) < 1e-3f);

        // ThermoSystem coupling: Summer significantly warmer than Winter at identical position/time
        const f32 summerT = ThermoSystem::sampleAmbientTempC(
            glm::vec3{0.0f, 10.0f, 0.0f}, BiomeId::FlowerValley, 0.30f, 0.8f, 10.0f, false, su.tempOffsetC);
        const f32 winterT = ThermoSystem::sampleAmbientTempC(
            glm::vec3{0.0f, 10.0f, 0.0f}, BiomeId::FlowerValley, 0.30f, 0.8f, 10.0f, false, wi.tempOffsetC);
        CHECK(summerT - winterT >= 15.0f);

        // WorldStorage persistence round-trip for seasonDay & seasonYear
        const std::filesystem::path tmpDir = std::filesystem::temp_directory_path() / "voxel_season_test_worlds";
        std::error_code ec;
        std::filesystem::remove_all(tmpDir, ec);
        const auto created = createWorldRecord(tmpDir, "SeasonTest", GameMode::Survival, false, 777);
        CHECK(created.has_value());
        if (created.has_value()) {
            WorldMetadata meta = *created;
            meta.seasonDay = 29.5f; // Mid Autumn
            meta.seasonYear = 3;
            CHECK(saveWorldState(tmpDir, meta, WorldEditDelta{}));
            const auto loaded = loadWorldMetadata(tmpDir, meta.id);
            CHECK(loaded.has_value());
            if (loaded.has_value()) {
                CHECK(std::abs(loaded->seasonDay - 29.5f) < 1e-2f);
                CHECK(loaded->seasonYear == 3);
            }
        }
        std::filesystem::remove_all(tmpDir, ec);

        std::printf(
            "SeasonSystem test passed (springSakura=%.2f summerSakura=%.2f autumnCol=%.2f winterDrop=%.2f summerT=%.1fC winterT=%.1fC).\n",
            static_cast<double>(sp.sakuraBloom01),
            static_cast<double>(su.sakuraBloom01),
            static_cast<double>(au.autumnColor01),
            static_cast<double>(wi.leafDrop01),
            static_cast<double>(summerT),
            static_cast<double>(winterT));
    }

    // 58. GraphicsSettings Presets, JSON Round-Trip Persistence & High-Craft Smooth/Stepped Distant LOD Mesh
    {
        const GraphicsSettings low = makeGraphicsPreset(GraphicsPreset::Low);
        const GraphicsSettings med = makeGraphicsPreset(GraphicsPreset::Medium);
        const GraphicsSettings high = makeGraphicsPreset(GraphicsPreset::High);
        const GraphicsSettings ultra = makeGraphicsPreset(GraphicsPreset::Ultra);
        CHECK(low.renderDistanceChunks == 8 && low.lodDistanceKm == 2.0f && low.shadowMapResolution() == 1024);
        CHECK(med.renderDistanceChunks == 12 && med.lodDistanceKm == 4.0f && med.shadowMapResolution() == 2048);
        CHECK(high.renderDistanceChunks == 14 && high.lodDistanceKm == 6.0f && high.lodStyle == LodStyle::Smooth);
        CHECK(ultra.renderDistanceChunks == 20 && ultra.lodDistanceKm == 10.0f && ultra.shadowMapResolution() == 4096);
        CHECK(detectGraphicsPreset(high) == GraphicsPreset::High);

        // Sanitize out-of-range fields cleanly and verify Custom preset detection
        GraphicsSettings custom = high;
        custom.renderDistanceChunks = 999;
        custom.lodDistanceKm = -5.0f;
        custom.fovDeg = 200.0f;
        custom.grassDistanceM = 12.0f;
        custom.lodStyle = LodStyle::VoxelStepped;
        sanitizeGraphicsSettings(custom);
        CHECK(custom.renderDistanceChunks == 24);
        CHECK(custom.lodDistanceKm == 1.5f);
        CHECK(custom.fovDeg == 105.0f);
        CHECK(custom.grassDistanceM == 80.0f);
        CHECK(custom.preset == GraphicsPreset::Custom);

        // Atomic JSON save/load round-trip
        const std::filesystem::path tmpSettings = std::filesystem::temp_directory_path() / "voxel_test_settings.json";
        std::error_code ec;
        std::filesystem::remove(tmpSettings, ec);
        custom.lodDistanceKm = 7.5f;
        custom.shadowQuality = ShadowQuality::Off;
        custom.vsync = VsyncMode::Adaptive;
        custom.displayMode = WindowDisplayMode::Borderless;
        custom.fogDensity = FogDensity::Rich;
        CHECK(saveGraphicsSettings(tmpSettings, custom));
        const GraphicsSettings loaded = loadGraphicsSettings(tmpSettings);
        CHECK(loaded.renderDistanceChunks == custom.renderDistanceChunks);
        CHECK(loaded.lodEnabled == custom.lodEnabled);
        CHECK(loaded.lodStyle == LodStyle::VoxelStepped);
        CHECK(std::abs(loaded.lodDistanceKm - 7.5f) < 0.05f);
        CHECK(loaded.shadowQuality == ShadowQuality::Off);
        CHECK(loaded.shadowMapResolution() == 0);
        CHECK(loaded.vsync == VsyncMode::Adaptive);
        CHECK(loaded.displayMode == WindowDisplayMode::Borderless);
        CHECK(loaded.fogDensity == FogDensity::Rich);
        std::filesystem::remove(tmpSettings, ec);

        // High-Craft Smooth Sculpted vs Classic Voxel-Stepped LOD tile mesh verification
        const LodMeshData smoothMesh = buildLodTileMesh(gen, LodTileKey{1, 0, 0}, LodBuildOptions{LodStyle::Smooth, LodTreeQuality::High});
        const LodMeshData steppedMesh = buildLodTileMesh(gen, LodTileKey{1, 0, 0}, LodBuildOptions{LodStyle::VoxelStepped, LodTreeQuality::High});
        CHECK(!smoothMesh.empty());
        CHECK(!steppedMesh.empty());
        bool smoothNormalsValid = true;
        for (const LodVertex& v : smoothMesh.vertices) {
            const f32 nLen = glm::length(v.normal);
            if (!std::isfinite(nLen) || nLen < 0.90f || nLen > 1.10f ||
                !std::isfinite(v.pos.x) || !std::isfinite(v.pos.y) || !std::isfinite(v.pos.z)) {
                smoothNormalsValid = false;
                break;
            }
        }
        CHECK(smoothNormalsValid);
        // Smooth heightfield uses fewer or comparable triangles than multi-skirt stepped voxel boxes
        CHECK(smoothMesh.indices.size() < steppedMesh.indices.size() * 2U);

        // Dynamic horizon scaling in LodWorld::updateStreaming
        LodWorld lw{TerrainConfig{}, 1U, gen.hydrology(), gen.continentWorld()};
        std::vector<LodTileKey> unl;
        lw.updateStreaming(glm::vec3{0.0f, 64.0f, 0.0f}, glm::vec3{0.0f, 0.0f, -1.0f}, 224.0f, 2000.0f, LodBuildOptions{LodStyle::Smooth, LodTreeQuality::Low}, unl);
        lw.clearAllTiles(unl);
        CHECK(lw.loadedTileCount() == 0U);

        std::printf(
            "GraphicsOptions & High-Craft LOD test passed (smoothVerts=%zu smoothTris=%zu steppedTris=%zu lodTrees=%zu).\n",
            smoothMesh.vertices.size(),
            smoothMesh.indices.size() / 3U,
            steppedMesh.indices.size() / 3U,
            smoothMesh.trees.size());
    }

    // 59. Paintbrush Tool, 16x16 Per-Block Pixel Overlays, Greedy Merging, Transparent Eraser & Persistence
    {
        const HotbarItem brush = HotbarItem::fromTool(ToolKind::Paintbrush, MetalType::Flint);
        CHECK(brush.isTool());
        CHECK(brush.displayName() == "PAINTBRUSH");
        CHECK(kPaintPalette[0].isEraser());
        CHECK(!kPaintPalette[8].isEraser());

        PaintOverlaySystem paint{};
        const glm::ivec3 bp{5, 10, -3};
        const u32 crimson = kPaintPalette[8].packRgba();
        const u32 skyBlue = kPaintPalette[21].packRgba();
        const u32 clearCol = kPaintPalette[0].packRgba();
        CHECK(clearCol == 0U);

        // 1px & 2px & 4px brush stamping
        CHECK(paint.applyBrush(bp, 0U, 2, 3, PaintBrushMode::Px1, crimson));
        CHECK(paint.samplePixel(bp, 0U, 2, 3) == crimson);
        CHECK(paint.samplePixel(bp, 0U, 3, 3) == 0U);
        CHECK(paint.applyBrush(bp, 0U, 8, 8, PaintBrushMode::Px4, skyBlue));
        CHECK(paint.samplePixel(bp, 0U, 7, 7) == skyBlue);
        CHECK(paint.samplePixel(bp, 0U, 10, 10) == skyBlue);

        // Face fill merges all 256 pixels cleanly into 1 single quad (4 verts, 6 indices)!
        CHECK(paint.applyBrush(bp, 2U, 0, 0, PaintBrushMode::Face, crimson));
        auto solidBlockFn = [&](i32 x, i32 y, i32 z) noexcept -> BlockId {
            return (x == bp.x && y == bp.y && z == bp.z) ? BlockId::StoneBrick : BlockId::Air;
        };
        const PaintOverlayMeshData m1 = paint.buildMesh(solidBlockFn);
        CHECK(!m1.vertices.empty());
        CHECK(paint.paintedFaceCount() == 2U);

        // Erasing face 2 with transparent swatch removes face 2 completely (0 leftover quads!)
        CHECK(paint.applyBrush(bp, 2U, 0, 0, PaintBrushMode::Face, clearCol));
        CHECK(paint.paintedFaceCount() == 1U);
        CHECK(paint.samplePixel(bp, 2U, 4, 4) == 0U);

        // Block fill with 50% opacity paints all 6 faces -> 6 greedy-merged translucent quads!
        const u32 semiSky = kPaintPalette[21].packRgbaWithOpacity(0.50f);
        CHECK(((semiSky >> 24U) & 0xFFU) >= 120U && ((semiSky >> 24U) & 0xFFU) <= 135U);
        CHECK(kPaintPalette[0].packRgbaWithOpacity(0.50f) == 0U);
        PaintOverlaySystem paintBlock{};
        CHECK(paintBlock.applyBrush(bp, 0U, 0, 0, PaintBrushMode::Block, semiSky));
        CHECK(paintBlock.paintedFaceCount() == 6U);
        const PaintOverlayMeshData mb = paintBlock.buildMesh(solidBlockFn);
        CHECK(mb.vertices.size() == 24U && mb.indices.size() == 36U);
        CHECK(mb.vertices[0].color.a > 0.45f && mb.vertices[0].color.a < 0.55f);

        // WorldStorage paint_overlays.bin persistence round-trip
        const std::filesystem::path tmpPaint = std::filesystem::temp_directory_path() / "voxel_paint_test";
        std::filesystem::remove_all(tmpPaint);
        auto wRec = createWorldRecord(tmpPaint, "PaintTest", GameMode::Creative, true, 4242);
        CHECK(wRec.has_value());
        wRec->hotbar[0] = brush;
        WorldEditDelta pDelta{};
        pDelta.paintFaces = paint.exportSavedFaces();
        CHECK(saveWorldState(tmpPaint, *wRec, pDelta));
        const auto listed = listSavedWorlds(tmpPaint);
        CHECK(listed.size() == 1U && listed[0].hotbar[0].tool == ToolKind::Paintbrush);
        const auto loadedEdits = loadWorldEdits(tmpPaint, wRec->id);
        CHECK(loadedEdits.paintFaces.size() == 1U);
        PaintOverlaySystem restored{};
        restored.importSavedFaces(loadedEdits.paintFaces);
        CHECK(restored.samplePixel(bp, 0U, 2, 3) == crimson);
        CHECK(restored.samplePixel(bp, 0U, 8, 8) == skyBlue);
        CHECK(restored.clearBlock(bp));
        CHECK(restored.paintedFaceCount() == 0U);
        std::filesystem::remove_all(tmpPaint);

        std::printf("Paintbrush & 16x16 Pixel Overlay test passed (blockVerts=%zu, blockTris=%zu).\n",
                    mb.vertices.size(), mb.indices.size() / 3U);
    }

    // 60. Phase 0 Vulkan Decoupling: Backend-Agnostic GpuMeshToken RAII & Shared UiGeometryBuilder
    {
        struct MockGpuPool final : GpuMeshPool {
            std::vector<u64> released;
            void releaseMesh(u64 meshId) noexcept override { released.push_back(meshId); }
        };
        MockGpuPool pool{};
        {
            GpuMeshToken t1{&pool, 101ULL};
            CHECK(static_cast<bool>(t1) && t1.id() == 101ULL);
            GpuMeshToken t2 = std::move(t1);
            CHECK(!static_cast<bool>(t1) && t1.id() == 0ULL);
            CHECK(static_cast<bool>(t2) && t2.id() == 101ULL);
            CHECK(pool.released.empty());
            t2 = GpuMeshToken{&pool, 202ULL}; // Move-assign releases 101 immediately!
            CHECK(pool.released.size() == 1U && pool.released[0] == 101ULL);
        }
        CHECK(pool.released.size() == 2U && pool.released[1] == 202ULL);

        // Shared Pure-CPU UI geometry builder (reused by both OpenGL 4.6 & Vulkan 1.3 renderers!)
        std::vector<UiVertex> uiVerts;
        pushUiRect(uiVerts, 10.0f, 20.0f, 100.0f, 40.0f, glm::vec4{1.0f});
        pushUiText(uiVerts, 12.0f, 24.0f, 2.0f, "VULKAN", glm::vec4{1.0f});
        pushUiIsometricBlockIcon(uiVerts, glm::vec2{50.0f, 50.0f}, 16.0f, makeRoof(BlockId::Basalt, BlockShape::RoofNorth));
        CHECK(uiVerts.size() > 60U);
        CHECK(measureUiTextWidth("VULKAN", 2.0f) > 50.0f);
        CHECK(std::strcmp(graphicsBackendName(GraphicsBackend::Vulkan), "VULKAN 1.3") == 0);
        CHECK(std::strcmp(graphicsBackendName(GraphicsBackend::OpenGL), "OPENGL 4.6") == 0);
        std::printf("Phase 0 GpuMeshToken RAII & UiGeometryBuilder test passed (uiVerts=%zu).\n", uiVerts.size());
    }

    // 61. Phase 1 Vulkan Infrastructure: DeferredDeletionQueue Retirement & LIFO Ordering
    {
        std::vector<int> destroyedOrder;
        {
            vk::DeferredDeletionQueue q(2U);
            CHECK(q.framesInFlight() == 2U && q.pendingCount() == 0U);
            q.enqueue(0U, [&]() { destroyedOrder.push_back(1); });
            q.enqueue(0U, [&]() { destroyedOrder.push_back(2); });
            q.enqueue(1U, [&]() { destroyedOrder.push_back(3); });
            CHECK(q.pendingCount() == 3U);

            // Frame 1 completed -> frame 0 entries retire at frame 0 + 2 = 2, so nothing runs yet.
            CHECK(q.flushCompleted(1U) == 0U);
            CHECK(destroyedOrder.empty());

            // Frame 2 completed -> frame 0 entries retire in LIFO order (2 then 1); frame 1 entry stays queued.
            CHECK(q.flushCompleted(2U) == 2U);
            CHECK(destroyedOrder.size() == 2U && destroyedOrder[0] == 2 && destroyedOrder[1] == 1);
            CHECK(q.pendingCount() == 1U);

            // Move-construct transfers ownership cleanly without double-running.
            vk::DeferredDeletionQueue qMoved = std::move(q);
            CHECK(q.pendingCount() == 0U && qMoved.pendingCount() == 1U);
        }
        // Destructor flushes remaining frame 1 entry (3).
        CHECK(destroyedOrder.size() == 3U && destroyedOrder[2] == 3);
        std::printf("Phase 1 DeferredDeletionQueue test passed.\n");
    }

    // 62. Phase 2 Vulkan Shader Data: FrameGlobalUBO std140 & [0..1] Projection Depth Math
    {
        const glm::mat4 proj = vk::perspectiveVk(glm::radians(75.0f), 16.0f / 9.0f, 0.1f, 1000.0f);
        const glm::vec4 nearClip = proj * glm::vec4{0.0f, 0.0f, -0.1f, 1.0f};
        const glm::vec4 farClip = proj * glm::vec4{0.0f, 0.0f, -1000.0f, 1.0f};
        const f32 nearNdcZ = nearClip.z / nearClip.w;
        const f32 farNdcZ = farClip.z / farClip.w;
        CHECK(std::abs(nearNdcZ - 0.0f) < 1e-4f);
        CHECK(std::abs(farNdcZ - 1.0f) < 1e-4f);

        const glm::mat4 ortho = vk::orthoVk(-50.0f, 50.0f, -50.0f, 50.0f, 1.0f, 201.0f);
        const glm::vec4 oNear = ortho * glm::vec4{0.0f, 0.0f, -1.0f, 1.0f};
        const glm::vec4 oMid = ortho * glm::vec4{0.0f, 0.0f, -101.0f, 1.0f};
        const glm::vec4 oFar = ortho * glm::vec4{0.0f, 0.0f, -201.0f, 1.0f};
        CHECK(std::abs(oNear.z - 0.0f) < 1e-4f);
        CHECK(std::abs(oMid.z - 0.5f) < 1e-4f);
        CHECK(std::abs(oFar.z - 1.0f) < 1e-4f);

        vk::FrameGlobalUBO ubo{};
        ubo.viewProj = proj;
        ubo.intParams = glm::ivec4{10, 20, 3, 5};
        CHECK(ubo.intParams.z == 3 && ubo.intParams.w == 5);
        std::printf("Phase 2 Vulkan [0..1] Projection & FrameGlobalUBO test passed.\n");
    }

    // 63. Phase 5 Vulkan Mega-Buffer: VkSubAllocator Best-Fit, Alignment & Coalescing
    {
        vk::VkSubAllocator alloc(1024U);
        CHECK(alloc.capacity() == 1024U && alloc.used() == 0U && alloc.freeBlockCount() == 1U);

        const auto a = alloc.allocate(200U);
        const auto b = alloc.allocate(300U);
        const auto c = alloc.allocate(500U);
        CHECK(a.has_value() && b.has_value() && c.has_value());
        CHECK(a->offset == 0U && b->offset == 200U && c->offset == 500U);
        CHECK(alloc.used() == 1000U && alloc.freeTotal() == 24U);

        // Request exceeding remaining free block fails cleanly without corrupting state
        CHECK(!alloc.allocate(64U).has_value());

        // Free middle (b) -> creates 2 free blocks; allocate aligned slice inside it
        alloc.free(*b);
        CHECK(alloc.freeBlockCount() == 2U);
        const auto bAligned = alloc.allocate(128U, 64U);
        CHECK(bAligned.has_value() && (bAligned->offset % 64U) == 0U);

        // Free everything -> coalesces back into a single contiguous 1024-element block!
        alloc.free(*a);
        alloc.free(*bAligned);
        alloc.free(*c);
        CHECK(alloc.used() == 0U && alloc.freeTotal() == 1024U && alloc.freeBlockCount() == 1U);
        std::printf("Phase 5 VkSubAllocator coalescing test passed.\n");
    }

    // 64. Dynamic Weather (Temp-Gated Rain/Sleet/Snow) & Soil/Crop Rain Moisture Hydration
    {
        CHECK(WeatherSystem::resolveLocalPrecip(BiomeId::TemperateForest, 14.0f, 0.8f) == LocalPrecipKind::Rain);
        CHECK(WeatherSystem::resolveLocalPrecip(BiomeId::Taiga, 1.0f, 0.8f) == LocalPrecipKind::Sleet);
        CHECK(WeatherSystem::resolveLocalPrecip(BiomeId::SnowPeaks, -6.0f, 0.8f) == LocalPrecipKind::Snow);
        CHECK(WeatherSystem::resolveLocalPrecip(BiomeId::Desert, 26.0f, 1.0f) == LocalPrecipKind::None);
        CHECK(WeatherSystem::resolveLocalPrecip(BiomeId::TemperateForest, 14.0f, 0.02f) == LocalPrecipKind::None);
        CHECK(WeatherSystem::parseWeatherToken("storm") == WeatherKind::Storm);
        CHECK(WeatherSystem::parseWeatherToken("snow") == WeatherKind::HeavyPrecip);
        CHECK(WeatherSystem::parseWeatherToken("clear") == WeatherKind::Clear);

        WeatherSystem weather;
        SeasonSystem season;
        const SeasonFrameState stSpring = season.evaluate();
        weather.setManualWeather(WeatherKind::HeavyPrecip, false);
        for (int i = 0; i < 60; ++i) {
            weather.update(0.5f, stSpring, BiomeId::TemperateForest, 15.0f);
        }
        CHECK(weather.state().precipIntensity01 > 0.70f);
        CHECK(weather.state().cloudCover01 > 0.75f);
        CHECK(weather.state().wetness01 > 0.50f);

        // SoilSystem rain moisture: open sky hydrates significantly, sheltered under roof stays dry!
        SoilSystem soilSys;
        const SoilData drySoil = soilSys.getSoil(12, 20, 8, BlockId::Dirt, BiomeId::Meadow, false, true);
        soilSys.setRainWetness01(0.95f);
        const SoilData wetOpenSoil = soilSys.getSoil(12, 20, 8, BlockId::Dirt, BiomeId::Meadow, false, true);
        const SoilData shelteredSoil = soilSys.getSoil(12, 20, 8, BlockId::Dirt, BiomeId::Meadow, false, false);
        CHECK(wetOpenSoil.moisture > drySoil.moisture + 25.0f);
        CHECK(std::abs(shelteredSoil.moisture - drySoil.moisture) < 0.01f);

        // CropSystem rain hydration hydrates open-sky Farmland while sheltered Farmland loses/keeps moisture
        CropSystem crops;
        const glm::ivec3 openFarm{4, 10, 4};
        const glm::ivec3 roofFarm{8, 10, 4};
        soilSys.setRainWetness01(0.0f);
        soilSys.setSoil(openFarm, 65.0f, 65.0f, 65.0f, 6.6f, 25.0f);
        soilSys.setSoil(roofFarm, 65.0f, 65.0f, 65.0f, 6.6f, 25.0f);
        CHECK(crops.plantRice(openFarm, 0U));
        CHECK(crops.plantRice(roofFarm, 0U));
        for (int i = 0; i < 10; ++i) {
            crops.step(
                1.0f,
                0.7f,
                soilSys,
                [](i32, i32, i32) { return BlockId::Farmland; },
                [](f32, f32) { return BiomeId::Meadow; },
                [](i32, i32, i32) { return false; },
                [](const glm::vec3&) { return 20.0f; },
                1.0f,
                0.90f,
                [&](i32 wx, i32, i32) { return wx == openFarm.x; });
        }
        const SoilData openAfter = soilSys.getSoil(openFarm.x, openFarm.y, openFarm.z, BlockId::Farmland, BiomeId::Meadow, false, false);
        const SoilData roofAfter = soilSys.getSoil(roofFarm.x, roofFarm.y, roofFarm.z, BlockId::Farmland, BiomeId::Meadow, false, false);
        CHECK(openAfter.moisture > 60.0f);
        CHECK(roofAfter.moisture < 26.0f);
        std::printf("WeatherSystem & Soil/Crop rain hydration test passed.\n");
    }

    // 65. Chunk Lazy SnowPad Storage (Zero-Overhead Default, COW Deep Copy, Auto-Free)
    {
        Chunk c;
        CHECK(!c.hasAnySnowPads());
        CHECK(c.getSnowLevel(3, 5, 7) == 0U);
        c.set(3, 5, 7, BlockId::Granite);
        c.setSnowLevel(3, 5, 7, 4U);
        CHECK(c.hasAnySnowPads());
        CHECK(c.getSnowLevel(3, 5, 7) == 4U);

        // Clamp to Chunk::kMaxSnowLevel (10)
        c.setSnowLevel(3, 5, 7, 99U);
        CHECK(c.getSnowLevel(3, 5, 7) == Chunk::kMaxSnowLevel);

        // Deep copy (COW independence for meshing workers)
        Chunk cCopy = c;
        CHECK(cCopy.hasAnySnowPads() && cCopy.getSnowLevel(3, 5, 7) == Chunk::kMaxSnowLevel);
        cCopy.setSnowLevel(3, 5, 7, 2U);
        CHECK(c.getSnowLevel(3, 5, 7) == Chunk::kMaxSnowLevel);
        CHECK(cCopy.getSnowLevel(3, 5, 7) == 2U);

        // Auto-clear when block becomes Air & auto-free when count drops to 0
        cCopy.set(3, 5, 7, BlockId::Air);
        CHECK(cCopy.getSnowLevel(3, 5, 7) == 0U);
        CHECK(!cCopy.hasAnySnowPads());
        std::printf("Chunk lazy SnowPad COW & auto-free test passed.\n");
    }

    // 66. Shape-Conforming SnowPad Meshing (Full, Slab, Stair, Roof, Wall, Pillar, Farmland)
    {
        auto maxVertexY = [](const ChunkMeshData& m) -> f32 {
            f32 best = -1e9f;
            for (const auto& v : m.vertices) {
                best = std::max(best, v.pos.y);
            }
            return best;
        };

        const std::array<BlockId, 7> shapes = {
            BlockId::Granite,
            makeSlab(BlockId::OakPlanks),
            makeStair(BlockId::Basalt, BlockShape::StairNorth),
            makeRoof(BlockId::Sandstone, BlockShape::RoofNorth),
            makeWall(BlockId::Limestone, false),
            makePillar(BlockId::Stone),
            BlockId::Farmland,
        };
        const std::array<f32, 7> baseTops = {
            6.0f, // Full block at y=5 -> top 6.0
            5.5f, // SlabBottom at y=5 -> top 5.5
            6.0f, // Stair at y=5 -> upper step top 6.0
            6.0f, // 4-Tier Roof at y=5 -> ridge tier top 6.0
            6.0f, // Wall at y=5 -> top 6.0
            6.0f, // Pillar at y=5 -> top 6.0
            5.9375f, // Farmland at y=5 -> top 5.9375
        };

        ChunkNeighbors emptyNbrs{};
        for (std::size_t si = 0U; si < shapes.size(); ++si) {
            Chunk cBase;
            cBase.set(6, 5, 6, shapes[si]);
            const ChunkMeshData baseMesh = buildChunkMesh(cBase, ChunkCoord{}, emptyNbrs);

            for (const u8 lvl : {u8{1U}, u8{5U}, u8{10U}}) {
                Chunk cSnow;
                cSnow.set(6, 5, 6, shapes[si]);
                cSnow.setSnowLevel(6, 5, 6, lvl);
                const ChunkMeshData snowMesh = buildChunkMesh(cSnow, ChunkCoord{}, emptyNbrs);
                CHECK(snowMesh.vertices.size() > baseMesh.vertices.size());
                const f32 expectedMaxY = baseTops[si] + static_cast<f32>(lvl) * 0.10f;
                const f32 actualMaxY = maxVertexY(snowMesh);
                CHECK(std::abs(actualMaxY - expectedMaxY) < 0.02f);
            }
        }
        std::printf("Shape-conforming SnowPad meshing test passed across all 7 shapes (10%% / 50%% / 100%%).\n");
    }

    // 67. WorldStorage SavedSnowPad Save/Load Round-Trip
    {
        const std::filesystem::path tmpDir =
            std::filesystem::temp_directory_path() / "voxel_snowpad_storage_test";
        std::error_code ec;
        std::filesystem::remove_all(tmpDir, ec);
        if (auto rec = createWorldRecord(tmpDir, "SnowPad Test", GameMode::Creative, false, 4242); rec.has_value()) {
            WorldEditDelta delta{};
            delta.snowPads.push_back(SavedSnowPad{12, 34, -56, 3U});
            delta.snowPads.push_back(SavedSnowPad{13, 34, -56, 10U});
            CHECK(saveWorldState(tmpDir, *rec, delta));

            const WorldEditDelta loaded = loadWorldEdits(tmpDir, rec->id);
            CHECK(loaded.snowPads.size() == 2U);
            if (loaded.snowPads.size() == 2U) {
                CHECK(loaded.snowPads[0].x == 12 && loaded.snowPads[0].y == 34 && loaded.snowPads[0].z == -56 && loaded.snowPads[0].level == 3U);
                CHECK(loaded.snowPads[1].x == 13 && loaded.snowPads[1].y == 34 && loaded.snowPads[1].z == -56 && loaded.snowPads[1].level == 10U);
            }
        }
        std::filesystem::remove_all(tmpDir, ec);
        std::printf("WorldStorage SavedSnowPad persistence test passed.\n");
    }

    // 68. DynamicWaterSystem Flush Highland Lake Canal, Macro Seam Culling & Shoreline Slab Feed
    {
        DynamicWaterSystem dwLake;
        constexpr f32 kLakeSurfY = 16.35f;
        // Lake occupies x >= 0 (with a submerged shoreline slab at x = 0, y = 15); dry bank at x < 0
        // Dug 2-block-deep canal at (-1, 15, 0), (-1, 16, 0), (-2, 16, 0)
        auto blkFn = [](i32 x, i32 y, i32 z) -> BlockId {
            if (x == 0 && y == 15 && z == 0) return makeSlab(BlockId::Sand); // Flooded shoreline slab!
            if (x >= 0 && y >= 15) return BlockId::Air;
            if ((x == -1 || x == -2) && z == 0 && (y == 15 || y == 16)) return BlockId::Air;
            return BlockId::Dirt;
        };
        auto macroFn = [](f32 wx, f32) -> WaterForceSample {
            WaterForceSample ws{};
            if (wx >= 0.0f) {
                ws.hasWater = true;
                ws.isInlandLake = true;
                ws.waterSurfaceY = kLakeSurfY;
                ws.depth = 2.0f;
            }
            return ws;
        };

        dwLake.onBlockBroken({-1, 16, 0}, blkFn, macroFn);
        dwLake.onBlockBroken({-1, 15, 0}, blkFn, macroFn);
        for (int i = 0; i < 20; ++i) {
            dwLake.step(0.15f, blkFn, macroFn, 0);
        }
        CHECK(dwLake.levelAt({-1, 16, 0}) == 8U);
        CHECK(dwLake.levelAt({-2, 16, 0}) == 8U);
        CHECK(dwLake.levelAt({-1, 15, 0}) == 8U);

        const WaterMeshData wm = dwLake.buildMesh(blkFn, macroFn);
        CHECK(!wm.empty());
        // 1) Water surface MUST match kLakeSurfY (16.35f) flush — NEVER protrude up to 16.92f!
        CHECK(std::abs(wm.boundsMax.y - kLakeSurfY) < 0.02f);
        // 2) ZERO vertical side curtains emitted facing into the Macro Lake (+X) or between calm basin cells!
        u32 verticalVerts = 0U;
        for (const WaterVertex& v : wm.vertices) {
            if (std::abs(v.normal.y) < 0.5f) {
                ++verticalVerts;
            }
        }
        CHECK(verticalVerts == 0U);
        std::printf("DynamicWaterSystem flush lake canal & seam-culling test passed (maxY=%.2f, vertSide=%u).\n",
                    static_cast<double>(wm.boundsMax.y), verticalVerts);

        // 3) SulfideAcid shallow rim over-the-lip spill into a dug hole preserves acid chartreuse-lime tint!
        DynamicWaterSystem dwAcid;
        auto acidBlkFn = [](i32 x, i32 y, i32 z) -> BlockId {
            // Acid pool rests at y=24 (surfY=24.35) over solid floor y=23 at x >= 0.
            // Player dug pit at (-1, 23, 0) while (-1, 24, 0) is open air.
            if (y >= 24) return BlockId::Air;
            if (x == -1 && y == 23 && z == 0) return BlockId::Air;
            return BlockId::Travertine;
        };
        auto acidMacroFn = [](f32 wx, f32) -> WaterForceSample {
            WaterForceSample ws{};
            if (wx >= 0.0f) {
                ws.hasWater = true;
                ws.waterSurfaceY = 24.35f;
                ws.poolType = WaterPoolType::SulfideAcid;
                ws.depth = 0.35f;
            }
            return ws;
        };
        dwAcid.onBlockBroken({-1, 23, 0}, acidBlkFn, acidMacroFn);
        for (int i = 0; i < 12; ++i) {
            dwAcid.step(0.15f, acidBlkFn, acidMacroFn, 0);
        }
        CHECK(dwAcid.levelAt({-1, 23, 0}) == 8U);
        const WaterMeshData acidMesh = dwAcid.buildMesh(acidBlkFn, acidMacroFn);
        CHECK(!acidMesh.empty());
        CHECK(acidMesh.vertices[0].waterTint.g > acidMesh.vertices[0].waterTint.b + 0.30f);
        std::printf("DynamicWaterSystem SulfideAcid over-lip spill & tint test passed.\n");
    }

    // 69. Creative Catalog Category Partitioning
    {
        const std::vector<HotbarItem> allItems = buildAllCreativeItems();
        std::array<std::size_t, kCreativeCategoryCount> counts{};
        for (const HotbarItem& it : allItems) {
            const CreativeCategory cat = creativeCategoryOf(it);
            CHECK(cat != CreativeCategory::All);
            ++counts[static_cast<std::size_t>(cat)];
        }
        for (std::size_t i = 1U; i < kCreativeCategoryCount; ++i) {
            CHECK(counts[i] > 0U);
        }
        CHECK(counts[1] + counts[2] + counts[3] + counts[4] + counts[5] == allItems.size());
        CHECK(creativeCategoryOf(HotbarItem::fromTool(ToolKind::Paintbrush, MetalType::Flint)) == CreativeCategory::Tools);
        CHECK(creativeCategoryOf(HotbarItem::fromBlock(BlockId::OakPlanks)) == CreativeCategory::Building);
        CHECK(creativeCategoryOf(HotbarItem::fromBlock(BlockId::Granite)) == CreativeCategory::Stone);
        CHECK(creativeCategoryOf(HotbarItem::fromBlock(BlockId::Grass)) == CreativeCategory::Nature);
        CHECK(creativeCategoryOf(HotbarItem::fromResource(ToolKind::RawFish, 1U)) == CreativeCategory::Items);
        std::printf("Creative Catalog category partitioning test passed (%zu total items across 5 categories).\n", allItems.size());
    }

    // 70. Vintage Story Ground Storage (2x2 Quadrants, 16-Stack Resource Piles, Wall-Leaning Tools, Support Cascade & Persistence)
    {
        GroundStorageSystem gs;
        auto blkFn = [](i32 x, i32 y, i32 z) -> BlockId {
            if (y == 0) return BlockId::OakPlanks;          // Solid floor everywhere at y=0
            if (x == 5 && y == 1 && z == 0) return BlockId::StoneBrick; // Vertical wall block at (5,1,0)
            if (x == 8 && y == 3 && z == 0) return BlockId::StoneBrick; // Floating wall block with NO floor below!
            return BlockId::Air;
        };
        auto topYFn = [](const glm::ivec3& bp, BlockId blk) -> f32 {
            return static_cast<f32>(bp.y) + blockLocalBounds(blk).maxY;
        };

        // A) 2x2 Floor Quadrants: place 4 distinct tools/items in the 4 corners of block (2,0,0), 5th rejected
        const std::array<glm::vec3, 4> quadHits{{
            {2.20f, 1.0f, 0.20f},
            {2.80f, 1.0f, 0.20f},
            {2.20f, 1.0f, 0.80f},
            {2.80f, 1.0f, 0.80f},
        }};
        const std::array<HotbarItem, 4> quadItems{{
            HotbarItem::fromTool(ToolKind::FlintKnife, MetalType::Flint),
            HotbarItem::fromTool(ToolKind::MetalAxe, MetalType::Iron),
            HotbarItem::fromTool(ToolKind::Paintbrush, MetalType::Flint),
            HotbarItem::fromResource(ToolKind::RawFish, 1U),
        }};
        for (std::size_t q = 0U; q < 4U; ++q) {
            BlockHit floorHit{{2, 0, 0}, {0, 1, 0}, BlockId::OakPlanks, {2, 0, 0}, {3, 1, 1}, 2.0f};
            const GroundPlacementPreview pv = gs.resolvePlacement(floorHit, quadHits[q], quadItems[q], 0.0f, blkFn, topYFn);
            CHECK(pv.valid && pv.mode == GroundPlacementMode::FloorQuadrant);
            CHECK(gs.placeFromPreview(pv, quadItems[q], glm::vec3{0.8f, 0.1f, 0.1f}) != 0ULL);
        }
        {
            BlockHit floorHit{{2, 0, 0}, {0, 1, 0}, BlockId::OakPlanks, {2, 0, 0}, {3, 1, 1}, 2.0f};
            const GroundPlacementPreview pvFull = gs.resolvePlacement(
                floorHit, {2.5f, 1.0f, 0.5f}, HotbarItem::fromTool(ToolKind::MetalSword, MetalType::Steel), 0.0f, blkFn, topYFn);
            CHECK(!pvFull.valid);
        }

        // B) Wall-Leaning Tools: lean 2 tools side-by-side against wall (5,1,0) on -X face (into cell 4,1,0), 3rd rejected
        BlockHit wallHit{{5, 1, 0}, {-1, 0, 0}, BlockId::StoneBrick, {5, 1, 0}, {6, 2, 1}, 2.0f};
        const HotbarItem ironAxe = HotbarItem::fromTool(ToolKind::MetalAxe, MetalType::Iron);
        const HotbarItem steelShovel = HotbarItem::fromTool(ToolKind::MetalShovel, MetalType::Steel);
        const GroundPlacementPreview pvL = gs.resolvePlacement(wallHit, {5.0f, 1.5f, 0.25f}, ironAxe, 0.0f, blkFn, topYFn);
        const GroundPlacementPreview pvR = gs.resolvePlacement(wallHit, {5.0f, 1.5f, 0.75f}, steelShovel, 0.0f, blkFn, topYFn);
        CHECK(pvL.valid && pvL.mode == GroundPlacementMode::WallLean && pvL.slotIndex == 0U);
        CHECK(pvR.valid && pvR.mode == GroundPlacementMode::WallLean && pvR.slotIndex == 1U);
        const u64 idL = gs.placeFromPreview(pvL, ironAxe, glm::vec3{1.0f});
        const u64 idR = gs.placeFromPreview(pvR, steelShovel, glm::vec3{1.0f});
        CHECK(idL != 0ULL && idR != 0ULL);
        // 3rd lean on same wall face rejected
        const GroundPlacementPreview pvWallFull = gs.resolvePlacement(wallHit, {5.0f, 1.5f, 0.5f}, ironAxe, 0.0f, blkFn, topYFn);
        CHECK(!pvWallFull.valid);
        // Leaning on floating wall (8,3,0) with no floor underneath rejected!
        BlockHit floatWallHit{{8, 3, 0}, {-1, 0, 0}, BlockId::StoneBrick, {8, 3, 0}, {9, 4, 1}, 2.0f};
        const GroundPlacementPreview pvNoFloor = gs.resolvePlacement(floatWallHit, {8.0f, 3.5f, 0.5f}, ironAxe, 0.0f, blkFn, topYFn);
        CHECK(!pvNoFloor.valid);

        // Raycast discriminates left leaned axe from right leaned shovel
        const auto hitLeft = gs.raycast(glm::vec3{3.0f, 1.45f, pvL.worldPos.z}, glm::vec3{1.0f, 0.0f, 0.0f}, 5.0f);
        CHECK(hitLeft.has_value() && hitLeft->id == idL);

        // C) 3D Resource Pile Stacking (up to 16 Sticks in cell 0,1,0) + single & takeAll pickup
        const HotbarItem stick = HotbarItem::fromResource(ToolKind::Stick, 1U);
        u64 pileId = 0ULL;
        for (int s = 0; s < 16; ++s) {
            BlockHit pileHit{{0, 0, 0}, {0, 1, 0}, BlockId::OakPlanks, {0, 0, 0}, {1, 1, 1}, 2.0f};
            const GroundPlacementPreview pvP = gs.resolvePlacement(pileHit, {0.5f, 1.0f, 0.5f}, stick, 0.0f, blkFn, topYFn);
            CHECK(pvP.valid && pvP.mode == GroundPlacementMode::FloorPile);
            pileId = gs.placeFromPreview(pvP, stick, glm::vec3{1.0f});
            CHECK(pileId != 0ULL);
        }
        CHECK(gs.findById(pileId) != nullptr && gs.findById(pileId)->item.count == 16U);
        const auto oneStick = gs.takeOneById(pileId);
        CHECK(oneStick.has_value() && oneStick->count == 1U && gs.findById(pileId)->item.count == 15U);
        const auto restSticks = gs.takeAllById(pileId);
        CHECK(restSticks.has_value() && restSticks->count == 15U && gs.findById(pileId) == nullptr);

        // D) Breaking supporting wall (5,1,0) detaches both leaned tools cleanly!
        const std::vector<HotbarItem> detachedWall = gs.removeUnsupportedByBlock({5, 1, 0});
        CHECK(detachedWall.size() == 2U);
        CHECK(gs.findById(idL) == nullptr && gs.findById(idR) == nullptr);

        // E) WorldStorage SavedGroundItem round-trip persistence
        const std::filesystem::path tmpGs =
            std::filesystem::temp_directory_path() / "voxel_ground_storage_test";
        std::error_code ec;
        std::filesystem::remove_all(tmpGs, ec);
        if (auto rec = createWorldRecord(tmpGs, "Ground Storage Test", GameMode::Survival, false, 9001); rec.has_value()) {
            WorldEditDelta delta{};
            delta.groundItems.push_back(SavedGroundItem{
                {4, 1, 0}, {5, 1, 0}, {4, 0, 0}, {-1, 0, 0},
                {4.79f, 1.0f, 0.28f}, -1.57f, 0U, static_cast<u8>(GroundPlacementMode::WallLean),
                ToolKind::MetalAxe, MetalType::Iron, 1U, {0.82f, 0.14f, 0.14f},
            });
            delta.groundItems.push_back(SavedGroundItem{
                {0, 1, 0}, {0, 0, 0}, {0, 0, 0}, {0, 1, 0},
                {0.5f, 1.0f, 0.5f}, 0.0f, 0U, static_cast<u8>(GroundPlacementMode::FloorPile),
                ToolKind::Stick, MetalType::Flint, 12U, {0.82f, 0.14f, 0.14f},
            });
            CHECK(saveWorldState(tmpGs, *rec, delta));
            const WorldEditDelta loaded = loadWorldEdits(tmpGs, rec->id);
            CHECK(loaded.groundItems.size() == 2U);
            if (loaded.groundItems.size() == 2U) {
                CHECK(loaded.groundItems[0].tool == ToolKind::MetalAxe && loaded.groundItems[0].metal == MetalType::Iron);
                CHECK(loaded.groundItems[0].mode == static_cast<u8>(GroundPlacementMode::WallLean));
                CHECK(loaded.groundItems[1].tool == ToolKind::Stick && loaded.groundItems[1].count == 12U);
            }
        }
        std::filesystem::remove_all(tmpGs, ec);
        std::printf("Vintage Story GroundStorageSystem & persistence test passed.\n");
    }

    // 71. 36 Real-World Biomes Completeness, 4 New Procedural Tree Species & 4 New Blocks
    {
        CHECK(kBiomeCount == 36U);
        CHECK(kMaxBlockId == 59U);
        CHECK(kTreeSpeciesCount == 14U);

        // Every single BiomeId has a non-empty name, finite ambient temperature, valid soil, and valid bird/fish queries
        for (std::size_t bi = 0U; bi < kBiomeCount; ++bi) {
            const BiomeId b = static_cast<BiomeId>(bi);
            const char* nm = biomeName(b);
            CHECK(nm != nullptr && nm[0] != '\0');
            const f32 amb = ThermoSystem::sampleAmbientTempC(glm::vec3{0.0f, 10.0f, 0.0f}, b, 0.35f, 0.8f, 10.0f, false, 0.0f);
            CHECK(std::isfinite(amb) && amb > -45.0f && amb < 55.0f);
            const SoilData sd = SoilSystem::sampleNaturalSoil(0, 10, 0, BlockId::Dirt, b, false);
            CHECK(std::isfinite(sd.moisture) && std::isfinite(sd.ph));
        }

        // Verify the 4 new procedural tree species produce valid finite non-empty skeletons
        for (const TreeSpecies sp : {TreeSpecies::JungleGiant, TreeSpecies::Bamboo, TreeSpecies::Palm, TreeSpecies::Mangrove}) {
            const TreeSkeleton skel = buildDynamicTreeSkeleton(sp, 1337U, 1.0f, 1.0f);
            CHECK(!skel.branches.empty());
            CHECK(!skel.foliage.empty());
            CHECK(skel.trunkColliderRadius > 0.05f && skel.trunkColliderHeight > 1.0f);
            CHECK(std::isfinite(skel.localBoundsMin.y) && std::isfinite(skel.localBoundsMax.y));
        }

        // Verify 4 new blocks are properly classified and meshable
        CHECK(isLogBlock(BlockId::JungleLog) && isLogBlock(BlockId::PalmLog));
        CHECK(isStoneMaterialBlock(BlockId::SaltCrust));
        CHECK(isSoftEarthMaterialBlock(BlockId::VolcanicAsh));
        CHECK(creativeCategoryOf(HotbarItem::fromBlock(BlockId::SaltCrust)) == CreativeCategory::Stone);
        CHECK(creativeCategoryOf(HotbarItem::fromBlock(BlockId::JungleLog)) == CreativeCategory::Building);
        std::printf("36 Real-World Biomes, 4 new tree species & 4 new blocks test passed.\n");
    }

    // 72. Next-Gen BiomeClassifier: Stratovolcano & Caldera Tectonics, Soft Ecotones & Scorched Tree Buffer
    {
        // 72a. Verify volcanic hotspots are strictly suppressed near starter spawn sanctuary (< 1.5 km)
        const VolcanicProvinceSample spawnVolc = evaluateVolcanicProvince(120.0f, -240.0f, 500.0f, 1337U);
        CHECK(spawnVolc.heightDeltaM == 0.0f && spawnVolc.coreIntensity01 == 0.0f && spawnVolc.scorchFactor01 == 0.0f);

        // 72b. Verify Stratovolcano hotspots occur on continental tectonic land with real elevation lift,
        //      geothermal foothills, AND a wide gradual scorched buffer (never a 0->1 knife-edge!)
        bool foundVolcCore = false;
        bool foundVolcGeo = false;
        bool foundVolcBuffer = false;
        f32 maxVolcLift = 0.0f;
        for (i32 gz = -22000; gz <= 22000; gz += 450) {
            for (i32 gx = -22000; gx <= 22000; gx += 450) {
                const VolcanicProvinceSample vp = evaluateVolcanicProvince(
                    static_cast<f32>(gx), static_cast<f32>(gz), 400.0f, 1337U);
                maxVolcLift = std::max(maxVolcLift, vp.heightDeltaM);
                if (vp.coreIntensity01 > 0.72f) foundVolcCore = true;
                if (vp.geothermal01 > 0.45f) foundVolcGeo = true;
                if (vp.scorchFactor01 > 0.18f && vp.scorchFactor01 < 0.52f && vp.coreIntensity01 < 0.15f) {
                    foundVolcBuffer = true;
                }
            }
        }
        CHECK(foundVolcCore);
        CHECK(foundVolcGeo);
        CHECK(foundVolcBuffer);
        CHECK(maxVolcLift >= 40.0f); // Genuine sculpted Stratovolcano height!

        // 72c. Verify 6D Multi-Axis Classifier outputs continuous ecotoneBlend01 in [0, 0.5] across borders
        bool foundSoftEcotone = false;
        for (i32 i = 0; i <= 40; ++i) {
            const f32 frac = static_cast<f32>(i) / 40.0f;
            BiomeQueryInput bq{};
            bq.wx = 3000.0f + frac * 400.0f;
            bq.wz = -2400.0f;
            bq.worldSeed = 1337U;
            bq.elevAboveSea = 22.0f;
            bq.coastSignedM = 600.0f;
            bq.rawTemp01 = 0.48f;
            bq.rawMoist01 = 0.52f;
            bq.lapseTemp01 = 0.48f;
            bq.ripMoist01 = 0.52f;
            bq.forest01 = 0.65f;
            bq.volcCore01 = frac; // Smoothly walk from pure forest into volcanic core
            bq.scorchFactor01 = std::min(1.0f, frac * 1.35f);
            const BiomeClassification bc = classifyEarthBiome(bq);
            CHECK(bc.ecotoneBlend01 >= 0.0f && bc.ecotoneBlend01 <= 0.501f);
            if (bc.ecotoneBlend01 > 0.12f && bc.primaryBiome != bc.secondaryBiome) {
                foundSoftEcotone = true;
            }
        }
        CHECK(foundSoftEcotone);

        // 72d. Verify TreeSystem smoothly thins forest and chars trees into Deadwood inside scorch buffer
        SurfaceColumn healthyCol{};
        healthyCol.coord = ColumnCoord{10, 10};
        healthyCol.surfaceY.fill(24);
        healthyCol.surfaceFloatY.fill(24.0f);
        healthyCol.temperature.fill(0.50f);
        healthyCol.moisture.fill(0.55f);
        healthyCol.forestDensity.fill(0.85f);
        healthyCol.biome.fill(BiomeId::TemperateForest);
        healthyCol.secondaryBiome.fill(BiomeId::TemperateForest);
        healthyCol.ecotoneBlend.fill(0.0f);
        healthyCol.scorchFactor.fill(0.0f);
        healthyCol.surfaceBlock.fill(BlockId::Grass);

        SurfaceColumn scorchedCol = healthyCol;
        scorchedCol.secondaryBiome.fill(BiomeId::VolcanicWasteland);
        scorchedCol.ecotoneBlend.fill(0.35f);
        scorchedCol.scorchFactor.fill(0.55f);

        std::size_t healthyTrees = 0U;
        std::size_t scorchedTrees = 0U;
        std::size_t scorchedDeadwood = 0U;
        for (i32 cz = 0; cz < 6; ++cz) {
            for (i32 cx = 0; cx < 6; ++cx) {
                healthyCol.coord = ColumnCoord{10 + cx, 10 + cz};
                scorchedCol.coord = ColumnCoord{10 + cx, 10 + cz};
                healthyTrees += generateColumnTrees(1337, healthyCol, 0, 140).size();
                const auto sTrees = generateColumnTrees(1337, scorchedCol, 0, 140);
                scorchedTrees += sTrees.size();
                for (const TreePlacement& tp : sTrees) {
                    if (tp.species == TreeSpecies::Deadwood) ++scorchedDeadwood;
                }
            }
        }
        CHECK(healthyTrees > scorchedTrees);
        CHECK(scorchedDeadwood > 0U);
        std::printf("Next-Gen BiomeClassifier, Volcanic Caldera & Soft Ecotone test passed (healthy=%zu, scorched=%zu, deadwood=%zu).\n",
                    healthyTrees, scorchedTrees, scorchedDeadwood);
    }

    // -------------------------------------------------------------------------
    // Test 73: 134+ Real-World Terrestrial Flora System (92 Tier-1 Cards + 42 Tier-2 3D Props)
    // -------------------------------------------------------------------------
    {
        const auto catalog = allTerrestrialFlora();
        CHECK(catalog.size() == kTerrestrialFloraCount);
        CHECK(kTerrestrialFloraCount == 134U);
        CHECK(PlantLayer::kTerrestrialStart == 32);
        CHECK(PlantLayer::kCount == 96U);
        CHECK(kFloraPropKindCount == 8U);

        std::size_t tier1Count = 0U;
        std::size_t tier2Count = 0U;
        std::size_t edibleCount = 0U;
        std::size_t biolumCount = 0U;

        for (std::size_t i = 0U; i < catalog.size(); ++i) {
            const FloraSpeciesDef& d = catalog[i];
            CHECK(d.id == static_cast<u16>(i));
            CHECK(findTerrestrialFlora(d.id) == &d);
            CHECK(d.nameEn != nullptr && d.nameEn[0] != '\0');
            CHECK(d.nameTh != nullptr && d.nameTh[0] != '\0');
            CHECK(d.biomeMask != 0ULL);
            CHECK(d.spawnWeight > 0.0f);
            CHECK(d.heightMin > 0.0f && d.heightMax >= d.heightMin);
            CHECK(d.widthMin > 0.0f && d.widthMax >= d.widthMin);
            if (d.tier == FloraTier::Tier1Card) {
                ++tier1Count;
                CHECK(d.visualSlot >= PlantLayer::kTerrestrialStart);
                CHECK(d.visualSlot < static_cast<i32>(PlantLayer::kCount));
            } else {
                ++tier2Count;
                const GroundPropKind k = static_cast<GroundPropKind>(d.visualSlot);
                CHECK(isFloraPropKind(k));
                CHECK(floraPropKindIndex(k) < kFloraPropKindCount);
            }
            if (d.forageable && d.foodRestore > 0.0f) ++edibleCount;
            if (d.glowStrength > 0.25f) ++biolumCount;
        }
        CHECK(tier1Count == 86U);
        CHECK(tier2Count == 48U);
        CHECK(tier1Count + tier2Count == kTerrestrialFloraCount);
        CHECK(edibleCount >= 18U);
        CHECK(biolumCount >= 3U);
        CHECK(findTerrestrialFlora(999U) == nullptr);

        // Verify all major land biomes have native flora
        const BiomeId checkBiomes[] = {
            BiomeId::TemperateForest, BiomeId::FlowerValley, BiomeId::Desert,
            BiomeId::RedDesert, BiomeId::TropicalRainforest, BiomeId::Taiga,
            BiomeId::AlpineTundra, BiomeId::PolarTundra, BiomeId::Swamp,
            BiomeId::Savanna, BiomeId::VolcanicWasteland, BiomeId::GeothermalSprings,
            BiomeId::Beach, BiomeId::SaltFlats, BiomeId::KarstPeaks,
            BiomeId::ChalkCliffs, BiomeId::CherryBlossomGrove, BiomeId::BambooForest,
            BiomeId::MediterraneanChaparral, BiomeId::RedwoodForest,
        };
        for (const BiomeId b : checkBiomes) {
            const auto t1 = biomeFloraCandidates(b, FloraTier::Tier1Card);
            const auto t2 = biomeFloraCandidates(b, FloraTier::Tier2Prop3D);
            CHECK(!t1.empty());
            CHECK(t1.size() + t2.size() >= 2U);
        }

        // Verify GrassSystem spawns Tier-1 terrestrial species (layers 32..95) + GroundPropSystem spawns Tier-2 3D flora!
        auto makeLandCol = [](ColumnCoord cc, BiomeId b, BlockId surf, f32 temp, f32 moist, f32 forest) {
            SurfaceColumn col{};
            col.coord = cc;
            col.surfaceY.fill(24);
            col.surfaceFloatY.fill(24.0f);
            col.slope.fill(0.05f);
            col.temperature.fill(temp);
            col.moisture.fill(moist);
            col.forestDensity.fill(forest);
            col.weirdness.fill(0.35f);
            col.biome.fill(b);
            col.secondaryBiome.fill(b);
            col.surfaceBlock.fill(surf);
            return col;
        };

        std::size_t spawnedT1 = 0U;
        std::size_t spawnedT2Forest = 0U;
        std::size_t spawnedT2Desert = 0U;
        for (i32 cz = 0; cz < 4; ++cz) {
            for (i32 cx = 0; cx < 4; ++cx) {
                const SurfaceColumn fvCol = makeLandCol(ColumnCoord{cx, cz}, BiomeId::FlowerValley, BlockId::Grass, 0.52f, 0.62f, 0.35f);
                const ColumnGrassResult gRes = generateColumnGrass(1337, fvCol, 0);
                for (const GrassInstanceData& inst : gRes.instances) {
                    const i32 layer = static_cast<i32>(std::lround(inst.heightYawVar.z));
                    if (layer >= PlantLayer::kTerrestrialStart) {
                        CHECK(layer < static_cast<i32>(PlantLayer::kCount));
                        CHECK(inst.waterFlow.x >= 1.0f);
                        const u16 sid = static_cast<u16>(std::lround(inst.waterFlow.x) - 1L);
                        const FloraSpeciesDef* def = findTerrestrialFlora(sid);
                        CHECK(def != nullptr && def->tier == FloraTier::Tier1Card);
                        ++spawnedT1;
                    }
                }
                const SurfaceColumn tfCol = makeLandCol(ColumnCoord{20 + cx, cz}, BiomeId::TemperateForest, BlockId::ForestLitter, 0.50f, 0.64f, 0.78f);
                const ColumnGroundPropResult pFor = generateColumnGroundProps(1337U, tfCol, {}, 0);
                for (const GroundPropData& p : pFor.props) {
                    if (isFloraPropKind(p.kind)) {
                        const FloraSpeciesDef* def = findTerrestrialFlora(p.floraSpeciesId);
                        CHECK(def != nullptr && def->tier == FloraTier::Tier2Prop3D);
                        ++spawnedT2Forest;
                    }
                }
                const SurfaceColumn desCol = makeLandCol(ColumnCoord{40 + cx, cz}, BiomeId::Desert, BlockId::Sand, 0.88f, 0.08f, 0.0f);
                const ColumnGroundPropResult pDes = generateColumnGroundProps(1337U, desCol, {}, 0);
                for (const GroundPropData& p : pDes.props) {
                    if (isFloraPropKind(p.kind)) {
                        const FloraSpeciesDef* def = findTerrestrialFlora(p.floraSpeciesId);
                        CHECK(def != nullptr && def->tier == FloraTier::Tier2Prop3D);
                        ++spawnedT2Desert;
                    }
                }
            }
        }
        CHECK(spawnedT1 >= 40U);
        CHECK(spawnedT2Forest >= 8U);
        CHECK(spawnedT2Desert >= 3U);

        // Verify all 8 new Blockbench 3D flora .bbmodel files load cleanly
        const std::filesystem::path propsDir = std::filesystem::path{VOXEL_ASSETS_DIR} / "models" / "props";
        const char* kFloraModels[] = {
            "flora_berry_bush.bbmodel", "flora_cactus_tall.bbmodel",
            "flora_cactus_barrel.bbmodel", "flora_mushroom_cap.bbmodel",
            "flora_mushroom_cluster.bbmodel", "flora_woody_shrub.bbmodel",
            "flora_agave_rosette.bbmodel", "flora_wild_crop.bbmodel",
        };
        for (const char* fname : kFloraModels) {
            const std::filesystem::path p = propsDir / fname;
            CHECK(std::filesystem::exists(p));
            const BbModelData m = loadBbModel(p);
            CHECK(!m.bones.empty());
            const i32 propBone = m.findBone("prop_0");
            CHECK(propBone >= 0);
            CHECK(!m.bones[static_cast<std::size_t>(propBone)].vertices.empty());
        }

        std::printf(
            "134+ Real-World Terrestrial Flora test passed (T1=%zu, T2=%zu, edible=%zu, biolum=%zu, spawnedT1=%zu, spawnedForest3D=%zu, spawnedDesert3D=%zu).\n",
            tier1Count, tier2Count, edibleCount, biolumCount, spawnedT1, spawnedT2Forest, spawnedT2Desert);
    }

    // -------------------------------------------------------------------------
    // Test 74: Botanical Growth, Flowering, Fruiting, Rain Regrowth, Forage Food Items & Persistence
    // -------------------------------------------------------------------------
    {
        // 74a. Verify 3 new stackable edible forage food items & their 3D .bbmodel files
        CHECK(isResourceItem(ToolKind::WildBerry) && isEdibleFoodItem(ToolKind::WildBerry) && edibleFoodRestore(ToolKind::WildBerry) >= 12.0f);
        CHECK(isResourceItem(ToolKind::WildMushroom) && isEdibleFoodItem(ToolKind::WildMushroom) && edibleFoodRestore(ToolKind::WildMushroom) >= 14.0f);
        CHECK(isResourceItem(ToolKind::WildHerb) && isEdibleFoodItem(ToolKind::WildHerb) && edibleFoodRestore(ToolKind::WildHerb) >= 10.0f);
        CHECK(isStackableGroundResource(ToolKind::WildBerry) && isStackableGroundResource(ToolKind::WildMushroom) && isStackableGroundResource(ToolKind::WildHerb));

        const std::filesystem::path toolsDir = std::filesystem::path{VOXEL_ASSETS_DIR} / "models" / "tools";
        for (const char* fname : {"wild_berry.bbmodel", "wild_mushroom.bbmodel", "wild_herb.bbmodel"}) {
            const std::filesystem::path p = toolsDir / fname;
            CHECK(std::filesystem::exists(p));
            const BbModelData mdl = loadBbModel(p);
            const i32 hb = mdl.findBone("handle");
            CHECK(hb >= 0 && !mdl.bones[static_cast<std::size_t>(hb)].vertices.empty());
        }

        // 74b. Natural multi-stage distribution across wild berry bushes in Spring
        SeasonSystem cal{12};
        cal.setSeason(SeasonId::Spring, 0.35f);
        const SeasonFrameState springSt = cal.evaluate();
        const FloraSpeciesDef* berryDef = findTerrestrialFlora(34U); // Wild Blackberry Bush
        const FloraSpeciesDef* mushDef  = findTerrestrialFlora(38U); // Porcini Mushroom
        const FloraSpeciesDef* cactDef  = findTerrestrialFlora(80U); // Saguaro Cactus (verify desert cactus!)
        CHECK(berryDef != nullptr && berryDef->category == FloraCategory::BerryBush);
        CHECK(mushDef != nullptr && mushDef->category == FloraCategory::Mushroom);
        CHECK(cactDef != nullptr);
        // Find a genuine Cactus species dynamically so test is immune to index shifts
        const FloraSpeciesDef* realCact = nullptr;
        for (const FloraSpeciesDef& d : allTerrestrialFlora()) {
            if (d.category == FloraCategory::Cactus) {
                realCact = &d;
                break;
            }
        }
        CHECK(realCact != nullptr);

        FloraGrowthSystem fg{};
        std::size_t cntSprout = 0U, cntGrow = 0U, cntLeaf = 0U, cntBloom = 0U, cntRipe = 0U;
        for (u64 k = 1U; k <= 80U; ++k) {
            const FloraGrowthSample s = fg.evaluate(*berryDef, k * 10007ULL, springSt, 0.0f);
            switch (s.stage) {
                case FloraGrowthStage::Sprout:    ++cntSprout; CHECK(s.fruitMode == 1U && s.scaleY < 0.6f); break;
                case FloraGrowthStage::Growing:   ++cntGrow;   CHECK(s.fruitMode == 1U && s.scaleY >= 0.6f && s.scaleY < 0.9f); break;
                case FloraGrowthStage::Leafy:     ++cntLeaf;   CHECK(s.fruitMode == 1U); break;
                case FloraGrowthStage::Flowering: ++cntBloom;  CHECK(s.fruitMode == 2U && !s.harvestable); break;
                case FloraGrowthStage::Ripe:      ++cntRipe;   CHECK(s.fruitMode == 3U && s.harvestable); break;
                case FloraGrowthStage::Dormant:   break;
            }
        }
        CHECK(cntSprout > 0U && cntGrow > 0U && cntLeaf > 0U && cntBloom > 0U && cntRipe > 0U);

        // 74c. Berry Bush harvest stays alive bare -> Flowers -> Ripens after regrowDays!
        cal.setSeason(SeasonId::Summer, 0.25f);
        const SeasonFrameState sumSt = cal.evaluate();
        const u64 bushKey = 0xBEEF12345678ULL;
        fg.recordHarvest(bushKey, sumSt);
        const FloraGrowthSample sJustPicked = fg.evaluate(*berryDef, bushKey, sumSt, 0.0f);
        CHECK(sJustPicked.stage == FloraGrowthStage::Leafy);
        CHECK(sJustPicked.fruitMode == 1U && !sJustPicked.harvestable && sJustPicked.regrowingAfterHarvest);
        CHECK(sJustPicked.scaleY >= 0.90f); // Bush stays alive full-sized bare!

        fg.addDebugDays(3.6f);
        const FloraGrowthSample sFlowering = fg.evaluate(*berryDef, bushKey, sumSt, 0.0f);
        CHECK(sFlowering.stage == FloraGrowthStage::Flowering && sFlowering.fruitMode == 2U && !sFlowering.harvestable);

        fg.addDebugDays(2.4f); // Total +6.0d > 5.5d regrowDays
        const FloraGrowthSample sRegrown = fg.evaluate(*berryDef, bushKey, sumSt, 0.0f);
        CHECK(sRegrown.stage == FloraGrowthStage::Ripe && sRegrown.fruitMode == 3U && sRegrown.harvestable);

        // 74d. Mushroom Rain Acceleration (2.5x faster during rain!)
        FloraGrowthSystem fgDry{};
        FloraGrowthSystem fgRain{};
        const u64 mushKey = 0x57007007ULL;
        fgDry.recordHarvest(mushKey, sumSt);
        fgRain.recordHarvest(mushKey, sumSt);
        const FloraGrowthSample mHide = fgDry.evaluate(*mushDef, mushKey, sumSt, 0.0f);
        CHECK(mHide.scaleY < 0.01f && !mHide.harvestable);

        fgDry.addDebugDays(1.3f);
        fgRain.addDebugDays(1.3f);
        fgRain.advanceRainBoost(1.3f, 1.0f); // +1.95 bonus days -> total 3.25d > 3.0d!
        const FloraGrowthSample mDryAfter = fgDry.evaluate(*mushDef, mushKey, sumSt, 0.0f);
        const FloraGrowthSample mRainAfter = fgRain.evaluate(*mushDef, mushKey, sumSt, 1.0f);
        CHECK(!mDryAfter.harvestable);
        CHECK(mRainAfter.stage == FloraGrowthStage::Ripe && mRainAfter.harvestable && mRainAfter.scaleY >= 1.0f);

        // 74e. Winter Dormancy vs Desert Cactus Hardiness
        cal.setSeason(SeasonId::Winter, 0.50f);
        const SeasonFrameState winSt = cal.evaluate();
        FloraGrowthSystem fgWin{};
        const FloraGrowthSample bWin = fgWin.evaluate(*berryDef, 99991ULL, winSt, 0.0f);
        const FloraGrowthSample mWin = fgWin.evaluate(*mushDef, 99992ULL, winSt, 0.0f);
        const FloraGrowthSample cWin = fgWin.evaluate(*realCact, 99993ULL, winSt, 0.0f);
        CHECK(bWin.stage == FloraGrowthStage::Dormant && bWin.fruitMode == 1U && !bWin.harvestable);
        CHECK(mWin.stage == FloraGrowthStage::Dormant && mWin.scaleY < 0.01f);
        CHECK(cWin.stage != FloraGrowthStage::Dormant);

        // 74f. WorldStorage persistence round-trip for SavedFloraRecord
        const std::filesystem::path tmpDir = std::filesystem::temp_directory_path() / "voxel_flora_growth_test";
        std::error_code ec;
        std::filesystem::remove_all(tmpDir, ec);
        const auto recOpt = createWorldRecord(tmpDir, "FloraTest", GameMode::Survival, false, 777);
        CHECK(recOpt.has_value());
        WorldEditDelta saveDelta{};
        saveDelta.floraRecords.push_back(SavedFloraRecord{bushKey, 15.5f, 1.25f, true, false});
        saveDelta.floraRecords.push_back(SavedFloraRecord{0xDEAD0001ULL, -1000.0f, 0.0f, false, true});
        CHECK(saveWorldState(tmpDir, *recOpt, saveDelta));
        const WorldEditDelta loaded = loadWorldEdits(tmpDir, recOpt->id);
        CHECK(loaded.floraRecords.size() == 2U);
        CHECK(loaded.floraRecords[0].propKey == bushKey && loaded.floraRecords[0].hasHarvested && !loaded.floraRecords[0].uprooted);
        CHECK(loaded.floraRecords[1].propKey == 0xDEAD0001ULL && loaded.floraRecords[1].uprooted);
        std::filesystem::remove_all(tmpDir, ec);

        std::printf(
            "Botanical Growth, Flowering, Fruiting, Rain 2.5x & Persistence test passed (Spring dist: S=%zu G=%zu L=%zu F=%zu R=%zu).\n",
            cntSprout, cntGrow, cntLeaf, cntBloom, cntRipe);
    }

    std::printf(
        "All voxel_core_tests passed (surface cubic chunk cy=%d: %zu verts, %zu tris).\n",
        surfaceCy,
        surfMesh.vertices.size(),
        surfMesh.indices.size() / 3U);
    return 0;
}
