#include "core/App.hpp"

#include "ecs/Components.hpp"
#include "gfx/ImageLoader.hpp"
#include "world/PlantRegistry.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <SDL3/SDL.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace voxel {

namespace {

[[nodiscard]] std::filesystem::path resolveAssetsDir() {
    const std::filesystem::path localAssets = std::filesystem::current_path() / "assets";
    if (std::filesystem::exists(localAssets / "shaders" / "block.vert")) {
        return localAssets;
    }
#ifdef VOXEL_ASSETS_DIR
    const std::filesystem::path buildAssets{VOXEL_ASSETS_DIR};
    if (std::filesystem::exists(buildAssets / "shaders" / "block.vert")) {
        return buildAssets;
    }
#endif
    return localAssets;
}

struct ResolvedBlockPlacement {
    glm::ivec3 targetPos{0};
    BlockId block = BlockId::Air;
    bool isMerge = false;
};

[[nodiscard]] ResolvedBlockPlacement resolveBlockPlacement(
    const BlockHit& hit,
    const glm::vec3& eyePos,
    const glm::vec3& lookDir,
    BlockId slotId) noexcept {
    const BlockId baseMat = baseBlock(slotId);
    const BlockId hitBlock = hit.block;
    const bool sameMat = (baseBlock(hitBlock) == baseMat);
    const bool hitShifted = isHalfYShifted(hitBlock);
    const bool hitIsBottomSlab = isBottomSlab(hitBlock) && !hitShifted;
    const bool hitIsShiftedBottomSlab = isBottomSlab(hitBlock) && hitShifted;

    // Place flush on top of Bottom Slabs (+0.5m offset) and propagate half-Y alignment across stacked/adjacent blocks!
    const bool wantHalfShift =
        (hitIsBottomSlab && hit.faceNormal.y == 1) ||
        (hitShifted && !hitIsShiftedBottomSlab && hit.faceNormal.y >= 0) ||
        (hitShifted && hit.faceNormal.y == -1 && !isSlab(slotId)) ||
        (hitIsShiftedBottomSlab && hit.faceNormal.y == 0);
    const auto applyShift = [wantHalfShift](BlockId id) noexcept -> BlockId {
        return wantHalfShift ? makeHalfYShifted(id) : id;
    };
    const auto blockRelY = [&]() noexcept -> f32 {
        const glm::vec3 hitPt = eyePos + lookDir * hit.distance;
        return hitPt.y - (static_cast<f32>(hit.blockPos.y) + blockYOffset(hitBlock));
    };

    // 1) Horizontal Slab (Top/Bottom + Double-Slab Merge + Flush Placement on Other Slabs)
    if (isSlab(slotId)) {
        const bool mergeBottom = sameMat && isBottomSlab(hitBlock) && hit.faceNormal.y == 1;
        const bool mergeTop = sameMat && isTopSlab(hitBlock) && hit.faceNormal.y == -1;
        if (mergeBottom || mergeTop) {
            return ResolvedBlockPlacement{
                hit.blockPos,
                hitShifted ? makeHalfYShifted(baseMat) : baseMat,
                true,
            };
        }
        BlockId placeId = makeSlab(slotId);
        if (hit.faceNormal.y == -1) {
            // Underside of a half-Y-shifted block sits at y - 0.5 -> a normal Bottom Slab at y - 1 fits flush!
            placeId = hitShifted ? makeSlab(slotId) : makeTopSlab(slotId);
        } else if (hit.faceNormal.y == 1) {
            placeId = applyShift(makeSlab(slotId));
        } else {
            const f32 fracY = blockRelY();
            if (wantHalfShift) {
                // Shifted SlabTop [0.0..0.5] is geometrically identical to canonical non-shifted SlabBottom!
                placeId = (fracY >= 0.5f) ? makeSlab(slotId) : makeHalfYShifted(makeSlab(slotId));
            } else {
                placeId = (fracY >= 0.5f) ? makeTopSlab(slotId) : makeSlab(slotId);
            }
        }
        return ResolvedBlockPlacement{hit.blockPos + hit.faceNormal, placeId, false};
    }

    // 2) Centered Vertical Wall (WallX or WallZ)
    if (isWall(slotId)) {
        BlockShape wallShape = (std::abs(lookDir.x) > std::abs(lookDir.z))
            ? BlockShape::WallZ
            : BlockShape::WallX;
        const BlockShape hitShape = blockShape(hitBlock);
        if (hit.faceNormal.y != 0 && isWall(hitBlock)) {
            wallShape = hitShape;
        } else if (hit.faceNormal.x != 0 && hitShape == BlockShape::WallX) {
            wallShape = BlockShape::WallX;
        } else if (hit.faceNormal.z != 0 && hitShape == BlockShape::WallZ) {
            wallShape = BlockShape::WallZ;
        }
        return ResolvedBlockPlacement{
            hit.blockPos + hit.faceNormal,
            applyShift(makeBlockWithShape(baseMat, wallShape)),
            false,
        };
    }

    // 2B) Architectural Pillar (0.75m square column that automatically bridges into adjacent Walls!)
    if (isPillar(slotId)) {
        return ResolvedBlockPlacement{
            hit.blockPos + hit.faceNormal,
            applyShift(makePillar(baseMat)),
            false,
        };
    }

    // 3) Side-Flush Vertical Slab (North/South/West/East + Opposite Double-Merge)
    if (isVertSlab(slotId)) {
        const BlockShape hitShape = blockShape(hitBlock);
        const bool mergeNorth = sameMat && hitShape == BlockShape::VertSlabNorth && hit.faceNormal.z == 1;
        const bool mergeSouth = sameMat && hitShape == BlockShape::VertSlabSouth && hit.faceNormal.z == -1;
        const bool mergeWest  = sameMat && hitShape == BlockShape::VertSlabWest  && hit.faceNormal.x == 1;
        const bool mergeEast  = sameMat && hitShape == BlockShape::VertSlabEast  && hit.faceNormal.x == -1;
        if (mergeNorth || mergeSouth || mergeWest || mergeEast) {
            return ResolvedBlockPlacement{
                hit.blockPos,
                hitShifted ? makeHalfYShifted(baseMat) : baseMat,
                true,
            };
        }

        BlockShape vsShape = BlockShape::VertSlabNorth;
        if (hit.faceNormal.y != 0) {
            if (isVertSlab(hitBlock)) {
                vsShape = hitShape;
            } else {
                const glm::vec3 hitPt = eyePos + lookDir * hit.distance;
                const f32 fx = hitPt.x - std::floor(hitPt.x);
                const f32 fz = hitPt.z - std::floor(hitPt.z);
                const f32 dNorth = fz;
                const f32 dSouth = 1.0f - fz;
                const f32 dWest  = fx;
                const f32 dEast  = 1.0f - fx;
                const f32 minD = std::min({dNorth, dSouth, dWest, dEast});
                if (minD == dNorth)      vsShape = BlockShape::VertSlabNorth;
                else if (minD == dSouth) vsShape = BlockShape::VertSlabSouth;
                else if (minD == dWest)  vsShape = BlockShape::VertSlabWest;
                else                     vsShape = BlockShape::VertSlabEast;
            }
        } else {
            const bool extendNS = (hit.faceNormal.x != 0) &&
                (hitShape == BlockShape::VertSlabNorth || hitShape == BlockShape::VertSlabSouth);
            const bool extendWE = (hit.faceNormal.z != 0) &&
                (hitShape == BlockShape::VertSlabWest || hitShape == BlockShape::VertSlabEast);
            if (extendNS || extendWE) {
                vsShape = hitShape;
            } else if (hit.faceNormal.z == 1) {
                vsShape = BlockShape::VertSlabNorth;
            } else if (hit.faceNormal.z == -1) {
                vsShape = BlockShape::VertSlabSouth;
            } else if (hit.faceNormal.x == 1) {
                vsShape = BlockShape::VertSlabWest;
            } else {
                vsShape = BlockShape::VertSlabEast;
            }
        }
        return ResolvedBlockPlacement{
            hit.blockPos + hit.faceNormal,
            applyShift(makeBlockWithShape(baseMat, vsShape)),
            false,
        };
    }

    // 4) 2-Step Stair (Normal & Upside-Down depending on ceiling / upper-half aim)
    if (isStair(slotId)) {
        const bool upsideDown = (hit.faceNormal.y == -1) ||
            (hit.faceNormal.y == 0 && (blockRelY() >= 0.5f));
        BlockShape stShape = upsideDown ? BlockShape::StairTopNorth : BlockShape::StairNorth;
        if (std::abs(lookDir.x) > std::abs(lookDir.z)) {
            if (lookDir.x >= 0.0f) stShape = upsideDown ? BlockShape::StairTopEast : BlockShape::StairEast;
            else                   stShape = upsideDown ? BlockShape::StairTopWest : BlockShape::StairWest;
        } else {
            if (lookDir.z >= 0.0f) stShape = upsideDown ? BlockShape::StairTopSouth : BlockShape::StairSouth;
            else                   stShape = upsideDown ? BlockShape::StairTopNorth : BlockShape::StairNorth;
        }
        return ResolvedBlockPlacement{
            hit.blockPos + hit.faceNormal,
            applyShift(makeBlockWithShape(baseMat, stShape)),
            false,
        };
    }

    // 5) 45-degree Pitched Roof (extends seamlessly when clicking side gable of existing Roof!)
    if (isRoof(slotId)) {
        BlockShape rfShape = BlockShape::RoofNorth;
        if (isRoof(hitBlock) && hit.faceNormal.y == 0) {
            i32 hfx = 0, hfz = -1;
            directionalFacingXZ(blockShape(hitBlock), hfx, hfz);
            const bool clickedSideGable = (hit.faceNormal.x * hfx + hit.faceNormal.z * hfz) == 0;
            if (clickedSideGable) {
                rfShape = blockShape(hitBlock);
                return ResolvedBlockPlacement{
                    hit.blockPos + hit.faceNormal,
                    applyShift(makeBlockWithShape(baseMat, rfShape)),
                    false,
                };
            }
        }
        if (std::abs(lookDir.x) > std::abs(lookDir.z)) {
            rfShape = (lookDir.x >= 0.0f) ? BlockShape::RoofEast : BlockShape::RoofWest;
        } else {
            rfShape = (lookDir.z >= 0.0f) ? BlockShape::RoofSouth : BlockShape::RoofNorth;
        }
        return ResolvedBlockPlacement{
            hit.blockPos + hit.faceNormal,
            applyShift(makeBlockWithShape(baseMat, rfShape)),
            false,
        };
    }

    return ResolvedBlockPlacement{hit.blockPos + hit.faceNormal, applyShift(baseMat), false};
}

[[nodiscard]] constexpr bool isAxeTool(ToolKind kind) noexcept {
    return kind == ToolKind::FlintAxe || kind == ToolKind::MetalAxe;
}

[[nodiscard]] constexpr bool isPickaxeTool(ToolKind kind) noexcept {
    return kind == ToolKind::MetalPickaxe;
}

[[nodiscard]] constexpr bool isShovelTool(ToolKind kind) noexcept {
    return kind == ToolKind::MetalShovel;
}

[[nodiscard]] constexpr bool isHoeTool(ToolKind kind) noexcept {
    return kind == ToolKind::MetalHoe;
}

[[nodiscard]] constexpr bool isKnifeTool(ToolKind kind) noexcept {
    return kind == ToolKind::FlintKnife;
}

[[nodiscard]] constexpr bool isDiggableEarthBlock(BlockId id) noexcept {
    switch (baseBlock(id)) {
        case BlockId::Grass:
        case BlockId::Dirt:
        case BlockId::Subsoil:
        case BlockId::Gravel:
        case BlockId::Sand:
        case BlockId::RedSand:
        case BlockId::Clay:
        case BlockId::Mud:
        case BlockId::Snow:
        case BlockId::Podzol:
        case BlockId::ForestLitter:
        case BlockId::DryDirt:
        case BlockId::HeatherGrass:
        case BlockId::Farmland:
        case BlockId::RiverPebbles:
        case BlockId::AlluvialSilt:
        case BlockId::Scree:
            return true;
        default:
            return false;
    }
}

[[nodiscard]] constexpr u8 shovelRequiredHitsForBlock(BlockId id, MetalType metal) noexcept {
    if (isDiggableEarthBlock(id)) {
        return shovelHitsToBreak(metal); // Copper=3, Bronze=2, Iron/Steel=1
    }
    return pickaxeHitsToBreak(metal); // Harder non-earth blocks still take 3-5 hits
}

[[nodiscard]] constexpr bool isStoneLikeBlock(BlockId id) noexcept {
    switch (baseBlock(id)) {
        case BlockId::Stone:
        case BlockId::DeepStone:
        case BlockId::Granite:
        case BlockId::Basalt:
        case BlockId::Limestone:
        case BlockId::Sandstone:
        case BlockId::RedSandstone:
        case BlockId::Terracotta:
        case BlockId::OchreTerracotta:
        case BlockId::MossyStone:
        case BlockId::StoneBrick:
        case BlockId::CrackedStoneBrick:
        case BlockId::Ice:
        case BlockId::CopperOre:
        case BlockId::Slate:
        case BlockId::Shale:
        case BlockId::Chalk:
        case BlockId::PackedGlacierIce:
        case BlockId::WetMossyCobble:
        case BlockId::SulfurCrust:
        case BlockId::Travertine:
        case BlockId::BasaltScoria:
            return true;
        default:
            return false;
    }
}

[[nodiscard]] constexpr bool isWoodBlock(BlockId id) noexcept {
    if (isLogBlock(id)) {
        return true;
    }
    const BlockId b = baseBlock(id);
    return b == BlockId::OakPlanks || b == BlockId::PinePlanks || b == BlockId::Scaffold;
}

/// Required overhead pickaxe hits to shatter `id` (1A hardness tiers):
/// - Stone / Rock / Masonry / Ice: 3-5 hits by pickaxe metal (Copper=5, Bronze=4, Iron/Steel=3)
/// - Wood / Logs / Planks: 2-4 hits (axe is still the right tool)
/// - Soft Earth / Soil / Sand / Gravel / Snow / Leaves: 1-2 hits (Copper=2, Bronze+=1)
[[nodiscard]] constexpr u8 pickaxeRequiredHitsForBlock(BlockId id, MetalType metal) noexcept {
    const u8 stoneHits = pickaxeHitsToBreak(metal);
    if (isStoneLikeBlock(id)) {
        return stoneHits;
    }
    if (isWoodBlock(id)) {
        return (stoneHits > 2U) ? static_cast<u8>(stoneHits - 1U) : u8{2};
    }
    return (metal == MetalType::Copper || metal == MetalType::Flint) ? u8{2} : u8{1};
}

[[nodiscard]] constexpr std::optional<u8> logSpeciesForBlock(BlockId id) noexcept {
    switch (baseBlock(id)) {
        case BlockId::OakLog:      return u8{0};
        case BlockId::PineLog:     return u8{1};
        case BlockId::BirchLog:    return u8{2};
        case BlockId::MapleLog:    return u8{3};
        case BlockId::SakuraLog:   return u8{4};
        case BlockId::AcaciaLog:   return u8{5};
        case BlockId::WillowLog:   return u8{6};
        case BlockId::RedwoodLog:  return u8{7};
        case BlockId::CypressLog:  return u8{8};
        case BlockId::DeadwoodLog: return u8{9};
        case BlockId::JungleLog:   return u8{10};
        case BlockId::PalmLog:     return u8{11};
        default:                   return std::nullopt;
    }
}

[[nodiscard]] constexpr BlockId blockForLogSpecies(u8 sp) noexcept {
    switch (sp) {
        case 1U:  return BlockId::PineLog;
        case 2U:  return BlockId::BirchLog;
        case 3U:  return BlockId::MapleLog;
        case 4U:  return BlockId::SakuraLog;
        case 5U:  return BlockId::AcaciaLog;
        case 6U:  return BlockId::WillowLog;
        case 7U:  return BlockId::RedwoodLog;
        case 8U:  return BlockId::CypressLog;
        case 9U:  return BlockId::DeadwoodLog;
        case 10U: return BlockId::JungleLog;
        case 11U: return BlockId::OakLog;
        case 12U: return BlockId::PalmLog;
        case 13U: return BlockId::JungleLog;
        default:  return BlockId::OakLog;
    }
}

[[nodiscard]] constexpr const char* logSpeciesUpperName(u8 sp) noexcept {
    switch (sp) {
        case 1U:  return "PINE";
        case 2U:  return "BIRCH";
        case 3U:  return "MAPLE";
        case 4U:  return "SAKURA";
        case 5U:  return "ACACIA";
        case 6U:  return "WILLOW";
        case 7U:  return "REDWOOD";
        case 8U:  return "CYPRESS";
        case 9U:  return "DEADWOOD";
        case 10U: return "JUNGLE";
        case 11U: return "BAMBOO";
        case 12U: return "PALM";
        case 13U: return "MANGROVE";
        default:  return "OAK";
    }
}

[[nodiscard]] i32 radialSectorFromOffset(const glm::vec2& offset) noexcept {
    constexpr f32 kPi = 3.14159265359f;
    constexpr f32 kTwoPi = 6.28318530718f;
    constexpr f32 kStep = kTwoPi / static_cast<f32>(kPlacementModeCount);
    constexpr f32 kStart = -kPi * 0.5f - kStep * 0.5f;
    f32 rel = std::atan2(offset.y, offset.x) - kStart;
    while (rel < 0.0f) rel += kTwoPi;
    while (rel >= kTwoPi) rel -= kTwoPi;
    return std::clamp(static_cast<i32>(rel / kStep), 0, kPlacementModeCount - 1);
}

} // namespace

App::App(const AppConfig& config)
    : config_(config),
      sdl_(SDL_INIT_VIDEO) {
    const GraphicsBootstrap gfxBoot = prepareGraphicsBackend(config_.backend);
    if (!gfxBoot.fallbackNotice.empty()) {
        std::printf("[Graphics] %s\n", gfxBoot.fallbackNotice.c_str());
    }

    const bool headlessRun = config_.smokeTest || !config_.captureWikiDir.empty() || !config_.captureFishDir.empty() || !config_.captureBirdDir.empty() || !config_.captureSeasonsDir.empty() || !config_.captureWorldMapDir.empty();
    const SDL_WindowFlags winFlags = gfxBoot.windowFlags | SDL_WINDOW_RESIZABLE |
                                     (headlessRun ? SDL_WINDOW_HIDDEN : 0U);
    window_ = UniqueWindow("Voxel Engine (3D Cubic Chunks)", config_.windowWidth, config_.windowHeight, winFlags);

    const std::filesystem::path assetsDir = resolveAssetsDir();
    meleeDb_ = loadMeleeConfigDatabase(assetsDir / "config" / "melee_weapons.json");
    renderer_ = createRenderer(gfxBoot.resolvedBackend, window_.get(), assetsDir);

    // Load 2D Character Layer PNG bank + Global Multi-World Character Roster (characters/profiles.json)
    loadCharacterLayerBank(
        assetsDir / "textures" / "character",
        [](const std::filesystem::path& p, CharacterSkinImage& outImg) -> bool {
            try {
                const RgbaImage img = loadRgbaImage(p);
                if (img.width == static_cast<i32>(kCharacterSkinWidth) &&
                    img.height == static_cast<i32>(kCharacterSkinHeight) &&
                    img.pixels.size() == kCharacterSkinByteCount) {
                    outImg.rgba = img.pixels;
                    outImg.valid = true;
                    return true;
                }
            } catch (...) {
            }
            return false;
        },
        characterLayerBank_);
    characterRoster_ = loadCharacterRoster(charactersDir_);
    selectedCharacterIndex_ = static_cast<i32>(characterRoster_.activeIndex());
    applyCharacterSkinToGpu(characterRoster_.activeProfile());

    // Load persistent Graphics Settings (defaults to HIGH: 14 chunks + 6.0 km Smooth Sculpted LOD)
    graphicsSettings_ = loadGraphicsSettings(settingsFilePath_);
    if (!config_.smokeTest && config_.captureWikiDir.empty() && config_.captureFishDir.empty() &&
        config_.captureBirdDir.empty() && config_.captureSeasonsDir.empty() && config_.captureWorldMapDir.empty()) {
        applyGraphicsSettings(false);
    } else {
        // Keep headless capture/smoke-test windowed & uncapped while honoring HIGH LOD/shadow quality!
        graphicsSettings_.displayMode = WindowDisplayMode::Windowed;
        graphicsSettings_.vsync = VsyncMode::Off;
        applyGraphicsSettings(false);
    }

    if (config_.smokeTest || !config_.captureWikiDir.empty() || !config_.captureFishDir.empty() || !config_.captureBirdDir.empty() || !config_.captureSeasonsDir.empty() || !config_.captureWorldMapDir.empty()) {
        // Bypass Main Menu for headless/automated --smoke-test or --capture-wiki-shots
        PendingWorldInit init{};
        init.world = std::make_unique<ChunkWorld>(config_.world);
        init.world->terrainGenerator().prewarmSpawnContinent();
        init.lodWorld = std::make_unique<LodWorld>(
            config_.world.terrain,
            4U,
            init.world->hydrology(),
            init.world->terrainGenerator().continentWorld());
        init.scenic = init.world->findScenicSpawn();
        init.ready = true;
        finalizeLoadedWorld(std::move(init));
        if (config_.smokeTest) {
            renderer_->warmupShadersAndCaches();
        }
        gameState_ = GameState::Playing;
    } else {
        gameState_ = GameState::MainMenu;
        mouseCaptured_ = false;
        SDL_SetWindowRelativeMouseMode(window_.get(), false);

        u16 mcpPort = 25580U;
        if (const char* envPort = std::getenv("VOXEL_MCP_PORT"); envPort != nullptr && envPort[0] != '\0') {
            const long parsed = std::strtol(envPort, nullptr, 10);
            if (parsed > 0 && parsed <= 65535) {
                mcpPort = static_cast<u16>(parsed);
            }
        }
        mcpBridge_ = std::make_unique<McpBridge>(mcpPort);
    }
}

App::~App() noexcept {
    saveActiveWorld();
    mcpBridge_.reset();
    if (worldInitThread_.joinable()) {
        worldInitThread_.join();
    }
}

glm::vec2 App::windowToFramebufferPos(f32 wx, f32 wy) const noexcept {
    int winW = 1;
    int winH = 1;
    int fbW = 1;
    int fbH = 1;
    SDL_GetWindowSize(window_.get(), &winW, &winH);
    SDL_GetWindowSizeInPixels(window_.get(), &fbW, &fbH);
    const f32 sx = static_cast<f32>(std::max(1, fbW)) / static_cast<f32>(std::max(1, winW));
    const f32 sy = static_cast<f32>(std::max(1, fbH)) / static_cast<f32>(std::max(1, winH));
    return glm::vec2{wx * sx, wy * sy};
}

void App::unloadWorld() {
    if (worldInitThread_.joinable()) {
        worldInitThread_.join();
    }
    {
        std::scoped_lock lock(worldInitMutex_);
        pendingWorld_ = PendingWorldInit{};
    }
    registry_.clear();
    chunkEntities_.clear();
    lodEntities_.clear();
    columnTrees_.clear();
    felledTreeKeys_.clear();
    axeImpactTreeEntity_ = entt::null;
    axePendingImpact_ = false;
    pickaxePendingImpact_ = false;
    shovelPendingImpact_ = false;
    hoePendingImpact_ = false;
    knifePendingImpact_ = false;
    activeBlockDamage_.reset();
    carvedBlockVerts_.clear();
    columnWater_.clear();
    columnGrass_.clear();
    columnGroundProps_.clear();
    pickedGroundPropKeys_.clear();
    cameraEntity_ = entt::null;
    lodWorld_.reset();
    world_.reset();
    soilSystem_ = SoilSystem{};
    thermoSystem_ = ThermoSystem{};
    dynamicWater_.clear();
    cropSystem_.clear();
    if (renderer_) {
        renderer_->updateDynamicWaterMesh(WaterMeshData{});
    }
    thermoSmoothedInit_ = false;
    debugLines_.clear();
    thermalCubes_.clear();
    campfires_.clear();
    campfireRenderList_.clear();
    placedTorches_.clear();
    placedTorchRenderList_.clear();
    groundStorage_.clear();
    floraGrowth_.clear();
    floraGrowthTickAccum_ = 0.0f;
    placedGroundItemRenderList_.clear();
    groundPlacementPrompt_.clear();
    fishSystem_.clear();
    birdSystem_.clear();
    birdTreePerches_.clear();
    fishingSystem_.reset(nullptr);
    fishingRmbPressed_ = false;
    fishingRmbReleased_ = false;
    fishingEvents_.clear();
    for (auto& fb : fishRenderBuckets_) {
        fb.clear();
    }
    for (auto& bb : birdRenderBuckets_) {
        bb.clear();
    }
    fireSession_ = FireStartSession{};
    heldTorchParticleAccum_ = 0.0f;
    logPiles_.clear();
    droppedLogs_.clear();
    logRenderList_.clear();
    fireParticles_.clear();
    waterBubbles_.clear();
    seasonalParticles_.clear();
    rainDrops_.clear();
    seasonalParticleAccum_ = 0.0f;
    windLeafAccum_ = 0.0f;
    rainDropAccum_ = 0.0f;
    snowPadTickAccum_ = 0.0f;
    lastLocalPrecipKind_ = LocalPrecipKind::None;
    soilSystem_.setRainWetness01(0.0f);
    paintOverlay_.clear();
    uploadedPaintOverlayVersion_ = 0ULL;
    paintMenuOpen_ = false;
    hasLastPaintDrag_ = false;
    if (renderer_) {
        renderer_->updatePaintOverlayMesh(PaintOverlayMeshData{});
    }
    playerInWater_ = false;
    playerSwimming_ = false;
    playerDiving_ = false;
    playerEyesUnderwater_ = false;
    playerSwimBlend_ = 0.0f;
    playerDiveBlend_ = 0.0f;
    playerSwimPitchDeg_ = 0.0f;
    playerOxygen_ = 100.0f;
    waterBubbleAccum_ = 0.0f;
    wasInWater_ = false;
    wasEyesUnderwater_ = false;
    waterRippleCursor_ = 0U;
    waterRippleCount_ = 0U;
    waterRippleTimer_ = 0.0f;
    playerWaterCollar01_ = 0.0f;
    playerClimbing_ = false;
    climbCooldownSec_ = 0.0f;
    playerClimbBlend_ = 0.0f;
    playerClimbProgress01_ = 0.0f;
    fractureShards_.clear();
    fractureRenderVerts_.clear();
    ghostBlueprints_.clear();
    ghostRenderList_.clear();
    showWindVectors_ = false;
    showThermalDebug_ = false;
    showSoundDebug_ = false;
    soundSystem_.clear();
    schematicMode_ = false;
    isFlatLandWorld_ = false;
    topDownMode_ = false;
    worldMapOpen_ = false;
    worldMapDirty_ = false;
    worldMapBuilding_ = false;
    if (worldMapWorker_.joinable()) {
        worldMapWorker_.request_stop();
        worldMapWorker_.join();
    }
    {
        std::scoped_lock lock(worldMapMutex_);
        worldMapPending_.reset();
    }
    worldMapImage_ = WorldMapImage{};
    architectWaypoints_.clear();
    activeNodeDrag_.reset();
    selectedStrokeIndex_.reset();
    zoneDragStart_.reset();
    structureHistory_.clear();
    evaluatedSettlementRegions_.clear();
    pendingWorldSettlements_.clear();
    settlementScanTimerSec_ = 0.0f;
    schematicNameInput_.clear();
    schematicPaths_.clear();
    schematicLabels_.clear();
    toastMessage_.clear();
    toastTimerSec_ = 0.0f;
    hotbar_ = HotbarState{};
    backHolster_ = BackHolsterAssignment{};
    toolHolstered_ = false;
    equipAnimPhase_ = EquipAnimPhase::None;
    equipAnimTimerSec_ = 0.0f;
    equipVisualHeldItem_ = HotbarItem{};
    equipVisualHeldSlot_ = BackHolsterAssignment::kNone;
    equipVisualInHand_ = false;
    equipHandoffDone_ = false;
    equipDrawAfterHolster_ = false;
    creativeSearch_.clear();
    creativeCursorItem_ = HotbarItem{};
    creativeScrollRow_ = 0;
    creativeCategory_ = CreativeCategory::All;
    activeWorldMeta_.reset();
    survivalBackpack_ = {};
    survivalCursorItem_ = HotbarItem{};
    craftingRecipeIndex_ = -1;
    craftingHeldSec_ = 0.0f;
    craftLmbHeld_ = false;
    craftDoneWaitRelease_ = false;
    playerHealth_ = 100.0f;
    playerHunger_ = 100.0f;
    damageFlashAlpha_ = 0.0f;
    deathReason_ = "YOU DIED";
    wasAirborne_ = false;
    SDL_StopTextInput(window_.get());
}

void App::refreshSavedWorlds() {
    savedWorlds_ = listSavedWorlds(worldsDir_);
    if (savedWorlds_.empty()) {
        selectedWorldIndex_ = -1;
        worldListScroll_ = 0;
    } else {
        if (selectedWorldIndex_ < 0 || static_cast<std::size_t>(selectedWorldIndex_) >= savedWorlds_.size()) {
            selectedWorldIndex_ = 0;
        }
        const i32 maxScroll = std::max(0, static_cast<i32>(savedWorlds_.size()) - static_cast<i32>(SinglePlayerLayout::kMaxVisible));
        worldListScroll_ = std::clamp(worldListScroll_, 0, maxScroll);
    }
    confirmDeleteWorld_ = false;
}

void App::openSinglePlayerMenu() {
    SDL_StopTextInput(window_.get());
    refreshSavedWorlds();
    gameState_ = GameState::SinglePlayerWorlds;
    mouseCaptured_ = false;
    SDL_SetWindowRelativeMouseMode(window_.get(), false);
}

void App::openCreateWorldMenu() {
    refreshSavedWorlds();
    createWorldName_ = "NEW WORLD";
    for (int n = 2; n <= 99; ++n) {
        bool dup = false;
        for (const auto& w : savedWorlds_) {
            if (w.name == createWorldName_) {
                dup = true;
                break;
            }
        }
        if (!dup) break;
        createWorldName_ = "NEW WORLD " + std::to_string(n);
    }
    createWorldSeed_.clear();
    createWorldMode_ = GameMode::Survival;
    createWorldFlat_ = false;
    createWorldFocusedField_ = 0;
    gameState_ = GameState::CreateWorld;
    mouseCaptured_ = false;
    SDL_SetWindowRelativeMouseMode(window_.get(), false);
    SDL_StartTextInput(window_.get());
}

void App::openMultiPlayerMenu() {
    SDL_StopTextInput(window_.get());
    gameState_ = GameState::MultiPlayer;
    mouseCaptured_ = false;
    SDL_SetWindowRelativeMouseMode(window_.get(), false);
}

void App::applyCharacterSkinToGpu(const CharacterProfile& profile) {
    if (!renderer_) {
        return;
    }
    const CharacterSkinImage skin = compositeCharacterSkin(profile, characterLayerBank_);
    if (skin.valid) {
        renderer_->updatePlayerSkinTexture(skin.rgba);
    }
}

void App::openCharacterSelectMenu(bool forSinglePlayerPlay) {
    SDL_StopTextInput(window_.get());
    characterSelectForPlay_ = forSinglePlayerPlay;
    confirmDeleteCharacter_ = false;
    draggingCharPreview_ = false;
    previewYawDeg_ = 180.0f;

    if (characterRoster_.profiles.empty()) {
        // First time creating a character before playing!
        openCharacterCreatorMenu(std::nullopt);
        return;
    }
    selectedCharacterIndex_ = static_cast<i32>(characterRoster_.activeIndex());
    const i32 maxScroll = std::max(
        0,
        static_cast<i32>(characterRoster_.profiles.size()) - static_cast<i32>(CharacterSelectLayout::kMaxVisible));
    characterListScroll_ = std::clamp(characterListScroll_, 0, maxScroll);
    applyCharacterSkinToGpu(characterRoster_.profiles[static_cast<std::size_t>(selectedCharacterIndex_)]);
    gameState_ = GameState::CharacterSelect;
    mouseCaptured_ = false;
    SDL_SetWindowRelativeMouseMode(window_.get(), false);
}

void App::openCharacterCreatorMenu(std::optional<std::size_t> editIndex) {
    confirmDeleteCharacter_ = false;
    draggingCharPreview_ = false;
    previewYawDeg_ = 180.0f;
    editingCharacterIndex_ = editIndex;
    if (editIndex.has_value() && *editIndex < characterRoster_.profiles.size()) {
        editingCharacter_ = characterRoster_.profiles[*editIndex];
    } else {
        editingCharacter_ = CharacterProfile{};
        editingCharacter_.name = characterRoster_.profiles.empty() ? "EXPLORER" : ("HERO " + std::to_string(characterRoster_.profiles.size() + 1U));
        editingCharacter_.id = makeUniqueCharacterId(characterRoster_, editingCharacter_.name);
    }
    editingCharacter_.clampIndices();
    applyCharacterSkinToGpu(editingCharacter_);
    creatorNameFocused_ = true;
    gameState_ = GameState::CharacterCreator;
    mouseCaptured_ = false;
    SDL_SetWindowRelativeMouseMode(window_.get(), false);
    SDL_StartTextInput(window_.get());
}

void App::saveActiveWorld() {
    if (!activeWorldMeta_.has_value() || !world_ || schematicMode_ || config_.smokeTest || !config_.captureWikiDir.empty()) {
        return;
    }
    WorldMetadata meta = *activeWorldMeta_;
    meta.mode = activeGameMode_;
    meta.flatLand = isFlatLandWorld_;
    meta.hasSavedPlayer = true;
    meta.playerPos = playerPos_;
    meta.yawDeg = playerLookYawDeg_;
    meta.pitchDeg = playerLookPitchDeg_;
    meta.timeOfDay01 = skyCycle_.settings().timePercent(skyCycle_.timeSec());
    meta.seasonDay = seasonSystem_.yearDay();
    meta.seasonYear = seasonSystem_.yearNumber();
    meta.health = playerHealth_;
    meta.hunger = playerHunger_;
    meta.hotbar = hotbar_.slots;
    meta.backpack = survivalBackpack_;
    meta.selectedSlot = hotbar_.selectedSlot;

    WorldEditDelta delta{};
    delta.blocks = world_->exportBlockEdits();
    delta.campfires.reserve(campfires_.size());
    for (const CampfireEntity& cf : campfires_) {
        delta.campfires.push_back(SavedCampfire{cf.blockPos, cf.worldPos, cf.yawRad, cf.lit, cf.fuel, cf.charAmount});
    }
    delta.logPiles.reserve(logPiles_.size());
    for (const LogPileEntity& lp : logPiles_) {
        delta.logPiles.push_back(SavedLogPile{lp.blockPos, lp.basePos, lp.species, lp.count, lp.alongX});
    }
    delta.crops.reserve(cropSystem_.count());
    for (const auto& [soilPos, cr] : cropSystem_.crops()) {
        delta.crops.push_back(SavedCrop{soilPos, cr.stage, cr.stageProgress});
    }
    delta.felledTreeKeys.assign(felledTreeKeys_.begin(), felledTreeKeys_.end());
    delta.torches.reserve(placedTorches_.size());
    for (const PlacedTorchEntity& pt : placedTorches_) {
        delta.torches.push_back(SavedTorch{pt.blockPos, pt.worldPos, pt.attachNormal, pt.lit});
    }
    delta.paintFaces = paintOverlay_.exportSavedFaces();
    delta.snowPads = world_->exportSnowPads();
    delta.groundItems.reserve(groundStorage_.size());
    for (const PlacedGroundItem& gi : groundStorage_.items()) {
        delta.groundItems.push_back(SavedGroundItem{
            gi.cellPos,
            gi.supportPos,
            gi.floorSupportPos,
            gi.wallNormal,
            gi.worldPos,
            gi.yawRad,
            gi.slotIndex,
            static_cast<u8>(gi.mode),
            gi.item.tool,
            gi.item.metal,
            gi.item.count,
            gi.paintTipColor,
        });
    }
    const auto exportedFlora = floraGrowth_.exportRecords();
    delta.floraRecords.reserve(exportedFlora.size());
    for (const FloraPlantRecord& rec : exportedFlora) {
        delta.floraRecords.push_back(SavedFloraRecord{
            rec.propKey,
            rec.lastHarvestTotalDays,
            rec.rainBonusAtHarvest,
            rec.hasHarvested,
            rec.uprooted,
        });
    }

    if (saveWorldState(worldsDir_, meta, delta)) {
        activeWorldMeta_ = meta;
    }
}

void App::respawnSurvivalPlayer() {
    playerPos_ = worldSpawnPos_;
    playerLookYawDeg_ = worldSpawnYawDeg_;
    playerLookPitchDeg_ = -8.0f;
    playerBodyYawDeg_ = playerLookYawDeg_;
    playerVel_ = glm::vec3{0.0f};
    playerOnGround_ = false;
    playerIsRunning_ = false;
    playerStance_ = PlayerStance::Standing;
    playerToggleStance_ = PlayerStance::Standing;
    playerCurrentHeight_ = 1.78f;
    playerCurrentEyeHeight_ = 1.62f;
    playerSneakBlend_ = 0.0f;
    playerCrouchBlend_ = 0.0f;
    playerProneBlend_ = 0.0f;
    playerInWater_ = false;
    playerSwimming_ = false;
    playerDiving_ = false;
    playerEyesUnderwater_ = false;
    playerSwimBlend_ = 0.0f;
    playerDiveBlend_ = 0.0f;
    playerSwimPitchDeg_ = 0.0f;
    playerOxygen_ = 100.0f;
    wasInWater_ = false;
    wasEyesUnderwater_ = false;
    waterRippleCursor_ = 0U;
    waterRippleCount_ = 0U;
    waterRippleTimer_ = 0.0f;
    playerWaterCollar01_ = 0.0f;
    playerClimbing_ = false;
    climbCooldownSec_ = 0.0f;
    playerClimbBlend_ = 0.0f;
    playerClimbProgress01_ = 0.0f;
    playerCombat_ = CombatRuntimeState{};
    playerCombatPose_ = CombatAnimPose{};
    if (const ShieldConfig* sh = activePlayerCombatShield()) {
        playerCombat_.shieldDurability = sh->maxDurability;
    }
    wasAirborne_ = false;
    fallStartY_ = playerPos_.y;
    playerHealth_ = 100.0f;
    playerHunger_ = 100.0f;
    damageFlashAlpha_ = 0.0f;
    gameState_ = GameState::Playing;
    mouseCaptured_ = true;
    SDL_SetWindowRelativeMouseMode(window_.get(), true);
    syncCameraToPlayer();
    showToast("RESPAWNED AT WORLD SPAWN", 3.0f);
}

bool App::addItemToHotbar(const HotbarItem& item) {
    if (item.isEmpty()) {
        return false;
    }
    if (activeGameMode_ == GameMode::Creative) {
        // Creative mode keeps 1 representative entry per distinct item/shape (infinite placement!)
        for (const HotbarItem& s : hotbar_.slots) {
            if (s.sameItemKind(item) && (!s.isBlock() || s.block == item.block)) {
                return true;
            }
        }
        if (hotbar_.slots[hotbar_.selectedSlot].isEmpty()) {
            hotbar_.slots[hotbar_.selectedSlot] = item;
            return true;
        }
        for (HotbarItem& s : hotbar_.slots) {
            if (s.isEmpty()) {
                s = item;
                return true;
            }
        }
        return false;
    }

    // Survival mode: stack blocks/resources up to 64 across Hotbar + 27-slot Backpack!
    return addItemToSurvivalInventory(hotbar_.slots, survivalBackpack_, item, hotbar_.selectedSlot);
}

void App::consumeActiveHotbarItem() noexcept {
    if (activeGameMode_ != GameMode::Survival) {
        return;
    }
    HotbarItem& slot = hotbar_.slots[std::min(hotbar_.selectedSlot, hotbar_.slots.size() - 1U)];
    if ((!slot.isBlock() && !slot.isResource() && !isTorchTool(slot.tool)) || slot.count == 0U) {
        return;
    }
    --slot.count;
    if (slot.count == 0U) {
        slot = HotbarItem{};
    }
}

void App::applySurvivalDamage(f32 amount, const char* reason) {
    if (activeGameMode_ != GameMode::Survival || gameState_ != GameState::Playing || amount <= 0.0f) {
        return;
    }
    playerHealth_ = std::max(0.0f, playerHealth_ - amount);
    if (amount >= 1.5f) {
        damageFlashAlpha_ = std::min(0.40f, damageFlashAlpha_ + std::clamp(amount * 0.025f, 0.12f, 0.36f));
    } else {
        damageFlashAlpha_ = std::max(damageFlashAlpha_, 0.13f + 0.05f * std::sin(elapsedSec_ * 5.0f));
    }
    if (amount >= 4.0f) {
        cameraPunchPitch_ = -3.0f;
    }
    if (playerHealth_ <= 0.0f) {
        deathReason_ = (reason != nullptr) ? reason : "YOU DIED";
        gameState_ = GameState::DeadRespawn;
        mouseCaptured_ = false;
        SDL_SetWindowRelativeMouseMode(window_.get(), false);
        saveActiveWorld();
    }
}

void App::rebuildCreativeFilter() {
    creativeFiltered_.clear();
    creativeScrollRow_ = 0;
    std::string needle;
    needle.reserve(creativeSearch_.size());
    for (const char ch : creativeSearch_) {
        needle.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
    }
    const std::vector<HotbarItem> all = buildAllCreativeItems();
    for (const HotbarItem& item : all) {
        if (creativeCategory_ != CreativeCategory::All &&
            creativeCategoryOf(item) != creativeCategory_) {
            continue;
        }
        if (needle.empty()) {
            creativeFiltered_.push_back(item);
            continue;
        }
        const std::string name = item.displayName();
        if (name.find(needle) != std::string::npos) {
            creativeFiltered_.push_back(item);
        }
    }
}

void App::openCreativeInventory() {
    gameState_ = GameState::CreativeInventory;
    mouseCaptured_ = false;
    SDL_SetWindowRelativeMouseMode(window_.get(), false);
    SDL_StartTextInput(window_.get());
    creativeCursorItem_ = HotbarItem{};
    creativeScrollRow_ = 0;
    skipInitialEChar_ = true;
    rebuildCreativeFilter();
    f32 mx = 0.0f;
    f32 my = 0.0f;
    SDL_GetMouseState(&mx, &my);
    const glm::vec2 fbPos = windowToFramebufferPos(mx, my);
    mouseFbX_ = fbPos.x;
    mouseFbY_ = fbPos.y;
}

void App::closeCreativeInventory() {
    SDL_StopTextInput(window_.get());
    creativeCursorItem_ = HotbarItem{};
    gameState_ = GameState::Playing;
    mouseCaptured_ = true;
    SDL_SetWindowRelativeMouseMode(window_.get(), true);
}

void App::openSurvivalInventory() {
    gameState_ = GameState::SurvivalInventory;
    mouseCaptured_ = false;
    SDL_SetWindowRelativeMouseMode(window_.get(), false);
    SDL_StopTextInput(window_.get());
    craftingRecipeIndex_ = -1;
    craftingHeldSec_ = 0.0f;
    craftLmbHeld_ = false;
    craftDoneWaitRelease_ = false;
    f32 mx = 0.0f;
    f32 my = 0.0f;
    SDL_GetMouseState(&mx, &my);
    const glm::vec2 fbPos = windowToFramebufferPos(mx, my);
    mouseFbX_ = fbPos.x;
    mouseFbY_ = fbPos.y;
}

void App::closeSurvivalInventory() {
    if (!survivalCursorItem_.isEmpty()) {
        (void)addItemToSurvivalInventory(hotbar_.slots, survivalBackpack_, survivalCursorItem_, hotbar_.selectedSlot);
        survivalCursorItem_ = HotbarItem{};
    }
    craftingRecipeIndex_ = -1;
    craftingHeldSec_ = 0.0f;
    craftLmbHeld_ = false;
    craftDoneWaitRelease_ = false;
    gameState_ = GameState::Playing;
    mouseCaptured_ = true;
    SDL_SetWindowRelativeMouseMode(window_.get(), true);
}

void App::openBuildMenu(const glm::ivec3& blockPos, f32 baseY, f32 yawRad, bool alongX) {
    pendingBuildBlockPos_ = blockPos;
    pendingBuildBaseY_ = baseY;
    pendingBuildYawRad_ = yawRad;
    pendingBuildAlongX_ = alongX;
    gameState_ = GameState::BuildMenu;
    mouseCaptured_ = false;
    SDL_SetWindowRelativeMouseMode(window_.get(), false);
    f32 mx = 0.0f;
    f32 my = 0.0f;
    SDL_GetMouseState(&mx, &my);
    const glm::vec2 fbPos = windowToFramebufferPos(mx, my);
    mouseFbX_ = fbPos.x;
    mouseFbY_ = fbPos.y;
}

void App::closeBuildMenu() {
    gameState_ = GameState::Playing;
    mouseCaptured_ = true;
    SDL_SetWindowRelativeMouseMode(window_.get(), true);
}

void App::showToast(std::string msg, f32 durationSec) {
    for (char& c : msg) {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    toastMessage_ = std::move(msg);
    toastTimerSec_ = durationSec;
}

void App::openSaveSchematicModal() {
    gameState_ = GameState::SaveSchematic;
    mouseCaptured_ = false;
    SDL_SetWindowRelativeMouseMode(window_.get(), false);
    SDL_StartTextInput(window_.get());
    f32 mx = 0.0f, my = 0.0f;
    SDL_GetMouseState(&mx, &my);
    const glm::vec2 fbPos = windowToFramebufferPos(mx, my);
    mouseFbX_ = fbPos.x;
    mouseFbY_ = fbPos.y;
}

void App::closeSaveSchematicModal() {
    SDL_StopTextInput(window_.get());
    gameState_ = GameState::Playing;
    mouseCaptured_ = true;
    SDL_SetWindowRelativeMouseMode(window_.get(), true);
}

void App::openLoadSchematicModal() {
    schematicPaths_ = listSchematicFiles(std::filesystem::path("schematics"));
    schematicLabels_.clear();
    schematicLabels_.reserve(schematicPaths_.size());
    for (const auto& p : schematicPaths_) {
        std::string label = p.stem().string();
        for (char& c : label) {
            c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        }
        schematicLabels_.push_back(std::move(label));
    }
    gameState_ = GameState::LoadSchematic;
    mouseCaptured_ = false;
    SDL_SetWindowRelativeMouseMode(window_.get(), false);
    f32 mx = 0.0f, my = 0.0f;
    SDL_GetMouseState(&mx, &my);
    const glm::vec2 fbPos = windowToFramebufferPos(mx, my);
    mouseFbX_ = fbPos.x;
    mouseFbY_ = fbPos.y;
}

void App::closeLoadSchematicModal() {
    gameState_ = GameState::Playing;
    mouseCaptured_ = true;
    SDL_SetWindowRelativeMouseMode(window_.get(), true);
}

void App::saveCurrentSchematic() {
    if (!world_) {
        closeSaveSchematicModal();
        return;
    }
    std::string safeName = schematicNameInput_.empty() ? "build_01" : schematicNameInput_;
    for (char& c : safeName) {
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-') {
            c = '_';
        }
    }
    const SchematicData data = captureSchematicRegion(
        glm::ivec3{0, 1, 0},
        glm::ivec3{23, 24, 23},
        [this](i32 x, i32 y, i32 z) noexcept { return world_->getBlock(x, y, z); },
        safeName);
    if (data.empty()) {
        showToast("BUILD PAD IS EMPTY - PLACE BLOCKS INSIDE WHITE BOX FIRST");
        closeSaveSchematicModal();
        return;
    }
    const std::filesystem::path dstPath = std::filesystem::path("schematics") / (safeName + ".vschem");
    if (saveSchematicFile(dstPath, data)) {
        char buf[128]{};
        std::snprintf(buf, sizeof(buf), "SAVED: %s.VSCHEM (%zu BLOCKS)", safeName.c_str(), data.voxels.size());
        showToast(buf);
    } else {
        showToast("FAILED TO SAVE SCHEMATIC FILE");
    }
    closeSaveSchematicModal();
}

void App::pasteSchematicByIndex(std::size_t idx) {
    if (!world_ || idx >= schematicPaths_.size()) {
        closeLoadSchematicModal();
        return;
    }
    const auto loaded = loadSchematicFile(schematicPaths_[idx]);
    if (!loaded.has_value() || loaded->empty()) {
        showToast("FAILED TO LOAD SCHEMATIC");
        closeLoadSchematicModal();
        return;
    }
    glm::ivec3 pasteOrigin{0, 1, 0};
    if (!schematicMode_) {
        const glm::vec3 eye = playerEyePos();
        const glm::vec3 dir = playerLookDir();
        if (const auto hit = world_->raycastBlock(eye, dir, 18.0f); hit.has_value()) {
            pasteOrigin = hit->blockPos + hit->faceNormal;
        } else {
            const glm::vec3 ahead = playerPos_ + glm::normalize(glm::vec3{dir.x, 0.0f, dir.z} + glm::vec3{1e-4f, 0.0f, 0.0f}) * 4.0f;
            pasteOrigin = glm::ivec3{
                static_cast<i32>(std::floor(ahead.x)),
                static_cast<i32>(std::floor(playerPos_.y)),
                static_cast<i32>(std::floor(ahead.z)),
            };
        }
    }

    std::vector<CompletedChunkMesh> immediate;
    for (const SchematicVoxel& v : loaded->voxels) {
        std::vector<CompletedChunkMesh> stepMeshes;
        const glm::ivec3 wp = pasteOrigin + glm::ivec3{v.x, v.y, v.z};
        if (world_->setBlock(wp.x, wp.y, wp.z, v.block, stepMeshes)) {
            for (auto& m : stepMeshes) {
                immediate.push_back(std::move(m));
            }
            clearPlantsInCell(wp, static_cast<f32>(wp.y) - 0.1f, static_cast<f32>(wp.y) + 1.1f);
        }
    }
    applyImmediateChunkMeshes(immediate);

    char buf[128]{};
    std::snprintf(buf, sizeof(buf), "PASTED: %s (%zu BLOCKS)", loaded->name.c_str(), loaded->voxels.size());
    showToast(buf);
    closeLoadSchematicModal();
}

void App::clearSchematicPad() {
    if (!world_ || !schematicMode_) {
        return;
    }
    std::vector<CompletedChunkMesh> immediate;
    for (i32 y = 1; y <= 24; ++y) {
        for (i32 z = 0; z <= 23; ++z) {
            for (i32 x = 0; x <= 23; ++x) {
                if (isSolidBlock(world_->getBlock(x, y, z))) {
                    std::vector<CompletedChunkMesh> stepMeshes;
                    if (world_->setBlock(x, y, z, BlockId::Air, stepMeshes)) {
                        for (auto& m : stepMeshes) {
                            immediate.push_back(std::move(m));
                        }
                    }
                }
            }
        }
    }
    applyImmediateChunkMeshes(immediate);
    structureHistory_.clear();
    zoneDragStart_.reset();
    architectWaypoints_.clear();
    activeNodeDrag_.reset();
    showToast("CLEARED SCHEMATIC BUILD PAD");
}

void App::requestWorldMapRebuild() {
    worldMapDirty_ = true;
}

void App::updateWorldMap() {
    if (!world_) {
        return;
    }
    // 1) Adopt any finished background map image
    {
        std::scoped_lock lock(worldMapMutex_);
        if (worldMapPending_.has_value()) {
            worldMapImage_ = std::move(*worldMapPending_);
            worldMapPending_.reset();
            worldMapBuilding_ = false;
        }
    }
    if (!worldMapOpen_ || worldMapBuilding_) {
        return;
    }

    // 2) Rebuild when zoom changed or the player walked far from the cached image center
    constexpr i32 kCells = 192;
    const f32 bpc = worldMapBlocksPerCell_;
    const glm::vec2 playerXZ{playerPos_.x, playerPos_.z};
    const f32 halfSpan = static_cast<f32>(kCells) * bpc * 0.5f;
    const glm::vec2 imgCenter = worldMapImage_.originXZ + glm::vec2{halfSpan};
    const bool zoomChanged = (worldMapImage_.cells != kCells) || (worldMapImage_.blocksPerCell != bpc);
    const bool movedFar = glm::length(playerXZ - imgCenter) > halfSpan * 0.22f;
    if (!worldMapDirty_ && !zoomChanged && !movedFar) {
        return;
    }
    worldMapDirty_ = false;
    worldMapBuilding_ = true;

    const i32 step = static_cast<i32>(bpc);
    const i32 originX = static_cast<i32>(std::floor(playerXZ.x / bpc)) * step - (kCells / 2) * step;
    const i32 originZ = static_cast<i32>(std::floor(playerXZ.y / bpc)) * step - (kCells / 2) * step;
    const f32 seaLevel = 0.0f;

    // Pure-CPU worker: copies the immutable, thread-safe TerrainGenerator so it never touches world_.
    worldMapWorker_ = std::jthread(
        [this, gen = world_->terrainGenerator(), originX, originZ, step, bpc, seaLevel](std::stop_token st) {
            std::vector<LodSample> samples;
            gen.sampleLodGrid(originX, originZ, step, kCells, samples);
            if (st.stop_requested()) {
                return;
            }
            WorldMapImage img{};
            img.cells = kCells;
            img.blocksPerCell = bpc;
            img.originXZ = glm::vec2{static_cast<f32>(originX), static_cast<f32>(originZ)};
            img.colors.resize(samples.size());
            const glm::vec3 kLight = glm::normalize(glm::vec3{-1.0f, 1.6f, -1.0f});
            for (i32 gz = 0; gz < kCells; ++gz) {
                for (i32 gx = 0; gx < kCells; ++gx) {
                    const std::size_t i = static_cast<std::size_t>(gz) * kCells + static_cast<std::size_t>(gx);
                    const LodSample& s = samples[i];
                    glm::vec3 c{};
                    if (s.isWater != 0U) {
                        if (s.waterPoolType == WaterPoolType::SulfideAcid) {
                            // Vivid Yellowstone chartreuse-yellow geothermal sulfide acid pool on World Map!
                            c = glm::vec3{0.66f, 0.78f, 0.16f};
                        } else {
                            const f32 d = std::clamp(s.waterDepth / 18.0f, 0.0f, 1.0f);
                            c = glm::mix(glm::vec3{0.30f, 0.52f, 0.66f}, glm::vec3{0.08f, 0.20f, 0.40f}, d);
                            if (s.waterSurfaceY > seaLevel + 1.5f) {
                                c = glm::mix(c, glm::vec3{0.24f, 0.50f, 0.58f}, 0.35f); // inland freshwater tint
                            }
                        }
                    } else {
                        // Hillshade relief from neighboring heights
                        const i32 gxl = std::max(0, gx - 1);
                        const i32 gxr = std::min(kCells - 1, gx + 1);
                        const i32 gzu = std::max(0, gz - 1);
                        const i32 gzd = std::min(kCells - 1, gz + 1);
                        auto h = [&](i32 x, i32 z) {
                            return static_cast<f32>(samples[static_cast<std::size_t>(z) * kCells + static_cast<std::size_t>(x)].surfaceY);
                        };
                        const f32 dx = (h(gxr, gz) - h(gxl, gz)) / (2.0f * bpc);
                        const f32 dz = (h(gx, gzd) - h(gx, gzu)) / (2.0f * bpc);
                        const glm::vec3 n = glm::normalize(glm::vec3{-dx, 1.0f, -dz});
                        const f32 shade = std::clamp(0.55f + 0.60f * glm::dot(n, kLight), 0.45f, 1.20f);
                        c = s.topColor;
                        // Darken dense forests slightly so woodland reads clearly
                        c *= 1.0f - 0.22f * std::clamp(s.forestDensity, 0.0f, 1.0f);
                        c *= shade;
                        // Subtle 16m contour lines
                        const i32 band = static_cast<i32>(std::floor(static_cast<f32>(s.surfaceY) / 16.0f));
                        const i32 bandR = static_cast<i32>(std::floor(h(gxr, gz) / 16.0f));
                        const i32 bandD = static_cast<i32>(std::floor(h(gx, gzd) / 16.0f));
                        if (band != bandR || band != bandD) {
                            c *= 0.86f;
                        }
                    }
                    img.colors[i] = glm::vec4{glm::clamp(c, glm::vec3{0.0f}, glm::vec3{1.0f}), 1.0f};
                }
            }
            std::scoped_lock lock(worldMapMutex_);
            worldMapPending_ = std::move(img);
        });
}

void App::toggleTopDownMode() {
    if (!world_ || (!schematicMode_ && !isFlatLandWorld_)) {
        return;
    }
    topDownMode_ = !topDownMode_;
    architectWaypoints_.clear();
    activeNodeDrag_.reset();
    if (topDownMode_) {
        if (schematicMode_) {
            topDownCenterXZ_ = glm::vec2{12.0f, 12.0f};
            topDownHeight_ = 28.0f;
            topDownBaseY_ = 1;
        } else {
            topDownCenterXZ_ = glm::vec2{playerPos_.x, playerPos_.z};
            topDownHeight_ = 42.0f;
            const i32 px = static_cast<i32>(std::floor(playerPos_.x));
            const i32 pz = static_cast<i32>(std::floor(playerPos_.z));
            topDownBaseY_ = world_->sampleSurfaceHeight(px, pz) + 1;
        }
        mouseCaptured_ = false;
        SDL_SetWindowRelativeMouseMode(window_.get(), false);
        f32 mx = 0.0f, my = 0.0f;
        SDL_GetMouseState(&mx, &my);
        const glm::vec2 fb = windowToFramebufferPos(mx, my);
        mouseFbX_ = fb.x;
        mouseFbY_ = fb.y;
        syncCameraToPlayer();
        showToast("TOP-DOWN ARCHITECT MODE: [1] CASTLE | [2] FARMLAND | [3] VILLAGE | [M] EXIT", 4.5f);
    } else {
        mouseCaptured_ = true;
        SDL_SetWindowRelativeMouseMode(window_.get(), true);
        syncCameraToPlayer();
        showToast("EXITED ARCHITECT MODE");
    }
}

std::optional<glm::ivec3> App::pickTopDownGridCell() const noexcept {
    if (!topDownMode_ || cameraEntity_ == entt::null || !registry_.valid(cameraEntity_)) {
        return std::nullopt;
    }
    int fbW = 0, fbH = 0;
    SDL_GetWindowSizeInPixels(window_.get(), &fbW, &fbH);
    if (fbW <= 0 || fbH <= 0) {
        return std::nullopt;
    }
    const auto& camT = registry_.get<const Transform>(cameraEntity_);
    const auto& camC = registry_.get<const Camera>(cameraEntity_);
    const f32 aspect = static_cast<f32>(fbW) / static_cast<f32>(fbH);
    const glm::mat4 proj = glm::perspective(glm::radians(camC.fovDeg), aspect, camC.nearPlane, camC.farPlane);
    const glm::vec3 fwd = camT.forward();
    const glm::mat4 view = glm::lookAt(camT.position, camT.position + fwd, glm::vec3{0.0f, 1.0f, 0.0f});
    const glm::mat4 invVP = glm::inverse(proj * view);

    const f32 ndcX = (2.0f * mouseFbX_ / static_cast<f32>(fbW)) - 1.0f;
    const f32 ndcY = 1.0f - (2.0f * mouseFbY_ / static_cast<f32>(fbH));
    glm::vec4 nearP = invVP * glm::vec4{ndcX, ndcY, -1.0f, 1.0f};
    glm::vec4 farP = invVP * glm::vec4{ndcX, ndcY, 1.0f, 1.0f};
    if (std::abs(nearP.w) < 1e-6f || std::abs(farP.w) < 1e-6f) {
        return std::nullopt;
    }
    const glm::vec3 ro = glm::vec3(nearP) / nearP.w;
    const glm::vec3 rd = glm::normalize(glm::vec3(farP) / farP.w - ro);
    if (std::abs(rd.y) < 1e-5f) {
        return std::nullopt;
    }
    const f32 planeY = static_cast<f32>(topDownBaseY_);
    const f32 t = (planeY - ro.y) / rd.y;
    if (t <= 0.0f || t > 400.0f) {
        return std::nullopt;
    }
    const glm::vec3 hit = ro + rd * t;
    return glm::ivec3{
        static_cast<i32>(std::floor(hit.x)),
        topDownBaseY_,
        static_cast<i32>(std::floor(hit.z)),
    };
}

void App::applyStructureSideEffects(
    const std::vector<CropSpawnIntent>& crops,
    const std::vector<PropSpawnIntent>& props) {
    for (const CropSpawnIntent& c : crops) {
        if (world_ && baseBlock(world_->getBlock(c.soilPos.x, c.soilPos.y, c.soilPos.z)) == BlockId::Farmland) {
            soilSystem_.setSoil(c.soilPos, 70.0f, 58.0f, 62.0f, 6.5f, c.soilMoisture);
            (void)cropSystem_.plantRice(c.soilPos, c.initialStage);
        }
    }
    for (const PropSpawnIntent& p : props) {
        const glm::vec3 wp{
            static_cast<f32>(p.blockPos.x) + 0.5f,
            static_cast<f32>(p.blockPos.y),
            static_cast<f32>(p.blockPos.z) + 0.5f,
        };
        if (p.kind == PropSpawnIntent::Kind::CampfireLit || p.kind == PropSpawnIntent::Kind::CampfireUnlit) {
            const bool exists = std::any_of(campfires_.begin(), campfires_.end(), [&](const CampfireEntity& cf) noexcept {
                return cf.blockPos == p.blockPos;
            });
            if (!exists) {
                const bool lit = (p.kind == PropSpawnIntent::Kind::CampfireLit);
                campfires_.push_back(CampfireEntity{p.blockPos, wp, 0.0f, lit, 1.0f, 0.0f, 0.0f, 0.0f});
                if (lit) {
                    thermoSystem_.addEmitter(HeatEmitter{p.blockPos, 185.0f, 3.0f});
                }
            }
        } else {
            const bool exists = std::any_of(logPiles_.begin(), logPiles_.end(), [&](const LogPileEntity& lp) noexcept {
                return lp.blockPos == p.blockPos;
            });
            if (!exists) {
                const u8 sp = (p.kind == PropSpawnIntent::Kind::LogPileBirch) ? 2U : 0U;
                logPiles_.push_back(LogPileEntity{p.blockPos, wp, sp, 6U, p.alongX});
            }
        }
    }
}

void App::revertStructureSideEffects(
    const std::vector<CropSpawnIntent>& crops,
    const std::vector<PropSpawnIntent>& props) {
    for (const CropSpawnIntent& c : crops) {
        (void)cropSystem_.removeAt(c.soilPos);
        soilSystem_.clearSoilAt(c.soilPos);
    }
    for (const PropSpawnIntent& p : props) {
        if (p.kind == PropSpawnIntent::Kind::CampfireLit || p.kind == PropSpawnIntent::Kind::CampfireUnlit) {
            std::erase_if(campfires_, [&](const CampfireEntity& cf) noexcept { return cf.blockPos == p.blockPos; });
            thermoSystem_.removeEmitterAt(p.blockPos);
        } else {
            std::erase_if(logPiles_, [&](const LogPileEntity& lp) noexcept { return lp.blockPos == p.blockPos; });
        }
    }
}

std::size_t App::bakeStructureStroke(ZoneStroke stroke) {
    if (!world_) {
        return 0U;
    }
    if (stroke.strokeId == 0ULL) {
        stroke.strokeId = nextStrokeId_++;
    }
    StructureRuleSet rules{};
    std::vector<ZoneStroke> existing;
    existing.reserve(structureHistory_.activeStrokes().size());
    for (const auto& tx : structureHistory_.activeStrokes()) {
        existing.push_back(tx.stroke);
    }

    auto getBlock = [this](i32 x, i32 y, i32 z) noexcept -> BlockId {
        return world_->getBlock(x, y, z);
    };
    const StructureBakeOutput output = structurePipeline_.generateOutput(
        stroke, rules, static_cast<u64>(config_.world.terrain.seed), getBlock, &existing);
    if (output.empty()) {
        if (stroke.kind == StructureKind::MedievalVillage) {
            showToast("VILLAGE ZONE TOO SMALL - SELECT AT LEAST 14x14 BLOCKS", 3.5f);
        } else {
            showToast("ZONE TOO SMALL - SELECT A LARGER AREA", 3.5f);
        }
        return 0U;
    }

    std::unordered_map<ChunkCoord, CompletedChunkMesh, ChunkCoordHash> latestMeshes;
    auto setBlock = [&](i32 x, i32 y, i32 z, BlockId b) -> bool {
        std::vector<CompletedChunkMesh> stepMeshes;
        if (!world_->setBlock(x, y, z, b, stepMeshes)) {
            return false;
        }
        const glm::ivec3 wp{x, y, z};
        soilSystem_.clearSoilAt(wp);
        if (isSolidBlock(b)) {
            clearPlantsInCell(wp, static_cast<f32>(y) - 0.1f, static_cast<f32>(y) + 1.1f);
        }
        for (auto& m : stepMeshes) {
            latestMeshes[m.coord] = std::move(m);
        }
        return true;
    };

    const std::size_t changed = structureHistory_.commitOutput(
        stroke,
        output,
        getBlock,
        setBlock,
        [this](const std::vector<CropSpawnIntent>& c, const std::vector<PropSpawnIntent>& p) {
            applyStructureSideEffects(c, p);
        });
    if (!structureHistory_.activeStrokes().empty()) {
        selectedStrokeIndex_ = structureHistory_.activeStrokes().size() - 1U;
    }

    std::vector<CompletedChunkMesh> batch;
    batch.reserve(latestMeshes.size());
    for (auto& [coord, mesh] : latestMeshes) {
        batch.push_back(std::move(mesh));
    }
    applyImmediateChunkMeshes(batch);

    char buf[144]{};
    std::snprintf(
        buf,
        sizeof(buf),
        "BUILT %s (%zu BLOCKS, %zu CROPS) - CTRL+Z UNDO",
        structureKindName(stroke.kind),
        changed,
        output.crops.size());
    showToast(buf, 4.0f);
    return changed;
}

std::size_t App::bakeCastlePolyline(
    const std::vector<glm::ivec3>& waypoints,
    bool closedLoop,
    bool addCornerRoofs) {
    if (!world_ || waypoints.size() < 2U) {
        showToast("MARK AT LEAST 2 NODES FIRST");
        return 0U;
    }
    ZoneStroke stroke{};
    stroke.strokeId = nextStrokeId_++;
    stroke.kind = architectTool_;
    stroke.waypoints = waypoints;
    stroke.closedLoop = closedLoop && (waypoints.size() >= 3U);
    if (addCornerRoofs) {
        stroke.useCustomRules = true;
        stroke.rulesOverride.castle.addCornerRoofs = true;
    }
    return bakeStructureStroke(std::move(stroke));
}

std::size_t App::updateBakedStrokeNode(const ActiveNodeDrag& drag) {
    if (!world_ || drag.strokeIndex >= structureHistory_.activeStrokes().size()) {
        return 0U;
    }
    ZoneStroke updated = structureHistory_.activeStrokes()[drag.strokeIndex].stroke;
    if (drag.isRectStroke) {
        if (drag.nodeIndex == 0U) {
            updated.startCorner.x = drag.currentPos.x;
            updated.startCorner.z = drag.currentPos.z;
        } else {
            updated.endCorner.x = drag.currentPos.x;
            updated.endCorner.z = drag.currentPos.z;
        }
    } else {
        if (drag.nodeIndex >= updated.waypoints.size()) {
            return 0U;
        }
        updated.waypoints[drag.nodeIndex].x = drag.currentPos.x;
        updated.waypoints[drag.nodeIndex].z = drag.currentPos.z;
    }

    StructureRuleSet rules{};
    std::vector<ZoneStroke> existing;
    for (std::size_t i = 0; i < structureHistory_.activeStrokes().size(); ++i) {
        if (i != drag.strokeIndex) {
            existing.push_back(structureHistory_.activeStrokes()[i].stroke);
        }
    }
    auto getBlock = [this](i32 x, i32 y, i32 z) noexcept -> BlockId {
        return world_->getBlock(x, y, z);
    };
    auto generateOut = [&](const ZoneStroke& st) -> StructureBakeOutput {
        return structurePipeline_.generateOutput(st, rules, static_cast<u64>(config_.world.terrain.seed), getBlock, &existing);
    };

    std::unordered_map<ChunkCoord, CompletedChunkMesh, ChunkCoordHash> latestMeshes;
    auto setBlock = [&](i32 x, i32 y, i32 z, BlockId b) -> bool {
        std::vector<CompletedChunkMesh> stepMeshes;
        if (!world_->setBlock(x, y, z, b, stepMeshes)) {
            return false;
        }
        const glm::ivec3 wp{x, y, z};
        soilSystem_.clearSoilAt(wp);
        if (isSolidBlock(b)) {
            clearPlantsInCell(wp, static_cast<f32>(y) - 0.1f, static_cast<f32>(y) + 1.1f);
        }
        for (auto& m : stepMeshes) {
            latestMeshes[m.coord] = std::move(m);
        }
        return true;
    };

    const std::size_t changed = structureHistory_.updateStrokeAt(
        drag.strokeIndex,
        updated,
        generateOut,
        getBlock,
        setBlock,
        [this](const std::vector<CropSpawnIntent>& c, const std::vector<PropSpawnIntent>& p) {
            applyStructureSideEffects(c, p);
        },
        [this](const std::vector<CropSpawnIntent>& c, const std::vector<PropSpawnIntent>& p) {
            revertStructureSideEffects(c, p);
        });
    selectedStrokeIndex_ = drag.strokeIndex;

    std::vector<CompletedChunkMesh> batch;
    batch.reserve(latestMeshes.size());
    for (auto& [coord, mesh] : latestMeshes) {
        batch.push_back(std::move(mesh));
    }
    applyImmediateChunkMeshes(batch);

    char buf[128]{};
    std::snprintf(buf, sizeof(buf), "ADJUSTED %s NODE -> (%d, %d) (%zu BLOCKS)", structureKindName(updated.kind), drag.currentPos.x, drag.currentPos.z, changed);
    showToast(buf, 3.0f);
    return changed;
}

std::size_t App::rerollSelectedStroke() {
    if (!world_ || structureHistory_.activeStrokes().empty()) {
        showToast("NO ZONE SELECTED TO REROLL");
        return 0U;
    }
    const std::size_t idx = (selectedStrokeIndex_.has_value() && *selectedStrokeIndex_ < structureHistory_.activeStrokes().size())
        ? *selectedStrokeIndex_
        : (structureHistory_.activeStrokes().size() - 1U);
    ZoneStroke updated = structureHistory_.activeStrokes()[idx].stroke;
    ++updated.seedOffset;

    StructureRuleSet rules{};
    auto getBlock = [this](i32 x, i32 y, i32 z) noexcept -> BlockId {
        return world_->getBlock(x, y, z);
    };
    auto generateOut = [&](const ZoneStroke& st) -> StructureBakeOutput {
        return structurePipeline_.generateOutput(st, rules, static_cast<u64>(config_.world.terrain.seed), getBlock);
    };
    std::unordered_map<ChunkCoord, CompletedChunkMesh, ChunkCoordHash> latestMeshes;
    auto setBlock = [&](i32 x, i32 y, i32 z, BlockId b) -> bool {
        std::vector<CompletedChunkMesh> stepMeshes;
        if (!world_->setBlock(x, y, z, b, stepMeshes)) return false;
        for (auto& m : stepMeshes) latestMeshes[m.coord] = std::move(m);
        return true;
    };

    const std::size_t changed = structureHistory_.updateStrokeAt(
        idx,
        updated,
        generateOut,
        getBlock,
        setBlock,
        [this](const std::vector<CropSpawnIntent>& c, const std::vector<PropSpawnIntent>& p) { applyStructureSideEffects(c, p); },
        [this](const std::vector<CropSpawnIntent>& c, const std::vector<PropSpawnIntent>& p) { revertStructureSideEffects(c, p); });

    std::vector<CompletedChunkMesh> batch;
    batch.reserve(latestMeshes.size());
    for (auto& [coord, mesh] : latestMeshes) batch.push_back(std::move(mesh));
    applyImmediateChunkMeshes(batch);

    char buf[128]{};
    std::snprintf(buf, sizeof(buf), "REROLLED %s SEED #%llu (%zu BLOCKS)",
                  structureKindName(updated.kind),
                  static_cast<unsigned long long>(updated.seedOffset),
                  changed);
    showToast(buf, 3.0f);
    return changed;
}

std::size_t App::deleteSelectedStroke() {
    if (!world_ || structureHistory_.activeStrokes().empty()) {
        showToast("NO ZONE SELECTED TO DELETE");
        return 0U;
    }
    const std::size_t idx = (selectedStrokeIndex_.has_value() && *selectedStrokeIndex_ < structureHistory_.activeStrokes().size())
        ? *selectedStrokeIndex_
        : (structureHistory_.activeStrokes().size() - 1U);
    std::unordered_map<ChunkCoord, CompletedChunkMesh, ChunkCoordHash> latestMeshes;
    const std::size_t reverted = structureHistory_.removeStrokeAt(
        idx,
        [&](i32 x, i32 y, i32 z, BlockId b) -> bool {
            std::vector<CompletedChunkMesh> stepMeshes;
            if (!world_->setBlock(x, y, z, b, stepMeshes)) return false;
            for (auto& m : stepMeshes) latestMeshes[m.coord] = std::move(m);
            return true;
        },
        [this](const std::vector<CropSpawnIntent>& c, const std::vector<PropSpawnIntent>& p) {
            revertStructureSideEffects(c, p);
        });
    if (structureHistory_.activeStrokes().empty()) {
        selectedStrokeIndex_.reset();
    } else {
        selectedStrokeIndex_ = structureHistory_.activeStrokes().size() - 1U;
    }
    std::vector<CompletedChunkMesh> batch;
    batch.reserve(latestMeshes.size());
    for (auto& [coord, mesh] : latestMeshes) batch.push_back(std::move(mesh));
    applyImmediateChunkMeshes(batch);
    char buf[96]{};
    std::snprintf(buf, sizeof(buf), "DELETED ZONE (%zu BLOCKS RESTORED - CTRL+Y REDO)", reverted);
    showToast(buf, 3.2f);
    return reverted;
}

void App::updateAutoWorldSettlements() {
    if (!enableAutoWorldSettlements_ || !world_ || schematicMode_ || isFlatLandWorld_ || config_.smokeTest || !config_.captureWikiDir.empty()) {
        return;
    }
    const i32 pRegX = floorDiv(static_cast<i32>(std::floor(playerPos_.x)), kSettlementRegionSize);
    const i32 pRegZ = floorDiv(static_cast<i32>(std::floor(playerPos_.z)), kSettlementRegionSize);

    for (i32 dz = -1; dz <= 1; ++dz) {
        for (i32 dx = -1; dx <= 1; ++dx) {
            const RegionCoord rc{pRegX + dx, pRegZ + dz};
            if (evaluatedSettlementRegions_.contains(rc)) {
                continue;
            }
            evaluatedSettlementRegions_.emplace(rc, true);
            auto planned = planWorldSettlementsInRegion(
                rc.x,
                rc.z,
                static_cast<u64>(config_.world.terrain.seed),
                [this](i32 wx, i32 wz) noexcept { return world_->sampleSurfaceHeight(wx, wz); },
                [this](f32 wx, f32 wz) { return world_->sampleBiomeAt(wx, wz); },
                [this](f32 wx, f32 wz) { return world_->sampleWaterForce(wx, wz).hasWater; });
            for (auto& s : planned) {
                pendingWorldSettlements_.push_back(std::move(s));
            }
        }
    }

    // Bake at most 1 nearby planned settlement when its center & boundary chunks are loaded
    for (auto it = pendingWorldSettlements_.begin(); it != pendingWorldSettlements_.end(); ++it) {
        const glm::vec2 d{
            static_cast<f32>(it->anchorPos.x) - playerPos_.x,
            static_cast<f32>(it->anchorPos.z) - playerPos_.z,
        };
        if (d.x * d.x + d.y * d.y > 140.0f * 140.0f) {
            continue;
        }
        const ChunkCoord centerCc = worldToChunkCoord(
            static_cast<f32>(it->anchorPos.x),
            static_cast<f32>(it->anchorPos.y),
            static_cast<f32>(it->anchorPos.z));
        bool chunksReady = true;
        for (i32 cz = -1; cz <= 1 && chunksReady; ++cz) {
            for (i32 cx = -1; cx <= 1; ++cx) {
                if (!chunkEntities_.contains(ChunkCoord{centerCc.x + cx, centerCc.y, centerCc.z + cz})) {
                    chunksReady = false;
                    break;
                }
            }
        }
        if (!chunksReady) {
            continue;
        }

        const PlannedWorldSettlement ready = std::move(*it);
        pendingWorldSettlements_.erase(it);

        for (ZoneStroke st : ready.strokes) {
            (void)bakeStructureStroke(std::move(st));
        }
        char buf[128]{};
        std::snprintf(
            buf,
            sizeof(buf),
            "DISCOVERED %s AT (%d, %d)",
            structureKindName(ready.primaryKind),
            ready.anchorPos.x,
            ready.anchorPos.z);
        showToast(buf, 4.5f);
        break;
    }
}

std::size_t App::bakeCastleZone(const glm::ivec3& c0, const glm::ivec3& c1, bool addCornerRoofs) {
    if (!world_) {
        return 0U;
    }
    ZoneStroke stroke{};
    stroke.strokeId = nextStrokeId_++;
    stroke.kind = architectTool_;
    stroke.startCorner = c0;
    stroke.endCorner = c1;
    if (addCornerRoofs) {
        stroke.useCustomRules = true;
        stroke.rulesOverride.castle.addCornerRoofs = true;
    }
    return bakeStructureStroke(std::move(stroke));
}

std::size_t App::undoLastStructure() {
    if (!world_ || !structureHistory_.canUndo()) {
        showToast("NOTHING TO UNDO");
        return 0U;
    }
    std::unordered_map<ChunkCoord, CompletedChunkMesh, ChunkCoordHash> latestMeshes;
    const std::size_t reverted = structureHistory_.undo(
        [&](i32 x, i32 y, i32 z, BlockId b) -> bool {
            std::vector<CompletedChunkMesh> stepMeshes;
            if (!world_->setBlock(x, y, z, b, stepMeshes)) {
                return false;
            }
            for (auto& m : stepMeshes) {
                latestMeshes[m.coord] = std::move(m);
            }
            return true;
        },
        [this](const std::vector<CropSpawnIntent>& c, const std::vector<PropSpawnIntent>& p) {
            revertStructureSideEffects(c, p);
        });
    if (structureHistory_.activeStrokes().empty()) {
        selectedStrokeIndex_.reset();
    } else {
        selectedStrokeIndex_ = structureHistory_.activeStrokes().size() - 1U;
    }
    std::vector<CompletedChunkMesh> batch;
    batch.reserve(latestMeshes.size());
    for (auto& [coord, mesh] : latestMeshes) {
        batch.push_back(std::move(mesh));
    }
    applyImmediateChunkMeshes(batch);
    char buf[96]{};
    std::snprintf(buf, sizeof(buf), "UNDO STROKE (%zu BLOCKS RESTORED)", reverted);
    showToast(buf);
    return reverted;
}

std::size_t App::redoLastStructure() {
    if (!world_ || !structureHistory_.canRedo()) {
        showToast("NOTHING TO REDO");
        return 0U;
    }
    std::unordered_map<ChunkCoord, CompletedChunkMesh, ChunkCoordHash> latestMeshes;
    const std::size_t applied = structureHistory_.redo(
        [&](i32 x, i32 y, i32 z, BlockId b) -> bool {
            std::vector<CompletedChunkMesh> stepMeshes;
            if (!world_->setBlock(x, y, z, b, stepMeshes)) {
                return false;
            }
            for (auto& m : stepMeshes) {
                latestMeshes[m.coord] = std::move(m);
            }
            return true;
        },
        [this](const std::vector<CropSpawnIntent>& c, const std::vector<PropSpawnIntent>& p) {
            applyStructureSideEffects(c, p);
        });
    if (!structureHistory_.activeStrokes().empty()) {
        selectedStrokeIndex_ = structureHistory_.activeStrokes().size() - 1U;
    }
    std::vector<CompletedChunkMesh> batch;
    batch.reserve(latestMeshes.size());
    for (auto& [coord, mesh] : latestMeshes) {
        batch.push_back(std::move(mesh));
    }
    applyImmediateChunkMeshes(batch);
    char buf[96]{};
    std::snprintf(buf, sizeof(buf), "REDO STROKE (%zu BLOCKS APPLIED)", applied);
    showToast(buf);
    return applied;
}

void App::placeGhostBlueprint(BlueprintKind kind) {
    const glm::ivec3 dst = pendingBuildBlockPos_;
    const bool occupied =
        std::any_of(campfires_.begin(), campfires_.end(), [&](const CampfireEntity& c) noexcept { return c.blockPos == dst; }) ||
        std::any_of(logPiles_.begin(), logPiles_.end(), [&](const LogPileEntity& l) noexcept { return l.blockPos == dst; }) ||
        std::any_of(ghostBlueprints_.begin(), ghostBlueprints_.end(), [&](const GhostBlueprintEntity& g) noexcept { return g.blockPos == dst; });
    if (!occupied) {
        const BlueprintDef& def = blueprintDef(kind);
        ghostBlueprints_.push_back(GhostBlueprintEntity{
            kind,
            dst,
            glm::vec3{static_cast<f32>(dst.x) + 0.5f, pendingBuildBaseY_, static_cast<f32>(dst.z) + 0.5f},
            pendingBuildYawRad_,
            pendingBuildAlongX_,
            0U,
            def.stonesRequired,
            0U,
            def.logsRequired,
            0U,
        });
        clearPlantsInCell(dst, pendingBuildBaseY_ - 0.15f, pendingBuildBaseY_ + 1.0f);
        startPlayerAction(PlayerActionAnim::GenericSwing, 0.32f);
    }
    closeBuildMenu();
}

void App::finalizeLoadedWorld(PendingWorldInit&& init) {
    world_ = std::move(init.world);
    lodWorld_ = std::move(init.lodWorld);
    cameraEntity_ = registry_.create();

    cameraMode_ = CameraMode::FirstPerson;
    playerLookYawDeg_ = init.scenic.yawDeg;
    playerLookPitchDeg_ = (config_.smokeTest || !config_.captureWikiDir.empty()) ? init.scenic.pitchDeg : -8.0f;
    playerBodyYawDeg_ = playerLookYawDeg_;
    playerVel_ = glm::vec3{0.0f};
    playerAnimTimeSec_ = 0.0f;
    playerLocomotion01_ = 0.0f;
    playerIsRunning_ = false;
    playerStance_ = PlayerStance::Standing;
    playerToggleStance_ = PlayerStance::Standing;
    playerCurrentHeight_ = 1.78f;
    playerCurrentEyeHeight_ = 1.62f;
    playerSneakBlend_ = 0.0f;
    playerCrouchBlend_ = 0.0f;
    playerProneBlend_ = 0.0f;
    playerInWater_ = false;
    playerSwimming_ = false;
    playerDiving_ = false;
    playerEyesUnderwater_ = false;
    playerSwimBlend_ = 0.0f;
    playerDiveBlend_ = 0.0f;
    playerSwimPitchDeg_ = 0.0f;
    playerOxygen_ = 100.0f;
    wasInWater_ = false;
    wasEyesUnderwater_ = false;
    waterRippleCursor_ = 0U;
    waterRippleCount_ = 0U;
    waterRippleTimer_ = 0.0f;
    playerWaterCollar01_ = 0.0f;
    playerClimbing_ = false;
    climbCooldownSec_ = 0.0f;
    playerClimbBlend_ = 0.0f;
    playerClimbProgress01_ = 0.0f;
    playerCombat_ = CombatRuntimeState{};
    playerCombatPose_ = CombatAnimPose{};
    if (const ShieldConfig* sh = activePlayerCombatShield()) {
        playerCombat_.shieldDurability = sh->maxDurability;
    }
    skeletons_.clear();
    skeletonDebris_.clear();
    skeletonDebrisRenderList_.clear();
    damagePopups_.clear();
    damagePopupRenderList_.clear();
    rmbHeld_ = false;
    combatLmbPressed_ = false;
    combatLmbReleased_ = false;
    combatStabPulse_ = false;
    playerSwingTimer_ = 0.0f;
    lastSpacePressSec_ = -10.0f;

    const i32 sx = static_cast<i32>(std::floor(init.scenic.cameraPos.x));
    const i32 sz = static_cast<i32>(std::floor(init.scenic.cameraPos.z));
    const i32 surfaceY = world_->sampleSurfaceHeight(sx, sz);
    worldSpawnPos_ = glm::vec3{
        init.scenic.cameraPos.x,
        static_cast<f32>(surfaceY + 1) + 0.05f,
        init.scenic.cameraPos.z,
    };
    worldSpawnYawDeg_ = init.scenic.yawDeg;

    if (config_.smokeTest || !config_.captureWikiDir.empty() || !config_.captureFishDir.empty() || !config_.captureBirdDir.empty() || !config_.captureSeasonsDir.empty() || !config_.captureWorldMapDir.empty()) {
        playerFlyMode_ = true;
        playerOnGround_ = false;
        playerPos_ = init.scenic.cameraPos - glm::vec3{0.0f, 1.62f, 0.0f};
    } else if (activeWorldMeta_.has_value() && activeWorldMeta_->hasSavedPlayer) {
        playerPos_ = activeWorldMeta_->playerPos;
        playerLookYawDeg_ = activeWorldMeta_->yawDeg;
        playerLookPitchDeg_ = activeWorldMeta_->pitchDeg;
        playerBodyYawDeg_ = playerLookYawDeg_;
        skyCycle_.setTimeOfDay01(activeWorldMeta_->timeOfDay01);
        seasonSystem_.restore(activeWorldMeta_->seasonDay, activeWorldMeta_->seasonYear);
        playerHealth_ = (activeWorldMeta_->health > 0.0f) ? activeWorldMeta_->health : 100.0f;
        playerHunger_ = activeWorldMeta_->hunger;
        hotbar_.slots = activeWorldMeta_->hotbar;
        survivalBackpack_ = activeWorldMeta_->backpack;
        hotbar_.selectedSlot = std::min<std::size_t>(activeWorldMeta_->selectedSlot, hotbar_.slots.size() - 1U);
        backHolster_ = resolveSmartBackHolsterSlots(hotbar_.slots, BackHolsterAssignment{});
        toolHolstered_ = false;
        equipAnimPhase_ = EquipAnimPhase::None;
        playerFlyMode_ = false;
        playerOnGround_ = false;
    } else {
        playerPos_ = worldSpawnPos_;
        playerFlyMode_ = false;
        playerOnGround_ = false;
        seasonSystem_.restore(3.84f, 1);
        playerHealth_ = 100.0f;
        playerHunger_ = 100.0f;
        // Survival starts completely empty-handed (user choice 1B!)
        hotbar_ = HotbarState{};
    backHolster_ = BackHolsterAssignment{};
    toolHolstered_ = false;
    equipAnimPhase_ = EquipAnimPhase::None;
    equipAnimTimerSec_ = 0.0f;
    equipVisualHeldItem_ = HotbarItem{};
    equipVisualHeldSlot_ = BackHolsterAssignment::kNone;
    equipVisualInHand_ = false;
    equipHandoffDone_ = false;
    equipDrawAfterHolster_ = false;
        survivalBackpack_ = {};
    }
    wasAirborne_ = false;
    fallStartY_ = playerPos_.y;

    // Restore persisted Campfires, Log Piles, Crops & Felled Trees from edits.dat
    for (const SavedCampfire& sc : init.loadedEdits.campfires) {
        campfires_.push_back(CampfireEntity{sc.blockPos, sc.worldPos, sc.yawRad, sc.lit, sc.fuel, sc.charAmount, 0.0f, 0.0f});
        if (sc.lit && sc.fuel > 0.02f) {
            thermoSystem_.addEmitter(HeatEmitter{sc.blockPos, 170.0f, 0.85f});
        }
    }
    for (const SavedLogPile& sl : init.loadedEdits.logPiles) {
        logPiles_.push_back(LogPileEntity{sl.blockPos, sl.basePos, sl.species, sl.count, sl.alongX});
    }
    for (const SavedCrop& cr : init.loadedEdits.crops) {
        cropSystem_.restoreCrop(cr.soilPos, cr.stage, cr.stageProgress);
    }
    for (const SavedTorch& st : init.loadedEdits.torches) {
        placedTorches_.push_back(PlacedTorchEntity{st.blockPos, st.worldPos, st.attachNormal, st.lit, 0.0f});
    }
    for (const SavedGroundItem& sg : init.loadedEdits.groundItems) {
        PlacedGroundItem restored{};
        restored.cellPos = sg.cellPos;
        restored.supportPos = sg.supportPos;
        restored.floorSupportPos = sg.floorSupportPos;
        restored.wallNormal = sg.wallNormal;
        restored.worldPos = sg.worldPos;
        restored.yawRad = sg.yawRad;
        restored.slotIndex = sg.slotIndex;
        restored.mode = static_cast<GroundPlacementMode>(std::min<u8>(sg.mode, 2U));
        restored.item = isResourceItem(sg.tool)
            ? HotbarItem::fromResource(sg.tool, sg.count)
            : HotbarItem::fromTool(sg.tool, sg.metal, 1U);
        restored.paintTipColor = sg.paintTipColor;
        groundStorage_.restoreItem(restored);
    }
    if (!init.loadedEdits.floraRecords.empty()) {
        std::vector<FloraPlantRecord> imported;
        imported.reserve(init.loadedEdits.floraRecords.size());
        for (const SavedFloraRecord& fr : init.loadedEdits.floraRecords) {
            imported.push_back(FloraPlantRecord{
                fr.propKey,
                fr.lastHarvestTotalDays,
                fr.rainBonusAtHarvest,
                fr.hasHarvested,
                fr.uprooted,
            });
        }
        floraGrowth_.importRecords(imported);
    }
    for (const u64 tk : init.loadedEdits.felledTreeKeys) {
        felledTreeKeys_.insert(tk);
    }
    paintOverlay_.importSavedFaces(init.loadedEdits.paintFaces);
    uploadedPaintOverlayVersion_ = 0ULL;
    weatherSystem_.reset(static_cast<u32>(config_.world.terrain.seed));
    soilSystem_.setRainWetness01(0.0f);
    rainDrops_.clear();
    rainDropAccum_ = 0.0f;
    snowPadTickAccum_ = 0.0f;
    lastLocalPrecipKind_ = LocalPrecipKind::None;

    registry_.emplace<Transform>(cameraEntity_, Transform{
        playerEyePos(),
        playerLookYawDeg_,
        playerLookPitchDeg_,
    });
    const f32 camFar = std::max(1800.0f, graphicsSettings_.lodDistanceKm * 1000.0f + 1600.0f);
    registry_.emplace<Camera>(cameraEntity_, Camera{graphicsSettings_.fovDeg, 0.08f, camFar});
    if (world_) {
        world_->setHorizontalRadius(graphicsSettings_.renderDistanceChunks);
    }
    syncCameraToPlayer();
}

void App::openOptionsMenu(GameState returnState) {
    optionsReturnState_ = returnState;
    optionsDragSlider_ = -1;
    gameState_ = GameState::Options;
    mouseCaptured_ = false;
    SDL_SetWindowRelativeMouseMode(window_.get(), false);
}

void App::applyGraphicsSettings(bool saveToDisk) {
    sanitizeGraphicsSettings(graphicsSettings_);

    // 1. Live ChunkWorld near render distance (no world reload required!)
    config_.world.horizontalRadius = graphicsSettings_.renderDistanceChunks;
    if (world_) {
        world_->setHorizontalRadius(graphicsSettings_.renderDistanceChunks);
    }

    // 2. Live Renderer quality settings (dynamic shadow map resolution, grass fade, fog density, LOD trees)
    if (renderer_) {
        renderer_->applyGraphicsSettings(graphicsSettings_);
    }

    // 3. Live Camera FOV & Far Clip Plane (stretches smoothly up to 12 km for 10 km Ultra LOD!)
    if (cameraEntity_ != entt::null && registry_.valid(cameraEntity_) && registry_.all_of<Camera>(cameraEntity_)) {
        auto& cam = registry_.get<Camera>(cameraEntity_);
        cam.fovDeg = graphicsSettings_.fovDeg;
        cam.farPlane = graphicsSettings_.lodEnabled
            ? std::max(2400.0f, graphicsSettings_.lodDistanceKm * 1000.0f + 1800.0f)
            : std::max(1400.0f, static_cast<f32>(graphicsSettings_.renderDistanceChunks + 10) * static_cast<f32>(kChunkSize));
    }

    // 4. Live Distant LOD cleanup when toggled OFF
    if (!graphicsSettings_.lodEnabled && lodWorld_) {
        std::vector<LodTileKey> unloadedLod;
        lodWorld_->clearAllTiles(unloadedLod);
        for (const auto& [key, ent] : lodEntities_) {
            (void)key;
            if (registry_.valid(ent)) {
                registry_.destroy(ent);
            }
        }
        lodEntities_.clear();
    }

    // 5. Live VSync (backend-agnostic via IRenderer)
    if (renderer_) {
        const i32 reqMode = (graphicsSettings_.vsync == VsyncMode::Off)
            ? 0
            : ((graphicsSettings_.vsync == VsyncMode::Adaptive) ? -1 : 1);
        vsyncMode_ = renderer_->setVsyncMode(reqMode);
    }

    // 6. Live Window Display Mode (Windowed / Borderless / Fullscreen)
    const bool headlessRun = config_.smokeTest || !config_.captureWikiDir.empty() || !config_.captureFishDir.empty() ||
                             !config_.captureBirdDir.empty() || !config_.captureSeasonsDir.empty() || !config_.captureWorldMapDir.empty();
    if (!headlessRun && window_.get() != nullptr) {
        if (graphicsSettings_.displayMode == WindowDisplayMode::Windowed) {
            SDL_SetWindowFullscreen(window_.get(), false);
            SDL_SetWindowBordered(window_.get(), true);
        } else if (graphicsSettings_.displayMode == WindowDisplayMode::Borderless) {
            SDL_SetWindowFullscreenMode(window_.get(), nullptr); // Desktop-resolution borderless fullscreen
            SDL_SetWindowFullscreen(window_.get(), true);
        } else {
            const SDL_DisplayID disp = SDL_GetDisplayForWindow(window_.get());
            const SDL_DisplayMode* mode = (disp != 0U) ? SDL_GetDesktopDisplayMode(disp) : nullptr;
            SDL_SetWindowFullscreenMode(window_.get(), mode);
            SDL_SetWindowFullscreen(window_.get(), true);
        }
    }

    if (saveToDisk) {
        (void)saveGraphicsSettings(settingsFilePath_, graphicsSettings_);
    }
}

void App::updateOptionsSliderAt(i32 sliderId, f32 mx, const OptionsMenuLayout& L, bool saveToDisk) {
    auto trackFrac = [&](const UiRect& r) noexcept -> f32 {
        return std::clamp((mx - r.x) / std::max(1.0f, r.w), 0.0f, 1.0f);
    };
    bool changed = false;
    if (sliderId == 0) {
        const i32 v = 8 + static_cast<i32>(std::lround(trackFrac(L.renderDistTrack) * 16.0f));
        if (v != graphicsSettings_.renderDistanceChunks) {
            graphicsSettings_.renderDistanceChunks = v;
            changed = true;
        }
    } else if (sliderId == 1 && graphicsSettings_.lodEnabled) {
        const f32 v = std::round((1.5f + trackFrac(L.lodHorizonTrack) * 8.5f) * 2.0f) * 0.5f;
        if (std::abs(v - graphicsSettings_.lodDistanceKm) > 0.05f) {
            graphicsSettings_.lodDistanceKm = v;
            changed = true;
        }
    } else if (sliderId == 2) {
        const f32 v = std::round((80.0f + trackFrac(L.grassDistTrack) * 360.0f) / 10.0f) * 10.0f;
        if (std::abs(v - graphicsSettings_.grassDistanceM) > 1.0f) {
            graphicsSettings_.grassDistanceM = v;
            changed = true;
        }
    } else if (sliderId == 3) {
        const f32 v = std::round(55.0f + trackFrac(L.fovTrack) * 50.0f);
        if (std::abs(v - graphicsSettings_.fovDeg) > 0.25f) {
            graphicsSettings_.fovDeg = v;
            changed = true;
        }
    }
    if (changed || saveToDisk) {
        applyGraphicsSettings(saveToDisk);
    }
}

void App::beginWorldLoad(bool flatLand, bool schematicMode) {
    unloadWorld();
    activeGameMode_ = GameMode::Creative;
    isFlatLandWorld_ = flatLand;
    schematicMode_ = schematicMode;
    gameState_ = GameState::LoadingWorld;
    mouseCaptured_ = false;
    SDL_SetWindowRelativeMouseMode(window_.get(), false);
    loadingProgress_ = 0.04f;
    loadingElapsedSec_ = 0.0f;
    loadingStreamElapsedSec_ = 0.0f;
    loadingWarmupFrames_ = 0;
    loadingTitle_ = schematicMode ? "SCHEMATIC EDITOR" : "GENERATING WORLD";
    loadingSubtitle_ = schematicMode
        ? "CREATIVE  |  SCHEMATIC BUILD PAD"
        : (flatLand
            ? ("CREATIVE  |  FLATLAND  |  SEED " + std::to_string(config_.world.terrain.seed))
            : ("CREATIVE  |  NORMAL  |  SEED " + std::to_string(config_.world.terrain.seed)));
    loadingStage_ = schematicMode
        ? "INITIALIZING SCHEMATIC BUILD PAD..."
        : (flatLand ? "INITIALIZING FLATLAND GENERATOR..." : "BUILDING NOISE & RIVER HYDROLOGY...");
    loadingDetail_ = flatLand
        ? "PREPARING FLAT TERRAIN CHUNK WORKER POOL"
        : "SIMULATING CONTINENTS, CLIMATE LAYERS & WATERSHEDS";
    loadingStepIndex_ = 0;

    auto setAsyncStatus = [this](std::string stage, std::string detail, i32 stepIdx, f32 minProg) {
        std::scoped_lock lock(worldInitMutex_);
        asyncLoadingStage_ = std::move(stage);
        asyncLoadingDetail_ = std::move(detail);
        asyncLoadingStepIndex_ = stepIdx;
        asyncLoadingMinProgress_ = minProg;
    };
    setAsyncStatus(loadingStage_, loadingDetail_, 0, 0.04f);

    ChunkWorldConfig worldCfg = config_.world;
    worldCfg.terrain.flatLand = flatLand;
    worldInitThread_ = std::jthread([this, worldCfg, schematicMode, setAsyncStatus](std::stop_token) {
        PendingWorldInit init{};
        setAsyncStatus(
            schematicMode ? "INITIALIZING SCHEMATIC PAD..." : "SIMULATING TERRAIN & HYDROLOGY...",
            worldCfg.terrain.flatLand
                ? "ALLOCATING FLATLAND CHUNK WORKERS"
                : ("SEED " + std::to_string(worldCfg.terrain.seed) + " - CONTINENTS, BIOMES & RIVERS"),
            0,
            0.08f);
        init.world = std::make_unique<ChunkWorld>(worldCfg);
        if (!worldCfg.terrain.flatLand) {
            init.world->terrainGenerator().prewarmSpawnContinent(
                [&setAsyncStatus](const char* stage, const char* detail, f32 p) {
                    setAsyncStatus(
                        stage ? std::string(stage) : std::string("SIMULATING CONTINENT & EROSION..."),
                        detail ? std::string(detail) : std::string("ERODING MOUNTAIN RANGES & WATERSHEDS"),
                        0,
                        0.08f + std::clamp(p, 0.0f, 1.0f) * 0.14f);
                });
        }

        setAsyncStatus(
            "INITIALIZING DISTANT LOD TERRAIN...",
            "BINDING CONTINENT & HYDROLOGY CACHE TO LOD WORKERS",
            1,
            0.22f);
        init.lodWorld = std::make_unique<LodWorld>(
            worldCfg.terrain,
            4U,
            init.world->hydrology(),
            init.world->terrainGenerator().continentWorld());

        setAsyncStatus(
            "SCANNING FOR SCENIC SPAWN...",
            "EVALUATING COASTLINES, MEADOWS & FLAT GROUND",
            1,
            0.30f);
        init.scenic = init.world->findScenicSpawn();
        {
            const BiomeId spawnBiome = init.world->sampleBiomeAt(init.scenic.cameraPos.x, init.scenic.cameraPos.z);
            char spawnBuf[128]{};
            std::snprintf(
                spawnBuf,
                sizeof(spawnBuf),
                "SPAWN READY: %s (X %.0f, Z %.0f)",
                biomeName(spawnBiome),
                init.scenic.cameraPos.x,
                init.scenic.cameraPos.z);
            setAsyncStatus("FINALIZING WORLD STATE...", spawnBuf, 2, 0.36f);
        }
        init.ready = true;
        std::scoped_lock lock(worldInitMutex_);
        pendingWorld_ = std::move(init);
    });
}

void App::beginWorldLoadFromMeta(const WorldMetadata& meta) {
    unloadWorld();
    activeWorldMeta_ = meta;
    activeGameMode_ = meta.mode;
    isFlatLandWorld_ = meta.flatLand;
    schematicMode_ = false;
    gameState_ = GameState::LoadingWorld;
    mouseCaptured_ = false;
    SDL_SetWindowRelativeMouseMode(window_.get(), false);
    loadingProgress_ = 0.04f;
    loadingElapsedSec_ = 0.0f;
    loadingStreamElapsedSec_ = 0.0f;
    loadingWarmupFrames_ = 0;
    loadingTitle_ = meta.hasSavedPlayer ? "LOADING WORLD" : "GENERATING WORLD";
    loadingSubtitle_ = meta.name + "  |  " + gameModeName(meta.mode) + "  |  " +
                       (meta.flatLand ? "FLATLAND" : "NORMAL") + "  |  SEED " + std::to_string(meta.seed);
    loadingStage_ = meta.flatLand ? "INITIALIZING FLATLAND GENERATOR..." : "BUILDING NOISE & RIVER HYDROLOGY...";
    loadingDetail_ = meta.flatLand
        ? "PREPARING FLAT TERRAIN WORKER POOL"
        : "SIMULATING CONTINENTS, CLIMATE LAYERS & WATERSHEDS";
    loadingStepIndex_ = 0;

    auto setAsyncStatus = [this](std::string stage, std::string detail, i32 stepIdx, f32 minProg) {
        std::scoped_lock lock(worldInitMutex_);
        asyncLoadingStage_ = std::move(stage);
        asyncLoadingDetail_ = std::move(detail);
        asyncLoadingStepIndex_ = stepIdx;
        asyncLoadingMinProgress_ = minProg;
    };
    setAsyncStatus(loadingStage_, loadingDetail_, 0, 0.04f);

    ChunkWorldConfig worldCfg = config_.world;
    worldCfg.terrain.flatLand = meta.flatLand;
    worldCfg.terrain.seed = meta.seed;
    const std::filesystem::path dir = worldsDir_;
    const std::string worldId = meta.id;
    const bool hasSavedPlayer = meta.hasSavedPlayer;
    const glm::vec3 savedPlayerPos = meta.playerPos;
    worldInitThread_ = std::jthread([this, worldCfg, dir, worldId, hasSavedPlayer, savedPlayerPos, setAsyncStatus](std::stop_token) {
        PendingWorldInit init{};
        setAsyncStatus(
            worldCfg.terrain.flatLand ? "INITIALIZING FLATLAND GENERATOR..." : "SIMULATING TERRAIN & HYDROLOGY...",
            worldCfg.terrain.flatLand
                ? "ALLOCATING FLATLAND CHUNK WORKERS"
                : ("SEED " + std::to_string(worldCfg.terrain.seed) + " - CONTINENTS, BIOMES & RIVERS"),
            0,
            0.08f);
        init.world = std::make_unique<ChunkWorld>(worldCfg);
        if (!worldCfg.terrain.flatLand) {
            init.world->terrainGenerator().prewarmSpawnContinent(
                [&setAsyncStatus](const char* stage, const char* detail, f32 p) {
                    setAsyncStatus(
                        stage ? std::string(stage) : std::string("SIMULATING CONTINENT & EROSION..."),
                        detail ? std::string(detail) : std::string("ERODING MOUNTAIN RANGES & WATERSHEDS"),
                        0,
                        0.08f + std::clamp(p, 0.0f, 1.0f) * 0.11f);
                });
        }

        setAsyncStatus(
            "LOADING SAVED WORLD EDITS...",
            "READING EDITS.DAT (BLOCKS, CAMPFIRES, CROPS, TREES)",
            1,
            0.20f);
        init.loadedEdits = loadWorldEdits(dir, worldId);
        if (!init.loadedEdits.blocks.empty()) {
            init.world->loadBlockEdits(init.loadedEdits.blocks);
        }
        if (!init.loadedEdits.snowPads.empty()) {
            init.world->loadSnowPads(init.loadedEdits.snowPads);
        }
        {
            char editBuf[128]{};
            if (init.loadedEdits.blocks.empty() && init.loadedEdits.campfires.empty() &&
                init.loadedEdits.crops.empty() && init.loadedEdits.felledTreeKeys.empty()) {
                std::snprintf(editBuf, sizeof(editBuf), "FRESH WORLD - ZERO SAVED BLOCK DELTAS");
            } else {
                std::snprintf(
                    editBuf,
                    sizeof(editBuf),
                    "RESTORED %zu BLOCKS, %zu CAMPFIRES, %zu CROPS, %zu TREES",
                    init.loadedEdits.blocks.size(),
                    init.loadedEdits.campfires.size(),
                    init.loadedEdits.crops.size(),
                    init.loadedEdits.felledTreeKeys.size());
            }
            setAsyncStatus("INITIALIZING DISTANT LOD TERRAIN...", editBuf, 1, 0.28f);
        }
        init.lodWorld = std::make_unique<LodWorld>(
            worldCfg.terrain,
            4U,
            init.world->hydrology(),
            init.world->terrainGenerator().continentWorld());

        setAsyncStatus(
            hasSavedPlayer ? "RESTORING PLAYER LOCATION..." : "SCANNING FOR SCENIC SPAWN...",
            hasSavedPlayer ? "PREPARING CHUNK STREAMING AROUND SAVED POSITION" : "EVALUATING COASTLINES, MEADOWS & FLAT GROUND",
            1,
            0.33f);
        init.scenic = init.world->findScenicSpawn();
        {
            const f32 sx = hasSavedPlayer ? savedPlayerPos.x : init.scenic.cameraPos.x;
            const f32 sz = hasSavedPlayer ? savedPlayerPos.z : init.scenic.cameraPos.z;
            const BiomeId spawnBiome = init.world->sampleBiomeAt(sx, sz);
            char spawnBuf[128]{};
            std::snprintf(
                spawnBuf,
                sizeof(spawnBuf),
                "%s: %s (X %.0f, Z %.0f)",
                hasSavedPlayer ? "PLAYER POSITION" : "SPAWN FOUND",
                biomeName(spawnBiome),
                sx,
                sz);
            setAsyncStatus("STARTING CHUNK STREAMING...", spawnBuf, 2, 0.38f);
        }
        init.ready = true;
        std::scoped_lock lock(worldInitMutex_);
        pendingWorld_ = std::move(init);
    });
}

void App::applyImmediateChunkMeshes(const std::vector<CompletedChunkMesh>& meshes) {
    for (const auto& item : meshes) {
        if (item.mesh.empty()) {
            if (const auto it = chunkEntities_.find(item.coord); it != chunkEntities_.end()) {
                registry_.destroy(it->second);
                chunkEntities_.erase(it);
            }
            continue;
        }
        ChunkGpuMesh gpu = renderer_->uploadChunkMesh(item.mesh);
        if (const auto it = chunkEntities_.find(item.coord); it != chunkEntities_.end()) {
            registry_.replace<ChunkGpuMesh>(it->second, std::move(gpu));
        } else {
            const entt::entity e = registry_.create();
            registry_.emplace<ChunkTag>(e, ChunkTag{item.coord});
            registry_.emplace<ChunkGpuMesh>(e, std::move(gpu));
            chunkEntities_.emplace(item.coord, e);
        }
    }
}

std::optional<App::PlantHit> App::raycastPlant(
    const glm::vec3& origin,
    const glm::vec3& dir,
    f32 maxDistance) const noexcept {
    const f32 len = glm::length(dir);
    if (len < 1e-6f || maxDistance <= 0.0f) {
        return std::nullopt;
    }
    const glm::vec3 d = dir / len;

    auto rayBoxHit = [&](const glm::vec3& bMin, const glm::vec3& bMax, f32 bestT) noexcept -> f32 {
        f32 tMin = 0.0f;
        f32 tMax = bestT;
        for (int a = 0; a < 3; ++a) {
            if (std::abs(d[a]) < 1e-7f) {
                if (origin[a] < bMin[a] || origin[a] > bMax[a]) {
                    return -1.0f;
                }
            } else {
                const f32 invD = 1.0f / d[a];
                f32 t0 = (bMin[a] - origin[a]) * invD;
                f32 t1 = (bMax[a] - origin[a]) * invD;
                if (t0 > t1) {
                    std::swap(t0, t1);
                }
                tMin = std::max(tMin, t0);
                tMax = std::min(tMax, t1);
                if (tMin > tMax) {
                    return -1.0f;
                }
            }
        }
        return (tMin >= 0.0f && tMin <= bestT) ? tMin : -1.0f;
    };

    auto plantNameForLayer = [](i32 layer, bool isLily, u16 speciesId = 0xFFFFU) noexcept -> const char* {
        if (isLily) {
            switch (layer) {
                case LilyLayer::kLilyPad:           return "LILY PAD";
                case LilyLayer::kPinkLotus:         return "PINK LOTUS";
                case LilyLayer::kGiantVictoriaLily: return "GIANT VICTORIA LILY";
                case LilyLayer::kDuckweedMat:       return "DUCKWEED";
                case LilyLayer::kWaterHyacinth:     return "WATER HYACINTH";
                case LilyLayer::kWaterLettuce:      return "WATER LETTUCE";
                case LilyLayer::kRedAzolla:         return "RED AZOLLA";
                case LilyLayer::kFloatingSargassum: return "FLOATING SARGASSUM";
                default:                            return "LILY PAD";
            }
        }
        if (speciesId != 0xFFFFU) {
            if (const FloraSpeciesDef* def = findTerrestrialFlora(speciesId); def != nullptr) {
                return def->nameEn;
            }
        }
        if (layer >= PlantLayer::kTerrestrialStart && layer < static_cast<i32>(PlantLayer::kCount)) {
            for (const FloraSpeciesDef& def : allTerrestrialFlora()) {
                if (def.tier == FloraTier::Tier1Card && def.visualSlot == layer) {
                    return def.nameEn;
                }
            }
            return "WILD FLORA";
        }
        switch (layer) {
            case PlantLayer::kShortGrass0:
            case PlantLayer::kShortGrass1:        return "SHORT GRASS";
            case PlantLayer::kTallGrass0:
            case PlantLayer::kTallGrass1:         return "TALL GRASS";
            case PlantLayer::kCattail:            return "CATTAIL";
            case PlantLayer::kRiverReeds:         return "REEDS";
            case PlantLayer::kOceanSeagrass:      return "SEAGRASS";
            case PlantLayer::kWaterFern:          return "WATER FERN";
            case PlantLayer::kTapeGrass:          return "TAPE GRASS";
            case PlantLayer::kHornwort:           return "HORNWORT";
            case PlantLayer::kStaghornCoral:      return "STAGHORN CORAL";
            case PlantLayer::kElkhornCoral:       return "ELKHORN CORAL";
            case PlantLayer::kGorgonianSeaFan:    return "GORGONIAN SEA FAN";
            case PlantLayer::kFireCoral:          return "FIRE CORAL";
            case PlantLayer::kOrganPipeCoral:     return "ORGAN PIPE CORAL";
            case PlantLayer::kSeaAnemone:         return "SEA ANEMONE";
            case PlantLayer::kGiantKelpStalk:
            case PlantLayer::kGiantKelpCrown:     return "GIANT KELP";
            case PlantLayer::kSeaLettuce:         return "SEA LETTUCE";
            case PlantLayer::kRedSeaweed:         return "RED SEAWEED";
            case PlantLayer::kBladderwrack:       return "BLADDERWRACK";
            case PlantLayer::kBiolumSeaPen:       return "BIOLUMINESCENT SEA PEN";
            case PlantLayer::kAbyssalGlowAnemone: return "ABYSSAL GLOW ANEMONE";
            case PlantLayer::kElodea:             return "ELODEA WATERWEED";
            case PlantLayer::kAmazonSword:        return "AMAZON SWORD";
            case PlantLayer::kRedRotala:          return "RED ROTALA";
            case PlantLayer::kRiverWaterMoss:     return "RIVER WATER MOSS";
            case PlantLayer::kDeepPondweed:       return "DEEP PONDWEED";
            case PlantLayer::kPapyrusSedge:       return "PAPYRUS SEDGE";
            case PlantLayer::kWaterIris:          return "WATER IRIS";
            case PlantLayer::kArrowhead:          return "ARROWHEAD";
            case PlantLayer::kHorsetailRush:      return "HORSETAIL RUSH";
            default:                              return "WILD GRASS";
        }
    };

    const i32 baseCx = floorDiv(static_cast<i32>(std::floor(origin.x)), kChunkSize);
    const i32 baseCz = floorDiv(static_cast<i32>(std::floor(origin.z)), kChunkSize);

    std::optional<PlantHit> best;
    f32 bestT = maxDistance;

    for (i32 dz = -1; dz <= 1; ++dz) {
        for (i32 dx = -1; dx <= 1; ++dx) {
            const ColumnCoord col{baseCx + dx, baseCz + dz};
            const auto it = columnGrass_.find(col);
            if (it == columnGrass_.end() || !registry_.valid(it->second)) {
                continue;
            }
            const auto& gd = registry_.get<const ColumnGrassData>(it->second);

            for (std::size_t i = 0; i < gd.instances.size(); ++i) {
                const GrassInstanceData& inst = gd.instances[i];
                const glm::vec3 base{inst.posAndScale.x, inst.posAndScale.y, inst.posAndScale.z};
                const f32 halfW = std::clamp(0.34f * inst.posAndScale.w, 0.18f, 0.52f);
                const f32 h = std::max(0.25f, inst.heightYawVar.x);
                const glm::vec3 bMin{base.x - halfW, base.y, base.z - halfW};
                const glm::vec3 bMax{base.x + halfW, base.y + h, base.z + halfW};
                const f32 t = rayBoxHit(bMin, bMax, bestT);
                if (t >= 0.0f && t < bestT) {
                    bestT = t;
                    const i32 layer = static_cast<i32>(std::lround(inst.heightYawVar.z));
                    const u16 speciesId = (layer >= PlantLayer::kTerrestrialStart && inst.waterFlow.x >= 0.5f)
                        ? static_cast<u16>(std::lround(inst.waterFlow.x) - 1L)
                        : 0xFFFFU;
                    best = PlantHit{
                        col,
                        false,
                        i,
                        glm::ivec3{
                            static_cast<i32>(std::floor(base.x)),
                            static_cast<i32>(std::floor(base.y + 0.05f)),
                            static_cast<i32>(std::floor(base.z)),
                        },
                        bMin,
                        bMax,
                        t,
                        plantNameForLayer(layer, false, speciesId),
                        layer,
                        speciesId,
                        inst.heightYawVar.w,
                    };
                }
            }

            for (std::size_t i = 0; i < gd.lilyPads.size(); ++i) {
                const GrassInstanceData& inst = gd.lilyPads[i];
                const glm::vec3 base{inst.posAndScale.x, inst.posAndScale.y, inst.posAndScale.z};
                const f32 halfW = std::clamp(0.42f * inst.posAndScale.w, 0.22f, 0.72f);
                const glm::vec3 bMin{base.x - halfW, base.y - 0.04f, base.z - halfW};
                const glm::vec3 bMax{base.x + halfW, base.y + 0.08f, base.z + halfW};
                const f32 t = rayBoxHit(bMin, bMax, bestT);
                if (t >= 0.0f && t < bestT) {
                    bestT = t;
                    const i32 lLayer = static_cast<i32>(std::lround(inst.heightYawVar.z));
                    best = PlantHit{
                        col,
                        true,
                        i,
                        glm::ivec3{
                            static_cast<i32>(std::floor(base.x)),
                            static_cast<i32>(std::floor(base.y)),
                            static_cast<i32>(std::floor(base.z)),
                        },
                        bMin,
                        bMax,
                        t,
                        plantNameForLayer(lLayer, true),
                        lLayer,
                    };
                }
            }
        }
    }
    return best;
}

void App::removePlant(const PlantHit& hit) noexcept {
    const auto it = columnGrass_.find(hit.column);
    if (it == columnGrass_.end() || !registry_.valid(it->second)) {
        return;
    }
    auto& gd = registry_.get<ColumnGrassData>(it->second);
    auto& vec = hit.isLilyPad ? gd.lilyPads : gd.instances;
    if (hit.index < vec.size()) {
        vec[hit.index] = vec.back();
        vec.pop_back();
    }
}

void App::clearPlantsInCell(const glm::ivec3& blockPos, f32 minY, f32 maxY) noexcept {
    const ColumnCoord col{
        floorDiv(blockPos.x, kChunkSize),
        floorDiv(blockPos.z, kChunkSize),
    };
    const auto it = columnGrass_.find(col);
    if (it == columnGrass_.end() || !registry_.valid(it->second)) {
        return;
    }
    auto& gd = registry_.get<ColumnGrassData>(it->second);
    auto prune = [&](std::vector<GrassInstanceData>& vec) {
        std::erase_if(vec, [&](const GrassInstanceData& inst) noexcept {
            const i32 ix = static_cast<i32>(std::floor(inst.posAndScale.x));
            const i32 iz = static_cast<i32>(std::floor(inst.posAndScale.z));
            return ix == blockPos.x && iz == blockPos.z &&
                   inst.posAndScale.y >= minY && inst.posAndScale.y <= maxY;
        });
    };
    prune(gd.instances);
    prune(gd.lilyPads);
}

std::optional<App::CampfireHit> App::raycastCampfire(
    const glm::vec3& origin,
    const glm::vec3& dir,
    f32 maxDistance) const noexcept {
    const f32 len = glm::length(dir);
    if (len < 1e-6f || maxDistance <= 0.0f || campfires_.empty()) {
        return std::nullopt;
    }
    const glm::vec3 d = dir / len;

    std::optional<CampfireHit> best;
    f32 bestT = maxDistance;

    for (std::size_t i = 0; i < campfires_.size(); ++i) {
        const CampfireEntity& cf = campfires_[i];
        const glm::vec3 bMin = cf.worldPos + glm::vec3{-0.48f, 0.0f, -0.48f};
        const glm::vec3 bMax = cf.worldPos + glm::vec3{ 0.48f, 0.34f,  0.48f};

        f32 tMin = 0.0f;
        f32 tMax = bestT;
        bool ok = true;
        for (int a = 0; a < 3; ++a) {
            if (std::abs(d[a]) < 1e-7f) {
                if (origin[a] < bMin[a] || origin[a] > bMax[a]) {
                    ok = false;
                    break;
                }
            } else {
                const f32 invD = 1.0f / d[a];
                f32 t0 = (bMin[a] - origin[a]) * invD;
                f32 t1 = (bMax[a] - origin[a]) * invD;
                if (t0 > t1) std::swap(t0, t1);
                tMin = std::max(tMin, t0);
                tMax = std::min(tMax, t1);
                if (tMin > tMax) {
                    ok = false;
                    break;
                }
            }
        }
        if (ok && tMin >= 0.0f && tMin < bestT) {
            bestT = tMin;
            best = CampfireHit{i, cf.blockPos, bMin, bMax, tMin, cf.lit, cf.fuel};
        }
    }
    return best;
}

std::optional<App::PlacedTorchHit> App::raycastPlacedTorch(
    const glm::vec3& origin,
    const glm::vec3& dir,
    f32 maxDistance) const noexcept {
    const f32 len = glm::length(dir);
    if (len < 1e-6f || maxDistance <= 0.0f || placedTorches_.empty()) {
        return std::nullopt;
    }
    const glm::vec3 d = dir / len;
    f32 bestT = maxDistance;
    std::optional<PlacedTorchHit> best;
    for (std::size_t i = 0U; i < placedTorches_.size(); ++i) {
        const PlacedTorchEntity& pt = placedTorches_[i];
        const glm::vec3 bMin = pt.worldPos + glm::vec3{-0.22f, -0.02f, -0.22f};
        const glm::vec3 bMax = pt.worldPos + glm::vec3{ 0.22f,  0.72f,  0.22f};
        f32 tMin = 0.0f;
        f32 tMax = bestT;
        bool ok = true;
        for (int axis = 0; axis < 3; ++axis) {
            if (std::abs(d[axis]) < 1e-7f) {
                if (origin[axis] < bMin[axis] || origin[axis] > bMax[axis]) {
                    ok = false;
                    break;
                }
            } else {
                const f32 invD = 1.0f / d[axis];
                f32 t0 = (bMin[axis] - origin[axis]) * invD;
                f32 t1 = (bMax[axis] - origin[axis]) * invD;
                if (t0 > t1) std::swap(t0, t1);
                tMin = std::max(tMin, t0);
                tMax = std::min(tMax, t1);
                if (tMin > tMax) {
                    ok = false;
                    break;
                }
            }
        }
        if (ok && tMin >= 0.0f && tMin < bestT) {
            bestT = tMin;
            best = PlacedTorchHit{i, pt.blockPos, pt.worldPos, bMin, bMax, tMin, pt.lit};
        }
    }
    return best;
}

void App::updateFireStartSession(f32 dt, const WindSample& hudWind) {
    if (fireSession_.goal == FireSessionGoal::None || dt <= 0.0f || !world_) {
        return;
    }
    const HotbarItem held = activeHeldHotbarItem();
    const f32 dist = glm::length(playerEyePos() - fireSession_.targetWorldPos);
    bool validTool = false;
    switch (fireSession_.goal) {
    case FireSessionGoal::LightCampfireWithFirestarter:
        validTool = (held.isTool() && held.tool == ToolKind::Firestarter);
        break;
    case FireSessionGoal::LightCampfireWithFlintSteel:
        validTool = (held.isTool() && held.tool == ToolKind::FlintAndSteel);
        break;
    case FireSessionGoal::LightCampfireWithTorch:
        validTool = (held.isTool() && held.tool == ToolKind::TorchLit);
        break;
    case FireSessionGoal::LightTorchFromCampfire:
    case FireSessionGoal::LightTorchFromPlacedTorch:
        validTool = (held.isTool() && held.tool == ToolKind::TorchUnlit);
        break;
    case FireSessionGoal::LightPlacedTorchWithTool:
        validTool = (held.isTool() &&
            (held.tool == ToolKind::Firestarter || held.tool == ToolKind::FlintAndSteel || held.tool == ToolKind::TorchLit));
        break;
    default:
        break;
    }

    if (!rmbHeld_ || !mouseCaptured_ || !validTool || dist > 4.4f) {
        fireSession_ = FireStartSession{};
        return;
    }

    const f32 stepDt = std::min(dt, 0.05f);
    fireSession_.elapsedSec += stepDt;
    const f32 p = std::clamp(fireSession_.elapsedSec / std::max(0.1f, fireSession_.durationSec), 0.0f, 1.0f);

    auto rand01 = [&]() noexcept -> f32 {
        particleRng_ ^= (particleRng_ << 13U);
        particleRng_ ^= (particleRng_ >> 17U);
        particleRng_ ^= (particleRng_ << 5U);
        return static_cast<f32>(particleRng_ & 0x00FFFFFFU) / static_cast<f32>(0x01000000U);
    };

    // Progressive realistic fire-starting particle cues!
    fireSession_.particleAccum += stepDt;
    const f32 emitInterval = (fireSession_.animKind == FireActionKind::FlintStrike) ? 0.05f : 0.075f;
    while (fireSession_.particleAccum >= emitInterval) {
        fireSession_.particleAccum -= emitInterval;
        const glm::vec3 base = fireSession_.targetWorldPos + glm::vec3{0.0f, 0.24f, 0.0f};
        const glm::vec3 windDrift{hudWind.globalFlowDirXZ.x * 0.25f, 0.0f, hudWind.globalFlowDirXZ.y * 0.25f};
        if (fireSession_.animKind == FireActionKind::FirestarterSpin) {
            // Smoke starts light -> thickens; hot orange embers emerge above 48%!
            fireParticles_.push_back(FireParticle{
                FireParticle::Kind::Smoke,
                base + glm::vec3{(rand01() - 0.5f) * 0.14f, 0.04f, (rand01() - 0.5f) * 0.14f},
                glm::vec3{(rand01() - 0.5f) * 0.14f, 0.48f + 0.35f * p, (rand01() - 0.5f) * 0.14f} + windDrift,
                0.0f, 1.0f + 0.6f * rand01(),
                0.07f + 0.05f * p, 0.24f + 0.14f * p,
                rand01() * 6.2831853f,
            });
            if (p > 0.45f) {
                fireParticles_.push_back(FireParticle{
                    FireParticle::Kind::Ember,
                    base + glm::vec3{(rand01() - 0.5f) * 0.10f, 0.05f, (rand01() - 0.5f) * 0.10f},
                    glm::vec3{(rand01() - 0.5f) * 0.45f, 0.65f + 0.55f * rand01(), (rand01() - 0.5f) * 0.45f},
                    0.0f, 0.45f + 0.35f * rand01(),
                    0.04f, 0.015f,
                    rand01() * 6.2831853f,
                });
            }
        } else if (fireSession_.animKind == FireActionKind::FlintStrike) {
            // Crisp golden-orange sparks spraying off flint & steel!
            for (int k = 0; k < 2; ++k) {
                fireParticles_.push_back(FireParticle{
                    FireParticle::Kind::Ember,
                    base + glm::vec3{(rand01() - 0.5f) * 0.12f, 0.06f, (rand01() - 0.5f) * 0.12f},
                    glm::vec3{(rand01() - 0.5f) * 1.6f, 0.7f + 1.1f * rand01(), (rand01() - 0.5f) * 1.6f},
                    0.0f, 0.35f + 0.25f * rand01(),
                    0.045f, 0.015f,
                    rand01() * 6.2831853f,
                });
            }
        } else {
            // TorchDip: rising sparks + warming flame wisps while holding torch in fire for 1.5s!
            fireParticles_.push_back(FireParticle{
                (p > 0.45f) ? FireParticle::Kind::Flame : FireParticle::Kind::Ember,
                base + glm::vec3{(rand01() - 0.5f) * 0.14f, 0.10f, (rand01() - 0.5f) * 0.14f},
                glm::vec3{(rand01() - 0.5f) * 0.28f, 0.75f + 0.45f * rand01(), (rand01() - 0.5f) * 0.28f} + windDrift,
                0.0f, 0.38f + 0.24f * rand01(),
                0.055f + 0.05f * p, 0.02f,
                rand01() * 6.2831853f,
            });
        }
    }

    if (p < 1.0f) {
        return;
    }

    // Complete ignition / fire propagation cleanly!
    const FireSessionGoal doneGoal = fireSession_.goal;
    const glm::ivec3 tgtPos = fireSession_.targetBlockPos;
    const glm::vec3 tgtWp = fireSession_.targetWorldPos;
    fireSession_ = FireStartSession{};
    rmbHeld_ = false;

    auto igniteCampfireAt = [&](const glm::ivec3& bp) {
        for (CampfireEntity& cf : campfires_) {
            if (cf.blockPos == bp && cf.fuel > 0.04f) {
                cf.lit = true;
                thermoSystem_.addEmitter(HeatEmitter{cf.blockPos, 170.0f, 0.85f});
                combatFlashes_.push_back(CombatFlashBurst{
                    cf.worldPos + glm::vec3{0.0f, 0.35f, 0.0f},
                    glm::vec3{1.0f, 0.68f, 0.22f}, 0.0f, 0.30f, 0.95f});
                showToast("CAMPFIRE LIT!", 2.2f);
                return;
            }
        }
    };

    auto lightActiveUnlitTorch = [&]() {
        HotbarItem& slot = hotbar_.slots[std::min(hotbar_.selectedSlot, hotbar_.slots.size() - 1U)];
        if (!slot.isTool() || slot.tool != ToolKind::TorchUnlit) {
            return;
        }
        const HotbarItem litTorch = HotbarItem::fromTool(ToolKind::TorchLit, MetalType::Flint, 1U);
        if (activeGameMode_ != GameMode::Survival || slot.count <= 1U) {
            slot = litTorch;
        } else {
            --slot.count;
            // Place newly lit torch into first free hotbar slot (and select it!) or backpack
            bool placed = false;
            for (std::size_t s = 0U; s < hotbar_.slots.size(); ++s) {
                if (hotbar_.slots[s].isEmpty()) {
                    hotbar_.slots[s] = litTorch;
                    hotbar_.selectedSlot = s;
                    placed = true;
                    break;
                }
            }
            if (!placed) {
                if (!addItemToHotbar(litTorch)) {
                    // Fallback: swap into current slot and stash remaining unlit torches in backpack
                    HotbarItem rest = slot;
                    slot = litTorch;
                    (void)addItemToHotbar(rest);
                }
            }
        }
        combatFlashes_.push_back(CombatFlashBurst{
            tgtWp + glm::vec3{0.0f, 0.35f, 0.0f},
            glm::vec3{1.0f, 0.72f, 0.26f}, 0.0f, 0.26f, 0.80f});
        showToast("TORCH LIT! (RMB ON GROUND/WALL TO PLACE)", 2.6f);
    };

    if (doneGoal == FireSessionGoal::LightCampfireWithFirestarter ||
        doneGoal == FireSessionGoal::LightCampfireWithFlintSteel ||
        doneGoal == FireSessionGoal::LightCampfireWithTorch) {
        igniteCampfireAt(tgtPos);
    } else if (doneGoal == FireSessionGoal::LightTorchFromCampfire ||
               doneGoal == FireSessionGoal::LightTorchFromPlacedTorch) {
        lightActiveUnlitTorch();
    } else if (doneGoal == FireSessionGoal::LightPlacedTorchWithTool) {
        for (PlacedTorchEntity& pt : placedTorches_) {
            if (pt.blockPos == tgtPos) {
                pt.lit = true;
                combatFlashes_.push_back(CombatFlashBurst{
                    pt.worldPos + glm::vec3{0.0f, 0.55f, 0.0f},
                    glm::vec3{1.0f, 0.72f, 0.24f}, 0.0f, 0.26f, 0.80f});
                showToast("TORCH LIT!", 2.0f);
                break;
            }
        }
    }
}

std::optional<App::LogPileHit> App::raycastLogPile(
    const glm::vec3& origin,
    const glm::vec3& dir,
    f32 maxDistance) const noexcept {
    const f32 len = glm::length(dir);
    if (len < 1e-6f || maxDistance <= 0.0f || logPiles_.empty()) {
        return std::nullopt;
    }
    const glm::vec3 d = dir / len;

    std::optional<LogPileHit> best;
    f32 bestT = maxDistance;

    for (std::size_t i = 0; i < logPiles_.size(); ++i) {
        const LogPileEntity& lp = logPiles_[i];
        const i32 rows = (static_cast<i32>(lp.count) + 3) / 4;
        const f32 h = std::clamp(static_cast<f32>(rows) * 0.24f, 0.24f, 1.0f);
        const glm::vec3 bMin = lp.basePos + glm::vec3{-0.50f, 0.0f, -0.50f};
        const glm::vec3 bMax = lp.basePos + glm::vec3{ 0.50f, h,     0.50f};

        f32 tMin = 0.0f;
        f32 tMax = bestT;
        glm::ivec3 hitNormal{0, 1, 0};
        bool ok = true;
        for (int a = 0; a < 3; ++a) {
            if (std::abs(d[a]) < 1e-7f) {
                if (origin[a] < bMin[a] || origin[a] > bMax[a]) {
                    ok = false;
                    break;
                }
            } else {
                const f32 invD = 1.0f / d[a];
                f32 t0 = (bMin[a] - origin[a]) * invD;
                f32 t1 = (bMax[a] - origin[a]) * invD;
                i32 nSign = -1;
                if (t0 > t1) {
                    std::swap(t0, t1);
                    nSign = 1;
                }
                if (t0 > tMin) {
                    tMin = t0;
                    hitNormal = glm::ivec3{0};
                    hitNormal[a] = nSign;
                }
                tMax = std::min(tMax, t1);
                if (tMin > tMax) {
                    ok = false;
                    break;
                }
            }
        }
        if (ok && tMin >= 0.0f && tMin < bestT) {
            bestT = tMin;
            best = LogPileHit{i, lp.blockPos, hitNormal, bMin, bMax, tMin, lp.species, lp.count};
        }
    }
    return best;
}

std::optional<App::GhostBlueprintHit> App::raycastGhostBlueprint(
    const glm::vec3& origin,
    const glm::vec3& dir,
    f32 maxDistance) const noexcept {
    const f32 len = glm::length(dir);
    if (len < 1e-6f || maxDistance <= 0.0f || ghostBlueprints_.empty()) {
        return std::nullopt;
    }
    const glm::vec3 d = dir / len;

    std::optional<GhostBlueprintHit> best;
    f32 bestT = maxDistance;
    for (std::size_t i = 0; i < ghostBlueprints_.size(); ++i) {
        const GhostBlueprintEntity& gb = ghostBlueprints_[i];
        const f32 halfW = 0.52f;
        const f32 h = (gb.kind == BlueprintKind::Campfire) ? 0.55f : 0.34f;
        const glm::vec3 bMin = gb.worldPos + glm::vec3{-halfW, 0.0f, -halfW};
        const glm::vec3 bMax = gb.worldPos + glm::vec3{ halfW, h,     halfW};

        f32 tMin = 0.0f;
        f32 tMax = bestT;
        bool ok = true;
        for (int a = 0; a < 3; ++a) {
            if (std::abs(d[a]) < 1e-7f) {
                if (origin[a] < bMin[a] || origin[a] > bMax[a]) {
                    ok = false;
                    break;
                }
            } else {
                const f32 invD = 1.0f / d[a];
                f32 t0 = (bMin[a] - origin[a]) * invD;
                f32 t1 = (bMax[a] - origin[a]) * invD;
                if (t0 > t1) std::swap(t0, t1);
                tMin = std::max(tMin, t0);
                tMax = std::min(tMax, t1);
                if (tMin > tMax) {
                    ok = false;
                    break;
                }
            }
        }
        if (ok && tMin >= 0.0f && tMin < bestT) {
            bestT = tMin;
            best = GhostBlueprintHit{i, gb.blockPos, bMin, bMax, tMin};
        }
    }
    return best;
}

void App::updateCampfireParticles(f32 dt, const WindSample& localWind) {
    if (dt <= 0.0f || !world_) {
        return;
    }
    auto nextRand01 = [&]() noexcept -> f32 {
        particleRng_ ^= particleRng_ << 13U;
        particleRng_ ^= particleRng_ >> 17U;
        particleRng_ ^= particleRng_ << 5U;
        return static_cast<f32>(particleRng_ & 0xFFFFFFU) / static_cast<f32>(0x1000000U);
    };
    auto randRange = [&](f32 lo, f32 hi) noexcept -> f32 {
        return lo + (hi - lo) * nextRand01();
    };

    const glm::vec2 flowDir = localWind.globalFlowDirXZ;
    const glm::vec2 upwindDir{-flowDir.x, -flowDir.y};
    const f32 openSpeed = std::min(localWind.globalSpeedMs, 14.0f);

    // Checks if a particle at `pos` is sheltered by an upwind wall (1..6m) or overhead roof (1..6m)
    auto particleWindAt = [&](const glm::vec3& pos) noexcept -> glm::vec3 {
        const i32 px = static_cast<i32>(std::floor(pos.x));
        const i32 py = static_cast<i32>(std::floor(pos.y));
        const i32 pz = static_cast<i32>(std::floor(pos.z));

        // Roof/ceiling check -> inside a room/cave: almost zero wind
        for (i32 dy = 1; dy <= 6; ++dy) {
            if (isSolidBlock(world_->getBlock(px, py + dy, pz))) {
                return glm::vec3{0.0f};
            }
        }
        // Upwind wall check (1..6m) -> sheltered inside a walled pit/courtyard/behind a wall!
        for (i32 d = 1; d <= 6; ++d) {
            const i32 ux = static_cast<i32>(std::floor(pos.x + upwindDir.x * static_cast<f32>(d)));
            const i32 uz = static_cast<i32>(std::floor(pos.z + upwindDir.y * static_cast<f32>(d)));
            if (isSolidBlock(world_->getBlock(ux, py, uz)) ||
                isSolidBlock(world_->getBlock(ux, py + 1, uz))) {
                return glm::vec3{flowDir.x, 0.0f, flowDir.y} * (openSpeed * 0.06f);
            }
        }
        return glm::vec3{flowDir.x, 0.0f, flowDir.y} * openSpeed;
    };

    // Burn fuel, char logs black, auto-extinguish when empty, and spawn 3D flames/embers/smoke!
    constexpr f32 kBurnRatePerSec = 1.0f / 90.0f; // Full stack burns ~90s through Full -> Low -> Empty
    for (CampfireEntity& cf : campfires_) {
        if (!cf.lit) {
            continue;
        }
        cf.fuel = std::max(0.0f, cf.fuel - kBurnRatePerSec * dt);
        cf.charAmount = std::clamp(cf.charAmount + dt * 0.032f, 0.0f, 1.0f);
        if (cf.fuel <= 0.001f) {
            cf.fuel = 0.0f;
            cf.lit = false;
            thermoSystem_.removeEmitterAt(cf.blockPos);
            continue;
        }
        const f32 fuelIntensity = 0.45f + 0.55f * cf.fuel;
        const glm::vec3 cfWind = particleWindAt(cf.worldPos + glm::vec3{0.0f, 0.45f, 0.0f});

        cf.flameAccum += dt * (42.0f * fuelIntensity);
        while (cf.flameAccum >= 1.0f && fireParticles_.size() < 2048U) {
            cf.flameAccum -= 1.0f;
            const f32 ang = randRange(0.0f, 6.2831853f);
            const f32 rad = randRange(0.0f, 0.22f * fuelIntensity);
            const bool isEmber = (nextRand01() < 0.22f);
            if (isEmber) {
                fireParticles_.push_back(FireParticle{
                    FireParticle::Kind::Ember,
                    cf.worldPos + glm::vec3{std::cos(ang) * rad, randRange(0.16f, 0.32f), std::sin(ang) * rad},
                    glm::vec3{randRange(-0.22f, 0.22f), randRange(1.0f, 1.9f) * fuelIntensity, randRange(-0.22f, 0.22f)} + cfWind * 0.10f,
                    0.0f,
                    randRange(0.85f, 1.75f),
                    0.048f,
                    0.018f,
                    randRange(0.0f, 6.2831853f),
                });
            } else {
                fireParticles_.push_back(FireParticle{
                    FireParticle::Kind::Flame,
                    cf.worldPos + glm::vec3{std::cos(ang) * rad, randRange(0.14f, 0.26f), std::sin(ang) * rad},
                    glm::vec3{randRange(-0.12f, 0.12f), randRange(0.75f, 1.45f) * fuelIntensity, randRange(-0.12f, 0.12f)} + cfWind * 0.05f,
                    0.0f,
                    randRange(0.30f, 0.58f),
                    randRange(0.12f, 0.20f) * fuelIntensity,
                    0.032f,
                    randRange(0.0f, 6.2831853f),
                });
            }
        }

        cf.smokeAccum += dt * (7.5f * fuelIntensity);
        while (cf.smokeAccum >= 1.0f && fireParticles_.size() < 2048U) {
            cf.smokeAccum -= 1.0f;
            const f32 ang = randRange(0.0f, 6.2831853f);
            const f32 rad = randRange(0.0f, 0.14f);
            fireParticles_.push_back(FireParticle{
                FireParticle::Kind::Smoke,
                cf.worldPos + glm::vec3{std::cos(ang) * rad, randRange(0.55f, 0.72f), std::sin(ang) * rad},
                glm::vec3{randRange(-0.10f, 0.10f), randRange(0.85f, 1.25f), randRange(-0.10f, 0.10f)} + cfWind * 0.14f,
                0.0f,
                randRange(2.4f, 4.0f),
                0.16f,
                randRange(0.46f, 0.68f),
                randRange(0.0f, 6.2831853f),
            });
        }
    }

    auto isBlockedPos = [&](const glm::vec3& p) noexcept -> bool {
        const i32 ix = static_cast<i32>(std::floor(p.x));
        const i32 iy = static_cast<i32>(std::floor(p.y));
        const i32 iz = static_cast<i32>(std::floor(p.z));
        const f32 lx = p.x - static_cast<f32>(ix);
        const f32 lz = p.z - static_cast<f32>(iz);
        auto testCell = [&](i32 cy) noexcept -> bool {
            const BlockId b = world_->getBlock(ix, cy, iz);
            if (!isSolidBlock(b)) {
                return false;
            }
            const f32 ly = p.y - static_cast<f32>(cy);
            if (isRoof(b)) {
                const f32 yOff = blockYOffset(b);
                const CornerKind ck = resolveDirectionalCorner(
                    b,
                    world_->getBlock(ix, cy, iz - 1),
                    world_->getBlock(ix, cy, iz + 1),
                    world_->getBlock(ix - 1, cy, iz),
                    world_->getBlock(ix + 1, cy, iz));
                return ly >= yOff && ly <= yOff + roofSurfaceY(blockShape(b), ck, lx, lz);
            }
            if (isWall(b) || isPillar(b) || isStair(b)) {
                const BlockId bN = world_->getBlock(ix, cy, iz - 1);
                const BlockId bS = world_->getBlock(ix, cy, iz + 1);
                const BlockId bW = world_->getBlock(ix - 1, cy, iz);
                const BlockId bE = world_->getBlock(ix + 1, cy, iz);
                const BlockBoxList boxes = isWall(b)
                    ? resolveWallBoxes(b, bN, bS, bW, bE)
                    : (isPillar(b)
                        ? resolvePillarBoxes(b, bN, bS, bW, bE)
                        : resolveStairCollisionBoxes(b, resolveDirectionalCorner(b, bN, bS, bW, bE)));
                for (u8 i = 0U; i < boxes.count; ++i) {
                    const BlockLocalBounds& bb = boxes.boxes[i];
                    if (lx >= bb.minX && lx <= bb.maxX &&
                        ly >= bb.minY && ly <= bb.maxY &&
                        lz >= bb.minZ && lz <= bb.maxZ) {
                        return true;
                    }
                }
                return false;
            }
            const BlockLocalBounds bb = blockLocalBounds(b);
            return lx >= bb.minX && lx <= bb.maxX &&
                   ly >= bb.minY && ly <= bb.maxY &&
                   lz >= bb.minZ && lz <= bb.maxZ;
        };
        return testCell(iy) || (isHalfYShifted(world_->getBlock(ix, iy + 1, iz)) && testCell(iy + 1));
    };

    // Advance particles with per-particle wind sheltering + 3D voxel wall/ceiling collision!
    // Also spawn live flames & rising wisps from every lit Placed Torch & handheld Lit Torch!
    auto nextTorchRand = [&]() noexcept -> f32 {
        particleRng_ ^= (particleRng_ << 13U);
        particleRng_ ^= (particleRng_ >> 17U);
        particleRng_ ^= (particleRng_ << 5U);
        return static_cast<f32>(particleRng_ & 0x00FFFFFFU) / static_cast<f32>(0x01000000U);
    };
    for (PlacedTorchEntity& pt : placedTorches_) {
        if (!pt.lit) continue;
        pt.particleAccum += dt;
        const glm::vec3 tipPos = pt.worldPos + ((pt.attachNormal.y > 0)
            ? glm::vec3{0.0f, 0.68f, 0.0f}
            : glm::vec3{static_cast<f32>(pt.attachNormal.x) * 0.24f, 0.52f, static_cast<f32>(pt.attachNormal.z) * 0.24f});
        while (pt.particleAccum >= 0.09f) {
            pt.particleAccum -= 0.09f;
            fireParticles_.push_back(FireParticle{
                FireParticle::Kind::Flame,
                tipPos + glm::vec3{(nextTorchRand() - 0.5f) * 0.05f, 0.0f, (nextTorchRand() - 0.5f) * 0.05f},
                glm::vec3{(nextTorchRand() - 0.5f) * 0.14f, 0.55f + 0.28f * nextTorchRand(), (nextTorchRand() - 0.5f) * 0.14f},
                0.0f, 0.28f + 0.16f * nextTorchRand(),
                0.075f, 0.025f,
                nextTorchRand() * 6.2831853f,
            });
            if (nextTorchRand() < 0.35f) {
                fireParticles_.push_back(FireParticle{
                    FireParticle::Kind::Smoke,
                    tipPos + glm::vec3{0.0f, 0.06f, 0.0f},
                    glm::vec3{(nextTorchRand() - 0.5f) * 0.12f, 0.52f + 0.20f * nextTorchRand(), (nextTorchRand() - 0.5f) * 0.12f},
                    0.0f, 0.75f + 0.45f * nextTorchRand(),
                    0.06f, 0.18f,
                    nextTorchRand() * 6.2831853f,
                });
            }
        }
    }
    const HotbarItem heldNow = activeHeldHotbarItem();
    if (heldNow.isTool() && heldNow.tool == ToolKind::TorchLit && world_) {
        // Extinguish handheld Lit Torch immediately if the player enters water (macro OR dynamic canals)!
        const PlayerWaterSample pw = samplePlayerWaterState();
        const bool inWater = pw.inWater && (pw.submergeDepth > 0.95f || pw.eyesUnderwater);
        if (inWater) {
            HotbarItem& activeSlot = hotbar_.slots[std::min(hotbar_.selectedSlot, hotbar_.slots.size() - 1U)];
            if (activeSlot.isTool() && activeSlot.tool == ToolKind::TorchLit) {
                activeSlot = HotbarItem::fromTool(ToolKind::TorchUnlit, MetalType::Flint, 1U);
                for (int k = 0; k < 8; ++k) {
                    fireParticles_.push_back(FireParticle{
                        FireParticle::Kind::Smoke,
                        playerEyePos() + playerLookDir() * 0.45f,
                        glm::vec3{(nextTorchRand() - 0.5f) * 0.45f, 0.85f + 0.45f * nextTorchRand(), (nextTorchRand() - 0.5f) * 0.45f},
                        0.0f, 0.75f + 0.4f * nextTorchRand(),
                        0.09f, 0.26f,
                        nextTorchRand() * 6.2831853f,
                    });
                }
                showToast("TORCH EXTINGUISHED BY WATER", 2.4f);
            }
        } else {
            heldTorchParticleAccum_ += dt;
            const glm::vec3 lookD = playerLookDir();
            const f32 yawRad = glm::radians(playerLookYawDeg_);
            const glm::vec3 rightD{-std::sin(yawRad), 0.0f, std::cos(yawRad)};
            const glm::vec3 handFlamePos = (cameraMode_ == CameraMode::FirstPerson)
                ? (playerEyePos() + lookD * 0.62f + rightD * 0.30f - glm::vec3{0.0f, 0.04f, 0.0f})
                : (playerPos_ + glm::vec3{0.0f, 1.48f, 0.0f} + lookD * 0.46f + rightD * 0.32f);
            while (heldTorchParticleAccum_ >= 0.085f) {
                heldTorchParticleAccum_ -= 0.085f;
                fireParticles_.push_back(FireParticle{
                    FireParticle::Kind::Flame,
                    handFlamePos + glm::vec3{(nextTorchRand() - 0.5f) * 0.04f, 0.0f, (nextTorchRand() - 0.5f) * 0.04f},
                    playerVel_ * 0.25f + glm::vec3{(nextTorchRand() - 0.5f) * 0.14f, 0.55f + 0.25f * nextTorchRand(), (nextTorchRand() - 0.5f) * 0.14f},
                    0.0f, 0.22f + 0.14f * nextTorchRand(),
                    0.068f, 0.022f,
                    nextTorchRand() * 6.2831853f,
                });
            }
        }
    }

    for (FireParticle& p : fireParticles_) {
        p.age += dt;
        const glm::vec3 pWind = particleWindAt(p.pos);
        const f32 swirl = std::sin(p.age * 5.2f + p.phase) * 0.30f;
        const f32 swirlZ = std::cos(p.age * 4.4f + p.phase) * 0.30f;
        if (p.kind == FireParticle::Kind::Flame) {
            p.vel.x += (pWind.x * 0.15f + swirl * 0.22f - p.vel.x * 1.5f) * dt;
            p.vel.z += (pWind.z * 0.15f + swirlZ * 0.22f - p.vel.z * 1.5f) * dt;
            p.vel.y += 0.45f * dt;
        } else if (p.kind == FireParticle::Kind::Ember) {
            p.vel.x += (pWind.x * 0.34f + swirl - p.vel.x * 1.0f) * dt;
            p.vel.z += (pWind.z * 0.34f + swirlZ - p.vel.z * 1.0f) * dt;
            p.vel.y += (0.25f - p.vel.y * 0.45f) * dt;
        } else {
            // Smoke rises straight inside chimneys/walls, then bends downwind once clearing the top!
            p.vel.x += (pWind.x * 0.40f + swirl * 0.35f - p.vel.x * 1.1f) * dt;
            p.vel.z += (pWind.z * 0.40f + swirlZ * 0.35f - p.vel.z * 1.1f) * dt;
            p.vel.y += (0.95f - p.vel.y) * 0.65f * dt;
        }

        // Axis-separated 3D voxel collision so smoke/flames NEVER pass through solid walls or ceilings!
        const glm::vec3 tryX{p.pos.x + p.vel.x * dt, p.pos.y, p.pos.z};
        if (!isBlockedPos(tryX)) {
            p.pos.x = tryX.x;
        } else {
            p.vel.x *= -0.15f;
        }
        const glm::vec3 tryZ{p.pos.x, p.pos.y, p.pos.z + p.vel.z * dt};
        if (!isBlockedPos(tryZ)) {
            p.pos.z = tryZ.z;
        } else {
            p.vel.z *= -0.15f;
        }
        const glm::vec3 tryY{p.pos.x, p.pos.y + p.vel.y * dt, p.pos.z};
        if (!isBlockedPos(tryY)) {
            p.pos.y = tryY.y;
        } else {
            // Hit a ceiling: spread gently sideways under the roof instead of clipping through!
            p.vel.y = 0.0f;
            p.vel.x += swirl * 0.6f * dt;
            p.vel.z += swirlZ * 0.6f * dt;
        }
    }
    std::erase_if(fireParticles_, [](const FireParticle& p) noexcept { return p.age >= p.maxAge; });
}

void App::updateSeasonalParticles(
    f32 dt,
    const SeasonFrameState& season,
    const WindSample& localWind,
    BiomeId hudBiome,
    f32 weatherSnowRate) {
    if (dt <= 0.0f || !world_) {
        return;
    }
    auto nextRand01 = [&]() noexcept -> f32 {
        particleRng_ ^= (particleRng_ << 13U);
        particleRng_ ^= (particleRng_ >> 17U);
        particleRng_ ^= (particleRng_ << 5U);
        return static_cast<f32>(particleRng_ & 0x00FFFFFFU) / static_cast<f32>(0x01000000U);
    };

    const auto& cam = registry_.get<const Transform>(cameraEntity_);
    const glm::vec3 focus = cam.position;
    constexpr std::size_t kMaxSeasonalParticles = 640U;
    const f32 windSpd = std::max(localWind.localSpeedMs, 0.0f);
    const f32 strongWind01 = std::clamp((windSpd - 5.5f) / 9.5f, 0.0f, 1.0f);
    const glm::vec2 flowDir = (glm::length(localWind.globalFlowDirXZ) > 1e-4f)
        ? glm::normalize(localWind.globalFlowDirXZ)
        : glm::vec2{1.0f, 0.0f};
    const glm::vec2 flowPerp{-flowDir.y, flowDir.x};

    auto isDeciduousTree = [](TreeSpecies sp) noexcept -> bool {
        return sp == TreeSpecies::Oak || sp == TreeSpecies::Birch ||
               sp == TreeSpecies::Maple || sp == TreeSpecies::Sakura ||
               sp == TreeSpecies::Willow;
    };

    // 1. Spring Sakura Petals, Autumn Deciduous Leaves, AND Strong-Wind Blown Leaves (from real loaded tree canopies!)
    const bool wantSeasonalTrees = (season.petalSpawnRate > 0.04f || season.autumnLeafSpawnRate > 0.04f);
    const bool wantWindLeaves = (strongWind01 > 0.01f && !playerEyesUnderwater_);
    if ((wantSeasonalTrees || wantWindLeaves) && seasonalParticles_.size() < kMaxSeasonalParticles) {
        const auto treeView = registry_.view<const TreeEntity>();
        std::vector<const TreeEntity*> sakuraTrees;
        std::vector<const TreeEntity*> autumnTrees;
        std::vector<const TreeEntity*> windLeafTrees;
        sakuraTrees.reserve(32U);
        autumnTrees.reserve(64U);
        windLeafTrees.reserve(96U);
        for (const auto [ent, tc] : treeView.each()) {
            (void)ent;
            if (tc.foliage.empty() || tc.falling) {
                continue;
            }
            const glm::vec3 d = tc.basePos - focus;
            if (d.x * d.x + d.z * d.z > 48.0f * 48.0f) {
                continue;
            }
            const bool decid = isDeciduousTree(tc.species);
            if (season.petalSpawnRate > 0.04f && tc.species == TreeSpecies::Sakura) {
                sakuraTrees.push_back(&tc);
            }
            if (season.autumnLeafSpawnRate > 0.04f && decid) {
                autumnTrees.push_back(&tc);
            }
            if (wantWindLeaves && (!decid || season.leafDrop01 < 0.82f)) {
                windLeafTrees.push_back(&tc);
            }
        }

        const f32 windBoost = 1.0f + std::clamp(windSpd * 0.16f, 0.0f, 2.2f);
        if (!sakuraTrees.empty()) {
            const f32 rate = std::min(48.0f, static_cast<f32>(sakuraTrees.size()) * 6.5f) * season.petalSpawnRate * windBoost;
            seasonalParticleAccum_ += rate * dt;
            int spawned = 0;
            while (seasonalParticleAccum_ >= 1.0f && spawned < 10 && seasonalParticles_.size() < kMaxSeasonalParticles) {
                seasonalParticleAccum_ -= 1.0f;
                ++spawned;
                const TreeEntity* tc = sakuraTrees[static_cast<std::size_t>(nextRand01() * static_cast<f32>(sakuraTrees.size())) % sakuraTrees.size()];
                const FoliageInstanceData& cl = tc->foliage[static_cast<std::size_t>(nextRand01() * static_cast<f32>(tc->foliage.size())) % tc->foliage.size()];
                const glm::vec3 spawnPos = glm::vec3{cl.centerAndRadius.x, cl.centerAndRadius.y, cl.centerAndRadius.z} +
                    glm::vec3{(nextRand01() - 0.5f) * 1.4f, (nextRand01() - 0.5f) * 0.8f, (nextRand01() - 0.5f) * 1.4f};
                const f32 tintRoll = nextRand01();
                const glm::vec3 petalCol = (tintRoll < 0.45f)
                    ? glm::vec3{0.99f, 0.80f, 0.88f}
                    : ((tintRoll < 0.80f) ? glm::vec3{0.96f, 0.66f, 0.78f} : glm::vec3{1.0f, 0.92f, 0.95f});
                const f32 initSpd = std::clamp(windSpd * 0.35f, 0.9f, 5.4f);
                seasonalParticles_.push_back(SeasonalParticle{
                    SeasonalParticle::Kind::SakuraPetal,
                    spawnPos,
                    glm::vec3{flowDir.x * initSpd, -0.55f - nextRand01() * 0.35f, flowDir.y * initSpd},
                    petalCol,
                    0.0f,
                    5.5f + nextRand01() * 4.0f,
                    0.075f + nextRand01() * 0.045f,
                    nextRand01() * 6.2831853f,
                });
            }
        } else if (!autumnTrees.empty()) {
            const f32 rate = std::min(36.0f, static_cast<f32>(autumnTrees.size()) * 2.2f) * season.autumnLeafSpawnRate * windBoost;
            seasonalParticleAccum_ += rate * dt;
            int spawned = 0;
            while (seasonalParticleAccum_ >= 1.0f && spawned < 8 && seasonalParticles_.size() < kMaxSeasonalParticles) {
                seasonalParticleAccum_ -= 1.0f;
                ++spawned;
                const TreeEntity* tc = autumnTrees[static_cast<std::size_t>(nextRand01() * static_cast<f32>(autumnTrees.size())) % autumnTrees.size()];
                const FoliageInstanceData& cl = tc->foliage[static_cast<std::size_t>(nextRand01() * static_cast<f32>(tc->foliage.size())) % tc->foliage.size()];
                const glm::vec3 spawnPos = glm::vec3{cl.centerAndRadius.x, cl.centerAndRadius.y, cl.centerAndRadius.z} +
                    glm::vec3{(nextRand01() - 0.5f) * 1.4f, (nextRand01() - 0.5f) * 0.8f, (nextRand01() - 0.5f) * 1.4f};
                glm::vec3 leafCol{0.84f, 0.56f, 0.16f};
                if (tc->species == TreeSpecies::Maple) {
                    leafCol = (nextRand01() < 0.55f) ? glm::vec3{0.86f, 0.22f, 0.14f} : glm::vec3{0.92f, 0.46f, 0.14f};
                } else if (tc->species == TreeSpecies::Birch) {
                    leafCol = glm::vec3{0.94f, 0.78f, 0.20f};
                } else if (tc->species == TreeSpecies::Sakura) {
                    leafCol = glm::vec3{0.84f, 0.38f, 0.20f};
                } else {
                    leafCol = (nextRand01() < 0.5f) ? glm::vec3{0.76f, 0.48f, 0.18f} : glm::vec3{0.62f, 0.34f, 0.16f};
                }
                const f32 initSpd = std::clamp(windSpd * 0.35f, 0.8f, 5.4f);
                seasonalParticles_.push_back(SeasonalParticle{
                    SeasonalParticle::Kind::AutumnLeaf,
                    spawnPos,
                    glm::vec3{flowDir.x * initSpd, -0.70f - nextRand01() * 0.45f, flowDir.y * initSpd},
                    leafCol,
                    0.0f,
                    5.0f + nextRand01() * 3.5f,
                    0.085f + nextRand01() * 0.045f,
                    nextRand01() * 6.2831853f,
                });
            }
        }

        // Strong-Wind Torn Leaves: whenever wind blows briskly (>= 5.5 m/s), leaves tear loose from nearby tree
        // canopies in their true seasonal species colors and stream downwind in visible gusts!
        if (!windLeafTrees.empty()) {
            const f32 treeDensity = std::min(1.0f, static_cast<f32>(windLeafTrees.size()) / 12.0f);
            const f32 windLeafRate = (3.5f + 46.0f * strongWind01 * strongWind01) * treeDensity;
            windLeafAccum_ += windLeafRate * dt;
            int spawned = 0;
            while (windLeafAccum_ >= 1.0f && spawned < 12 && seasonalParticles_.size() < kMaxSeasonalParticles) {
                windLeafAccum_ -= 1.0f;
                ++spawned;
                const TreeEntity* tc = windLeafTrees[static_cast<std::size_t>(nextRand01() * static_cast<f32>(windLeafTrees.size())) % windLeafTrees.size()];
                const FoliageInstanceData& cl = tc->foliage[static_cast<std::size_t>(nextRand01() * static_cast<f32>(tc->foliage.size())) % tc->foliage.size()];
                const f32 rad = std::max(cl.centerAndRadius.w, 0.5f);
                const glm::vec3 spawnPos = glm::vec3{cl.centerAndRadius.x, cl.centerAndRadius.y, cl.centerAndRadius.z} +
                    glm::vec3{
                        flowDir.x * (rad * 0.65f) + (nextRand01() - 0.5f) * (rad * 1.4f),
                        (nextRand01() - 0.45f) * (rad * 1.1f),
                        flowDir.y * (rad * 0.65f) + (nextRand01() - 0.5f) * (rad * 1.4f)};

                glm::vec3 leafCol = tc->leafColor;
                const bool decid = isDeciduousTree(tc->species);
                if (tc->species == TreeSpecies::Sakura && season.sakuraBloom01 > 0.30f) {
                    const glm::vec3 pink = (nextRand01() < 0.5f) ? glm::vec3{0.98f, 0.76f, 0.85f} : glm::vec3{0.94f, 0.62f, 0.75f};
                    leafCol = glm::mix(leafCol, pink, std::clamp(season.sakuraBloom01, 0.0f, 1.0f));
                } else if (decid && season.autumnColor01 > 0.25f) {
                    glm::vec3 autCol{0.82f, 0.52f, 0.16f};
                    if (tc->species == TreeSpecies::Maple) {
                        autCol = (nextRand01() < 0.55f) ? glm::vec3{0.88f, 0.24f, 0.14f} : glm::vec3{0.94f, 0.48f, 0.14f};
                    } else if (tc->species == TreeSpecies::Birch) {
                        autCol = glm::vec3{0.94f, 0.78f, 0.22f};
                    } else if (tc->species == TreeSpecies::Sakura) {
                        autCol = glm::vec3{0.84f, 0.38f, 0.20f};
                    }
                    leafCol = glm::mix(leafCol, autCol, std::clamp(season.autumnColor01, 0.0f, 1.0f));
                } else if (decid && season.springW > 0.2f) {
                    leafCol = glm::mix(leafCol, leafCol * glm::vec3{1.06f, 1.15f, 0.92f} + glm::vec3{0.02f, 0.04f, 0.01f}, season.springW * 0.5f);
                }
                const f32 shadeVar = 0.86f + nextRand01() * 0.32f;
                leafCol = glm::clamp(leafCol * shadeVar, glm::vec3{0.05f}, glm::vec3{1.0f});

                const f32 launchSpd = std::clamp(windSpd * (0.40f + nextRand01() * 0.16f), 1.4f, 6.8f);
                const f32 crossKick = (nextRand01() - 0.5f) * (0.9f + strongWind01 * 1.1f);
                const f32 liftKick = -0.20f + nextRand01() * (0.45f + strongWind01 * 0.65f);
                seasonalParticles_.push_back(SeasonalParticle{
                    SeasonalParticle::Kind::WindLeaf,
                    spawnPos,
                    glm::vec3{
                        flowDir.x * launchSpd + flowPerp.x * crossKick,
                        liftKick,
                        flowDir.y * launchSpd + flowPerp.y * crossKick},
                    leafCol,
                    0.0f,
                    4.2f + nextRand01() * 3.8f,
                    0.085f + nextRand01() * 0.050f,
                    nextRand01() * 6.2831853f,
                });
            }
        }
    }
    windLeafAccum_ = std::min(windLeafAccum_, 6.0f);

    // 2. Winter & Dynamic Weather Snowflakes (temperature-gated, skipped in hot deserts & sheltered indoors!)
    const bool aridNoSnow = (hudBiome == BiomeId::Desert || hudBiome == BiomeId::Badlands);
    const f32 effectiveSnowRate = std::max(season.snowSpawnRate * (hudBiome == BiomeId::Savanna ? 0.0f : 1.0f), weatherSnowRate);
    if (effectiveSnowRate > 0.05f && !aridNoSnow && !playerEyesUnderwater_ &&
        seasonalParticles_.size() < kMaxSeasonalParticles) {
        seasonalParticleAccum_ += (52.0f + 95.0f * weatherSnowRate) * effectiveSnowRate * dt;
        int spawned = 0;
        while (seasonalParticleAccum_ >= 1.0f && spawned < 18 && seasonalParticles_.size() < kMaxSeasonalParticles) {
            seasonalParticleAccum_ -= 1.0f;
            ++spawned;
            const f32 ang = nextRand01() * 6.2831853f;
            const f32 rad = 1.2f + std::sqrt(nextRand01()) * 26.0f;
            const f32 sx = focus.x + std::cos(ang) * rad;
            const f32 sz = focus.z + std::sin(ang) * rad;
            const f32 sy = focus.y + 8.0f + nextRand01() * 14.0f;
            // Skip spawning inside caves/under solid roofs
            const i32 ix = static_cast<i32>(std::floor(sx));
            const i32 iy = static_cast<i32>(std::floor(sy));
            const i32 iz = static_cast<i32>(std::floor(sz));
            if (isSolidBlock(world_->getBlock(ix, iy, iz)) || !world_->isSkyExposed(ix, iy, iz)) {
                continue;
            }
            seasonalParticles_.push_back(SeasonalParticle{
                SeasonalParticle::Kind::Snowflake,
                glm::vec3{sx, sy, sz},
                glm::vec3{flowDir.x * (0.7f + 1.4f * weatherSnowRate), -1.35f - nextRand01() * 0.75f, flowDir.y * (0.7f + 1.4f * weatherSnowRate)},
                glm::vec3{0.94f, 0.96f, 1.0f},
                0.0f,
                6.5f + nextRand01() * 3.0f,
                0.055f + nextRand01() * 0.035f,
                nextRand01() * 6.2831853f,
            });
        }
    }
    seasonalParticleAccum_ = std::min(seasonalParticleAccum_, 8.0f);

    // 3. Advance all active seasonal & wind-blown leaf particles along live wind currents & settle cleanly on ground
    const f32 windAdvectSpd = std::clamp(windSpd * (0.32f + 0.20f * strongWind01), 0.35f, 7.8f);
    const glm::vec2 windXZ = flowDir * windAdvectSpd;
    for (SeasonalParticle& p : seasonalParticles_) {
        p.age += dt;
        if (p.kind == SeasonalParticle::Kind::RainSplash) {
            p.vel.y -= 9.5f * dt;
            p.pos += p.vel * dt;
            continue;
        }
        const bool isWindLeaf = (p.kind == SeasonalParticle::Kind::WindLeaf);
        const f32 freq = isWindLeaf ? (3.0f + strongWind01 * 1.4f) : 2.4f;
        const f32 t = p.age * freq + p.phase;
        const f32 flutterAmp = (p.kind == SeasonalParticle::Kind::Snowflake)
            ? 0.55f
            : (isWindLeaf ? (0.95f + strongWind01 * 0.95f) : (1.15f + strongWind01 * 0.45f));
        const f32 gustSurge = isWindLeaf
            ? (1.0f + strongWind01 * 0.38f * std::sin(p.age * 1.7f + p.phase * 0.7f))
            : 1.0f;
        const f32 crossSwirl = std::sin(t) * flutterAmp;
        const f32 alongFlutter = std::cos(t * 0.87f) * flutterAmp * 0.45f;
        const f32 targetVx = windXZ.x * gustSurge + flowDir.x * alongFlutter + flowPerp.x * crossSwirl;
        const f32 targetVz = windXZ.y * gustSurge + flowDir.y * alongFlutter + flowPerp.y * crossSwirl;

        f32 targetVy = -0.82f + std::sin(t * 1.2f) * 0.26f;
        if (p.kind == SeasonalParticle::Kind::Snowflake) {
            targetVy = -1.45f;
        } else if (p.kind == SeasonalParticle::Kind::SakuraPetal) {
            targetVy = -0.62f + std::sin(t * 1.4f) * 0.22f + strongWind01 * std::sin(t * 0.65f) * 0.35f;
        } else if (isWindLeaf) {
            // Wind-torn leaves ride horizontal air gusts with undulating updraft swoops before settling!
            targetVy = -0.68f + strongWind01 * (0.24f + std::sin(t * 0.55f + p.phase) * 0.62f) + std::sin(t * 1.35f) * 0.28f;
        } else {
            targetVy = -0.82f + std::sin(t * 1.2f) * 0.26f + strongWind01 * std::sin(t * 0.60f) * 0.38f;
        }

        const f32 horizResp = isWindLeaf ? 3.2f : 2.4f;
        p.vel.x += (targetVx - p.vel.x) * std::min(1.0f, dt * horizResp);
        p.vel.z += (targetVz - p.vel.z) * std::min(1.0f, dt * horizResp);
        p.vel.y += (targetVy - p.vel.y) * std::min(1.0f, dt * 2.8f);

        const glm::vec3 nextPos = p.pos + p.vel * dt;
        const i32 ix = static_cast<i32>(std::floor(nextPos.x));
        const i32 iy = static_cast<i32>(std::floor(nextPos.y));
        const i32 iz = static_cast<i32>(std::floor(nextPos.z));
        if (isSolidBlock(world_->getBlock(ix, iy, iz))) {
            // Settle gently on ground/roof for ~0.35s before fading out
            p.vel = glm::vec3{0.0f};
            p.age = std::max(p.age, p.maxAge - 0.35f);
        } else {
            p.pos = nextPos;
        }
    }
    std::erase_if(seasonalParticles_, [&](const SeasonalParticle& p) noexcept {
        const glm::vec3 d = p.pos - focus;
        return p.age >= p.maxAge || (d.x * d.x + d.z * d.z > 62.0f * 62.0f);
    });
}

void App::updateWeatherPrecipitationAndSnowPads(
    f32 dt,
    const WindSample& localWind,
    BiomeId hudBiome,
    f32 airTempC) {
    if (dt <= 0.0f || !world_ || !registry_.valid(cameraEntity_)) {
        return;
    }

    auto nextRand01 = [&]() noexcept -> f32 {
        snowPadRng_ += 0x9E3779B97F4A7C15ULL;
        u64 z = snowPadRng_;
        z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
        z ^= (z >> 31U);
        return static_cast<f32>(z & 0xFFFFFFU) / static_cast<f32>(0x1000000U);
    };

    const WeatherFrameState& ws = weatherSystem_.state();
    const LocalPrecipKind localKind = WeatherSystem::resolveLocalPrecip(hudBiome, airTempC, ws.precipIntensity01);
    lastLocalPrecipKind_ = localKind;

    // Sync live rain wetness into SoilSystem (open-sky soil wets dynamically; freezes/stops during snow)
    soilSystem_.setRainWetness01((localKind == LocalPrecipKind::Snow) ? 0.0f : ws.wetness01);

    const auto& cam = registry_.get<const Transform>(cameraEntity_);
    const glm::vec3 focus = cam.position;
    const glm::vec2 flowDir = (glm::length(localWind.globalFlowDirXZ) > 1e-4f)
        ? glm::normalize(localWind.globalFlowDirXZ)
        : glm::vec2{1.0f, 0.0f};
    const f32 windTilt = std::clamp(localWind.localSpeedMs * 0.28f, 0.3f, 6.2f);

    // 1. Slanted Wind-Driven Rain Streaks + Ground/Water Impact Splashes (strictly skipped under roofs & indoors!)
    constexpr std::size_t kMaxRainDrops = 560U;
    if ((localKind == LocalPrecipKind::Rain || localKind == LocalPrecipKind::Sleet) && !playerEyesUnderwater_) {
        const f32 rateMul = (localKind == LocalPrecipKind::Sleet) ? 0.65f : 1.0f;
        rainDropAccum_ += (240.0f + 460.0f * ws.precipIntensity01) * rateMul * dt;
        int spawned = 0;
        while (rainDropAccum_ >= 1.0f && spawned < 64 && rainDrops_.size() < kMaxRainDrops) {
            rainDropAccum_ -= 1.0f;
            ++spawned;
            const f32 ang = nextRand01() * 6.2831853f;
            const f32 rad = 0.8f + std::sqrt(nextRand01()) * 23.0f;
            const f32 rx = focus.x + std::cos(ang) * rad;
            const f32 rz = focus.z + std::sin(ang) * rad;
            const f32 ry = focus.y + 8.5f + nextRand01() * 11.5f;
            const i32 ix = static_cast<i32>(std::floor(rx));
            const i32 iy = static_cast<i32>(std::floor(ry));
            const i32 iz = static_cast<i32>(std::floor(rz));
            if (isSolidBlock(world_->getBlock(ix, iy, iz)) || !world_->isSkyExposed(ix, iy, iz)) {
                continue;
            }
            const f32 fallSpd = 18.5f + nextRand01() * 5.5f + ws.precipIntensity01 * 4.0f;
            rainDrops_.push_back(RainDropParticle{
                glm::vec3{rx, ry, rz},
                glm::vec3{flowDir.x * windTilt, -fallSpd, flowDir.y * windTilt},
                0.0f,
                1.35f + nextRand01() * 0.45f,
            });
        }
    }
    rainDropAccum_ = std::min(rainDropAccum_, 16.0f);

    for (RainDropParticle& rd : rainDrops_) {
        rd.age += dt;
        const glm::vec3 nextPos = rd.pos + rd.vel * dt;
        const i32 ix = static_cast<i32>(std::floor(nextPos.x));
        const i32 iy = static_cast<i32>(std::floor(nextPos.y));
        const i32 iz = static_cast<i32>(std::floor(nextPos.z));
        const BlockId hitBlk = world_->getBlock(ix, iy, iz);
        const WaterForceSample wSurf = world_->sampleWaterForce(nextPos.x, nextPos.z);
        const bool hitWater = wSurf.hasWater && nextPos.y <= wSurf.waterSurfaceY + 0.04f;
        if (isSolidBlock(hitBlk) || hitWater) {
            if (seasonalParticles_.size() < 620U && nextRand01() < 0.24f) {
                const f32 sy = hitWater
                    ? (wSurf.waterSurfaceY + 0.05f)
                    : (static_cast<f32>(iy) + blockLocalBounds(hitBlk).maxY +
                       static_cast<f32>(world_->getSnowLevel(ix, iy, iz)) * 0.10f + 0.04f);
                seasonalParticles_.push_back(SeasonalParticle{
                    SeasonalParticle::Kind::RainSplash,
                    glm::vec3{nextPos.x, sy, nextPos.z},
                    glm::vec3{(nextRand01() - 0.5f) * 1.1f, 1.3f + nextRand01() * 0.9f, (nextRand01() - 0.5f) * 1.1f},
                    glm::vec3{0.82f, 0.90f, 0.98f},
                    0.0f,
                    0.22f + nextRand01() * 0.10f,
                    0.042f,
                    0.0f,
                });
            }
            rd.age = rd.maxAge;
        } else {
            rd.pos = nextPos;
        }
    }
    std::erase_if(rainDrops_, [&](const RainDropParticle& rd) noexcept {
        const glm::vec3 d = rd.pos - focus;
        return rd.age >= rd.maxAge || (d.x * d.x + d.z * d.z > 34.0f * 34.0f);
    });

    // 2. Stochastic Shape-Conforming SnowPad Accumulation (10% -> 20% -> ... -> 100%) & Thermal Melting
    snowPadTickAccum_ += dt;
    if (snowPadTickAccum_ < 0.24f) {
        return;
    }
    snowPadTickAccum_ = 0.0f;

    const SeasonFrameState seasonSt = seasonSystem_.evaluate();
    const f32 tod01 = skyCycle_.settings().timePercent(skyCycle_.timeSec());
    const f32 sunElev = skyCycle_.evaluate(seasonSt, ws.shaderParams()).sunDir.y;

    std::vector<SavedSnowPad> snowUpdates;
    std::unordered_set<ChunkCoord, ChunkCoordHash> touchedChunks;
    constexpr std::size_t kMaxChunksPerTick = 4U;

    auto sampleColumnTempC = [&](i32 wx, i32 wy, i32 wz, BiomeId b, bool hasW) noexcept -> f32 {
        const glm::vec3 wp{static_cast<f32>(wx) + 0.5f, static_cast<f32>(wy) + 1.05f, static_cast<f32>(wz) + 0.5f};
        const f32 ambC = ThermoSystem::sampleAmbientTempC(
            wp, b, tod01, sunElev, static_cast<f32>(wy), hasW, seasonSt.tempOffsetC);
        return thermoSystem_.sampleGridTempC(wp, ambC);
    };

    auto nearHeatSource = [&](i32 wx, i32 wy, i32 wz) noexcept -> bool {
        const glm::vec3 p{static_cast<f32>(wx) + 0.5f, static_cast<f32>(wy) + 0.5f, static_cast<f32>(wz) + 0.5f};
        for (const CampfireEntity& cf : campfires_) {
            if (!cf.lit || cf.fuel <= 0.02f) continue;
            const glm::vec3 d = p - cf.worldPos;
            if (glm::dot(d, d) <= 6.2f * 6.2f) return true;
        }
        for (const PlacedTorchEntity& pt : placedTorches_) {
            if (!pt.lit) continue;
            const glm::vec3 d = p - pt.worldPos;
            if (glm::dot(d, d) <= 3.6f * 3.6f) return true;
        }
        return false;
    };

    auto tryQueueSnowUpdate = [&](i32 wx, i32 wy, i32 wz, u8 nextLvl) -> bool {
        const ChunkCoord cc{floorDiv(wx, kChunkSize), floorDiv(wy, kChunkSize), floorDiv(wz, kChunkSize)};
        if (!touchedChunks.contains(cc) && touchedChunks.size() >= kMaxChunksPerTick) {
            return false;
        }
        touchedChunks.insert(cc);
        snowUpdates.push_back(SavedSnowPad{wx, wy, wz, nextLvl});
        return true;
    };

    // 2A) Accumulate SnowPads in freezing precipitation (10 -> 20 -> ... -> 100%)
    if (ws.precipIntensity01 >= 0.14f) {
        const int samples = static_cast<int>(12.0f + 28.0f * ws.precipIntensity01);
        const i32 minY = static_cast<i32>(std::floor(playerPos_.y)) - 22;
        const i32 maxY = static_cast<i32>(std::floor(playerPos_.y)) + 36;
        for (int s = 0; s < samples; ++s) {
            const f32 ang = nextRand01() * 6.2831853f;
            const f32 rad = std::sqrt(nextRand01()) * 36.0f;
            const i32 wx = static_cast<i32>(std::floor(playerPos_.x + std::cos(ang) * rad));
            const i32 wz = static_cast<i32>(std::floor(playerPos_.z + std::sin(ang) * rad));
            const auto topYOpt = world_->findHighestSolidY(wx, wz, minY, maxY);
            if (!topYOpt.has_value()) continue;
            const i32 wy = *topYOpt;
            const BlockId blk = world_->getBlock(wx, wy, wz);
            if (!isSolidBlock(blk) || isLeafBlock(blk) || isScaffold(blk)) continue;

            const WaterForceSample wS = world_->sampleWaterForce(static_cast<f32>(wx) + 0.5f, static_cast<f32>(wz) + 0.5f);
            if (wS.hasWater && static_cast<f32>(wy) <= wS.waterSurfaceY) continue;
            if (!world_->isSkyExposed(wx, wy, wz)) continue;

            const BiomeId b = world_->sampleBiomeAt(static_cast<f32>(wx) + 0.5f, static_cast<f32>(wz) + 0.5f);
            if (b == BiomeId::Desert || b == BiomeId::Badlands) continue;
            const f32 colTempC = sampleColumnTempC(wx, wy, wz, b, wS.hasWater);
            if (colTempC > 0.8f || nearHeatSource(wx, wy, wz)) continue;

            const u8 curLvl = world_->getSnowLevel(wx, wy, wz);
            if (curLvl >= Chunk::kMaxSnowLevel) continue;
            if (!tryQueueSnowUpdate(wx, wy, wz, static_cast<u8>(curLvl + 1U))) {
                break;
            }
        }
    }

    // 2B) Natural Warm-Air Thaw + Active Campfire/Torch Snow Melting (+ Snowmelt Soil Hydration!)
    {
        const i32 minY = static_cast<i32>(std::floor(playerPos_.y)) - 18;
        const i32 maxY = static_cast<i32>(std::floor(playerPos_.y)) + 28;
        auto attemptMeltAt = [&](i32 wx, i32 wz, bool forceHeat) {
            const auto topYOpt = world_->findHighestSolidY(wx, wz, minY, maxY);
            if (!topYOpt.has_value()) return;
            const i32 wy = *topYOpt;
            const u8 curLvl = world_->getSnowLevel(wx, wy, wz);
            if (curLvl == 0U) return;
            const BlockId blk = world_->getBlock(wx, wy, wz);
            const BiomeId b = world_->sampleBiomeAt(static_cast<f32>(wx) + 0.5f, static_cast<f32>(wz) + 0.5f);
            const WaterForceSample wS = world_->sampleWaterForce(static_cast<f32>(wx) + 0.5f, static_cast<f32>(wz) + 0.5f);
            const f32 colTempC = sampleColumnTempC(wx, wy, wz, b, wS.hasWater);
            if (!forceHeat && colTempC < 2.2f && !nearHeatSource(wx, wy, wz)) return;

            if (tryQueueSnowUpdate(wx, wy, wz, static_cast<u8>(curLvl - 1U))) {
                // Melting snow soaks fresh moisture into underlying soil!
                if (isSoilBlock(blk)) {
                    const bool nearW = isSoilNearWater(wx, wy, wz);
                    (void)soilSystem_.applyAmendment(
                        glm::ivec3{wx, wy, wz}, blk, b, nearW, 0.0f, 0.0f, 0.0f, 0.0f, +8.0f);
                }
            }
        };

        // Focused warm-ring melt right around lit Campfires & Placed Torches
        for (const CampfireEntity& cf : campfires_) {
            if (!cf.lit || cf.fuel <= 0.02f) continue;
            for (int k = 0; k < 6; ++k) {
                const f32 ang = nextRand01() * 6.2831853f;
                const f32 rad = 0.5f + std::sqrt(nextRand01()) * 5.8f;
                attemptMeltAt(
                    static_cast<i32>(std::floor(cf.worldPos.x + std::cos(ang) * rad)),
                    static_cast<i32>(std::floor(cf.worldPos.z + std::sin(ang) * rad)),
                    true);
            }
        }
        for (const PlacedTorchEntity& pt : placedTorches_) {
            if (!pt.lit) continue;
            for (int k = 0; k < 2; ++k) {
                const f32 ang = nextRand01() * 6.2831853f;
                const f32 rad = 0.4f + nextRand01() * 3.0f;
                attemptMeltAt(
                    static_cast<i32>(std::floor(pt.worldPos.x + std::cos(ang) * rad)),
                    static_cast<i32>(std::floor(pt.worldPos.z + std::sin(ang) * rad)),
                    true);
            }
        }
        // Ambient warm-weather thaw around player
        if (airTempC >= 2.0f) {
            for (int s = 0; s < 24; ++s) {
                const f32 ang = nextRand01() * 6.2831853f;
                const f32 rad = std::sqrt(nextRand01()) * 36.0f;
                attemptMeltAt(
                    static_cast<i32>(std::floor(playerPos_.x + std::cos(ang) * rad)),
                    static_cast<i32>(std::floor(playerPos_.z + std::sin(ang) * rad)),
                    false);
            }
        }
    }

    if (!snowUpdates.empty()) {
        std::vector<CompletedChunkMesh> immediate;
        world_->applySnowPadBatch(snowUpdates, immediate, /*promoteFullBlockAt100=*/true);
        applyImmediateChunkMeshes(immediate);
    }
}

bool App::tryClearSnowPadAt(
    const glm::ivec3& blockPos,
    const glm::ivec3& faceNormal,
    bool withShovel) {
    if (!world_) {
        return false;
    }
    const u8 curLvl = world_->getSnowLevel(blockPos.x, blockPos.y, blockPos.z);
    if (curLvl == 0U) {
        return false;
    }
    const u8 nextLvl = withShovel ? 0U : ((curLvl > 3U) ? static_cast<u8>(curLvl - 3U) : 0U);
    std::vector<CompletedChunkMesh> immediate;
    if (!world_->setSnowLevel(blockPos.x, blockPos.y, blockPos.z, nextLvl, immediate, false)) {
        return false;
    }
    applyImmediateChunkMeshes(immediate);
    particleRng_ ^= (particleRng_ << 13U);
    particleRng_ ^= (particleRng_ >> 17U);
    particleRng_ ^= (particleRng_ << 5U);
    spawnVoronoiChipBurst(blockPos, faceNormal, BlockId::Snow, particleRng_, withShovel ? 8U : 4U, fractureShards_);
    soundSystem_.emitPulse(glm::vec3{blockPos} + glm::vec3{0.5f}, withShovel ? 9.5f : 6.0f, SoundCategory::ToolWork, false);
    return true;
}

void App::handleEvents() {
    SDL_Event ev{};
    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_EVENT_QUIT) {
            saveActiveWorld();
            running_ = false;
            continue;
        }

        // Front-end Menu & Loading Screen input handling (MainMenu, CharacterSelect, CharacterCreator, SinglePlayerWorlds, CreateWorld, MultiPlayer)
        if (gameState_ == GameState::MainMenu ||
            gameState_ == GameState::CharacterSelect ||
            gameState_ == GameState::CharacterCreator ||
            gameState_ == GameState::SinglePlayerWorlds ||
            gameState_ == GameState::CreateWorld ||
            gameState_ == GameState::MultiPlayer ||
            gameState_ == GameState::LoadingWorld) {
            if (ev.type == SDL_EVENT_MOUSE_MOTION) {
                const glm::vec2 fbPos = windowToFramebufferPos(ev.motion.x, ev.motion.y);
                if (draggingCharPreview_ &&
                    (gameState_ == GameState::CharacterSelect || gameState_ == GameState::CharacterCreator)) {
                    const f32 dx = fbPos.x - lastPreviewDragX_;
                    previewYawDeg_ = std::fmod(previewYawDeg_ + dx * 0.65f + 360.0f, 360.0f);
                    lastPreviewDragX_ = fbPos.x;
                }
                mouseFbX_ = fbPos.x;
                mouseFbY_ = fbPos.y;
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_UP && ev.button.button == SDL_BUTTON_LEFT) {
                draggingCharPreview_ = false;
            } else if (ev.type == SDL_EVENT_MOUSE_WHEEL && gameState_ == GameState::SinglePlayerWorlds) {
                const i32 maxScroll = std::max(
                    0,
                    static_cast<i32>(savedWorlds_.size()) - static_cast<i32>(SinglePlayerLayout::kMaxVisible));
                if (ev.wheel.y < 0.0f) {
                    worldListScroll_ = std::min(maxScroll, worldListScroll_ + 1);
                } else if (ev.wheel.y > 0.0f) {
                    worldListScroll_ = std::max(0, worldListScroll_ - 1);
                }
            } else if (ev.type == SDL_EVENT_MOUSE_WHEEL && gameState_ == GameState::CharacterSelect) {
                const i32 maxScroll = std::max(
                    0,
                    static_cast<i32>(characterRoster_.profiles.size()) - static_cast<i32>(CharacterSelectLayout::kMaxVisible));
                if (ev.wheel.y < 0.0f) {
                    characterListScroll_ = std::min(maxScroll, characterListScroll_ + 1);
                } else if (ev.wheel.y > 0.0f) {
                    characterListScroll_ = std::max(0, characterListScroll_ - 1);
                }
            } else if (ev.type == SDL_EVENT_TEXT_INPUT && gameState_ == GameState::CreateWorld) {
                std::string& dstStr = (createWorldFocusedField_ == 0) ? createWorldName_ : createWorldSeed_;
                const std::size_t maxLen = (createWorldFocusedField_ == 0) ? 28U : 24U;
                for (const char* p = ev.text.text; p != nullptr && *p != '\0'; ++p) {
                    const unsigned char uc = static_cast<unsigned char>(*p);
                    if (uc >= 32U && uc < 127U && *p != '=' && dstStr.size() < maxLen) {
                        dstStr.push_back(static_cast<char>(std::toupper(uc)));
                    }
                }
            } else if (ev.type == SDL_EVENT_TEXT_INPUT && gameState_ == GameState::CharacterCreator && creatorNameFocused_) {
                for (const char* p = ev.text.text; p != nullptr && *p != '\0'; ++p) {
                    const unsigned char uc = static_cast<unsigned char>(*p);
                    if (uc >= 32U && uc < 127U && *p != '"' && *p != '\\' && editingCharacter_.name.size() < 20U) {
                        editingCharacter_.name.push_back(static_cast<char>(std::toupper(uc)));
                    }
                }
            } else if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat) {
                if (ev.key.key == SDLK_ESCAPE) {
                    if (gameState_ == GameState::MainMenu) {
                        running_ = false;
                    } else if (gameState_ == GameState::CharacterCreator) {
                        SDL_StopTextInput(window_.get());
                        draggingCharPreview_ = false;
                        if (characterRoster_.profiles.empty()) {
                            gameState_ = GameState::MainMenu;
                        } else {
                            openCharacterSelectMenu(characterSelectForPlay_);
                        }
                    } else if (gameState_ == GameState::CharacterSelect) {
                        draggingCharPreview_ = false;
                        applyCharacterSkinToGpu(characterRoster_.activeProfile());
                        gameState_ = GameState::MainMenu;
                    } else if (gameState_ == GameState::SinglePlayerWorlds || gameState_ == GameState::MultiPlayer) {
                        SDL_StopTextInput(window_.get());
                        gameState_ = GameState::MainMenu;
                    } else if (gameState_ == GameState::CreateWorld) {
                        openSinglePlayerMenu();
                    }
                } else if (gameState_ == GameState::CharacterCreator && creatorNameFocused_) {
                    if (ev.key.key == SDLK_BACKSPACE && !editingCharacter_.name.empty()) {
                        editingCharacter_.name.pop_back();
                    } else if (ev.key.key == SDLK_RETURN || ev.key.key == SDLK_KP_ENTER) {
                        creatorNameFocused_ = false;
                    }
                } else if (gameState_ == GameState::CreateWorld) {
                    if (ev.key.key == SDLK_BACKSPACE) {
                        std::string& dstStr = (createWorldFocusedField_ == 0) ? createWorldName_ : createWorldSeed_;
                        if (!dstStr.empty()) {
                            dstStr.pop_back();
                        }
                    } else if (ev.key.key == SDLK_TAB) {
                        createWorldFocusedField_ = (createWorldFocusedField_ + 1) % 2;
                    } else if (ev.key.key == SDLK_RETURN || ev.key.key == SDLK_KP_ENTER) {
                        particleRng_ ^= (particleRng_ << 13U);
                        particleRng_ ^= (particleRng_ >> 17U);
                        particleRng_ ^= (particleRng_ << 5U);
                        const i32 fallbackSeed = static_cast<i32>(particleRng_ & 0x7FFFFFFFU);
                        const i32 seed = parseOrHashSeed(createWorldSeed_, fallbackSeed);
                        if (auto created = createWorldRecord(worldsDir_, createWorldName_, createWorldMode_, createWorldFlat_, seed);
                            created.has_value()) {
                            SDL_StopTextInput(window_.get());
                            beginWorldLoadFromMeta(*created);
                        }
                    }
                }
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN && ev.button.button == SDL_BUTTON_LEFT) {
                const glm::vec2 fbPos = windowToFramebufferPos(ev.button.x, ev.button.y);
                mouseFbX_ = fbPos.x;
                mouseFbY_ = fbPos.y;
                int fbW = 1;
                int fbH = 1;
                SDL_GetWindowSizeInPixels(window_.get(), &fbW, &fbH);

                if (gameState_ == GameState::MainMenu) {
                    const MainMenuLayout layout = computeMainMenuLayout(fbW, fbH);
                    if (layout.singlePlayerBtn.contains(mouseFbX_, mouseFbY_)) {
                        // Choice 1A: SINGLE PLAYER -> Character Select / Creator -> World Select!
                        openCharacterSelectMenu(true);
                    } else if (layout.charactersBtn.contains(mouseFbX_, mouseFbY_)) {
                        openCharacterSelectMenu(false);
                    } else if (layout.multiPlayerBtn.contains(mouseFbX_, mouseFbY_)) {
                        openMultiPlayerMenu();
                    } else if (layout.schematicBtn.contains(mouseFbX_, mouseFbY_)) {
                        beginWorldLoad(true, true);
                    } else if (layout.optionsBtn.contains(mouseFbX_, mouseFbY_)) {
                        openOptionsMenu(GameState::MainMenu);
                    } else if (layout.exitBtn.contains(mouseFbX_, mouseFbY_)) {
                        running_ = false;
                    }
                } else if (gameState_ == GameState::CharacterSelect) {
                    const CharacterSelectLayout layout = computeCharacterSelectLayout(fbW, fbH);
                    if (layout.previewBox.contains(mouseFbX_, mouseFbY_)) {
                        draggingCharPreview_ = true;
                        lastPreviewDragX_ = mouseFbX_;
                    } else if (layout.rotateLeftBtn.contains(mouseFbX_, mouseFbY_)) {
                        previewYawDeg_ = std::fmod(previewYawDeg_ - 35.0f + 360.0f, 360.0f);
                    } else if (layout.rotateRightBtn.contains(mouseFbX_, mouseFbY_)) {
                        previewYawDeg_ = std::fmod(previewYawDeg_ + 35.0f, 360.0f);
                    } else {
                        bool clickedRow = false;
                        for (std::size_t i = 0U; i < CharacterSelectLayout::kMaxVisible; ++i) {
                            const std::size_t cIdx = static_cast<std::size_t>(std::max(0, characterListScroll_)) + i;
                            if (cIdx < characterRoster_.profiles.size() && layout.rows[i].contains(mouseFbX_, mouseFbY_)) {
                                clickedRow = true;
                                confirmDeleteCharacter_ = false;
                                const i32 clickedIdx = static_cast<i32>(cIdx);
                                const bool isDoubleClick = (clickedIdx == lastCharRowClickIdx_) &&
                                                           ((elapsedSec_ - lastCharRowClickSec_) <= 0.38f);
                                selectedCharacterIndex_ = clickedIdx;
                                lastCharRowClickIdx_ = clickedIdx;
                                lastCharRowClickSec_ = elapsedSec_;
                                characterRoster_.activeId = characterRoster_.profiles[cIdx].id;
                                applyCharacterSkinToGpu(characterRoster_.profiles[cIdx]);
                                (void)saveCharacterRoster(charactersDir_, characterRoster_);
                                if (isDoubleClick) {
                                    if (characterSelectForPlay_) {
                                        openSinglePlayerMenu();
                                    } else {
                                        gameState_ = GameState::MainMenu;
                                    }
                                }
                                break;
                            }
                        }
                        if (!clickedRow) {
                            const bool hasSel = (selectedCharacterIndex_ >= 0 &&
                                                 static_cast<std::size_t>(selectedCharacterIndex_) < characterRoster_.profiles.size());
                            if (hasSel && layout.continueBtn.contains(mouseFbX_, mouseFbY_)) {
                                const std::size_t idx = static_cast<std::size_t>(selectedCharacterIndex_);
                                characterRoster_.activeId = characterRoster_.profiles[idx].id;
                                applyCharacterSkinToGpu(characterRoster_.profiles[idx]);
                                (void)saveCharacterRoster(charactersDir_, characterRoster_);
                                if (characterSelectForPlay_) {
                                    openSinglePlayerMenu();
                                } else {
                                    gameState_ = GameState::MainMenu;
                                }
                            } else if (layout.createBtn.contains(mouseFbX_, mouseFbY_)) {
                                openCharacterCreatorMenu(std::nullopt);
                            } else if (hasSel && layout.editBtn.contains(mouseFbX_, mouseFbY_)) {
                                openCharacterCreatorMenu(static_cast<std::size_t>(selectedCharacterIndex_));
                            } else if (hasSel && characterRoster_.profiles.size() > 1U && layout.deleteBtn.contains(mouseFbX_, mouseFbY_)) {
                                if (confirmDeleteCharacter_) {
                                    const std::size_t delIdx = static_cast<std::size_t>(selectedCharacterIndex_);
                                    characterRoster_.profiles.erase(
                                        characterRoster_.profiles.begin() + static_cast<std::ptrdiff_t>(delIdx));
                                    selectedCharacterIndex_ = std::clamp(
                                        selectedCharacterIndex_,
                                        0,
                                        static_cast<i32>(characterRoster_.profiles.size()) - 1);
                                    characterRoster_.activeId = characterRoster_.profiles[static_cast<std::size_t>(selectedCharacterIndex_)].id;
                                    (void)saveCharacterRoster(charactersDir_, characterRoster_);
                                    applyCharacterSkinToGpu(characterRoster_.activeProfile());
                                    confirmDeleteCharacter_ = false;
                                } else {
                                    confirmDeleteCharacter_ = true;
                                }
                            } else if (layout.backBtn.contains(mouseFbX_, mouseFbY_)) {
                                confirmDeleteCharacter_ = false;
                                applyCharacterSkinToGpu(characterRoster_.activeProfile());
                                gameState_ = GameState::MainMenu;
                            } else {
                                confirmDeleteCharacter_ = false;
                            }
                        }
                    }
                } else if (gameState_ == GameState::CharacterCreator) {
                    const CharacterCreatorLayout layout = computeCharacterCreatorLayout(fbW, fbH);
                    bool appearanceChanged = false;
                    creatorNameFocused_ = layout.nameBox.contains(mouseFbX_, mouseFbY_);

                    auto stepWrap = [](u8& val, i32 delta, u8 count) noexcept {
                        const i32 next = (static_cast<i32>(val) + delta + static_cast<i32>(count)) % static_cast<i32>(count);
                        val = static_cast<u8>(next);
                    };

                    if (layout.previewBox.contains(mouseFbX_, mouseFbY_)) {
                        draggingCharPreview_ = true;
                        lastPreviewDragX_ = mouseFbX_;
                    } else if (layout.rotateLeftBtn.contains(mouseFbX_, mouseFbY_)) {
                        previewYawDeg_ = std::fmod(previewYawDeg_ - 35.0f + 360.0f, 360.0f);
                    } else if (layout.rotateRightBtn.contains(mouseFbX_, mouseFbY_)) {
                        previewYawDeg_ = std::fmod(previewYawDeg_ + 35.0f, 360.0f);
                    } else if (layout.maleBtn.contains(mouseFbX_, mouseFbY_)) {
                        editingCharacter_.bodyType = BodyType::Male;
                        appearanceChanged = true;
                    } else if (layout.femaleBtn.contains(mouseFbX_, mouseFbY_)) {
                        editingCharacter_.bodyType = BodyType::Female;
                        appearanceChanged = true;
                    } else if (layout.randomizeBtn.contains(mouseFbX_, mouseFbY_)) {
                        particleRng_ ^= (particleRng_ << 13U);
                        particleRng_ ^= (particleRng_ >> 17U);
                        particleRng_ ^= (particleRng_ << 5U);
                        editingCharacter_ = randomizeCharacterProfile(editingCharacter_, static_cast<u64>(particleRng_) ^ static_cast<u64>(elapsedSec_ * 1000.0f));
                        appearanceChanged = true;
                    } else if (layout.eyePrevBtn.contains(mouseFbX_, mouseFbY_)) {
                        stepWrap(editingCharacter_.eyeStyleIdx, -1, kEyeStyleCount);
                        appearanceChanged = true;
                    } else if (layout.eyeNextBtn.contains(mouseFbX_, mouseFbY_)) {
                        stepWrap(editingCharacter_.eyeStyleIdx, 1, kEyeStyleCount);
                        appearanceChanged = true;
                    } else if (layout.hairPrevBtn.contains(mouseFbX_, mouseFbY_)) {
                        stepWrap(editingCharacter_.hairStyleIdx, -1, kHairStyleCount);
                        appearanceChanged = true;
                    } else if (layout.hairNextBtn.contains(mouseFbX_, mouseFbY_)) {
                        stepWrap(editingCharacter_.hairStyleIdx, 1, kHairStyleCount);
                        appearanceChanged = true;
                    } else if (layout.topPrevBtn.contains(mouseFbX_, mouseFbY_)) {
                        stepWrap(editingCharacter_.topStyleIdx, -1, kTopStyleCount);
                        appearanceChanged = true;
                    } else if (layout.topNextBtn.contains(mouseFbX_, mouseFbY_)) {
                        stepWrap(editingCharacter_.topStyleIdx, 1, kTopStyleCount);
                        appearanceChanged = true;
                    } else if (layout.bottomPrevBtn.contains(mouseFbX_, mouseFbY_)) {
                        stepWrap(editingCharacter_.bottomStyleIdx, -1, kBottomStyleCount);
                        appearanceChanged = true;
                    } else if (layout.bottomNextBtn.contains(mouseFbX_, mouseFbY_)) {
                        stepWrap(editingCharacter_.bottomStyleIdx, 1, kBottomStyleCount);
                        appearanceChanged = true;
                    } else if (layout.bootsPrevBtn.contains(mouseFbX_, mouseFbY_)) {
                        stepWrap(editingCharacter_.bootsStyleIdx, -1, kBootsStyleCount);
                        appearanceChanged = true;
                    } else if (layout.bootsNextBtn.contains(mouseFbX_, mouseFbY_)) {
                        stepWrap(editingCharacter_.bootsStyleIdx, 1, kBootsStyleCount);
                        appearanceChanged = true;
                    } else if (layout.accPrevBtn.contains(mouseFbX_, mouseFbY_)) {
                        stepWrap(editingCharacter_.accessoryIdx, -1, kAccessoryCount);
                        appearanceChanged = true;
                    } else if (layout.accNextBtn.contains(mouseFbX_, mouseFbY_)) {
                        stepWrap(editingCharacter_.accessoryIdx, 1, kAccessoryCount);
                        appearanceChanged = true;
                    } else if (layout.saveBtn.contains(mouseFbX_, mouseFbY_)) {
                        SDL_StopTextInput(window_.get());
                        editingCharacter_.clampIndices();
                        if (editingCharacterIndex_.has_value() && *editingCharacterIndex_ < characterRoster_.profiles.size()) {
                            characterRoster_.profiles[*editingCharacterIndex_] = editingCharacter_;
                            characterRoster_.activeId = editingCharacter_.id;
                        } else {
                            editingCharacter_.id = makeUniqueCharacterId(characterRoster_, editingCharacter_.name);
                            characterRoster_.profiles.push_back(editingCharacter_);
                            characterRoster_.activeId = editingCharacter_.id;
                        }
                        (void)saveCharacterRoster(charactersDir_, characterRoster_);
                        applyCharacterSkinToGpu(characterRoster_.activeProfile());
                        openCharacterSelectMenu(characterSelectForPlay_);
                    } else if (layout.cancelBtn.contains(mouseFbX_, mouseFbY_)) {
                        SDL_StopTextInput(window_.get());
                        if (characterRoster_.profiles.empty()) {
                            gameState_ = GameState::MainMenu;
                        } else {
                            openCharacterSelectMenu(characterSelectForPlay_);
                        }
                    } else {
                        auto checkSwatches = [&](const auto& rects, u8& dst) {
                            for (std::size_t si = 0U; si < rects.size(); ++si) {
                                if (rects[si].contains(mouseFbX_, mouseFbY_)) {
                                    dst = static_cast<u8>(si);
                                    appearanceChanged = true;
                                    return true;
                                }
                            }
                            return false;
                        };
                        (void)(checkSwatches(layout.skinSwatches, editingCharacter_.skinToneIdx) ||
                               checkSwatches(layout.eyeSwatches, editingCharacter_.eyeColorIdx) ||
                               checkSwatches(layout.hairSwatches, editingCharacter_.hairColorIdx) ||
                               checkSwatches(layout.topSwatches, editingCharacter_.topColorIdx) ||
                               checkSwatches(layout.bottomSwatches, editingCharacter_.bottomColorIdx) ||
                               checkSwatches(layout.bootsSwatches, editingCharacter_.bootsColorIdx));
                    }

                    if (appearanceChanged) {
                        editingCharacter_.clampIndices();
                        applyCharacterSkinToGpu(editingCharacter_);
                    }
                } else if (gameState_ == GameState::SinglePlayerWorlds) {
                    const SinglePlayerLayout layout = computeSinglePlayerLayout(fbW, fbH);
                    if (layout.changeCharBtn.contains(mouseFbX_, mouseFbY_)) {
                        openCharacterSelectMenu(true);
                        continue;
                    }
                    bool clickedRow = false;
                    for (std::size_t i = 0; i < SinglePlayerLayout::kMaxVisible; ++i) {
                        const std::size_t wIdx = static_cast<std::size_t>(std::max(0, worldListScroll_)) + i;
                        if (wIdx < savedWorlds_.size() && layout.rows[i].contains(mouseFbX_, mouseFbY_)) {
                            clickedRow = true;
                            confirmDeleteWorld_ = false;
                            const i32 clickedIdx = static_cast<i32>(wIdx);
                            const bool isDoubleClick = (clickedIdx == lastWorldRowClickIdx_) &&
                                                       ((elapsedSec_ - lastWorldRowClickSec_) <= 0.38f);
                            selectedWorldIndex_ = clickedIdx;
                            lastWorldRowClickIdx_ = clickedIdx;
                            lastWorldRowClickSec_ = elapsedSec_;
                            if (isDoubleClick) {
                                beginWorldLoadFromMeta(savedWorlds_[wIdx]);
                            }
                            break;
                        }
                    }
                    if (!clickedRow) {
                        const bool hasSel = (selectedWorldIndex_ >= 0 &&
                                             static_cast<std::size_t>(selectedWorldIndex_) < savedWorlds_.size());
                        if (hasSel && layout.playBtn.contains(mouseFbX_, mouseFbY_)) {
                            beginWorldLoadFromMeta(savedWorlds_[static_cast<std::size_t>(selectedWorldIndex_)]);
                        } else if (layout.createBtn.contains(mouseFbX_, mouseFbY_)) {
                            openCreateWorldMenu();
                        } else if (hasSel && layout.deleteBtn.contains(mouseFbX_, mouseFbY_)) {
                            if (confirmDeleteWorld_) {
                                const std::string delId = savedWorlds_[static_cast<std::size_t>(selectedWorldIndex_)].id;
                                (void)deleteSavedWorld(worldsDir_, delId);
                                refreshSavedWorlds();
                            } else {
                                confirmDeleteWorld_ = true;
                            }
                        } else if (layout.backBtn.contains(mouseFbX_, mouseFbY_)) {
                            confirmDeleteWorld_ = false;
                            gameState_ = GameState::MainMenu;
                        } else {
                            confirmDeleteWorld_ = false;
                        }
                    }
                } else if (gameState_ == GameState::CreateWorld) {
                    const CreateWorldLayout layout = computeCreateWorldLayout(fbW, fbH);
                    if (layout.nameBox.contains(mouseFbX_, mouseFbY_)) {
                        createWorldFocusedField_ = 0;
                    } else if (layout.seedBox.contains(mouseFbX_, mouseFbY_)) {
                        createWorldFocusedField_ = 1;
                    } else if (layout.survivalBtn.contains(mouseFbX_, mouseFbY_)) {
                        createWorldMode_ = GameMode::Survival;
                    } else if (layout.creativeBtn.contains(mouseFbX_, mouseFbY_)) {
                        createWorldMode_ = GameMode::Creative;
                    } else if (layout.normalTypeBtn.contains(mouseFbX_, mouseFbY_)) {
                        createWorldFlat_ = false;
                    } else if (layout.flatTypeBtn.contains(mouseFbX_, mouseFbY_)) {
                        createWorldFlat_ = true;
                    } else if (layout.createBtn.contains(mouseFbX_, mouseFbY_)) {
                        particleRng_ ^= (particleRng_ << 13U);
                        particleRng_ ^= (particleRng_ >> 17U);
                        particleRng_ ^= (particleRng_ << 5U);
                        const i32 fallbackSeed = static_cast<i32>(particleRng_ & 0x7FFFFFFFU);
                        const i32 seed = parseOrHashSeed(createWorldSeed_, fallbackSeed);
                        if (auto created = createWorldRecord(worldsDir_, createWorldName_, createWorldMode_, createWorldFlat_, seed);
                            created.has_value()) {
                            SDL_StopTextInput(window_.get());
                            beginWorldLoadFromMeta(*created);
                        }
                    } else if (layout.cancelBtn.contains(mouseFbX_, mouseFbY_)) {
                        openSinglePlayerMenu();
                    }
                } else if (gameState_ == GameState::MultiPlayer) {
                    const MultiPlayerLayout layout = computeMultiPlayerLayout(fbW, fbH);
                    if (layout.backBtn.contains(mouseFbX_, mouseFbY_)) {
                        gameState_ = GameState::MainMenu;
                    }
                }
            }
            continue;
        }

        // Survival Death & Respawn Overlay input handling
        if (gameState_ == GameState::DeadRespawn) {
            if (ev.type == SDL_EVENT_MOUSE_MOTION) {
                const glm::vec2 fbPos = windowToFramebufferPos(ev.motion.x, ev.motion.y);
                mouseFbX_ = fbPos.x;
                mouseFbY_ = fbPos.y;
            } else if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat &&
                       (ev.key.key == SDLK_RETURN || ev.key.key == SDLK_SPACE)) {
                respawnSurvivalPlayer();
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN && ev.button.button == SDL_BUTTON_LEFT) {
                const glm::vec2 fbPos = windowToFramebufferPos(ev.button.x, ev.button.y);
                mouseFbX_ = fbPos.x;
                mouseFbY_ = fbPos.y;
                int fbW = 1;
                int fbH = 1;
                SDL_GetWindowSizeInPixels(window_.get(), &fbW, &fbH);
                const RespawnOverlayLayout rl = computeRespawnOverlayLayout(fbW, fbH);
                if (rl.respawnBtn.contains(mouseFbX_, mouseFbY_)) {
                    respawnSurvivalPlayer();
                } else if (rl.mainMenuBtn.contains(mouseFbX_, mouseFbY_)) {
                    saveActiveWorld();
                    unloadWorld();
                    gameState_ = GameState::MainMenu;
                    mouseCaptured_ = false;
                    SDL_SetWindowRelativeMouseMode(window_.get(), false);
                }
            }
            continue;
        }

        // Pause Overlay input handling
        if (gameState_ == GameState::Paused) {
            if (ev.type == SDL_EVENT_MOUSE_MOTION) {
                const glm::vec2 fbPos = windowToFramebufferPos(ev.motion.x, ev.motion.y);
                mouseFbX_ = fbPos.x;
                mouseFbY_ = fbPos.y;
            } else if (ev.type == SDL_EVENT_KEY_DOWN && ev.key.key == SDLK_ESCAPE && !ev.key.repeat) {
                gameState_ = GameState::Playing;
                mouseCaptured_ = true;
                SDL_SetWindowRelativeMouseMode(window_.get(), true);
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN && ev.button.button == SDL_BUTTON_LEFT) {
                const glm::vec2 fbPos = windowToFramebufferPos(ev.button.x, ev.button.y);
                mouseFbX_ = fbPos.x;
                mouseFbY_ = fbPos.y;
                int fbW = 1;
                int fbH = 1;
                SDL_GetWindowSizeInPixels(window_.get(), &fbW, &fbH);
                const PauseMenuLayout layout = computePauseMenuLayout(fbW, fbH);
                if (layout.resumeBtn.contains(mouseFbX_, mouseFbY_)) {
                    gameState_ = GameState::Playing;
                    mouseCaptured_ = true;
                    SDL_SetWindowRelativeMouseMode(window_.get(), true);
                } else if (layout.optionsBtn.contains(mouseFbX_, mouseFbY_)) {
                    openOptionsMenu(GameState::Paused);
                } else if (layout.mainMenuBtn.contains(mouseFbX_, mouseFbY_)) {
                    saveActiveWorld();
                    unloadWorld();
                    gameState_ = GameState::MainMenu;
                    mouseCaptured_ = false;
                    SDL_SetWindowRelativeMouseMode(window_.get(), false);
                } else if (layout.exitBtn.contains(mouseFbX_, mouseFbY_)) {
                    saveActiveWorld();
                    running_ = false;
                }
            }
            continue;
        }

        // Live Graphics Options Menu (accessible from BOTH ESC Pause Menu and Main Menu!)
        if (gameState_ == GameState::Options) {
            int fbW = 1;
            int fbH = 1;
            SDL_GetWindowSizeInPixels(window_.get(), &fbW, &fbH);
            const OptionsMenuLayout L = computeOptionsMenuLayout(fbW, fbH);

            if (ev.type == SDL_EVENT_MOUSE_MOTION) {
                const glm::vec2 fbPos = windowToFramebufferPos(ev.motion.x, ev.motion.y);
                mouseFbX_ = fbPos.x;
                mouseFbY_ = fbPos.y;
                if (optionsDragSlider_ >= 0) {
                    updateOptionsSliderAt(optionsDragSlider_, mouseFbX_, L, false);
                }
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_UP && ev.button.button == SDL_BUTTON_LEFT) {
                if (optionsDragSlider_ >= 0) {
                    updateOptionsSliderAt(optionsDragSlider_, mouseFbX_, L, true);
                    optionsDragSlider_ = -1;
                }
            } else if (ev.type == SDL_EVENT_KEY_DOWN && ev.key.key == SDLK_ESCAPE && !ev.key.repeat) {
                optionsDragSlider_ = -1;
                (void)saveGraphicsSettings(settingsFilePath_, graphicsSettings_);
                gameState_ = optionsReturnState_;
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN && ev.button.button == SDL_BUTTON_LEFT) {
                const glm::vec2 fbPos = windowToFramebufferPos(ev.button.x, ev.button.y);
                mouseFbX_ = fbPos.x;
                mouseFbY_ = fbPos.y;

                // 1. Quality Preset buttons
                constexpr std::array<GraphicsPreset, 4U> kPresets{{
                    GraphicsPreset::Low, GraphicsPreset::Medium, GraphicsPreset::High, GraphicsPreset::Ultra
                }};
                bool handled = false;
                for (std::size_t i = 0U; i < OptionsMenuLayout::kPresetCount; ++i) {
                    if (L.presetBtns[i].contains(mouseFbX_, mouseFbY_)) {
                        const f32 keepFov = graphicsSettings_.fovDeg;
                        const VsyncMode keepVsync = graphicsSettings_.vsync;
                        const WindowDisplayMode keepDisp = graphicsSettings_.displayMode;
                        graphicsSettings_ = makeGraphicsPreset(kPresets[i]);
                        graphicsSettings_.fovDeg = keepFov;
                        graphicsSettings_.vsync = keepVsync;
                        graphicsSettings_.displayMode = keepDisp;
                        applyGraphicsSettings(true);
                        handled = true;
                        break;
                    }
                }
                if (!handled) {
                    // 2. Draggable Sliders
                    if (L.renderDistTrack.contains(mouseFbX_, mouseFbY_)) {
                        optionsDragSlider_ = 0;
                        updateOptionsSliderAt(0, mouseFbX_, L, false);
                    } else if (graphicsSettings_.lodEnabled && L.lodHorizonTrack.contains(mouseFbX_, mouseFbY_)) {
                        optionsDragSlider_ = 1;
                        updateOptionsSliderAt(1, mouseFbX_, L, false);
                    } else if (L.grassDistTrack.contains(mouseFbX_, mouseFbY_)) {
                        optionsDragSlider_ = 2;
                        updateOptionsSliderAt(2, mouseFbX_, L, false);
                    } else if (L.fovTrack.contains(mouseFbX_, mouseFbY_)) {
                        optionsDragSlider_ = 3;
                        updateOptionsSliderAt(3, mouseFbX_, L, false);
                    } else if (L.lodToggleBtn.contains(mouseFbX_, mouseFbY_)) {
                        graphicsSettings_.lodEnabled = !graphicsSettings_.lodEnabled;
                        applyGraphicsSettings(true);
                    } else if (graphicsSettings_.lodEnabled && L.lodStyleBtn.contains(mouseFbX_, mouseFbY_)) {
                        graphicsSettings_.lodStyle = (graphicsSettings_.lodStyle == LodStyle::Smooth)
                            ? LodStyle::VoxelStepped
                            : LodStyle::Smooth;
                        applyGraphicsSettings(true);
                    } else if (graphicsSettings_.lodEnabled && L.lodTreesBtn.contains(mouseFbX_, mouseFbY_)) {
                        graphicsSettings_.lodTreeQuality = static_cast<LodTreeQuality>(
                            (static_cast<u8>(graphicsSettings_.lodTreeQuality) + 1U) % 3U);
                        applyGraphicsSettings(true);
                    } else if (L.shadowQualityBtn.contains(mouseFbX_, mouseFbY_)) {
                        graphicsSettings_.shadowQuality = static_cast<ShadowQuality>(
                            (static_cast<u8>(graphicsSettings_.shadowQuality) + 1U) % 4U);
                        applyGraphicsSettings(true);
                    } else if (L.fogDensityBtn.contains(mouseFbX_, mouseFbY_)) {
                        graphicsSettings_.fogDensity = static_cast<FogDensity>(
                            (static_cast<u8>(graphicsSettings_.fogDensity) + 1U) % 4U);
                        applyGraphicsSettings(true);
                    } else if (L.vsyncBtn.contains(mouseFbX_, mouseFbY_)) {
                        graphicsSettings_.vsync = static_cast<VsyncMode>(
                            (static_cast<u8>(graphicsSettings_.vsync) + 1U) % 3U);
                        applyGraphicsSettings(true);
                    } else if (L.displayModeBtn.contains(mouseFbX_, mouseFbY_)) {
                        graphicsSettings_.displayMode = static_cast<WindowDisplayMode>(
                            (static_cast<u8>(graphicsSettings_.displayMode) + 1U) % 3U);
                        applyGraphicsSettings(true);
                    } else if (L.resetBtn.contains(mouseFbX_, mouseFbY_)) {
                        graphicsSettings_ = makeGraphicsPreset(GraphicsPreset::High);
                        applyGraphicsSettings(true);
                    } else if (L.backBtn.contains(mouseFbX_, mouseFbY_)) {
                        (void)saveGraphicsSettings(settingsFilePath_, graphicsSettings_);
                        gameState_ = optionsReturnState_;
                    }
                }
            }
            continue;
        }

        // Survival Inventory Overlay ([E] in Survival): 3D Player Preview + 9x3 Backpack + 9 Hotbar + Hold-to-Craft Side Tab
        if (gameState_ == GameState::SurvivalInventory) {
            auto buildVisibleRecipes = [&]() {
                std::vector<std::size_t> out;
                out.reserve(kSurvivalRecipes.size());
                for (std::size_t ri = 0U; ri < kSurvivalRecipes.size(); ++ri) {
                    if (craftCategory_ == CraftCategory::All || kSurvivalRecipes[ri].category == craftCategory_) {
                        out.push_back(ri);
                    }
                }
                return out;
            };
            auto cancelCraftHold = [&]() {
                craftLmbHeld_ = false;
                craftingRecipeIndex_ = -1;
                craftingHeldSec_ = 0.0f;
                craftDoneWaitRelease_ = false;
            };

            if (ev.type == SDL_EVENT_MOUSE_MOTION) {
                const glm::vec2 fbPos = windowToFramebufferPos(ev.motion.x, ev.motion.y);
                mouseFbX_ = fbPos.x;
                mouseFbY_ = fbPos.y;
                if (craftLmbHeld_ && craftingRecipeIndex_ >= 0) {
                    int fbW = 1, fbH = 1;
                    SDL_GetWindowSizeInPixels(window_.get(), &fbW, &fbH);
                    const SurvivalInventoryLayout sil = computeSurvivalInventoryLayout(fbW, fbH);
                    const auto vis = buildVisibleRecipes();
                    const std::size_t sStart = static_cast<std::size_t>(std::max(0, craftScroll_));
                    bool stillOverHeldRow = false;
                    for (std::size_t row = 0U; row < SurvivalInventoryLayout::kMaxVisibleRecipes; ++row) {
                        const std::size_t li = sStart + row;
                        if (li < vis.size() && static_cast<i32>(vis[li]) == craftingRecipeIndex_ &&
                            sil.recipeRows[row].contains(mouseFbX_, mouseFbY_)) {
                            stillOverHeldRow = true;
                            break;
                        }
                    }
                    if (!stillOverHeldRow) {
                        cancelCraftHold();
                    }
                }
            } else if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat) {
                if (ev.key.key == SDLK_E || ev.key.key == SDLK_ESCAPE || ev.key.key == SDLK_TAB) {
                    closeSurvivalInventory();
                } else if (ev.key.key >= SDLK_1 && ev.key.key <= SDLK_9) {
                    hotbar_.selectedSlot = static_cast<std::size_t>(ev.key.key - SDLK_1);
                }
            } else if (ev.type == SDL_EVENT_MOUSE_WHEEL) {
                const auto vis = buildVisibleRecipes();
                const i32 maxScroll = std::max(0, static_cast<i32>(vis.size()) - static_cast<i32>(SurvivalInventoryLayout::kMaxVisibleRecipes));
                if (ev.wheel.y > 0.0f) {
                    craftScroll_ = std::max(0, craftScroll_ - 1);
                } else if (ev.wheel.y < 0.0f) {
                    craftScroll_ = std::min(maxScroll, craftScroll_ + 1);
                }
                cancelCraftHold();
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_UP && ev.button.button == SDL_BUTTON_LEFT) {
                cancelCraftHold();
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                const glm::vec2 fbPos = windowToFramebufferPos(ev.button.x, ev.button.y);
                mouseFbX_ = fbPos.x;
                mouseFbY_ = fbPos.y;
                int fbW = 1, fbH = 1;
                SDL_GetWindowSizeInPixels(window_.get(), &fbW, &fbH);
                const SurvivalInventoryLayout sil = computeSurvivalInventoryLayout(fbW, fbH);
                const bool shiftHeld = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0U;

                if (ev.button.button == SDL_BUTTON_LEFT) {
                    if (sil.closeBtn.contains(mouseFbX_, mouseFbY_)) {
                        closeSurvivalInventory();
                        continue;
                    }
                    if (sil.tabAllBtn.contains(mouseFbX_, mouseFbY_)) {
                        craftCategory_ = CraftCategory::All;
                        craftScroll_ = 0;
                        cancelCraftHold();
                        continue;
                    }
                    if (sil.tabToolsBtn.contains(mouseFbX_, mouseFbY_)) {
                        craftCategory_ = CraftCategory::Tools;
                        craftScroll_ = 0;
                        cancelCraftHold();
                        continue;
                    }
                    if (sil.tabMatsBtn.contains(mouseFbX_, mouseFbY_)) {
                        craftCategory_ = CraftCategory::Materials;
                        craftScroll_ = 0;
                        cancelCraftHold();
                        continue;
                    }

                    // Check Crafting Side Tab rows (Hold LMB to craft!)
                    bool handledCraft = false;
                    const auto vis = buildVisibleRecipes();
                    const std::size_t sStart = static_cast<std::size_t>(std::max(0, craftScroll_));
                    for (std::size_t row = 0U; row < SurvivalInventoryLayout::kMaxVisibleRecipes; ++row) {
                        const std::size_t li = sStart + row;
                        if (li >= vis.size()) break;
                        if (sil.recipeRows[row].contains(mouseFbX_, mouseFbY_)) {
                            const std::size_t rIdx = vis[li];
                            if (canCraftRecipe(hotbar_.slots, survivalBackpack_, kSurvivalRecipes[rIdx])) {
                                craftLmbHeld_ = true;
                                craftingRecipeIndex_ = static_cast<i32>(rIdx);
                                craftingHeldSec_ = 0.0f;
                                craftDoneWaitRelease_ = false;
                            } else {
                                showToast("MISSING MATERIALS TO CRAFT", 1.3f);
                            }
                            handledCraft = true;
                            break;
                        }
                    }
                    if (handledCraft) {
                        continue;
                    }
                }

                // Backpack (27) & Hotbar (9) slot click / stack / swap / split / Shift-quick-move
                auto handleSlotClick = [&](HotbarItem& slot, bool isHotbarSlot) {
                    if (ev.button.button == SDL_BUTTON_LEFT) {
                        if (shiftHeld && survivalCursorItem_.isEmpty() && !slot.isEmpty()) {
                            // Shift+LMB quick-move between Hotbar <-> Backpack
                            u16 rem = slot.count;
                            const u16 maxSt = slot.maxStackSize();
                            auto tryMoveInto = [&](auto& dstArr) {
                                if (maxSt > 1U) {
                                    for (HotbarItem& d : dstArr) {
                                        if (rem == 0U) return;
                                        if (d.sameItemKind(slot) && d.count < maxSt) {
                                            const u16 add = std::min<u16>(static_cast<u16>(maxSt - d.count), rem);
                                            d.count = static_cast<u16>(d.count + add);
                                            rem = static_cast<u16>(rem - add);
                                        }
                                    }
                                }
                                for (HotbarItem& d : dstArr) {
                                    if (rem == 0U) return;
                                    if (d.isEmpty()) {
                                        HotbarItem moved = slot;
                                        moved.count = std::min(rem, maxSt);
                                        d = moved;
                                        rem = static_cast<u16>(rem - moved.count);
                                    }
                                }
                            };
                            if (isHotbarSlot) {
                                tryMoveInto(survivalBackpack_);
                            } else {
                                tryMoveInto(hotbar_.slots);
                            }
                            slot.count = rem;
                            if (slot.count == 0U) {
                                slot = HotbarItem{};
                            }
                            return;
                        }
                        if (survivalCursorItem_.isEmpty()) {
                            if (!slot.isEmpty()) {
                                survivalCursorItem_ = slot;
                                slot = HotbarItem{};
                            }
                        } else if (slot.isEmpty()) {
                            slot = survivalCursorItem_;
                            survivalCursorItem_ = HotbarItem{};
                        } else if (slot.sameItemKind(survivalCursorItem_) && slot.maxStackSize() > 1U) {
                            const u16 room = static_cast<u16>(slot.maxStackSize() - slot.count);
                            const u16 add = std::min(room, survivalCursorItem_.count);
                            slot.count = static_cast<u16>(slot.count + add);
                            survivalCursorItem_.count = static_cast<u16>(survivalCursorItem_.count - add);
                            if (survivalCursorItem_.count == 0U) {
                                survivalCursorItem_ = HotbarItem{};
                            }
                        } else {
                            std::swap(slot, survivalCursorItem_);
                        }
                    } else if (ev.button.button == SDL_BUTTON_RIGHT) {
                        if (survivalCursorItem_.isEmpty()) {
                            if (!slot.isEmpty() && slot.count >= 2U) {
                                const u16 take = static_cast<u16>((slot.count + 1U) / 2U);
                                survivalCursorItem_ = slot;
                                survivalCursorItem_.count = take;
                                slot.count = static_cast<u16>(slot.count - take);
                            } else if (!slot.isEmpty()) {
                                survivalCursorItem_ = slot;
                                slot = HotbarItem{};
                            }
                        } else if (slot.isEmpty()) {
                            slot = survivalCursorItem_;
                            slot.count = 1U;
                            --survivalCursorItem_.count;
                            if (survivalCursorItem_.count == 0U) {
                                survivalCursorItem_ = HotbarItem{};
                            }
                        } else if (slot.sameItemKind(survivalCursorItem_) && slot.count < slot.maxStackSize()) {
                            ++slot.count;
                            --survivalCursorItem_.count;
                            if (survivalCursorItem_.count == 0U) {
                                survivalCursorItem_ = HotbarItem{};
                            }
                        }
                    }
                };

                bool hitSlot = false;
                for (i32 row = 0; row < SurvivalInventoryLayout::kBackpackRows && !hitSlot; ++row) {
                    for (i32 col = 0; col < SurvivalInventoryLayout::kCols; ++col) {
                        if (sil.backpackRect(col, row).contains(mouseFbX_, mouseFbY_)) {
                            const std::size_t idx = static_cast<std::size_t>(row * SurvivalInventoryLayout::kCols + col);
                            handleSlotClick(survivalBackpack_[idx], false);
                            hitSlot = true;
                            break;
                        }
                    }
                }
                if (!hitSlot) {
                    for (i32 col = 0; col < SurvivalInventoryLayout::kCols; ++col) {
                        if (sil.hotbarRect(col).contains(mouseFbX_, mouseFbY_)) {
                            const std::size_t idx = static_cast<std::size_t>(col);
                            handleSlotClick(hotbar_.slots[idx], true);
                            hotbar_.selectedSlot = idx;
                            hitSlot = true;
                            break;
                        }
                    }
                }
            }
            continue;
        }

        // Creative Inventory Overlay input handling (Search Box + Block Grid + Hotbar Slot Assignment)
        if (gameState_ == GameState::CreativeInventory) {
            if (ev.type == SDL_EVENT_MOUSE_MOTION) {
                const glm::vec2 fbPos = windowToFramebufferPos(ev.motion.x, ev.motion.y);
                mouseFbX_ = fbPos.x;
                mouseFbY_ = fbPos.y;
            } else if (ev.type == SDL_EVENT_TEXT_INPUT) {
                if (ev.text.text != nullptr) {
                    if (skipInitialEChar_) {
                        skipInitialEChar_ = false;
                        if ((ev.text.text[0] == 'e' || ev.text.text[0] == 'E') && ev.text.text[1] == '\0') {
                            continue;
                        }
                    }
                    for (const char* p = ev.text.text; *p != '\0'; ++p) {
                        const unsigned char uc = static_cast<unsigned char>(*p);
                        if ((std::isalnum(uc) || uc == ' ') && creativeSearch_.size() < 28U) {
                            creativeSearch_.push_back(static_cast<char>(std::toupper(uc)));
                        }
                    }
                    rebuildCreativeFilter();
                }
            } else if (ev.type == SDL_EVENT_KEY_DOWN) {
                if ((ev.key.key == SDLK_ESCAPE || ev.key.key == SDLK_TAB) && !ev.key.repeat) {
                    closeCreativeInventory();
                } else if (ev.key.key == SDLK_BACKSPACE) {
                    if (!creativeSearch_.empty()) {
                        creativeSearch_.pop_back();
                        rebuildCreativeFilter();
                    }
                }
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                const glm::vec2 fbPos = windowToFramebufferPos(ev.button.x, ev.button.y);
                mouseFbX_ = fbPos.x;
                mouseFbY_ = fbPos.y;
                int fbW = 1;
                int fbH = 1;
                SDL_GetWindowSizeInPixels(window_.get(), &fbW, &fbH);
                const CreativeCatalogLayout cat = computeCreativeCatalogLayout(fbW, fbH);
                const HotbarLayout hb = computeHotbarLayout(fbW, fbH);

                if (ev.button.button == SDL_BUTTON_LEFT) {
                    if (cat.closeBtn.contains(mouseFbX_, mouseFbY_)) {
                        closeCreativeInventory();
                        continue;
                    }
                    if (!creativeSearch_.empty() && cat.clearSearchBtn.contains(mouseFbX_, mouseFbY_)) {
                        creativeSearch_.clear();
                        rebuildCreativeFilter();
                        continue;
                    }

                    // Category Tab clicks (ALL | TOOLS | BUILDING | STONE | NATURE | ITEMS)
                    bool clickedTab = false;
                    for (std::size_t ti = 0U; ti < kCreativeCategoryCount; ++ti) {
                        if (cat.categoryTabs[ti].contains(mouseFbX_, mouseFbY_)) {
                            creativeCategory_ = static_cast<CreativeCategory>(ti);
                            rebuildCreativeFilter();
                            clickedTab = true;
                            break;
                        }
                    }
                    if (clickedTab) {
                        continue;
                    }

                    bool handled = false;
                    // Check Creative Catalog 9x5 Tools & Blocks grid (respecting scroll offset)
                    const std::size_t maxVis = static_cast<std::size_t>(CreativeCatalogLayout::kCols * CreativeCatalogLayout::kRows);
                    const std::size_t startIdx = static_cast<std::size_t>(std::max(0, creativeScrollRow_)) *
                                                 static_cast<std::size_t>(CreativeCatalogLayout::kCols);
                    const bool shiftHeld = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0U;
                    for (std::size_t idx = 0; idx < maxVis; ++idx) {
                        const std::size_t itemIdx = startIdx + idx;
                        if (itemIdx >= creativeFiltered_.size()) {
                            break;
                        }
                        const i32 col = static_cast<i32>(idx % static_cast<std::size_t>(CreativeCatalogLayout::kCols));
                        const i32 row = static_cast<i32>(idx / static_cast<std::size_t>(CreativeCatalogLayout::kCols));
                        if (cat.cellRect(col, row).contains(mouseFbX_, mouseFbY_)) {
                            const HotbarItem& clickedItem = creativeFiltered_[itemIdx];
                            if (shiftHeld) {
                                std::size_t targetSlot = hotbar_.selectedSlot;
                                for (std::size_t s = 0; s < hotbar_.slots.size(); ++s) {
                                    if (hotbar_.slots[s].isEmpty()) {
                                        targetSlot = s;
                                        break;
                                    }
                                }
                                hotbar_.slots[targetSlot] = clickedItem;
                                hotbar_.selectedSlot = targetSlot;
                            } else {
                                creativeCursorItem_ = clickedItem;
                            }
                            handled = true;
                            break;
                        }
                    }

                    // Check bottom 9-slot Hotbar click to drop / swap / select
                    if (!handled) {
                        for (std::size_t s = 0; s < hb.slots.size(); ++s) {
                            if (hb.slots[s].contains(mouseFbX_, mouseFbY_)) {
                                if (!creativeCursorItem_.isEmpty()) {
                                    hotbar_.slots[s] = creativeCursorItem_;
                                    hotbar_.selectedSlot = s;
                                    creativeCursorItem_ = HotbarItem{};
                                } else {
                                    hotbar_.selectedSlot = s;
                                    if (!hotbar_.slots[s].isEmpty()) {
                                        creativeCursorItem_ = hotbar_.slots[s];
                                    }
                                }
                                handled = true;
                                break;
                            }
                        }
                    }

                    // Clicking outside both panel & hotbar clears cursor item or closes catalog
                    if (!handled && !cat.panel.contains(mouseFbX_, mouseFbY_) && !hb.bar.contains(mouseFbX_, mouseFbY_)) {
                        if (!creativeCursorItem_.isEmpty()) {
                            creativeCursorItem_ = HotbarItem{};
                        } else {
                            closeCreativeInventory();
                        }
                    }
                } else if (ev.button.button == SDL_BUTTON_RIGHT) {
                    bool clearedSlot = false;
                    for (std::size_t s = 0; s < hb.slots.size(); ++s) {
                        if (hb.slots[s].contains(mouseFbX_, mouseFbY_)) {
                            hotbar_.slots[s] = HotbarItem{};
                            clearedSlot = true;
                            break;
                        }
                    }
                    if (!clearedSlot) {
                        creativeCursorItem_ = HotbarItem{};
                    }
                }
            } else if (ev.type == SDL_EVENT_MOUSE_WHEEL) {
                const i32 totalRows = static_cast<i32>(
                    (creativeFiltered_.size() + static_cast<std::size_t>(CreativeCatalogLayout::kCols) - 1U) /
                    static_cast<std::size_t>(CreativeCatalogLayout::kCols));
                const i32 maxScroll = std::max(0, totalRows - CreativeCatalogLayout::kRows);
                if (ev.wheel.y < 0.0f) {
                    creativeScrollRow_ = std::min(maxScroll, creativeScrollRow_ + 1);
                } else if (ev.wheel.y > 0.0f) {
                    creativeScrollRow_ = std::max(0, creativeScrollRow_ - 1);
                }
            }
            continue;
        }

        if (gameState_ == GameState::BuildMenu) {
            int fbW = 1280;
            int fbH = 720;
            SDL_GetWindowSizeInPixels(window_.get(), &fbW, &fbH);
            const BuildMenuLayout bm = computeBuildMenuLayout(fbW, fbH);

            if (ev.type == SDL_EVENT_MOUSE_MOTION) {
                const glm::vec2 fbPos = windowToFramebufferPos(ev.motion.x, ev.motion.y);
                mouseFbX_ = fbPos.x;
                mouseFbY_ = fbPos.y;
            } else if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat) {
                if (ev.key.key == SDLK_ESCAPE) {
                    closeBuildMenu();
                }
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN && ev.button.button == SDL_BUTTON_LEFT) {
                const glm::vec2 fbPos = windowToFramebufferPos(ev.button.x, ev.button.y);
                mouseFbX_ = fbPos.x;
                mouseFbY_ = fbPos.y;

                if (bm.closeBtn.contains(mouseFbX_, mouseFbY_) || !bm.panel.contains(mouseFbX_, mouseFbY_)) {
                    closeBuildMenu();
                } else {
                    for (std::size_t i = 0; i < kBlueprints.size(); ++i) {
                        if (bm.items[i].contains(mouseFbX_, mouseFbY_)) {
                            placeGhostBlueprint(kBlueprints[i].kind);
                            break;
                        }
                    }
                }
            }
            continue;
        }

        if (gameState_ == GameState::SaveSchematic) {
            int fbW = 1280, fbH = 720;
            SDL_GetWindowSizeInPixels(window_.get(), &fbW, &fbH);
            const SaveSchematicLayout sl = computeSaveSchematicLayout(fbW, fbH);
            if (ev.type == SDL_EVENT_MOUSE_MOTION) {
                const glm::vec2 fbPos = windowToFramebufferPos(ev.motion.x, ev.motion.y);
                mouseFbX_ = fbPos.x;
                mouseFbY_ = fbPos.y;
            } else if (ev.type == SDL_EVENT_TEXT_INPUT) {
                if (ev.text.text != nullptr) {
                    for (const char* p = ev.text.text; *p != '\0'; ++p) {
                        const unsigned char uc = static_cast<unsigned char>(*p);
                        if ((std::isalnum(uc) || *p == '_' || *p == '-') && schematicNameInput_.size() < 32U) {
                            schematicNameInput_.push_back(*p);
                        }
                    }
                }
            } else if (ev.type == SDL_EVENT_KEY_DOWN) {
                if (ev.key.key == SDLK_ESCAPE && !ev.key.repeat) {
                    closeSaveSchematicModal();
                } else if ((ev.key.key == SDLK_RETURN || ev.key.key == SDLK_KP_ENTER) && !ev.key.repeat) {
                    saveCurrentSchematic();
                } else if (ev.key.key == SDLK_BACKSPACE && !schematicNameInput_.empty()) {
                    schematicNameInput_.pop_back();
                }
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN && ev.button.button == SDL_BUTTON_LEFT) {
                const glm::vec2 fbPos = windowToFramebufferPos(ev.button.x, ev.button.y);
                mouseFbX_ = fbPos.x;
                mouseFbY_ = fbPos.y;
                if (sl.saveBtn.contains(mouseFbX_, mouseFbY_)) {
                    saveCurrentSchematic();
                } else if (sl.cancelBtn.contains(mouseFbX_, mouseFbY_) ||
                           sl.closeBtn.contains(mouseFbX_, mouseFbY_) ||
                           !sl.panel.contains(mouseFbX_, mouseFbY_)) {
                    closeSaveSchematicModal();
                }
            }
            continue;
        }

        if (gameState_ == GameState::LoadSchematic) {
            int fbW = 1280, fbH = 720;
            SDL_GetWindowSizeInPixels(window_.get(), &fbW, &fbH);
            const LoadSchematicLayout ll = computeLoadSchematicLayout(fbW, fbH);
            if (ev.type == SDL_EVENT_MOUSE_MOTION) {
                const glm::vec2 fbPos = windowToFramebufferPos(ev.motion.x, ev.motion.y);
                mouseFbX_ = fbPos.x;
                mouseFbY_ = fbPos.y;
            } else if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat) {
                if (ev.key.key == SDLK_ESCAPE) {
                    closeLoadSchematicModal();
                }
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN && ev.button.button == SDL_BUTTON_LEFT) {
                const glm::vec2 fbPos = windowToFramebufferPos(ev.button.x, ev.button.y);
                mouseFbX_ = fbPos.x;
                mouseFbY_ = fbPos.y;
                if (ll.closeBtn.contains(mouseFbX_, mouseFbY_) || !ll.panel.contains(mouseFbX_, mouseFbY_)) {
                    closeLoadSchematicModal();
                } else {
                    const std::size_t count = std::min(schematicPaths_.size(), LoadSchematicLayout::kMaxVisible);
                    for (std::size_t i = 0; i < count; ++i) {
                        if (ll.rows[i].contains(mouseFbX_, mouseFbY_)) {
                            pasteSchematicByIndex(i);
                            break;
                        }
                    }
                }
            }
            continue;
        }

        // In-Game Command Console ([/] or [Enter]) input capture
        if (consoleOpen_) {
            auto resetConsoleTab = [&]() {
                consoleTabActive_ = false;
                consoleTabMatches_.clear();
                consoleTabLabels_.clear();
                consoleTabIdx_ = 0U;
                consoleTabHint_.clear();
                std::string lowNow = consoleInput_;
                if (!lowNow.empty() && lowNow.front() == '/') lowNow.erase(lowNow.begin());
                for (char& ch : lowNow) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                if (lowNow == "tpbiome " || lowNow == "locate ") {
                    consoleTabHint_ = "TAB: CYCLE ALL 36 BIOMES  |  SHIFT+TAB: PREV";
                }
            };
            auto buildConsoleTabHint = [&]() {
                consoleTabHint_.clear();
                if (!consoleTabActive_ || consoleTabLabels_.empty()) {
                    return;
                }
                const std::size_t total = consoleTabLabels_.size();
                char hdr[48]{};
                std::snprintf(hdr, sizeof(hdr), "TAB [%zu/%zu] ", consoleTabIdx_ + 1U, total);
                consoleTabHint_ = hdr;
                // Show active candidate + up to 3 upcoming neighbors in a clean scrolling strip
                const std::size_t previewCount = std::min<std::size_t>(total, 4U);
                for (std::size_t k = 0U; k < previewCount; ++k) {
                    const std::size_t idx = (consoleTabIdx_ + k) % total;
                    if (k > 0U) consoleTabHint_ += "  ";
                    if (k == 0U) {
                        consoleTabHint_ += "[" + consoleTabLabels_[idx] + "]";
                    } else {
                        if (consoleTabHint_.size() + consoleTabLabels_[idx].size() + 2U > 64U) {
                            consoleTabHint_ += "...";
                            break;
                        }
                        consoleTabHint_ += consoleTabLabels_[idx];
                    }
                }
            };

            if (ev.type == SDL_EVENT_TEXT_INPUT) {
                if (consoleIgnoreFirstText_) {
                    consoleIgnoreFirstText_ = false;
                } else if (ev.text.text != nullptr) {
                    for (const char* p = ev.text.text; *p != '\0'; ++p) {
                        const unsigned char uc = static_cast<unsigned char>(*p);
                        if (uc >= 32U && uc <= 126U && consoleInput_.size() < 96U) {
                            consoleInput_.push_back(*p);
                        }
                    }
                    resetConsoleTab();
                }
            } else if (ev.type == SDL_EVENT_KEY_DOWN) {
                if (ev.key.key == SDLK_ESCAPE && !ev.key.repeat) {
                    closeConsole();
                } else if ((ev.key.key == SDLK_RETURN || ev.key.key == SDLK_KP_ENTER) && !ev.key.repeat) {
                    const std::string cmd = consoleInput_;
                    closeConsole();
                    if (!cmd.empty()) {
                        executeConsoleCommand(cmd);
                    }
                } else if (ev.key.key == SDLK_BACKSPACE && !consoleInput_.empty()) {
                    consoleInput_.pop_back();
                    resetConsoleTab();
                } else if (ev.key.key == SDLK_UP && !consoleHistory_.empty()) {
                    if (consoleHistoryIdx_ < 0) {
                        consoleHistoryIdx_ = static_cast<i32>(consoleHistory_.size()) - 1;
                    } else if (consoleHistoryIdx_ > 0) {
                        --consoleHistoryIdx_;
                    }
                    consoleInput_ = consoleHistory_[static_cast<std::size_t>(consoleHistoryIdx_)];
                    resetConsoleTab();
                } else if (ev.key.key == SDLK_DOWN && !consoleHistory_.empty()) {
                    if (consoleHistoryIdx_ >= 0 && consoleHistoryIdx_ + 1 < static_cast<i32>(consoleHistory_.size())) {
                        ++consoleHistoryIdx_;
                        consoleInput_ = consoleHistory_[static_cast<std::size_t>(consoleHistoryIdx_)];
                    } else {
                        consoleHistoryIdx_ = -1;
                        consoleInput_.clear();
                    }
                    resetConsoleTab();
                } else if (ev.key.key == SDLK_TAB) {
                    const bool shiftHeld = (ev.key.mod & SDL_KMOD_SHIFT) != 0U;
                    if (consoleTabActive_ && !consoleTabMatches_.empty()) {
                        const std::size_t n = consoleTabMatches_.size();
                        consoleTabIdx_ = shiftHeld ? ((consoleTabIdx_ + n - 1U) % n) : ((consoleTabIdx_ + 1U) % n);
                        consoleInput_ = consoleTabMatches_[consoleTabIdx_];
                        buildConsoleTabHint();
                    } else {
                        std::string low = consoleInput_;
                        if (!low.empty() && low.front() == '/') low.erase(low.begin());
                        for (char& ch : low) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                        const bool hadSlash = (!consoleInput_.empty() && consoleInput_.front() == '/');
                        const std::string prefix = hadSlash ? "/" : "";

                        consoleTabMatches_.clear();
                        consoleTabLabels_.clear();

                        const bool isTpBiome = (low == "tpbiome" || low.starts_with("tpbiome "));
                        const bool isLocate  = (low == "locate"  || low.starts_with("locate "));
                        if (isTpBiome || isLocate) {
                            const std::string verb = isTpBiome ? "tpbiome " : "locate ";
                            std::string arg;
                            if (low.size() > verb.size()) {
                                arg = low.substr(verb.size());
                                while (!arg.empty() && arg.front() == ' ') arg.erase(arg.begin());
                            }
                            static constexpr std::array<std::string_view, 36> kBiomeSlugs{{
                                "ocean", "deep-ocean", "beach", "rocky-coast", "lake", "swamp",
                                "meadow", "flower-valley", "temperate-forest", "autumn-forest", "redwood-forest",
                                "taiga", "highland-moor", "alpine-tundra", "snow-peaks", "savanna", "desert", "badlands",
                                "tropical-rainforest", "bamboo-forest", "mangrove-swamp", "coral-reef",
                                "cherry-blossom-grove", "birch-forest", "mediterranean-hills", "steppe-prairie",
                                "polar-tundra", "glacier-ice-sheet", "frozen-ocean",
                                "red-desert", "salt-flats", "desert-oasis",
                                "volcanic-wasteland", "geothermal-springs", "karst-peaks", "chalk-cliffs",
                            }};
                            // Prefix matches first, then substring matches so typing "desert" cycles desert -> desert-oasis -> red-desert
                            for (const std::string_view slug : kBiomeSlugs) {
                                if (arg.empty() || slug.starts_with(arg)) {
                                    consoleTabMatches_.push_back(prefix + verb + std::string(slug));
                                    consoleTabLabels_.push_back(std::string(slug));
                                }
                            }
                            if (!arg.empty()) {
                                for (const std::string_view slug : kBiomeSlugs) {
                                    if (!slug.starts_with(arg) && slug.find(arg) != std::string_view::npos) {
                                        consoleTabMatches_.push_back(prefix + verb + std::string(slug));
                                        consoleTabLabels_.push_back(std::string(slug));
                                    }
                                }
                            }
                        } else {
                            static constexpr std::array<std::string_view, 36> kCompletions{{
                                "tpbiome ",
                                "locate ",
                                "biomes",
                                "season spring",
                                "season summer",
                                "season autumn",
                                "season winter",
                                "weather clear",
                                "weather rain",
                                "weather storm",
                                "weather snow",
                                "weather auto",
                                "summon skeleton_warrior",
                                "summon bird golden_eagle",
                                "summon bird clear",
                                "summon clear",
                                "bird_stats",
                                "fish_stats",
                                "flora_stats",
                                "flora_grow 3",
                                "flora_grow ripe",
                                "flora_grow reset",
                                "sound_ring on",
                                "sound_ring sneak",
                                "sound_ring off",
                                "debug sound",
                                "debug wind",
                                "debug thermal",
                                "debug heat",
                                "debug heat clear",
                                "debug off",
                                "vsync off",
                                "time day",
                                "time pause",
                                "shield iron",
                                "shield wooden",
                            }};
                            for (const std::string_view cand : kCompletions) {
                                if (low.empty() || cand.starts_with(low)) {
                                    consoleTabMatches_.push_back(prefix + std::string(cand));
                                    consoleTabLabels_.push_back(std::string(cand));
                                }
                            }
                        }

                        if (!consoleTabMatches_.empty()) {
                            consoleTabIdx_ = shiftHeld ? (consoleTabMatches_.size() - 1U) : 0U;
                            consoleInput_ = consoleTabMatches_[consoleTabIdx_];
                            // If a single command completed to "tpbiome " or "locate ", immediately allow next Tab to cycle all 36 biomes!
                            if (consoleTabMatches_.size() == 1U &&
                                !consoleInput_.empty() && consoleInput_.back() == ' ') {
                                resetConsoleTab();
                            } else {
                                consoleTabActive_ = true;
                                buildConsoleTabHint();
                            }
                        }
                    }
                }
            }
            continue;
        }

        // [R] Paintbrush Size, Opacity & Color Palette Studio Modal (mouse unlocked to click/drag!)
        if (paintMenuOpen_) {
            auto setOpacityFromMouse = [&](f32 mx, const PaintMenuLayout& pm) {
                const f32 frac = std::clamp((mx - pm.opacityTrack.x) / std::max(pm.opacityTrack.w, 1.0f), 0.0f, 1.0f);
                paintOpacity_ = std::round((0.10f + frac * 0.90f) * 100.0f) / 100.0f;
            };
            if (ev.type == SDL_EVENT_MOUSE_MOTION) {
                const glm::vec2 fbPos = windowToFramebufferPos(ev.motion.x, ev.motion.y);
                mouseFbX_ = fbPos.x;
                mouseFbY_ = fbPos.y;
                if (paintDraggingOpacity_) {
                    int fbW = 1, fbH = 1;
                    SDL_GetWindowSizeInPixels(window_.get(), &fbW, &fbH);
                    setOpacityFromMouse(mouseFbX_, computePaintMenuLayout(fbW, fbH));
                }
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_UP && ev.button.button == SDL_BUTTON_LEFT) {
                paintDraggingOpacity_ = false;
            } else if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat) {
                if (ev.key.key == SDLK_ESCAPE || ev.key.key == SDLK_R) {
                    closePaintMenu();
                }
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN && ev.button.button == SDL_BUTTON_LEFT) {
                const glm::vec2 fbPos = windowToFramebufferPos(ev.button.x, ev.button.y);
                mouseFbX_ = fbPos.x;
                mouseFbY_ = fbPos.y;
                int fbW = 1, fbH = 1;
                SDL_GetWindowSizeInPixels(window_.get(), &fbW, &fbH);
                const PaintMenuLayout pm = computePaintMenuLayout(fbW, fbH);
                if (pm.closeBtn.contains(mouseFbX_, mouseFbY_) || !pm.panel.contains(mouseFbX_, mouseFbY_)) {
                    closePaintMenu();
                } else if (pm.opacityTrack.contains(mouseFbX_, mouseFbY_)) {
                    paintDraggingOpacity_ = true;
                    setOpacityFromMouse(mouseFbX_, pm);
                } else {
                    for (i32 i = 0; i < kPaintBrushModeCount; ++i) {
                        if (pm.sizeBtns[static_cast<std::size_t>(i)].contains(mouseFbX_, mouseFbY_)) {
                            paintBrushMode_ = static_cast<PaintBrushMode>(i);
                            break;
                        }
                    }
                    for (std::size_t i = 0U; i < kPaintPaletteCount; ++i) {
                        if (pm.colorSwatches[i].contains(mouseFbX_, mouseFbY_)) {
                            paintColorIndex_ = static_cast<i32>(i);
                            break;
                        }
                    }
                }
            }
            continue;
        }

        // Active Playing state input handling
        switch (ev.type) {
            case SDL_EVENT_KEY_DOWN:
                if (ev.key.key == SDLK_ESCAPE && !ev.key.repeat) {
                    if (worldMapOpen_) {
                        worldMapOpen_ = false;
                        break;
                    }
                    if (radialWheelOpen_ || rKeyHeld_) {
                        rKeyHeld_ = false;
                        rHoldSec_ = 0.0f;
                        radialWheelOpen_ = false;
                        radialCursorOffset_ = {0.0f, 0.0f};
                        break;
                    }
                    gameState_ = GameState::Paused;
                    mouseCaptured_ = false;
                    SDL_SetWindowRelativeMouseMode(window_.get(), false);
                    f32 mx = 0.0f;
                    f32 my = 0.0f;
                    SDL_GetMouseState(&mx, &my);
                    const glm::vec2 fbPos = windowToFramebufferPos(mx, my);
                    mouseFbX_ = fbPos.x;
                    mouseFbY_ = fbPos.y;
                } else if (ev.key.key == SDLK_E && !ev.key.repeat) {
                    if (activeGameMode_ == GameMode::Survival) {
                        openSurvivalInventory();
                    } else {
                        openCreativeInventory();
                    }
                } else if (ev.key.key == SDLK_F && !ev.key.repeat && !topDownMode_ && world_) {
                    (void)tryPickupGroundItem();
                } else if (ev.key.key == SDLK_V && !ev.key.repeat && !topDownMode_ && world_) {
                    (void)tryPlaceHeldItemInWorld(true);
                } else if (ev.key.key == SDLK_F1 && !ev.key.repeat) {
                    hideHud_ = !hideHud_;
                } else if (ev.key.key == SDLK_F5 && !ev.key.repeat) {
                    const u8 nextMode = static_cast<u8>((static_cast<u8>(cameraMode_) + 1U) % 3U);
                    cameraMode_ = static_cast<CameraMode>(nextMode);
                    syncCameraToPlayer();
                } else if (ev.key.key == SDLK_F6 && !ev.key.repeat && schematicMode_) {
                    openSaveSchematicModal();
                } else if (ev.key.key == SDLK_F7 && !ev.key.repeat) {
                    openLoadSchematicModal();
                } else if (ev.key.key == SDLK_F8 && !ev.key.repeat && schematicMode_) {
                    clearSchematicPad();
                } else if (ev.key.key == SDLK_M && !ev.key.repeat && world_) {
                    if (activeGameMode_ == GameMode::Creative && (schematicMode_ || isFlatLandWorld_)) {
                        worldMapOpen_ = false;
                        toggleTopDownMode();
                    } else if (!topDownMode_) {
                        worldMapOpen_ = !worldMapOpen_;
                        if (worldMapOpen_) {
                            requestWorldMapRebuild();
                        }
                    }
                } else if (ev.key.key == SDLK_RETURN && !ev.key.repeat && topDownMode_) {
                    if (architectWaypoints_.size() >= 2U) {
                        const auto pts = architectWaypoints_;
                        architectWaypoints_.clear();
                        const bool autoClose = (architectTool_ != StructureKind::MedievalCastle) && (pts.size() >= 3U);
                        bakeCastlePolyline(pts, autoClose, false);
                    }
                } else if ((ev.key.key == SDLK_SLASH || ev.key.key == SDLK_RETURN || ev.key.key == SDLK_KP_ENTER) &&
                           !ev.key.repeat && !topDownMode_ && world_) {
                    openConsole(ev.key.key == SDLK_SLASH);
                } else if (ev.key.key == SDLK_BACKSPACE && !ev.key.repeat && topDownMode_) {
                    if (!architectWaypoints_.empty()) {
                        architectWaypoints_.pop_back();
                        showToast("REMOVED LAST NODE");
                    }
                } else if (ev.key.key == SDLK_DELETE && !ev.key.repeat && topDownMode_) {
                    deleteSelectedStroke();
                } else if (ev.key.key == SDLK_G && !ev.key.repeat && schematicMode_ && world_) {
                    if ((ev.key.mod & SDL_KMOD_SHIFT) != 0) {
                        zoneDragStart_.reset();
                        showToast("ZONE SELECTION CANCELLED");
                    } else {
                        const glm::vec3 eye = playerEyePos();
                        const glm::vec3 dir = playerLookDir();
                        glm::ivec3 pick{
                            static_cast<i32>(std::floor(playerPos_.x)),
                            static_cast<i32>(std::floor(playerPos_.y)),
                            static_cast<i32>(std::floor(playerPos_.z)),
                        };
                        if (const auto hit = world_->raycastBlock(eye, dir, 32.0f); hit.has_value()) {
                            pick = hit->blockPos + hit->faceNormal;
                        }
                        if (!zoneDragStart_.has_value()) {
                            zoneDragStart_ = pick;
                            char buf[128]{};
                            std::snprintf(buf, sizeof(buf), "CASTLE ZONE START (%d,%d,%d) - PRESS [G] AT CORNER 2", pick.x, pick.y, pick.z);
                            showToast(buf, 4.0f);
                        } else {
                            const glm::ivec3 c0 = *zoneDragStart_;
                            zoneDragStart_.reset();
                            bakeCastleZone(c0, glm::ivec3{pick.x, c0.y, pick.z}, false);
                        }
                    }
                } else if (ev.key.key == SDLK_Z && !ev.key.repeat && (ev.key.mod & SDL_KMOD_CTRL) != 0) {
                    undoLastStructure();
                } else if (ev.key.key == SDLK_Z && !ev.key.repeat && (ev.key.mod & SDL_KMOD_CTRL) == 0 &&
                           !topDownMode_ && !playerFlyMode_) {
                    // Toggle Prone (Z): lie flat & crawl (0.62m hitbox), with automatic ceiling clearance check
                    if (playerStance_ == PlayerStance::Prone || playerToggleStance_ == PlayerStance::Prone) {
                        if (!playerCollidesAt(playerPos_, 1.78f)) {
                            playerToggleStance_ = PlayerStance::Standing;
                        } else if (!playerCollidesAt(playerPos_, 1.28f)) {
                            playerToggleStance_ = PlayerStance::Crouching;
                        }
                    } else {
                        playerToggleStance_ = PlayerStance::Prone;
                    }
                } else if (ev.key.key == SDLK_X && !ev.key.repeat && (ev.key.mod & SDL_KMOD_CTRL) == 0 &&
                           !topDownMode_ && !playerFlyMode_) {
                    // Toggle Crouch (X): squat stance (1.28m hitbox), with automatic ceiling clearance check
                    if (playerStance_ == PlayerStance::Crouching || playerToggleStance_ == PlayerStance::Crouching) {
                        if (!playerCollidesAt(playerPos_, 1.78f)) {
                            playerToggleStance_ = PlayerStance::Standing;
                        }
                    } else if (playerStance_ == PlayerStance::Prone || playerToggleStance_ == PlayerStance::Prone) {
                        if (!playerCollidesAt(playerPos_, 1.28f)) {
                            playerToggleStance_ = PlayerStance::Crouching;
                        }
                    } else {
                        playerToggleStance_ = PlayerStance::Crouching;
                    }
                } else if (ev.key.key == SDLK_Y && !ev.key.repeat && (ev.key.mod & SDL_KMOD_CTRL) != 0) {
                    redoLastStructure();
                } else if (ev.key.key == SDLK_SPACE && !ev.key.repeat) {
                    const f32 sinceLast = elapsedSec_ - lastSpacePressSec_;
                    if (activeGameMode_ == GameMode::Creative && sinceLast > 0.02f && sinceLast <= 0.30f) {
                        playerFlyMode_ = !playerFlyMode_;
                        playerClimbing_ = false;
                        playerVel_.y = 0.0f;
                        if (playerFlyMode_) {
                            playerToggleStance_ = PlayerStance::Standing;
                            playerStance_ = PlayerStance::Standing;
                            playerCurrentHeight_ = 1.78f;
                        }
                        lastSpacePressSec_ = -10.0f;
                    } else {
                        lastSpacePressSec_ = elapsedSec_;
                        if (!playerFlyMode_ && !playerClimbing_) {
                            if (playerToggleStance_ == PlayerStance::Prone || playerToggleStance_ == PlayerStance::Crouching) {
                                // Pressing Space while Crouching or Prone stands up cleanly (if headroom allows)
                                if (!playerCollidesAt(playerPos_, 1.78f)) {
                                    playerToggleStance_ = PlayerStance::Standing;
                                } else if (playerToggleStance_ == PlayerStance::Prone && !playerCollidesAt(playerPos_, 1.28f)) {
                                    playerToggleStance_ = PlayerStance::Crouching;
                                }
                            } else {
                                const f32 yawRad = glm::radians(playerLookYawDeg_);
                                const glm::vec3 fwdXZ{std::cos(yawRad), 0.0f, std::sin(yawRad)};
                                if (tryStartLedgeClimb(fwdXZ, playerOnGround_)) {
                                    // Immediately grabbed 2-block ledge!
                                } else if (playerOnGround_) {
                                    playerVel_.y = 8.4f;
                                    playerOnGround_ = false;
                                }
                            }
                        }
                    }
                } else if (ev.key.key == SDLK_TAB && !ev.key.repeat) {
                    mouseCaptured_ = !mouseCaptured_;
                    SDL_SetWindowRelativeMouseMode(window_.get(), mouseCaptured_);
                } else if (ev.key.key >= SDLK_1 && ev.key.key <= SDLK_9 && !ev.key.repeat) {
                    if (topDownMode_) {
                        if (ev.key.key == SDLK_1) {
                            architectTool_ = StructureKind::MedievalCastle;
                            architectWaypoints_.clear();
                            showToast("ARCHITECT TOOL: MEDIEVAL CASTLE");
                        } else if (ev.key.key == SDLK_2) {
                            architectTool_ = StructureKind::Farmland;
                            architectWaypoints_.clear();
                            showToast("ARCHITECT TOOL: TERRACED FARMLAND + RICE");
                        } else if (ev.key.key == SDLK_3) {
                            architectTool_ = StructureKind::MedievalVillage;
                            architectWaypoints_.clear();
                            showToast("ARCHITECT TOOL: MEDIEVAL VILLAGE");
                        }
                    } else if (!radialWheelOpen_) {
                        selectHotbarSlot(static_cast<std::size_t>(ev.key.key - SDLK_1), true);
                    }
                } else if (ev.key.key == SDLK_T && !ev.key.repeat && world_ && !topDownMode_) {
                    // Till aimed soil block into plowed Farmland (preserving NPK/pH/Moisture!)
                    const auto hit = world_->raycastBlock(playerEyePos(), playerLookDir(), 10.0f);
                    if (hit.has_value() && isTillableSoilBlock(hit->block)) {
                        const glm::ivec3 bp = hit->blockPos;
                        if (isSolidBlock(world_->getBlock(bp.x, bp.y + 1, bp.z))) {
                            showToast("CLEAR BLOCK ABOVE SOIL BEFORE TILLING");
                        } else {
                            const f32 bx = static_cast<f32>(bp.x) + 0.5f;
                            const f32 bz = static_cast<f32>(bp.z) + 0.5f;
                            const BiomeId b = world_->sampleBiomeAt(bx, bz);
                            const bool nearW = isSoilNearWater(bp.x, bp.y, bp.z);
                            const SoilData prevSoil = soilSystem_.getSoil(bp.x, bp.y, bp.z, hit->block, b, nearW);
                            std::vector<CompletedChunkMesh> immediate;
                            const BlockId farmId = isHalfYShifted(hit->block) ? makeHalfYShifted(BlockId::Farmland) : BlockId::Farmland;
                            if (world_->setBlock(bp.x, bp.y, bp.z, farmId, immediate)) {
                                soilSystem_.setSoil(
                                    bp,
                                    prevSoil.nitrogen,
                                    prevSoil.phosphorus,
                                    prevSoil.potassium,
                                    prevSoil.ph,
                                    std::min(100.0f, prevSoil.moisture + 6.0f));
                                clearPlantsInCell(bp + glm::ivec3{0, 1, 0}, static_cast<f32>(bp.y) + 0.85f, static_cast<f32>(bp.y) + 2.1f);
                                applyImmediateChunkMeshes(immediate);
                                startPlayerAction(PlayerActionAnim::GenericSwing, 0.32f);
                                showToast("TILLED SOIL -> FARMLAND (PRESS [P] TO PLANT RICE)");
                            }
                        }
                    } else if (hit.has_value() && baseBlock(hit->block) == BlockId::Farmland) {
                        showToast("ALREADY TILLED - PRESS [P] TO PLANT RICE SEED");
                    } else {
                        showToast("AIM AT SOIL BLOCK TO TILL [T]");
                    }
                } else if (ev.key.key == SDLK_P && !ev.key.repeat && world_ && !topDownMode_) {
                    // Plant Rice Seed (Stage 0/10) on aimed Farmland block
                    const auto hit = world_->raycastBlock(playerEyePos(), playerLookDir(), 10.0f);
                    if (hit.has_value() && baseBlock(hit->block) == BlockId::Farmland) {
                        const glm::ivec3 bp = hit->blockPos;
                        if (isSolidBlock(world_->getBlock(bp.x, bp.y + 1, bp.z))) {
                            showToast("BLOCK ABOVE FARMLAND OBSTRUCTS PLANTING");
                        } else if (cropSystem_.plantRice(bp)) {
                            clearPlantsInCell(bp + glm::ivec3{0, 1, 0}, static_cast<f32>(bp.y) + 0.85f, static_cast<f32>(bp.y) + 2.1f);
                            startPlayerAction(PlayerActionAnim::GenericSwing, 0.32f);
                            showToast("PLANTED RICE SEED (STAGE 1/10 - SEED)");
                        } else {
                            showToast("RICE ALREADY PLANTED HERE");
                        }
                    } else if (hit.has_value() && isTillableSoilBlock(hit->block)) {
                        showToast("PRESS [T] TO TILL SOIL INTO FARMLAND FIRST");
                    } else {
                        showToast("AIM AT FARMLAND TO PLANT RICE [P]");
                    }
                } else if (ev.key.key == SDLK_R && !ev.key.repeat) {
                    if (topDownMode_) {
                        rerollSelectedStroke();
                    } else {
                        const HotbarItem& slot = hotbar_.slots[hotbar_.selectedSlot];
                        if (slot.isTool() && slot.tool == ToolKind::Paintbrush) {
                            openPaintMenu();
                        } else if (slot.isBlock()) {
                            rKeyHeld_ = true;
                            rHoldSec_ = 0.0f;
                            radialWheelOpen_ = false;
                            radialWheelHovered_ = blockPlacementModeIndex(slot.block);
                            radialCursorOffset_ = {0.0f, 0.0f};
                        }
                    }
                } else if (ev.key.key == SDLK_Q && !ev.key.repeat && !topDownMode_) {
                    if (activePlayerMeleeWeapon() != nullptr) {
                        combatStabPulse_ = true;
                    }
                }
                break;
            case SDL_EVENT_KEY_UP:
                if (ev.key.key == SDLK_R && rKeyHeld_) {
                    HotbarItem& slot = hotbar_.slots[hotbar_.selectedSlot];
                    if (slot.isBlock()) {
                        if (radialWheelOpen_) {
                            if (radialWheelHovered_ >= 0 && radialWheelHovered_ < kPlacementModeCount) {
                                slot.block = makeBlockForPlacementMode(slot.block, radialWheelHovered_);
                            }
                        } else {
                            // Quick tap (< 0.14s) cycles Full -> Slab -> Wall -> Vert Slab -> Stair -> Roof
                            const i32 nextMode = (blockPlacementModeIndex(slot.block) + 1) % kPlacementModeCount;
                            slot.block = makeBlockForPlacementMode(slot.block, nextMode);
                        }
                    }
                    rKeyHeld_ = false;
                    rHoldSec_ = 0.0f;
                    radialWheelOpen_ = false;
                    radialCursorOffset_ = {0.0f, 0.0f};
                }
                break;
            case SDL_EVENT_MOUSE_WHEEL: {
                if (radialWheelOpen_) {
                    break;
                }
                if (worldMapOpen_) {
                    // Zoom the world map: 2..256 blocks per map cell (384m .. 49.2 km full planetary continent view!)
                    const f32 prevBpc = worldMapBlocksPerCell_;
                    if (ev.wheel.y > 0.0f) {
                        worldMapBlocksPerCell_ = std::max(2.0f, worldMapBlocksPerCell_ * 0.5f);
                    } else if (ev.wheel.y < 0.0f) {
                        worldMapBlocksPerCell_ = std::min(256.0f, worldMapBlocksPerCell_ * 2.0f);
                    }
                    if (worldMapBlocksPerCell_ != prevBpc) {
                        requestWorldMapRebuild();
                    }
                    break;
                }
                if (topDownMode_) {
                    topDownHeight_ = std::clamp(topDownHeight_ - ev.wheel.y * 3.0f, 12.0f, 72.0f);
                    syncCameraToPlayer();
                    break;
                }
                constexpr std::size_t kSlots = 9U;
                if (ev.wheel.y > 0.0f) {
                    selectHotbarSlot((hotbar_.selectedSlot + kSlots - 1U) % kSlots, false);
                } else if (ev.wheel.y < 0.0f) {
                    selectHotbarSlot((hotbar_.selectedSlot + 1U) % kSlots, false);
                }
                break;
            }
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                if (topDownMode_) {
                    const glm::vec2 fb = windowToFramebufferPos(ev.button.x, ev.button.y);
                    mouseFbX_ = fb.x;
                    mouseFbY_ = fb.y;
                    if (ev.button.button == SDL_BUTTON_LEFT) {
                        int fbW = 1280, fbH = 720;
                        SDL_GetWindowSizeInPixels(window_.get(), &fbW, &fbH);
                        const ArchitectToolbarLayout tb = computeArchitectToolbarLayout(fbW, fbH);
                        if (tb.bar.contains(mouseFbX_, mouseFbY_)) {
                            if (tb.castleBtn.contains(mouseFbX_, mouseFbY_)) {
                                architectTool_ = StructureKind::MedievalCastle;
                                architectWaypoints_.clear();
                                showToast("ARCHITECT TOOL: MEDIEVAL CASTLE");
                            } else if (tb.farmlandBtn.contains(mouseFbX_, mouseFbY_)) {
                                architectTool_ = StructureKind::Farmland;
                                architectWaypoints_.clear();
                                showToast("ARCHITECT TOOL: TERRACED FARMLAND + RICE");
                            } else if (tb.villageBtn.contains(mouseFbX_, mouseFbY_)) {
                                architectTool_ = StructureKind::MedievalVillage;
                                architectWaypoints_.clear();
                                showToast("ARCHITECT TOOL: MEDIEVAL VILLAGE");
                            } else if (tb.rerollBtn.contains(mouseFbX_, mouseFbY_)) {
                                rerollSelectedStroke();
                            } else if (tb.deleteBtn.contains(mouseFbX_, mouseFbY_)) {
                                deleteSelectedStroke();
                            } else if (tb.undoBtn.contains(mouseFbX_, mouseFbY_)) {
                                undoLastStructure();
                            } else if (tb.redoBtn.contains(mouseFbX_, mouseFbY_)) {
                                redoLastStructure();
                            } else if (tb.exitBtn.contains(mouseFbX_, mouseFbY_)) {
                                toggleTopDownMode();
                            }
                            break;
                        }
                        if (const auto cell = pickTopDownGridCell(); cell.has_value()) {
                            // 1) If not currently drawing a new path, allow grabbing & dragging any existing node handle!
                            if (architectWaypoints_.empty()) {
                                const auto& strokes = structureHistory_.activeStrokes();
                                i32 bestDistSq = 9; // Within ~3 blocks of a bastion node handle
                                std::optional<ActiveNodeDrag> bestHit;
                                for (std::size_t si = 0; si < strokes.size(); ++si) {
                                    const ZoneStroke& st = strokes[si].stroke;
                                    if (st.waypoints.size() >= 2U) {
                                        for (std::size_t ni = 0; ni < st.waypoints.size(); ++ni) {
                                            const i32 dx = cell->x - st.waypoints[ni].x;
                                            const i32 dz = cell->z - st.waypoints[ni].z;
                                            const i32 d2 = dx * dx + dz * dz;
                                            if (d2 <= bestDistSq) {
                                                bestDistSq = d2;
                                                bestHit = ActiveNodeDrag{si, ni, false, st.waypoints[ni], st.waypoints[ni]};
                                            }
                                        }
                                    } else {
                                        const std::array<glm::ivec3, 2> corners{{st.startCorner, st.endCorner}};
                                        for (std::size_t ci = 0; ci < 2U; ++ci) {
                                            const i32 dx = cell->x - corners[ci].x;
                                            const i32 dz = cell->z - corners[ci].z;
                                            const i32 d2 = dx * dx + dz * dz;
                                            if (d2 <= bestDistSq) {
                                                bestDistSq = d2;
                                                bestHit = ActiveNodeDrag{si, ci, true, corners[ci], corners[ci]};
                                            }
                                        }
                                    }
                                }
                                if (bestHit.has_value()) {
                                    activeNodeDrag_ = bestHit;
                                    selectedStrokeIndex_ = bestHit->strokeIndex;
                                    showToast("DRAGGING NODE - RELEASE LMB TO UPDATE | [R] REROLL | [DEL] DELETE", 2.5f);
                                    break;
                                }
                            }

                            // Snap base Y to actual surface on the very first node in PLAY worlds!
                            glm::ivec3 placedCell = *cell;
                            if (!schematicMode_ && !isFlatLandWorld_ && world_) {
                                if (architectWaypoints_.empty()) {
                                    placedCell.y = world_->sampleSurfaceHeight(placedCell.x, placedCell.z) + 1;
                                    topDownBaseY_ = placedCell.y;
                                } else {
                                    placedCell.y = architectWaypoints_.front().y;
                                }
                            }

                            // 2) Snap-close loop if clicking near Node #1 with >= 3 nodes!
                            if (architectWaypoints_.size() >= 3U) {
                                const glm::ivec3 first = architectWaypoints_.front();
                                const i32 dx = placedCell.x - first.x;
                                const i32 dz = placedCell.z - first.z;
                                if (dx * dx + dz * dz <= 4) {
                                    const auto pts = architectWaypoints_;
                                    architectWaypoints_.clear();
                                    bakeCastlePolyline(pts, true, false);
                                    break;
                                }
                            }
                            architectWaypoints_.push_back(placedCell);
                            char buf[128]{};
                            std::snprintf(
                                buf,
                                sizeof(buf),
                                "%s NODE #%zu (%d,%d,%d) - LMB ADD | CLICK #1 CLOSE | RMB BUILD",
                                structureKindName(architectTool_),
                                architectWaypoints_.size(),
                                placedCell.x,
                                placedCell.y,
                                placedCell.z);
                            showToast(buf, 3.5f);
                        }
                    } else if (ev.button.button == SDL_BUTTON_RIGHT) {
                        if (architectWaypoints_.size() >= 2U) {
                            const auto pts = architectWaypoints_;
                            architectWaypoints_.clear();
                            const bool autoClose = (architectTool_ != StructureKind::MedievalCastle) && (pts.size() >= 3U);
                            bakeCastlePolyline(pts, autoClose, false);
                        } else if (!architectWaypoints_.empty()) {
                            architectWaypoints_.clear();
                            showToast("CANCELLED PATH");
                        }
                    }
                    break;
                }
                if (radialWheelOpen_) {
                    if (ev.button.button == SDL_BUTTON_LEFT &&
                        radialWheelHovered_ >= 0 && radialWheelHovered_ < kPlacementModeCount) {
                        HotbarItem& slot = hotbar_.slots[hotbar_.selectedSlot];
                        if (slot.isBlock()) {
                            slot.block = makeBlockForPlacementMode(slot.block, radialWheelHovered_);
                        }
                    }
                    rKeyHeld_ = false;
                    rHoldSec_ = 0.0f;
                    radialWheelOpen_ = false;
                    radialCursorOffset_ = {0.0f, 0.0f};
                    break;
                }
                if (!mouseCaptured_) {
                    mouseCaptured_ = true;
                    SDL_SetWindowRelativeMouseMode(window_.get(), true);
                    break;
                }
                {
                    const glm::vec3 eyePos = playerEyePos();
                    const glm::vec3 lookDir = playerLookDir();
                    const std::optional<BlockHit> hit = world_->raycastBlock(eyePos, lookDir, 16.0f);
                    const f32 propMaxDist = hit.has_value() ? hit->distance : 16.0f;
                    const std::optional<GhostBlueprintHit> gbHit = raycastGhostBlueprint(eyePos, lookDir, propMaxDist);
                    const f32 cfMaxDist = gbHit.has_value() ? gbHit->distance : propMaxDist;
                    const std::optional<CampfireHit> cfHit = raycastCampfire(eyePos, lookDir, cfMaxDist);
                    const f32 ptMaxDist = cfHit.has_value() ? cfHit->distance : cfMaxDist;
                    const std::optional<PlacedTorchHit> ptHit = raycastPlacedTorch(eyePos, lookDir, ptMaxDist);
                    const f32 lpMaxDist = ptHit.has_value() ? ptHit->distance : ptMaxDist;
                    const std::optional<LogPileHit> lpHit = raycastLogPile(eyePos, lookDir, lpMaxDist);
                    const f32 plantMaxDist = lpHit.has_value() ? lpHit->distance : lpMaxDist;
                    const std::optional<PlantHit> plantHit = raycastPlant(eyePos, lookDir, plantMaxDist);
                    const f32 treeMaxDist = std::min(7.5f, plantHit.has_value() ? plantHit->distance : plantMaxDist);
                    const std::optional<TreeTargetHit> treeHit = raycastTree(eyePos, lookDir, treeMaxDist);

                    if (ev.button.button == SDL_BUTTON_LEFT) {
                        if (equipAnimPhase_ != EquipAnimPhase::None) {
                            break; // Wait briefly for weapon draw/holster handoff to finish
                        }
                        lmbHeld_ = true;
                        lmbHoldSec_ = 0.0f;
                        const HotbarItem activeTool = activeHeldHotbarItem();
                        if (activeTool.isTool() && activeTool.tool == ToolKind::FishingRod) {
                            break; // LMB held reels in hooked fish smoothly without punching blocks!
                        }
                        if (activeTool.isTool() && activeTool.tool == ToolKind::Paintbrush) {
                            hasLastPaintDrag_ = false;
                            if (applyPaintAtCrosshair(false)) {
                                startPlayerAction(PlayerActionAnim::GenericSwing, 0.16f);
                            }
                            break;
                        }
                        const bool holdingSword = activeTool.isTool() && activeTool.tool == ToolKind::MetalSword;
                        const bool holdingAxe = activeTool.isTool() && isAxeTool(activeTool.tool);
                        const bool holdingPickaxe = activeTool.isTool() && isPickaxeTool(activeTool.tool);
                        const bool holdingShovel = activeTool.isTool() && isShovelTool(activeTool.tool);
                        const bool holdingHoe = activeTool.isTool() && isHoeTool(activeTool.tool);
                        const bool holdingKnife = activeTool.isTool() && isKnifeTool(activeTool.tool);

                        // Check if aiming directly at a Skeleton NPC so Axe/Knife also engage Melee Combat cleanly
                        bool aimingSkeleton = false;
                        for (const SkeletonNpc& sk : skeletons_) {
                            const glm::vec3 toSk = (sk.pos + glm::vec3{0.0f, 1.0f, 0.0f}) - eyePos;
                            const f32 dist = glm::length(toSk);
                            if (dist < 3.6f && dist > 1e-4f && glm::dot(toSk / dist, lookDir) > 0.82f) {
                                aimingSkeleton = true;
                                break;
                            }
                        }
                        if (holdingSword || (aimingSkeleton && (holdingAxe || holdingKnife))) {
                            combatLmbPressed_ = true;
                            break;
                        }

                        const f32 cropMaxDist = plantHit.has_value() ? plantHit->distance : plantMaxDist;
                        const auto cropHit = cropSystem_.raycast(eyePos, lookDir, cropMaxDist);

                        // Holding Flint Knife: realistic two-handed stalk-grab + horizontal slicing cut
                        // on Cattails, Reeds, Tall Grass, Ferns, Bushes, Wild Flowers & Rice Crops!
                        if (holdingKnife) {
                            if (cropHit.has_value() || plantHit.has_value()) {
                                if (playerActionAnim_ != PlayerActionAnim::KnifeCut || playerSwingTimer_ <= 0.14f) {
                                    startPlayerAction(PlayerActionAnim::KnifeCut, 0.52f);
                                    knifePendingImpact_ = true;
                                }
                                break;
                            }
                            if (lpHit.has_value()) {
                                startPlayerAction(PlayerActionAnim::KnifeCut, 0.52f);
                                knifePendingImpact_ = false;
                                const bool shiftHeld = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0U;
                                LogPileEntity& lp = logPiles_[lpHit->index];
                                if (shiftHeld || lp.count <= 1U) {
                                    logPiles_[lpHit->index] = logPiles_.back();
                                    logPiles_.pop_back();
                                } else {
                                    --lp.count;
                                }
                            } else if (cfHit.has_value()) {
                                startPlayerAction(PlayerActionAnim::KnifeCut, 0.52f);
                                knifePendingImpact_ = false;
                                const glm::ivec3 cfPos = campfires_[cfHit->index].blockPos;
                                thermoSystem_.removeEmitterAt(cfPos);
                                campfires_[cfHit->index] = campfires_.back();
                                campfires_.pop_back();
                            } else if (gbHit.has_value()) {
                                startPlayerAction(PlayerActionAnim::KnifeCut, 0.52f);
                                knifePendingImpact_ = false;
                                ghostBlueprints_[gbHit->index] = ghostBlueprints_.back();
                                ghostBlueprints_.pop_back();
                            } else if (hit.has_value()) {
                                if (activeGameMode_ == GameMode::Survival) {
                                    if (playerSwingTimer_ <= 0.08f) {
                                        startPlayerAction(PlayerActionAnim::KnifeCut, 0.44f);
                                        knifePendingImpact_ = false;
                                        bool broke = false;
                                        applySurvivalHandHitToBlock(hit->blockPos, hit->faceNormal, broke);
                                    }
                                } else {
                                    startPlayerAction(PlayerActionAnim::KnifeCut, 0.52f);
                                    knifePendingImpact_ = false;
                                    breakVoxelBlock(hit->blockPos);
                                }
                            } else {
                                if (playerActionAnim_ != PlayerActionAnim::KnifeCut || playerSwingTimer_ <= 0.14f) {
                                    startPlayerAction(PlayerActionAnim::KnifeCut, 0.52f);
                                    knifePendingImpact_ = false;
                                }
                            }
                            break;
                        }

                        if (cropHit.has_value()) {
                            if (const auto removed = cropSystem_.removeAt(cropHit->soilPos); removed.has_value()) {
                                startPlayerAction(
                                    holdingAxe ? PlayerActionAnim::AxeAttack : PlayerActionAnim::GenericSwing,
                                    holdingAxe ? 0.42f : 0.32f);
                                if (removed->stage >= kRiceStageCount - 1U) {
                                    showToast("HARVESTED MATURE RICE! (STAGE 10/10)");
                                } else {
                                    char buf[96]{};
                                    std::snprintf(
                                        buf,
                                        sizeof(buf),
                                        "REMOVED RICE (STAGE %u/10 - %s)",
                                        static_cast<unsigned>(removed->stage + 1U),
                                        riceStageName(removed->stage));
                                    showToast(buf);
                                }
                            }
                            break;
                        }

                        // Real 3D Tree Trunk Chopping (3-5 two-handed blows depending on Axe tier!)
                        if (treeHit.has_value()) {
                            if (holdingAxe) {
                                if (playerActionAnim_ != PlayerActionAnim::AxeChop || playerSwingTimer_ <= 0.16f) {
                                    startPlayerAction(PlayerActionAnim::AxeChop, 0.78f);
                                    axePendingImpact_ = true;
                                    axeImpactIsLogPile_ = false;
                                    axeImpactTreeEntity_ = treeHit->entity;
                                    axeImpactTreePoint_ = treeHit->hitPoint;
                                }
                            } else {
                                startPlayerAction(PlayerActionAnim::GenericSwing, 0.32f);
                                showToast("EQUIP AN AXE TO CHOP TREES", 2.2f);
                            }
                            break;
                        }

                        // Holding a Shovel (MetalShovel):
                        // - Aiming at a solid block -> Two-Handed Thrust-Scoop-Flick Dig (1-3 hits on earth + 3D cracks!)
                        if (holdingShovel) {
                            const bool targetIsSolidBlock =
                                !plantHit.has_value() && !lpHit.has_value() && !cfHit.has_value() && !gbHit.has_value() &&
                                hit.has_value();

                            if (targetIsSolidBlock) {
                                if (playerActionAnim_ != PlayerActionAnim::ShovelDig || playerSwingTimer_ <= 0.14f) {
                                    startPlayerAction(PlayerActionAnim::ShovelDig, 0.62f);
                                    shovelPendingImpact_ = true;
                                    shovelImpactBlockPos_ = hit->blockPos;
                                    shovelImpactFaceNormal_ = hit->faceNormal;
                                }
                                break;
                            }

                            if (ptHit.has_value()) {
                            startPlayerAction(PlayerActionAnim::GenericSwing, 0.28f);
                            const PlacedTorchEntity taken = placedTorches_[ptHit->index];
                            placedTorches_[ptHit->index] = placedTorches_.back();
                            placedTorches_.pop_back();
                            (void)addItemToHotbar(HotbarItem::fromTool(
                                taken.lit ? ToolKind::TorchLit : ToolKind::TorchUnlit,
                                MetalType::Flint,
                                1U));
                        } else if (plantHit.has_value()) {
                                startPlayerAction(PlayerActionAnim::GenericSwing, 0.32f);
                                removePlant(*plantHit);
                            } else if (lpHit.has_value()) {
                                startPlayerAction(PlayerActionAnim::GenericSwing, 0.32f);
                                const bool shiftHeld = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0U;
                                LogPileEntity& lp = logPiles_[lpHit->index];
                                if (shiftHeld || lp.count <= 1U) {
                                    logPiles_[lpHit->index] = logPiles_.back();
                                    logPiles_.pop_back();
                                } else {
                                    --lp.count;
                                }
                            } else if (cfHit.has_value()) {
                                startPlayerAction(PlayerActionAnim::GenericSwing, 0.32f);
                                const glm::ivec3 cfPos = campfires_[cfHit->index].blockPos;
                                thermoSystem_.removeEmitterAt(cfPos);
                                campfires_[cfHit->index] = campfires_.back();
                                campfires_.pop_back();
                            } else if (gbHit.has_value()) {
                                startPlayerAction(PlayerActionAnim::GenericSwing, 0.32f);
                                ghostBlueprints_[gbHit->index] = ghostBlueprints_.back();
                                ghostBlueprints_.pop_back();
                            } else {
                                if (playerActionAnim_ != PlayerActionAnim::ShovelDig || playerSwingTimer_ <= 0.14f) {
                                    startPlayerAction(PlayerActionAnim::ShovelDig, 0.62f);
                                    shovelPendingImpact_ = false;
                                }
                            }
                            break;
                        }

                        // Holding a Hoe (MetalHoe):
                        // - LMB on earth/soil block -> Two-Handed Chop-and-Pull Hoe swing (3A)
                        if (holdingHoe) {
                            const bool targetIsSolidBlock =
                                !plantHit.has_value() && !lpHit.has_value() && !cfHit.has_value() && !gbHit.has_value() &&
                                hit.has_value();

                            if (targetIsSolidBlock) {
                                if (playerActionAnim_ != PlayerActionAnim::HoeTill || playerSwingTimer_ <= 0.14f) {
                                    startPlayerAction(PlayerActionAnim::HoeTill, 0.64f);
                                    hoePendingImpact_ = true;
                                    hoeImpactIsTill_ = false;
                                    hoeImpactBlockPos_ = hit->blockPos;
                                    hoeImpactFaceNormal_ = hit->faceNormal;
                                }
                                break;
                            }

                            if (ptHit.has_value()) {
                            startPlayerAction(PlayerActionAnim::GenericSwing, 0.28f);
                            const PlacedTorchEntity taken = placedTorches_[ptHit->index];
                            placedTorches_[ptHit->index] = placedTorches_.back();
                            placedTorches_.pop_back();
                            (void)addItemToHotbar(HotbarItem::fromTool(
                                taken.lit ? ToolKind::TorchLit : ToolKind::TorchUnlit,
                                MetalType::Flint,
                                1U));
                        } else if (plantHit.has_value()) {
                                startPlayerAction(PlayerActionAnim::HoeTill, 0.64f);
                                hoePendingImpact_ = false;
                                removePlant(*plantHit);
                            } else if (lpHit.has_value()) {
                                startPlayerAction(PlayerActionAnim::GenericSwing, 0.32f);
                                const bool shiftHeld = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0U;
                                LogPileEntity& lp = logPiles_[lpHit->index];
                                if (shiftHeld || lp.count <= 1U) {
                                    logPiles_[lpHit->index] = logPiles_.back();
                                    logPiles_.pop_back();
                                } else {
                                    --lp.count;
                                }
                            } else if (cfHit.has_value()) {
                                startPlayerAction(PlayerActionAnim::GenericSwing, 0.32f);
                                const glm::ivec3 cfPos = campfires_[cfHit->index].blockPos;
                                thermoSystem_.removeEmitterAt(cfPos);
                                campfires_[cfHit->index] = campfires_.back();
                                campfires_.pop_back();
                            } else if (gbHit.has_value()) {
                                startPlayerAction(PlayerActionAnim::GenericSwing, 0.32f);
                                ghostBlueprints_[gbHit->index] = ghostBlueprints_.back();
                                ghostBlueprints_.pop_back();
                            } else {
                                if (playerActionAnim_ != PlayerActionAnim::HoeTill || playerSwingTimer_ <= 0.14f) {
                                    startPlayerAction(PlayerActionAnim::HoeTill, 0.64f);
                                    hoePendingImpact_ = false;
                                }
                            }
                            break;
                        }

                        // Holding a Pickaxe (MetalPickaxe):
                        // - Aiming at a solid voxel block -> Two-Handed Overhead Wind-Up Mine (3-5 hits by tier!)
                        // - Aiming at plants / props -> Quick action without delaying plant removal
                        if (holdingPickaxe) {
                            const auto reefHit = raycastGroundProp(eyePos, lookDir, plantMaxDist);
                            const bool hitReefProp = reefHit.has_value() && isReefPropKind(reefHit->kind);
                            const bool targetIsSolidBlock =
                                !hitReefProp && !plantHit.has_value() && !lpHit.has_value() && !cfHit.has_value() && !gbHit.has_value() &&
                                hit.has_value();

                            if (targetIsSolidBlock) {
                                // Don't interrupt an active overhead pickaxe wind-up before impact
                                if (playerActionAnim_ != PlayerActionAnim::PickaxeMine || playerSwingTimer_ <= 0.16f) {
                                    startPlayerAction(PlayerActionAnim::PickaxeMine, 0.76f);
                                    pickaxePendingImpact_ = true;
                                    pickaxeImpactBlockPos_ = hit->blockPos;
                                    pickaxeImpactFaceNormal_ = hit->faceNormal;
                                }
                                break;
                            }

                            if (hitReefProp) {
                                startPlayerAction(PlayerActionAnim::PickaxeMine, 0.56f);
                                pickaxePendingImpact_ = false;
                                const auto rit = columnGroundProps_.find(reefHit->column);
                                if (rit != columnGroundProps_.end() && registry_.valid(rit->second)) {
                                    auto& gp = registry_.get<ColumnGroundProps>(rit->second);
                                    if (reefHit->index < gp.props.size()) {
                                        const u64 rmKey = gp.props[reefHit->index].key;
                                        pickedGroundPropKeys_.insert(rmKey);
                                        if (isFloraPropKind(reefHit->kind)) {
                                            floraGrowth_.recordUproot(rmKey);
                                        }
                                        gp.props[reefHit->index] = gp.props.back();
                                        gp.props.pop_back();
                                        particleRng_ ^= (particleRng_ << 13U);
                                        particleRng_ ^= (particleRng_ >> 17U);
                                        particleRng_ ^= (particleRng_ << 5U);
                                        spawnVoronoiChipBurst(reefHit->blockPos, glm::ivec3{0, 1, 0}, BlockId::Limestone, particleRng_, 6U, fractureShards_);
                                    }
                                }
                                break;
                            }

                            if (ptHit.has_value()) {
                            startPlayerAction(PlayerActionAnim::GenericSwing, 0.28f);
                            const PlacedTorchEntity taken = placedTorches_[ptHit->index];
                            placedTorches_[ptHit->index] = placedTorches_.back();
                            placedTorches_.pop_back();
                            (void)addItemToHotbar(HotbarItem::fromTool(
                                taken.lit ? ToolKind::TorchLit : ToolKind::TorchUnlit,
                                MetalType::Flint,
                                1U));
                        } else if (plantHit.has_value()) {
                                startPlayerAction(PlayerActionAnim::GenericSwing, 0.32f);
                                const bool isHardC = !plantHit->isLilyPad && PlantLayer::isHardCoralLayer(plantHit->layer);
                                const glm::ivec3 pbp = plantHit->blockPos;
                                removePlant(*plantHit);
                                if (isHardC) {
                                    particleRng_ ^= (particleRng_ << 13U);
                                    particleRng_ ^= (particleRng_ >> 17U);
                                    particleRng_ ^= (particleRng_ << 5U);
                                    spawnVoronoiChipBurst(pbp, glm::ivec3{0, 1, 0}, BlockId::Limestone, particleRng_, 5U, fractureShards_);
                                }
                            } else if (lpHit.has_value()) {
                                startPlayerAction(PlayerActionAnim::GenericSwing, 0.32f);
                                const bool shiftHeld = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0U;
                                LogPileEntity& lp = logPiles_[lpHit->index];
                                if (shiftHeld || lp.count <= 1U) {
                                    logPiles_[lpHit->index] = logPiles_.back();
                                    logPiles_.pop_back();
                                } else {
                                    --lp.count;
                                }
                            } else if (cfHit.has_value()) {
                                startPlayerAction(PlayerActionAnim::GenericSwing, 0.32f);
                                const glm::ivec3 cfPos = campfires_[cfHit->index].blockPos;
                                thermoSystem_.removeEmitterAt(cfPos);
                                campfires_[cfHit->index] = campfires_.back();
                                campfires_.pop_back();
                            } else if (gbHit.has_value()) {
                                startPlayerAction(PlayerActionAnim::GenericSwing, 0.32f);
                                ghostBlueprints_[gbHit->index] = ghostBlueprints_.back();
                                ghostBlueprints_.pop_back();
                            } else {
                                // Swinging pickaxe in air still plays the overhead mining arc cleanly
                                if (playerActionAnim_ != PlayerActionAnim::PickaxeMine || playerSwingTimer_ <= 0.16f) {
                                    startPlayerAction(PlayerActionAnim::PickaxeMine, 0.76f);
                                    pickaxePendingImpact_ = false;
                                }
                            }
                            break;
                        }

                        // Holding an Axe (FlintAxe / MetalAxe):
                        // - Aiming at Wood (Log / Planks / LogPile) -> Two-Handed Wind-Up Wood Chop (breaks right at impact!)
                        // - Aiming elsewhere / air -> Crisp Diagonal Normal Attack Strike!
                        if (holdingAxe) {
                            const bool targetIsWoodPile = !plantHit.has_value() && lpHit.has_value();
                            const bool targetIsWoodBlock =
                                !plantHit.has_value() && !lpHit.has_value() && !cfHit.has_value() && !gbHit.has_value() &&
                                hit.has_value() && isWoodBlock(hit->block);

                            if (targetIsWoodPile || targetIsWoodBlock) {
                                // Don't interrupt an active two-handed wind-up before impact
                                if (playerActionAnim_ != PlayerActionAnim::AxeChop || playerSwingTimer_ <= 0.16f) {
                                    startPlayerAction(PlayerActionAnim::AxeChop, 0.78f);
                                    axePendingImpact_ = true;
                                    axeImpactTreeEntity_ = entt::null;
                                    axeImpactIsLogPile_ = targetIsWoodPile;
                                    axeImpactBlockPos_ = targetIsWoodPile ? lpHit->blockPos : hit->blockPos;
                                }
                                break;
                            }

                            // Normal Combat / Quick Strike (diagonal overhead cleave)
                            if (playerActionAnim_ != PlayerActionAnim::AxeChop || playerSwingTimer_ <= 0.16f) {
                                startPlayerAction(PlayerActionAnim::AxeAttack, 0.42f);
                            }
                            if (ptHit.has_value()) {
                            startPlayerAction(PlayerActionAnim::GenericSwing, 0.28f);
                            const PlacedTorchEntity taken = placedTorches_[ptHit->index];
                            placedTorches_[ptHit->index] = placedTorches_.back();
                            placedTorches_.pop_back();
                            (void)addItemToHotbar(HotbarItem::fromTool(
                                taken.lit ? ToolKind::TorchLit : ToolKind::TorchUnlit,
                                MetalType::Flint,
                                1U));
                        } else if (plantHit.has_value()) {
                                removePlant(*plantHit);
                            } else if (cfHit.has_value()) {
                                const glm::ivec3 cfPos = campfires_[cfHit->index].blockPos;
                                thermoSystem_.removeEmitterAt(cfPos);
                                campfires_[cfHit->index] = campfires_.back();
                                campfires_.pop_back();
                            } else if (gbHit.has_value()) {
                                ghostBlueprints_[gbHit->index] = ghostBlueprints_.back();
                                ghostBlueprints_.pop_back();
                            } else if (hit.has_value()) {
                                if (activeGameMode_ == GameMode::Survival) {
                                    bool broke = false;
                                    applySurvivalHandHitToBlock(hit->blockPos, hit->faceNormal, broke);
                                } else {
                                    breakVoxelBlock(hit->blockPos);
                                }
                            }
                            break;
                        }

                        if (ptHit.has_value()) {
                            startPlayerAction(PlayerActionAnim::GenericSwing, 0.28f);
                            const PlacedTorchEntity taken = placedTorches_[ptHit->index];
                            placedTorches_[ptHit->index] = placedTorches_.back();
                            placedTorches_.pop_back();
                            (void)addItemToHotbar(HotbarItem::fromTool(
                                taken.lit ? ToolKind::TorchLit : ToolKind::TorchUnlit,
                                MetalType::Flint,
                                1U));
                        } else if (const auto reefHit = raycastGroundProp(eyePos, lookDir, plantMaxDist);
                                   reefHit.has_value() && (isReefPropKind(reefHit->kind) || isFloraPropKind(reefHit->kind))) {
                            startPlayerAction(PlayerActionAnim::GenericSwing, 0.32f);
                            if (isHardReefPropKind(reefHit->kind) && activeGameMode_ == GameMode::Survival) {
                                showToast("USE A PICKAXE TO HARVEST HARD CORAL", 2.0f);
                            } else {
                                const auto rit = columnGroundProps_.find(reefHit->column);
                                if (rit != columnGroundProps_.end() && registry_.valid(rit->second)) {
                                    auto& gp = registry_.get<ColumnGroundProps>(rit->second);
                                    if (reefHit->index < gp.props.size()) {
                                        const u64 rmKey = gp.props[reefHit->index].key;
                                        pickedGroundPropKeys_.insert(rmKey);
                                        if (isFloraPropKind(reefHit->kind)) {
                                            floraGrowth_.recordUproot(rmKey);
                                        }
                                        gp.props[reefHit->index] = gp.props.back();
                                        gp.props.pop_back();
                                        particleRng_ ^= (particleRng_ << 13U);
                                        particleRng_ ^= (particleRng_ >> 17U);
                                        particleRng_ ^= (particleRng_ << 5U);
                                        const BlockId chipMat = isFloraPropKind(reefHit->kind) ? BlockId::Grass : BlockId::Limestone;
                                        spawnVoronoiChipBurst(reefHit->blockPos, glm::ivec3{0, 1, 0}, chipMat, particleRng_, 4U, fractureShards_);
                                    }
                                }
                            }
                        } else if (plantHit.has_value()) {
                            startPlayerAction(PlayerActionAnim::GenericSwing, 0.32f);
                            if (!plantHit->isLilyPad && PlantLayer::isHardCoralLayer(plantHit->layer) &&
                                activeGameMode_ == GameMode::Survival) {
                                showToast("USE A PICKAXE TO HARVEST HARD CORAL", 2.0f);
                            } else {
                                removePlant(*plantHit);
                            }
                        } else if (lpHit.has_value()) {
                            startPlayerAction(PlayerActionAnim::GenericSwing, 0.32f);
                            // Left-Click takes 1 log from stack (Shift+LMB removes entire pile!)
                            const bool shiftHeld = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0U;
                            LogPileEntity& lp = logPiles_[lpHit->index];
                            if (shiftHeld || lp.count <= 1U) {
                                logPiles_[lpHit->index] = logPiles_.back();
                                logPiles_.pop_back();
                            } else {
                                --lp.count;
                            }
                        } else if (cfHit.has_value()) {
                            startPlayerAction(PlayerActionAnim::GenericSwing, 0.32f);
                            const glm::ivec3 cfPos = campfires_[cfHit->index].blockPos;
                            thermoSystem_.removeEmitterAt(cfPos);
                            campfires_[cfHit->index] = campfires_.back();
                            campfires_.pop_back();
                        } else if (gbHit.has_value()) {
                            startPlayerAction(PlayerActionAnim::GenericSwing, 0.32f);
                            // Cancel / remove Ghost Blueprint
                            ghostBlueprints_[gbHit->index] = ghostBlueprints_.back();
                            ghostBlueprints_.pop_back();
                        } else if (hit.has_value()) {
                            if (activeGameMode_ == GameMode::Survival) {
                                // Enforce swing cooldown so clicking cannot bypass bare-hand mining duration!
                                if (playerSwingTimer_ <= 0.06f) {
                                    startPlayerAction(PlayerActionAnim::GenericSwing, 0.40f);
                                    bool broke = false;
                                    applySurvivalHandHitToBlock(hit->blockPos, hit->faceNormal, broke);
                                }
                            } else {
                                startPlayerAction(PlayerActionAnim::GenericSwing, 0.32f);
                                breakVoxelBlock(hit->blockPos);
                            }
                        } else {
                            startPlayerAction(PlayerActionAnim::GenericSwing, 0.32f);
                        }
                    } else if (ev.button.button == SDL_BUTTON_RIGHT) {
                        if (equipAnimPhase_ != EquipAnimPhase::None) {
                            break;
                        }
                        const HotbarItem heldItem = activeHeldHotbarItem();
                        const bool shiftHeld = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0U;

                        // Vintage Story Ground Storage & Wall-Leaning Tools:
                        // 1) Shift + RMB while holding any Tool / Weapon / Resource places on floor (2x2 / pile) or leans against wall!
                        if (shiftHeld && canPlaceItemOnGround(heldItem) &&
                            !gbHit.has_value() && !cfHit.has_value() && !ptHit.has_value() && !lpHit.has_value() &&
                            hit.has_value() && hit->distance <= 4.6f) {
                            (void)tryPlaceHeldItemInWorld(true);
                            break;
                        }
                        // 2) RMB with empty hand (without Shift) picks up a placed ground item or wall-leaned tool!
                        if (!shiftHeld && heldItem.isEmpty() &&
                            !gbHit.has_value() && !cfHit.has_value() && !ptHit.has_value() && !lpHit.has_value()) {
                            const f32 giMaxDist = hit.has_value() ? std::min(hit->distance + 0.08f, 4.6f) : 4.6f;
                            if (const auto giHit = groundStorage_.raycast(eyePos, lookDir, giMaxDist); giHit.has_value()) {
                                (void)tryPickupPlacedGroundItem(giHit->id, false);
                                break;
                            }
                        }

                        if (heldItem.isTool() && heldItem.tool == ToolKind::FishingRod) {
                            rmbHeld_ = true;
                            fishingRmbPressed_ = true;
                            break; // RMB charges/casts bobber, hooks on bite, or releases line!
                        }
                        if (heldItem.isTool() && heldItem.tool == ToolKind::Paintbrush) {
                            pickPaintColorAtCrosshair();
                            break;
                        }
                        // Holding Wild Berries / Wild Mushroom / Wild Herbs + RMB (without Shift) eats to restore Hunger!
                        if (!shiftHeld && heldItem.isResource() && isEdibleFoodItem(heldItem.tool) &&
                            !gbHit.has_value() && !cfHit.has_value() && !ptHit.has_value() && !lpHit.has_value()) {
                            if (playerHunger_ >= 99.5f) {
                                showToast("ALREADY FULL", 1.3f);
                            } else {
                                const f32 restore = edibleFoodRestore(heldItem.tool);
                                playerHunger_ = std::min(100.0f, playerHunger_ + restore);
                                if (activeGameMode_ == GameMode::Survival) {
                                    consumeActiveHotbarItem();
                                }
                                startPlayerAction(PlayerActionAnim::GenericSwing, 0.30f);
                                soundSystem_.emitPulse(playerPos_, 1.8f, SoundCategory::Footstep, false);
                                char eatMsg[96]{};
                                std::snprintf(
                                    eatMsg,
                                    sizeof(eatMsg),
                                    "ATE %s  (+%d HUNGER)",
                                    toolKindName(heldItem.tool),
                                    static_cast<int>(std::lround(restore)));
                                showToast(eatMsg, 1.8f);
                            }
                            break;
                        }
                        const BlockId heldSlot = heldItem.isBlock() ? heldItem.block : BlockId::Air;
                        const std::optional<u8> heldLogSpecies = logSpeciesForBlock(heldSlot);

                        // Holding a melee weapon + RMB always engages Guard / Parry (even while sneaking with Shift!)
                        if (activePlayerMeleeWeapon() != nullptr &&
                            !gbHit.has_value() && !cfHit.has_value() && !lpHit.has_value()) {
                            rmbHeld_ = true;
                            break;
                        }

                        // Holding a Metal Hoe + RMB on any tillable soil block plays HoeTill & converts to Farmland at impact!
                        if (heldItem.isTool() && heldItem.tool == ToolKind::MetalHoe &&
                            hit.has_value() && !shiftHeld && isTillableSoilBlock(hit->block)) {
                            const glm::ivec3 bp = hit->blockPos;
                            if (!isSolidBlock(world_->getBlock(bp.x, bp.y + 1, bp.z))) {
                                if (playerActionAnim_ != PlayerActionAnim::HoeTill || playerSwingTimer_ <= 0.14f) {
                                    startPlayerAction(PlayerActionAnim::HoeTill, 0.64f);
                                    hoePendingImpact_ = true;
                                    hoeImpactIsTill_ = true;
                                    hoeImpactBlockPos_ = bp;
                                    hoeImpactFaceNormal_ = hit->faceNormal;
                                }
                            }
                            break;
                        }

                        // RMB on Ghost Blueprint fills required Stone / Log until 100% built!
                        if (gbHit.has_value() && !cfHit.has_value() && !lpHit.has_value()) {
                            GhostBlueprintEntity& gb = ghostBlueprints_[gbHit->index];
                            bool added = false;
                            if (gb.stonesAdded < gb.stonesRequired &&
                                (matchesMaterialCategory(heldSlot, MaterialCategory::Stone) ||
                                 heldItem.tool == ToolKind::Cobblestone)) {
                                ++gb.stonesAdded;
                                added = true;
                            } else if (gb.logsAdded < gb.logsRequired &&
                                       matchesMaterialCategory(heldSlot, MaterialCategory::Log)) {
                                ++gb.logsAdded;
                                if (heldLogSpecies.has_value()) {
                                    gb.lastLogSpecies = *heldLogSpecies;
                                }
                                added = true;
                            }
                            if (added) {
                                consumeActiveHotbarItem();
                                startPlayerAction(PlayerActionAnim::GenericSwing, 0.32f);
                                if (gb.stonesAdded >= gb.stonesRequired && gb.logsAdded >= gb.logsRequired) {
                                    const GhostBlueprintEntity finished = gb;
                                    ghostBlueprints_[gbHit->index] = ghostBlueprints_.back();
                                    ghostBlueprints_.pop_back();
                                    if (finished.kind == BlueprintKind::Campfire) {
                                        campfires_.push_back(CampfireEntity{
                                            finished.blockPos,
                                            finished.worldPos,
                                            finished.yawRad,
                                            false, // Starts UNLIT (RMB to ignite!)
                                            1.0f,
                                            0.0f,
                                            0.0f,
                                            0.0f,
                                        });
                                    }
                                }
                            }
                            break;
                        }

                        if (ptHit.has_value() && !lpHit.has_value()) {
                            PlacedTorchEntity& pt = placedTorches_[ptHit->index];
                            if (pt.lit && heldItem.isTool() && heldItem.tool == ToolKind::TorchUnlit) {
                                rmbHeld_ = true;
                                fireSession_ = FireStartSession{
                                    FireSessionGoal::LightTorchFromPlacedTorch,
                                    FireActionKind::TorchDip,
                                    pt.blockPos,
                                    pt.worldPos + glm::vec3{0.0f, 0.35f, 0.0f},
                                    0.0f,
                                    1.55f,
                                    0.0f,
                                    "LIGHTING TORCH",
                                };
                            } else if (!pt.lit && heldItem.isTool() &&
                                       (heldItem.tool == ToolKind::Firestarter ||
                                        heldItem.tool == ToolKind::FlintAndSteel ||
                                        heldItem.tool == ToolKind::TorchLit)) {
                                rmbHeld_ = true;
                                const bool isFlint = (heldItem.tool == ToolKind::FlintAndSteel);
                                const bool isSpin = (heldItem.tool == ToolKind::Firestarter);
                                fireSession_ = FireStartSession{
                                    FireSessionGoal::LightPlacedTorchWithTool,
                                    isFlint ? FireActionKind::FlintStrike
                                            : (isSpin ? FireActionKind::FirestarterSpin : FireActionKind::TorchDip),
                                    pt.blockPos,
                                    pt.worldPos + glm::vec3{0.0f, 0.35f, 0.0f},
                                    0.0f,
                                    isFlint ? 0.65f : (isSpin ? computeFirestarterDurationSec(smoothedWindSpeedMs_, smoothedWindShelter_) : 1.40f),
                                    0.0f,
                                    isFlint ? "STRIKING FLINT & STEEL" : (isSpin ? "SPINNING FIRESTARTER" : "LIGHTING TORCH"),
                                };
                            } else if (pt.lit && shiftHeld && heldItem.isEmpty()) {
                                pt.lit = false;
                                startPlayerAction(PlayerActionAnim::GenericSwing, 0.28f);
                                showToast("TORCH EXTINGUISHED", 1.8f);
                            }
                            break;
                        }

                        if (cfHit.has_value() && !lpHit.has_value()) {
                            CampfireEntity& cf = campfires_[cfHit->index];
                            if (heldLogSpecies.has_value() && cf.fuel < 0.98f) {
                                cf.fuel = std::min(1.0f, cf.fuel + 0.50f);
                                cf.charAmount *= 0.35f;
                                consumeActiveHotbarItem();
                                startPlayerAction(PlayerActionAnim::GenericSwing, 0.32f);
                            } else if (!cf.lit) {
                                if (cf.fuel <= 0.04f) {
                                    showToast("CAMPFIRE OUT OF FUEL - ADD LOGS FIRST", 2.2f);
                                } else if (heldItem.isTool() && heldItem.tool == ToolKind::Firestarter) {
                                    rmbHeld_ = true;
                                    fireSession_ = FireStartSession{
                                        FireSessionGoal::LightCampfireWithFirestarter,
                                        FireActionKind::FirestarterSpin,
                                        cf.blockPos,
                                        cf.worldPos,
                                        0.0f,
                                        computeFirestarterDurationSec(smoothedWindSpeedMs_, smoothedWindShelter_),
                                        0.0f,
                                        "SPINNING FIRESTARTER",
                                    };
                                } else if (heldItem.isTool() && heldItem.tool == ToolKind::FlintAndSteel) {
                                    rmbHeld_ = true;
                                    fireSession_ = FireStartSession{
                                        FireSessionGoal::LightCampfireWithFlintSteel,
                                        FireActionKind::FlintStrike,
                                        cf.blockPos,
                                        cf.worldPos,
                                        0.0f,
                                        0.70f,
                                        0.0f,
                                        "STRIKING FLINT & STEEL",
                                    };
                                } else if (heldItem.isTool() && heldItem.tool == ToolKind::TorchLit) {
                                    rmbHeld_ = true;
                                    fireSession_ = FireStartSession{
                                        FireSessionGoal::LightCampfireWithTorch,
                                        FireActionKind::TorchDip,
                                        cf.blockPos,
                                        cf.worldPos,
                                        0.0f,
                                        1.45f,
                                        0.0f,
                                        "IGNITING CAMPFIRE",
                                    };
                                } else {
                                    showToast("NEED FIRESTARTER, FLINT & STEEL, OR LIT TORCH TO LIGHT", 2.6f);
                                }
                            } else {
                                // Campfire is LIT!
                                if (heldItem.isTool() && heldItem.tool == ToolKind::TorchUnlit) {
                                    rmbHeld_ = true;
                                    fireSession_ = FireStartSession{
                                        FireSessionGoal::LightTorchFromCampfire,
                                        FireActionKind::TorchDip,
                                        cf.blockPos,
                                        cf.worldPos,
                                        0.0f,
                                        1.55f,
                                        0.0f,
                                        "LIGHTING TORCH",
                                    };
                                } else if (shiftHeld && heldItem.isEmpty()) {
                                    cf.lit = false;
                                    thermoSystem_.removeEmitterAt(cf.blockPos);
                                    startPlayerAction(PlayerActionAnim::GenericSwing, 0.32f);
                                    showToast("CAMPFIRE EXTINGUISHED", 2.0f);
                                }
                            }
                            break;
                        }
                        if (lpHit.has_value() && heldLogSpecies.has_value()) {
                            LogPileEntity& lp = logPiles_[lpHit->index];
                            if (lp.species == *heldLogSpecies && lp.count < 16U) {
                                ++lp.count;
                                consumeActiveHotbarItem();
                                startPlayerAction(PlayerActionAnim::GenericSwing, 0.32f);
                            } else {
                                const glm::ivec3 dst = lp.blockPos + lpHit->faceNormal;
                                const bool occupied = std::any_of(
                                    logPiles_.begin(),
                                    logPiles_.end(),
                                    [&](const LogPileEntity& other) noexcept { return other.blockPos == dst; });
                                if (!occupied && !isSolidBlock(world_->getBlock(dst.x, dst.y, dst.z))) {
                                    const bool alongX = (std::abs(lookDir.x) < std::abs(lookDir.z));
                                    logPiles_.push_back(LogPileEntity{
                                        dst,
                                        glm::vec3{static_cast<f32>(dst.x) + 0.5f, static_cast<f32>(dst.y), static_cast<f32>(dst.z) + 0.5f},
                                        *heldLogSpecies,
                                        1U,
                                        alongX,
                                    });
                                    consumeActiveHotbarItem();
                                    startPlayerAction(PlayerActionAnim::GenericSwing, 0.32f);
                                }
                            }
                            break;
                        }
                        if (!hit.has_value()) {
                            break;
                        }
                        // Place Torch (Lit or Unlit) on solid ground top or side walls!
                        if (heldItem.isTool() && isTorchTool(heldItem.tool) && hit->faceNormal.y >= 0) {
                            const glm::ivec3 dst = hit->blockPos + hit->faceNormal;
                            const bool occupied =
                                isSolidBlock(world_->getBlock(dst.x, dst.y, dst.z)) ||
                                std::any_of(placedTorches_.begin(), placedTorches_.end(), [&](const PlacedTorchEntity& t) noexcept {
                                    return t.blockPos == dst;
                                });
                            if (!occupied) {
                                glm::vec3 wp{
                                    static_cast<f32>(dst.x) + 0.5f,
                                    static_cast<f32>(dst.y),
                                    static_cast<f32>(dst.z) + 0.5f,
                                };
                                if (hit->faceNormal.y == 1) {
                                    wp.y = hit->boxMax.y;
                                } else {
                                    wp.x = static_cast<f32>(dst.x) + 0.5f - static_cast<f32>(hit->faceNormal.x) * 0.44f;
                                    wp.y = static_cast<f32>(dst.y) + 0.28f;
                                    wp.z = static_cast<f32>(dst.z) + 0.5f - static_cast<f32>(hit->faceNormal.z) * 0.44f;
                                }
                                placedTorches_.push_back(PlacedTorchEntity{
                                    dst,
                                    wp,
                                    hit->faceNormal,
                                    heldItem.tool == ToolKind::TorchLit,
                                    0.0f,
                                });
                                consumeActiveHotbarItem();
                                startPlayerAction(PlayerActionAnim::GenericSwing, 0.26f);
                            }
                            break;
                        }

                        // Shift+RMB with EMPTY hands opens the Build Blueprint Menu (never while holding a sword/tool/item!)
                        if (shiftHeld && heldItem.isEmpty()) {
                            const glm::ivec3 dst = hit->blockPos + hit->faceNormal;
                            const f32 baseY = (hit->faceNormal.y == 1)
                                ? hit->boxMax.y
                                : static_cast<f32>(dst.y);
                            const bool alongX = (std::abs(lookDir.x) < std::abs(lookDir.z));
                            openBuildMenu(dst, baseY, glm::radians(playerLookYawDeg_), alongX);
                            break;
                        }
                        // Place selected hotbar block (Full / Slab / Wall / Vertical Slab) with smart snap & double-slab merge!
                        const BlockId slotId = heldSlot;
                        if (isSolidBlock(slotId)) {
                            ResolvedBlockPlacement resolved = resolveBlockPlacement(*hit, eyePos, lookDir, slotId);
                            // Smart Scaffold Stacking & Length Extension:
                            // - RMB on TOP of a Scaffold stacks straight UP the tower (up to +24 blocks!)
                            // - RMB on SIDE of a Scaffold extends outward along that direction (up to 12 blocks!)
                            // - RMB on BOTTOM of a Scaffold drops straight DOWN (up to 16 blocks!)
                            if (isScaffold(slotId)) {
                                const bool scafShift = isScaffold(hit->block)
                                    ? isHalfYShifted(hit->block)
                                    : isHalfYShifted(resolved.block);
                                resolved.block = scafShift ? makeHalfYShifted(BlockId::Scaffold) : BlockId::Scaffold;
                                resolved.isMerge = false;
                                if (isScaffold(hit->block)) {
                                    const glm::ivec3 step = hit->faceNormal;
                                    const i32 maxScan = (step.y > 0) ? 24 : ((step.y < 0) ? 16 : 12);
                                    glm::ivec3 probe = hit->blockPos + step;
                                    for (i32 s = 0; s < maxScan; ++s) {
                                        const BlockId cur = world_->getBlock(probe.x, probe.y, probe.z);
                                        if (!isSolidBlock(cur)) {
                                            resolved.targetPos = probe;
                                            break;
                                        }
                                        if (!isScaffold(cur)) {
                                            break;
                                        }
                                        probe += step;
                                    }
                                }
                            }
                            const glm::ivec3 dst = resolved.targetPos;
                            BlockId placeId = resolved.block;
                            bool verticalBlocked = false;
                            if (!resolved.isMerge) {
                                const BlockId belowB = world_->getBlock(dst.x, dst.y - 1, dst.z);
                                const BlockId aboveB = world_->getBlock(dst.x, dst.y + 1, dst.z);
                                const bool belowProtrudes = isSolidBlock(belowB) && blockLocalBounds(belowB).maxY > 0.501f;
                                const bool aboveProtrudesDown = isHalfYShifted(aboveB) && blockLocalBounds(aboveB).minY < -0.001f;
                                // Never interpenetrate a full block below when extending sideways from a half-Y-shifted block
                                if (isHalfYShifted(placeId) && belowProtrudes) {
                                    placeId = clearHalfYShift(placeId);
                                }
                                // Never interpenetrate a half-Y-shifted block hanging into [dst.y+0.5..dst.y+1.0] from above
                                if (aboveProtrudesDown && blockLocalBounds(placeId).maxY > 0.501f) {
                                    if (!belowProtrudes && !isHalfYShifted(placeId)) {
                                        placeId = makeHalfYShifted(placeId);
                                    } else {
                                        verticalBlocked = true;
                                    }
                                }
                            }
                            const BlockLocalBounds bb = blockLocalBounds(placeId);
                            const f32 bMinX = static_cast<f32>(dst.x) + bb.minX;
                            const f32 bMaxX = static_cast<f32>(dst.x) + bb.maxX;
                            const f32 bMinY = static_cast<f32>(dst.y) + bb.minY;
                            const f32 bMaxY = static_cast<f32>(dst.y) + bb.maxY;
                            const f32 bMinZ = static_cast<f32>(dst.z) + bb.minZ;
                            const f32 bMaxZ = static_cast<f32>(dst.z) + bb.maxZ;
                            constexpr f32 kHalfW = 0.28f;
                            const f32 kHeight = playerCurrentHeight_ + 0.02f;
                            const bool overlapsPlayer =
                                !resolved.isMerge &&
                                (playerPos_.x + kHalfW > bMinX) &&
                                (playerPos_.x - kHalfW < bMaxX) &&
                                (playerPos_.z + kHalfW > bMinZ) &&
                                (playerPos_.z - kHalfW < bMaxZ) &&
                                (playerPos_.y + kHeight > bMinY) &&
                                (playerPos_.y < bMaxY);
                            if (!overlapsPlayer && !verticalBlocked) {
                                std::vector<CompletedChunkMesh> immediate;
                                if (world_->setBlock(dst.x, dst.y, dst.z, placeId, immediate)) {
                                    applyImmediateChunkMeshes(immediate);
                                    if (!resolved.isMerge) {
                                        soilSystem_.clearSoilAt(dst);
                                        dynamicWater_.onBlockPlaced(dst);
                                    }
                                    clearPlantsInCell(dst, bMinY - 0.15f, bMaxY + 0.1f);
                                    clearGroundPropsInCell(dst, bMinY - 0.15f, bMaxY + 0.1f);
                                    consumeActiveHotbarItem();
                                    startPlayerAction(PlayerActionAnim::GenericSwing, 0.32f);
                                }
                            }
                        }
                    } else if (ev.button.button == SDL_BUTTON_MIDDLE) {
                        if (activePlayerMeleeWeapon() != nullptr) {
                            combatStabPulse_ = true;
                            break;
                        }
                        BlockId rawPicked = BlockId::Air;
                        if (lpHit.has_value()) {
                            rawPicked = blockForLogSpecies(lpHit->species);
                        } else if (hit.has_value()) {
                            rawPicked = hit->block;
                        }
                        if (isSolidBlock(rawPicked)) {
                            const HotbarItem picked = HotbarItem::fromBlock(canonicalItemBlock(rawPicked));
                            bool foundExisting = false;
                            for (std::size_t i = 0; i < hotbar_.slots.size(); ++i) {
                                if (hotbar_.slots[i].sameItemKind(picked)) {
                                    hotbar_.selectedSlot = i;
                                    foundExisting = true;
                                    break;
                                }
                            }
                            if (!foundExisting && activeGameMode_ != GameMode::Survival) {
                                hotbar_.slots[hotbar_.selectedSlot] = picked;
                            }
                        }
                    }
                }
                break;
            case SDL_EVENT_MOUSE_BUTTON_UP:
                if (ev.button.button == SDL_BUTTON_LEFT) {
                    if (lmbHeld_) {
                        combatLmbReleased_ = true;
                    }
                    lmbHeld_ = false;
                    lmbHoldSec_ = 0.0f;
                } else if (ev.button.button == SDL_BUTTON_RIGHT) {
                    if (rmbHeld_) {
                        fishingRmbReleased_ = true;
                    }
                    rmbHeld_ = false;
                }
                if (topDownMode_ && ev.button.button == SDL_BUTTON_LEFT && activeNodeDrag_.has_value()) {
                    const ActiveNodeDrag finished = *activeNodeDrag_;
                    activeNodeDrag_.reset();
                    if (finished.currentPos.x != finished.originalPos.x ||
                        finished.currentPos.z != finished.originalPos.z) {
                        updateBakedStrokeNode(finished);
                    }
                }
                break;
            case SDL_EVENT_MOUSE_MOTION:
                if (radialWheelOpen_) {
                    if (mouseCaptured_) {
                        radialCursorOffset_ += glm::vec2{ev.motion.xrel, ev.motion.yrel} * 0.85f;
                    } else {
                        int fbW = 1280, fbH = 720;
                        SDL_GetWindowSizeInPixels(window_.get(), &fbW, &fbH);
                        const glm::vec2 fb = windowToFramebufferPos(ev.motion.x, ev.motion.y);
                        radialCursorOffset_ = fb - glm::vec2{static_cast<f32>(fbW) * 0.5f, static_cast<f32>(fbH) * 0.5f};
                    }
                    const f32 rLen = std::sqrt(radialCursorOffset_.x * radialCursorOffset_.x + radialCursorOffset_.y * radialCursorOffset_.y);
                    if (rLen > 125.0f) {
                        radialCursorOffset_ *= (125.0f / rLen);
                    }
                    if (rLen >= 20.0f) {
                        radialWheelHovered_ = radialSectorFromOffset(radialCursorOffset_);
                    }
                } else if (topDownMode_) {
                    const glm::vec2 fb = windowToFramebufferPos(ev.motion.x, ev.motion.y);
                    mouseFbX_ = fb.x;
                    mouseFbY_ = fb.y;
                    if (activeNodeDrag_.has_value()) {
                        if (const auto cell = pickTopDownGridCell(); cell.has_value()) {
                            activeNodeDrag_->currentPos.x = cell->x;
                            activeNodeDrag_->currentPos.z = cell->z;
                        }
                    }
                } else if (mouseCaptured_) {
                    constexpr f32 kSensitivity = 0.14f;
                    playerLookYawDeg_ += ev.motion.xrel * kSensitivity;
                    playerLookPitchDeg_ = std::clamp(playerLookPitchDeg_ - ev.motion.yrel * kSensitivity, -89.0f, 89.0f);
                    syncCameraToPlayer();
                }
                break;
            default:
                break;
        }
    }
}

bool App::isSoilNearWater(i32 wx, i32 wy, i32 wz) const noexcept {
    if (!world_) {
        return false;
    }
    const WaterForceSample w = world_->sampleWaterForce(static_cast<f32>(wx) + 0.5f, static_cast<f32>(wz) + 0.5f);
    if (w.hasWater || w.bankBlend > 0.05f) {
        return true;
    }
    // Check local Dynamic Voxel Water canals/ditches within 4 blocks!
    for (i32 dz = -4; dz <= 4; ++dz) {
        for (i32 dx = -4; dx <= 4; ++dx) {
            if (dx * dx + dz * dz > 16) {
                continue;
            }
            for (i32 dy = -1; dy <= 1; ++dy) {
                if (dynamicWater_.levelAt(glm::ivec3{wx + dx, wy + dy, wz + dz}) > 0U) {
                    return true;
                }
            }
        }
    }
    return false;
}

glm::vec3 App::playerEyePos() const noexcept {
    return playerPos_ + glm::vec3{0.0f, playerCurrentEyeHeight_ + playerStepVisualOffsetY_, 0.0f};
}

App::PlayerWaterSample App::samplePlayerWaterState() const noexcept {
    PlayerWaterSample out{};
    if (!world_) {
        return out;
    }

    // 1) Macro hydrology (Oceans + live Gerstner waves, Rivers + flow velocity, Lakes)
    const WaterForceSample ws = world_->sampleWaterForce(playerPos_.x, playerPos_.z);
    if (ws.hasWater) {
        f32 surfY = ws.waterSurfaceY;
        const BiomeId b = world_->sampleBiomeAt(playerPos_.x, playerPos_.z);
        if (b == BiomeId::DeepOcean || b == BiomeId::Ocean ||
            b == BiomeId::Beach || b == BiomeId::RockyCoast) {
            const f32 oceanExp = (b == BiomeId::DeepOcean) ? 1.0f : 0.92f;
            const WindSample wNow = windSystem_.sampleAt(playerPos_, elapsedSec_, nullptr, nullptr);
            surfY += evalOceanWaveHeight(
                glm::vec2{playerPos_.x, playerPos_.z},
                ws.depth,
                oceanExp,
                elapsedSec_,
                wNow.globalFlowDirXZ,
                wNow.globalSpeedMs);
        }
        if (playerPos_.y < surfY - 0.02f) {
            out.inWater = true;
            out.waterSurfaceY = surfY;
            out.submergeDepth = surfY - playerPos_.y;
            const glm::vec2 flowXZ{ws.flowVelocity.x, ws.flowVelocity.z};
            const f32 flowLen = glm::length(flowXZ);
            if (flowLen > 1e-4f) {
                out.flowVelXZ = (flowXZ / flowLen) * std::min(flowLen, 2.2f);
            }
        }
    }

    // 2) Local Dynamic Voxel Water (dug canals, flooded caves, player pools)
    const DynamicWaterSystem::DynamicWaterSample dynLo =
        dynamicWater_.sampleWaterAt(playerPos_ + glm::vec3{0.0f, 0.25f, 0.0f});
    const DynamicWaterSystem::DynamicWaterSample dynHi =
        dynamicWater_.sampleWaterAt(playerPos_ + glm::vec3{0.0f, 1.05f, 0.0f});
    auto considerDyn = [&](const DynamicWaterSystem::DynamicWaterSample& ds) noexcept {
        if (!ds.hasWater) return;
        if (!out.inWater || ds.surfaceY > out.waterSurfaceY) {
            out.inWater = true;
            out.waterSurfaceY = ds.surfaceY;
            out.submergeDepth = std::max(0.0f, ds.surfaceY - playerPos_.y);
        }
    };
    considerDyn(dynLo);
    considerDyn(dynHi);

    if (out.inWater) {
        out.canSwim = (out.submergeDepth >= 0.85f);
        out.eyesUnderwater = (playerEyePos().y < out.waterSurfaceY - 0.04f);
    }
    return out;
}

bool App::tryStartLedgeClimb(const glm::vec3& probeDirXZ, bool fromGround) noexcept {
    if (!world_ || playerFlyMode_ || playerClimbing_ || climbCooldownSec_ > 0.0f ||
        playerStance_ == PlayerStance::Prone) {
        return false;
    }
    const bool inWaterClimb = playerSwimming_;
    f32 waterSurfY = -1e9f;
    if (inWaterClimb) {
        const PlayerWaterSample ws = samplePlayerWaterState();
        // While diving deep underwater, Space swims upward rather than mantling submerged riverbed slabs!
        if (playerDiving_ && ws.submergeDepth > 1.55f) {
            return false;
        }
        waterSurfY = ws.waterSurfaceY;
    } else if (playerDiving_) {
        return false;
    }

    glm::vec3 dir{probeDirXZ.x, 0.0f, probeDirXZ.z};
    const f32 lenSq = glm::dot(dir, dir);
    if (lenSq < 1e-4f) {
        const f32 yawRad = glm::radians(playerLookYawDeg_);
        dir = glm::vec3{std::cos(yawRad), 0.0f, std::sin(yawRad)};
    } else {
        dir /= std::sqrt(lenSq);
    }

    // Measure actual ground floor directly beneath player so 0.5m dry-land slabs, rolling hills,
    // and 1.0m single dry blocks NEVER falsely trigger the 2-block climbing animation!
    f32 baseGroundY = playerPos_.y;
    if (!fromGround && !inWaterClimb) {
        // Scan down up to 1.6m to find the ground we jumped from
        for (f32 drop = 0.15f; drop <= 1.65f; drop += 0.15f) {
            if (playerCollidesAt(glm::vec3{playerPos_.x, playerPos_.y - drop, playerPos_.z}, 0.35f)) {
                baseGroundY = playerPos_.y - drop + 0.15f;
                break;
            }
        }
    }

    // On land: climb 1.5-block (block+slab) up to 2.25-block ledges (>= 1.38m), while NEVER false-triggering
    // on 0.5m single slabs or 1.0m normal jumpable blocks!
    // From water: allow climbing out onto BOTH low 0.5m shoreline slabs AND 1-2 block riverbanks/docks!
    const f32 minWallHeight = inWaterClimb ? 0.45f : 1.38f;
    const f32 minDeltaY = fromGround ? 1.35f : (inWaterClimb ? 0.40f : 0.52f);
    const f32 maxDeltaY = 2.28f;

    constexpr std::array<f32, 4> kProbeDists{{0.46f, 0.62f, 0.78f, 0.94f}};
    for (const f32 d : kProbeDists) {
        // Must have a solid vertical wall/bank face right in front of the player!
        // On land, a 0.5m dry slab is AIR at baseGroundY + 0.78m and is rejected immediately.
        // In water, probe from +0.28m..+0.96m so low shoreline slabs & riverbanks catch reliably!
        const f32 wallD = inWaterClimb ? std::max(0.32f, d - 0.14f) : std::min(d - 0.06f, 0.50f);
        const f32 wallX = playerPos_.x + dir.x * wallD;
        const f32 wallZ = playerPos_.z + dir.z * wallD;
        const f32 wallCheckY = inWaterClimb ? (baseGroundY + 0.28f) : (baseGroundY + 0.78f);
        const f32 wallCheckH = inWaterClimb ? 0.70f : 0.45f;
        if (!playerCollidesAt(glm::vec3{wallX, wallCheckY, wallZ}, wallCheckH)) {
            continue;
        }

        const f32 landX = playerPos_.x + dir.x * d;
        const f32 landZ = playerPos_.z + dir.z * d;

        for (f32 deltaY = minDeltaY; deltaY <= maxDeltaY + 0.02f; deltaY += 0.14f) {
            const f32 candY = playerPos_.y + deltaY;
            const bool fitsStand = !playerCollidesAt(glm::vec3{landX, candY, landZ}, 1.78f);
            const bool fitsCrouch = !fitsStand && !playerCollidesAt(glm::vec3{landX, candY, landZ}, 1.28f);
            if (!fitsStand && !fitsCrouch) {
                continue;
            }
            // Confirm real solid top surface directly below candY
            if (!playerCollidesAt(glm::vec3{landX, candY - 0.20f, landZ}, 0.22f)) {
                continue;
            }

            const f32 fitH = fitsStand ? 1.78f : 1.28f;
            f32 lo = candY - 0.20f;
            f32 hi = candY;
            for (int it = 0; it < 6; ++it) {
                const f32 mid = 0.5f * (lo + hi);
                if (playerCollidesAt(glm::vec3{landX, mid, landZ}, fitH)) {
                    lo = mid;
                } else {
                    hi = mid;
                }
            }
            const f32 exactTopY = hi;
            const f32 actualDy = exactTopY - playerPos_.y;
            const f32 wallRise = exactTopY - baseGroundY;
            if (wallRise < minWallHeight || actualDy < minDeltaY - 0.05f || actualDy > maxDeltaY + 0.06f) {
                continue;
            }
            // In water, only mantle onto shoreline slabs/banks near or above the waterline (never deep submerged riverbed steps!)
            if (inWaterClimb && exactTopY < waterSurfY - 0.35f) {
                continue;
            }
            // On land, verify upper wall lip right below exactTopY is solid (sheer ledge, not an empty step-slope!)
            if (!inWaterClimb && !playerCollidesAt(glm::vec3{wallX, exactTopY - 0.32f, wallZ}, 0.28f)) {
                continue;
            }

            // Ensure vertical pull-up shaft directly above current XZ is not blocked by an overhang ceiling!
            if (playerCollidesAt(glm::vec3{playerPos_.x, exactTopY - 0.38f, playerPos_.z}, 1.12f)) {
                continue;
            }
            // Ensure midpoint over the ledge lip is clear
            const f32 midX = 0.5f * (playerPos_.x + landX);
            const f32 midZ = 0.5f * (playerPos_.z + landZ);
            if (playerCollidesAt(glm::vec3{midX, exactTopY + 0.02f, midZ}, fitH)) {
                continue;
            }

            playerClimbing_ = true;
            playerSwimming_ = false;
            playerDiving_ = false;
            playerOnGround_ = false;
            playerVel_ = glm::vec3{0.0f};
            climbStartPos_ = playerPos_;
            climbLedgeY_ = exactTopY;
            climbEndPos_ = glm::vec3{landX, exactTopY + 0.01f, landZ};
            climbYawDeg_ = glm::degrees(std::atan2(dir.z, dir.x));
            climbElapsedSec_ = 0.0f;
            climbDurationSec_ = std::clamp(0.36f + 0.095f * actualDy, 0.38f, 0.62f);
            climbFinishCrouch_ = !fitsStand;
            playerClimbProgress01_ = 0.0f;
            playerClimbBlend_ = 1.0f;
            playerStance_ = PlayerStance::Climbing;
            fireSession_ = FireStartSession{};
            wasAirborne_ = false;
            fallStartY_ = exactTopY;
            return true;
        }
    }
    return false;
}

glm::vec3 App::playerLookDir() const noexcept {
    const f32 yaw = glm::radians(playerLookYawDeg_);
    const f32 pitch = glm::radians(playerLookPitchDeg_);
    return glm::normalize(glm::vec3{
        std::cos(yaw) * std::cos(pitch),
        std::sin(pitch),
        std::sin(yaw) * std::cos(pitch),
    });
}

bool App::playerHasGroundSupportAt(const glm::vec3& feetPos) const noexcept {
    // Probes a 0.60m deep box starting 0.02m below feet: allows stepping onto 0.5m slabs, stops before >= 1-block drops!
    return playerCollidesAt(feetPos - glm::vec3{0.0f, 0.62f, 0.0f}, 0.60f);
}

bool App::playerCollidesAt(const glm::vec3& feetPos, f32 heightOverride) const noexcept {
    if (!world_) {
        return false;
    }
    constexpr f32 kHalfW = 0.28f;
    const f32 kHeight = (heightOverride > 0.0f) ? heightOverride : playerCurrentHeight_;
    const f32 minX = feetPos.x - kHalfW;
    const f32 maxX = feetPos.x + kHalfW;
    const f32 minY = feetPos.y + 0.002f;
    const f32 maxY = feetPos.y + kHeight;
    const f32 minZ = feetPos.z - kHalfW;
    const f32 maxZ = feetPos.z + kHalfW;

    const i32 bx0 = static_cast<i32>(std::floor(minX));
    const i32 bx1 = static_cast<i32>(std::floor(maxX));
    const i32 by0 = static_cast<i32>(std::floor(minY));
    const i32 by1 = static_cast<i32>(std::floor(maxY));
    const i32 bz0 = static_cast<i32>(std::floor(minZ));
    const i32 bz1 = static_cast<i32>(std::floor(maxZ));

    // Check from by0 - 1 (for SnowPads protruding up to +1.0m above blocks below!) up to by1 + 1 (half-Y-shifted blocks)
    for (i32 y = by0 - 1; y <= by1 + 1; ++y) {
        for (i32 z = bz0; z <= bz1; ++z) {
            for (i32 x = bx0; x <= bx1; ++x) {
                const BlockId b = world_->getBlock(x, y, z);
                if (!isSolidBlock(b)) {
                    continue;
                }
                const f32 snowH = static_cast<f32>(world_->getSnowLevel(x, y, z)) * 0.10f;
                if (isRoof(b)) {
                    const f32 ovX0 = std::clamp(minX - static_cast<f32>(x), 0.0f, 1.0f);
                    const f32 ovX1 = std::clamp(maxX - static_cast<f32>(x), 0.0f, 1.0f);
                    const f32 ovZ0 = std::clamp(minZ - static_cast<f32>(z), 0.0f, 1.0f);
                    const f32 ovZ1 = std::clamp(maxZ - static_cast<f32>(z), 0.0f, 1.0f);
                    if (ovX1 <= ovX0 + 1e-4f || ovZ1 <= ovZ0 + 1e-4f) {
                        continue;
                    }
                    const CornerKind ck = resolveDirectionalCorner(
                        b,
                        world_->getBlock(x, y, z - 1),
                        world_->getBlock(x, y, z + 1),
                        world_->getBlock(x - 1, y, z),
                        world_->getBlock(x + 1, y, z));
                    const BlockShape sh = blockShape(b);
                    const f32 cx = 0.5f * (ovX0 + ovX1);
                    const f32 cz = 0.5f * (ovZ0 + ovZ1);
                    const f32 maxRoofH = std::max({
                        roofSurfaceY(sh, ck, ovX0, ovZ0),
                        roofSurfaceY(sh, ck, ovX1, ovZ0),
                        roofSurfaceY(sh, ck, ovX0, ovZ1),
                        roofSurfaceY(sh, ck, ovX1, ovZ1),
                        roofSurfaceY(sh, ck, cx, cz),
                    });
                    const f32 yOff = blockYOffset(b);
                    const f32 bMinY = static_cast<f32>(y) + yOff;
                    const f32 bMaxY = static_cast<f32>(y) + yOff + maxRoofH + snowH;
                    if (maxY > bMinY && minY < bMaxY) {
                        return true;
                    }
                    continue;
                }
                if (isWall(b) || isPillar(b) || isStair(b)) {
                    const BlockId bN = world_->getBlock(x, y, z - 1);
                    const BlockId bS = world_->getBlock(x, y, z + 1);
                    const BlockId bW = world_->getBlock(x - 1, y, z);
                    const BlockId bE = world_->getBlock(x + 1, y, z);
                    const BlockBoxList boxes = isWall(b)
                        ? resolveWallBoxes(b, bN, bS, bW, bE)
                        : (isPillar(b)
                            ? resolvePillarBoxes(b, bN, bS, bW, bE)
                            : resolveStairCollisionBoxes(b, resolveDirectionalCorner(b, bN, bS, bW, bE)));
                    for (u8 i = 0U; i < boxes.count; ++i) {
                        const BlockLocalBounds& bb = boxes.boxes[i];
                        const f32 bMinX = static_cast<f32>(x) + bb.minX;
                        const f32 bMaxX = static_cast<f32>(x) + bb.maxX;
                        const f32 bMinY = static_cast<f32>(y) + bb.minY;
                        const f32 bMaxY = static_cast<f32>(y) + bb.maxY + snowH;
                        const f32 bMinZ = static_cast<f32>(z) + bb.minZ;
                        const f32 bMaxZ = static_cast<f32>(z) + bb.maxZ;
                        if (maxX > bMinX && minX < bMaxX &&
                            maxY > bMinY && minY < bMaxY &&
                            maxZ > bMinZ && minZ < bMaxZ) {
                            return true;
                        }
                    }
                    continue;
                }
                const BlockLocalBounds bb = blockLocalBounds(b);
                const f32 bMinX = static_cast<f32>(x) + bb.minX;
                const f32 bMaxX = static_cast<f32>(x) + bb.maxX;
                const f32 bMinY = static_cast<f32>(y) + bb.minY;
                const f32 bMaxY = static_cast<f32>(y) + bb.maxY + snowH;
                const f32 bMinZ = static_cast<f32>(z) + bb.minZ;
                const f32 bMaxZ = static_cast<f32>(z) + bb.maxZ;
                if (maxX > bMinX && minX < bMaxX &&
                    maxY > bMinY && minY < bMaxY &&
                    maxZ > bMinZ && minZ < bMaxZ) {
                    return true;
                }
            }
        }
    }

    // Solid Procedural Tree Trunk & Cut-Stump Cylinder Collision (cannot walk through trees!)
    const i32 pColX = floorDiv(static_cast<i32>(std::floor(feetPos.x)), kChunkSize);
    const i32 pColZ = floorDiv(static_cast<i32>(std::floor(feetPos.z)), kChunkSize);
    for (i32 dz = -1; dz <= 1; ++dz) {
        for (i32 dx = -1; dx <= 1; ++dx) {
            const auto it = columnTrees_.find(ColumnCoord{pColX + dx, pColZ + dz});
            if (it == columnTrees_.end()) {
                continue;
            }
            for (const entt::entity te : it->second) {
                if (!registry_.valid(te) || !registry_.all_of<TreeEntity>(te)) {
                    continue;
                }
                const auto& tree = registry_.get<const TreeEntity>(te);
                if (tree.falling || tree.branches.empty()) {
                    continue;
                }
                // Broad-phase XZ check against tree footprint
                const f32 baseDx = feetPos.x - tree.basePos.x;
                const f32 baseDz = feetPos.z - tree.basePos.z;
                const f32 broadR = std::max(1.5f, tree.baseTrunkRadius * 2.5f) + kHalfW + 0.8f;
                if (baseDx * baseDx + baseDz * baseDz > broadR * broadR) {
                    continue;
                }
                const f32 tMinY = tree.basePos.y - 0.10f;
                const f32 tMaxY = tree.stumpOnly
                    ? (tree.basePos.y + std::max(0.42f, tree.chopCutY))
                    : (tree.basePos.y + std::max(2.6f, tree.trunkHeight + 1.0f));
                if (maxY <= tMinY || minY >= tMaxY) {
                    continue;
                }
                // Core base trunk cylinder (exact ground root/trunk solidity)
                const f32 coreTrunkR = std::max(0.20f, tree.baseTrunkRadius * 0.92f);
                const f32 combinedCore = kHalfW + coreTrunkR;
                if (baseDx * baseDx + baseDz * baseDz < combinedCore * combinedCore) {
                    return true;
                }
                // Also test angled / leaning lower trunk & heavy bough segments overlapping player height
                if (!tree.stumpOnly) {
                    for (const BranchInstanceData& br : tree.branches) {
                        const f32 rMax = std::max(br.startAndR0.w, br.endAndR1.w);
                        if (rMax < 0.13f) {
                            continue;
                        }
                        const f32 segMinY = std::min(br.startAndR0.y, br.endAndR1.y) - rMax;
                        const f32 segMaxY = std::max(br.startAndR0.y, br.endAndR1.y) + rMax;
                        if (maxY <= segMinY || minY >= segMaxY) {
                            continue;
                        }
                        // Closest point on the 3D trunk segment to the vertical center of the player body
                        const glm::vec3 a{br.startAndR0.x, br.startAndR0.y, br.startAndR0.z};
                        const glm::vec3 b{br.endAndR1.x, br.endAndR1.y, br.endAndR1.z};
                        const glm::vec3 ab = b - a;
                        const f32 abLenSq = glm::dot(ab, ab);
                        const glm::vec3 pMid{feetPos.x, std::clamp(0.5f * (minY + maxY), segMinY, segMaxY), feetPos.z};
                        const f32 t = (abLenSq > 1e-6f) ? std::clamp(glm::dot(pMid - a, ab) / abLenSq, 0.0f, 1.0f) : 0.0f;
                        const glm::vec3 closest = a + ab * t;
                        if (closest.y < minY - 0.05f || closest.y > maxY + 0.05f) {
                            continue;
                        }
                        const f32 segR = br.startAndR0.w + (br.endAndR1.w - br.startAndR0.w) * t;
                        const f32 dxSeg = feetPos.x - closest.x;
                        const f32 dzSeg = feetPos.z - closest.z;
                        const f32 comb = kHalfW + segR * 0.90f;
                        if (dxSeg * dxSeg + dzSeg * dzSeg < comb * comb) {
                            return true;
                        }
                    }
                }
            }
        }
    }

    return false;
}

void App::syncCameraToPlayer() noexcept {
    if (cameraEntity_ == entt::null || !registry_.valid(cameraEntity_)) {
        return;
    }
    auto& cam = registry_.get<Transform>(cameraEntity_);
    if (topDownMode_) {
        cam.position = glm::vec3{
            topDownCenterXZ_.x,
            static_cast<f32>(topDownBaseY_) + topDownHeight_,
            topDownCenterXZ_.y + 0.6f,
        };
        cam.yawDeg = -90.0f;
        cam.pitchDeg = -88.0f;
        return;
    }
    const glm::vec3 eye = playerEyePos();
    const glm::vec3 lookDir = playerLookDir();
    const f32 yawRad = glm::radians(playerLookYawDeg_);
    const glm::vec3 horizFwd{std::cos(yawRad), 0.0f, std::sin(yawRad)};

    if (cameraMode_ == CameraMode::FirstPerson) {
        cam.yawDeg = playerLookYawDeg_ + cameraPunchYaw_;
        cam.pitchDeg = std::clamp(playerLookPitchDeg_ + cameraPunchPitch_, -89.0f, 89.0f);
        // True-FPS eye clearance: sit cleanly at brow line so full body/arms/legs stay visible without chest clipping!
        const f32 lookDown01 = std::clamp((-cam.pitchDeg - 30.0f) / 55.0f, 0.0f, 1.0f);
        const f32 horizClear = (playerSwimBlend_ > 0.15f || playerProneBlend_ > 0.15f)
            ? 0.24f
            : (0.15f + 0.11f * lookDown01);
        cam.position = eye + horizFwd * horizClear;
    } else if (cameraMode_ == CameraMode::ThirdPersonBack) {
        // Over-the-right-shoulder TPS camera (clears player head/back from the crosshair!)
        cam.yawDeg = playerLookYawDeg_ + cameraPunchYaw_ * 0.55f;
        cam.pitchDeg = std::clamp(playerLookPitchDeg_ + cameraPunchPitch_ * 0.55f, -89.0f, 89.0f);

        const glm::vec3 horizRight{-horizFwd.z, 0.0f, horizFwd.x};
        f32 shoulderRight = 0.58f;
        constexpr f32 kShoulderUp = 0.12f;
        f32 backDist = 2.55f;

        // Stage 1: Check right-shoulder clearance so tight tunnels never clip the camera into walls
        glm::vec3 pivot = eye + glm::vec3{0.0f, kShoulderUp, 0.0f};
        if (world_) {
            if (const auto sideHit = world_->raycastBlock(pivot, horizRight, shoulderRight + 0.24f); sideHit.has_value()) {
                shoulderRight = std::max(0.0f, sideHit->distance - 0.24f);
            }
        }
        const glm::vec3 shoulderAnchor = pivot + horizRight * shoulderRight;

        // Stage 2: Pull back behind the right shoulder with obstacle collision avoidance
        if (world_) {
            if (const auto backHit = world_->raycastBlock(shoulderAnchor, -lookDir, backDist + 0.28f); backHit.has_value()) {
                backDist = std::max(0.45f, backHit->distance - 0.28f);
            }
        }
        cam.position = shoulderAnchor - lookDir * backDist;
    } else {
        cam.yawDeg = playerLookYawDeg_ + 180.0f;
        cam.pitchDeg = -playerLookPitchDeg_;
        f32 dist = 3.6f;
        if (world_) {
            if (const auto hit = world_->raycastBlock(eye, lookDir, dist); hit.has_value()) {
                dist = std::max(0.45f, hit->distance - 0.28f);
            }
        }
        cam.position = eye + lookDir * dist + glm::vec3{0.0f, 0.12f, 0.0f};
    }
}

void App::startPlayerAction(PlayerActionAnim kind, f32 durationSec) noexcept {
    playerActionAnim_ = kind;
    playerActionDuration_ = std::max(0.05f, durationSec);
    playerSwingTimer_ = playerActionDuration_;
    playerHitStopTimer_ = 0.0f;
    axePendingImpact_ = false;
    axeImpactTreeEntity_ = entt::null;
}

std::optional<App::TreeTargetHit> App::raycastTree(
    const glm::vec3& origin,
    const glm::vec3& dir,
    f32 maxDistance) const noexcept {
    const f32 len = glm::length(dir);
    if (len < 1e-6f || maxDistance <= 0.0f) {
        return std::nullopt;
    }
    const glm::vec3 d = dir / len;
    f32 bestDist = maxDistance;
    std::optional<TreeTargetHit> best;

    const auto treeView = registry_.view<const TreeEntity>();
    for (const auto [te, tree] : treeView.each()) {
        if (tree.falling || (tree.branches.empty() && tree.foliage.empty())) {
            continue;
        }
        const f32 dx = tree.basePos.x - origin.x;
        const f32 dz = tree.basePos.z - origin.z;
        const f32 maxR = bestDist + 3.0f;
        if (dx * dx + dz * dz > maxR * maxR) {
            continue;
        }
        const f32 trunkRad = std::max(0.26f, tree.baseTrunkRadius * 1.18f);
        const f32 trunkH = tree.stumpOnly
            ? std::max(0.42f, tree.chopCutY + 0.06f)
            : std::max(2.4f, tree.trunkHeight);
        const auto hit = raycastTreeTrunk(origin, d, bestDist, tree.basePos, trunkRad, trunkH);
        if (!hit.has_value() || hit->distance >= bestDist) {
            continue;
        }
        bestDist = hit->distance;
        const f32 boxR = std::max(0.26f, tree.baseTrunkRadius * 1.15f);
        const f32 boxH = tree.stumpOnly
            ? std::max(0.42f, tree.chopCutY + 0.04f)
            : std::min(trunkH, 4.2f);
        best = TreeTargetHit{
            te,
            hit->point,
            glm::vec3{tree.basePos.x - boxR, tree.basePos.y, tree.basePos.z - boxR},
            glm::vec3{tree.basePos.x + boxR, tree.basePos.y + boxH, tree.basePos.z + boxR},
            hit->distance,
            tree.species,
            tree.baseTrunkRadius,
            tree.chopProgress,
            tree.chopCount,
            tree.stumpOnly,
        };
    }
    return best;
}

std::optional<App::DroppedLogHit> App::raycastDroppedLog(
    const glm::vec3& origin,
    const glm::vec3& dir,
    f32 maxDistance) const noexcept {
    if (droppedLogs_.empty() || maxDistance <= 0.0f) {
        return std::nullopt;
    }
    const f32 len = glm::length(dir);
    if (len < 1e-6f) {
        return std::nullopt;
    }
    const glm::vec3 d = dir / len;
    f32 bestDist = maxDistance;
    std::optional<DroppedLogHit> best;

    for (std::size_t i = 0; i < droppedLogs_.size(); ++i) {
        const DroppedLogEntity& dl = droppedLogs_[i];
        const f32 sc = dl.scale;
        const f32 halfLen = 0.48f * sc;
        const f32 halfRad = 0.14f * sc;
        const f32 c = std::abs(std::cos(dl.yawRad));
        const f32 s = std::abs(std::sin(dl.yawRad));
        const f32 ex = s * halfLen + c * halfRad;
        const f32 ez = c * halfLen + s * halfRad;
        const glm::vec3 bMin{dl.pos.x - ex, dl.pos.y, dl.pos.z - ez};
        const glm::vec3 bMax{dl.pos.x + ex, dl.pos.y + 0.28f * sc, dl.pos.z + ez};

        f32 tNear = 0.0f;
        f32 tFar = bestDist;
        auto slabAxis = [&](f32 o, f32 dirComp, f32 minV, f32 maxV) noexcept -> bool {
            if (std::abs(dirComp) < 1e-7f) return (o >= minV && o <= maxV);
            f32 t0 = (minV - o) / dirComp;
            f32 t1 = (maxV - o) / dirComp;
            if (t0 > t1) std::swap(t0, t1);
            tNear = std::max(tNear, t0);
            tFar = std::min(tFar, t1);
            return tNear <= tFar;
        };
        if (!slabAxis(origin.x, d.x, bMin.x, bMax.x)) continue;
        if (!slabAxis(origin.y, d.y, bMin.y, bMax.y)) continue;
        if (!slabAxis(origin.z, d.z, bMin.z, bMax.z)) continue;
        if (tNear < 0.0f || tNear >= bestDist) continue;
        bestDist = tNear;
        best = DroppedLogHit{
            i,
            glm::ivec3{
                static_cast<i32>(std::floor(dl.pos.x)),
                static_cast<i32>(std::floor(dl.pos.y)),
                static_cast<i32>(std::floor(dl.pos.z)),
            },
            bMin,
            bMax,
            tNear,
            dl.species,
        };
    }
    return best;
}

bool App::applyAxeChopToTree(entt::entity treeEntity, const glm::vec3& hitPoint, MetalType axeMetal) {
    if (treeEntity == entt::null || !registry_.valid(treeEntity) || !registry_.all_of<TreeEntity>(treeEntity)) {
        return false;
    }
    TreeEntity& tree = registry_.get<TreeEntity>(treeEntity);
    if (tree.falling) {
        return false;
    }

    const BlockId woodBlock = blockForLogSpecies(static_cast<u8>(tree.species));

    // Chopping out an existing cut stump removes it cleanly & yields wood shards
    if (tree.stumpOnly) {
        const glm::ivec3 bp{
            static_cast<i32>(std::floor(tree.basePos.x)),
            static_cast<i32>(std::floor(tree.basePos.y + 0.2f)),
            static_cast<i32>(std::floor(tree.basePos.z)),
        };
        particleRng_ ^= (particleRng_ << 13U);
        particleRng_ ^= (particleRng_ >> 17U);
        particleRng_ ^= (particleRng_ << 5U);
        spawnVoronoiBlockFracture(bp, makeSlab(woodBlock), particleRng_, fractureShards_);
        felledTreeKeys_.insert(tree.key);
        tree.branches.clear();
        tree.shadowBranches.clear();
        tree.foliage.clear();
        ++tree.visualVersion;
        return true;
    }

    // Lock the notch cut height & chopping side on the very first blow
    if (tree.chopCount == 0U) {
        tree.chopCutY = std::clamp(
            hitPoint.y - tree.basePos.y,
            0.52f,
            std::min(1.65f, std::max(0.75f, tree.trunkHeight - 0.50f)));
    }
    glm::vec2 toPlayer{playerPos_.x - tree.basePos.x, playerPos_.z - tree.basePos.z};
    const f32 tpLen = glm::length(toPlayer);
    toPlayer = (tpLen > 1e-3f) ? (toPlayer / tpLen) : glm::vec2{0.0f, 1.0f};
    if (tree.chopCount == 0U) {
        tree.chopFromDirXZ = toPlayer;
    }

    const u8 requiredChops = axeChopsToFell(axeMetal, tree.baseTrunkRadius);
    tree.chopProgress = std::min(1.0f, tree.chopProgress + (1.0f / static_cast<f32>(requiredChops)) + 0.0001f);
    ++tree.chopCount;
    tree.shakeTimer = 0.24f;
    ++tree.visualVersion;

    // Burst crisp wood chips right out of the axe notch!
    const glm::ivec3 chipCell{
        static_cast<i32>(std::floor(tree.basePos.x + tree.chopFromDirXZ.x * (tree.baseTrunkRadius + 0.15f))),
        static_cast<i32>(std::floor(tree.basePos.y + tree.chopCutY)),
        static_cast<i32>(std::floor(tree.basePos.z + tree.chopFromDirXZ.y * (tree.baseTrunkRadius + 0.15f))),
    };
    particleRng_ ^= (particleRng_ << 13U);
    particleRng_ ^= (particleRng_ >> 17U);
    particleRng_ ^= (particleRng_ << 5U);
    spawnVoronoiBlockFracture(chipCell, makeWall(woodBlock, false), particleRng_, fractureShards_);
    soundSystem_.emitPulse(hitPoint, 20.0f, SoundCategory::ToolWork, false);

    if (tree.chopProgress >= 0.999f) {
        // Tree cracks cleanly at the notch and begins toppling AWAY from the player!
        tree.falling = true;
        tree.fallAngleRad = 0.035f;
        tree.fallAngVel = 0.52f;
        tree.fallDirXZ = -toPlayer;
        tree.fallenRestTimer = 0.0f;
        felledTreeKeys_.insert(tree.key);

        char buf[96]{};
        std::snprintf(buf, sizeof(buf), "FELLED %s TREE!", treeSpeciesName(tree.species));
        for (char* c = buf; *c != '\0'; ++c) {
            *c = static_cast<char>(std::toupper(static_cast<unsigned char>(*c)));
        }
        showToast(buf, 2.6f);
    }
    return true;
}

void App::clearActiveBlockDamage() {
    const bool hadDamage = activeBlockDamage_.has_value() || !carvedBlockVerts_.empty();
    activeBlockDamage_.reset();
    carvedBlockVerts_.clear();
    if (hadDamage && world_) {
        std::vector<CompletedChunkMesh> immediate;
        world_->setCarvedVisualBlock(std::nullopt, immediate);
        applyImmediateChunkMeshes(immediate);
    }
}

bool App::applyPickaxeHitToBlock(
    const glm::ivec3& blockPos,
    const glm::ivec3& faceNormal,
    MetalType pickMetal,
    bool& outBrokeBlock) {
    outBrokeBlock = false;
    if (!world_) {
        return false;
    }
    const BlockId curBlock = world_->getBlock(blockPos.x, blockPos.y, blockPos.z);
    if (!isSolidBlock(curBlock)) {
        if (activeBlockDamage_.has_value() && activeBlockDamage_->blockPos == blockPos) {
            clearActiveBlockDamage();
        }
        return false;
    }

    const u8 reqHits = pickaxeRequiredHitsForBlock(curBlock, pickMetal);
    if (!activeBlockDamage_.has_value() ||
        activeBlockDamage_->blockPos != blockPos ||
        activeBlockDamage_->blockId != curBlock) {
        activeBlockDamage_ = ActiveBlockDamage{blockPos, faceNormal, curBlock, 0U, reqHits, 0.0f};
    } else {
        activeBlockDamage_->faceNormal = faceNormal;
    }

    activeBlockDamage_->requiredHits = reqHits;
    activeBlockDamage_->idleSec = 0.0f;
    if (activeBlockDamage_->hits < 255U) {
        ++activeBlockDamage_->hits;
    }

    if (activeBlockDamage_->hits >= reqHits) {
        clearActiveBlockDamage();
        outBrokeBlock = breakVoxelBlock(blockPos);
        return outBrokeBlock;
    }

    // Keep intact block visible (zero chunk remesh!) and build Minecraft 10-stage pixel crack overlay!
    const f32 frac = static_cast<f32>(activeBlockDamage_->hits) / static_cast<f32>(std::max<u8>(1U, reqHits));
    buildCarvedVoronoiBlockMesh(blockPos, faceNormal, curBlock, frac, carvedBlockVerts_);

    // Partial mining strike: burst crisp Minecraft cubic crumbs off the struck face!
    particleRng_ ^= (particleRng_ << 13U);
    particleRng_ ^= (particleRng_ >> 17U);
    particleRng_ ^= (particleRng_ << 5U);
    spawnVoronoiChipBurst(blockPos, faceNormal, curBlock, particleRng_, 5U, fractureShards_);
    soundSystem_.emitPulse(glm::vec3{blockPos} + glm::vec3{0.5f}, 18.0f, SoundCategory::ToolWork, false);
    return true;
}

bool App::applyShovelHitToBlock(
    const glm::ivec3& blockPos,
    const glm::ivec3& faceNormal,
    MetalType shovelMetal,
    bool& outBrokeBlock) {
    outBrokeBlock = false;
    if (!world_) {
        return false;
    }
    const BlockId curBlock = world_->getBlock(blockPos.x, blockPos.y, blockPos.z);
    if (!isSolidBlock(curBlock)) {
        if (activeBlockDamage_.has_value() && activeBlockDamage_->blockPos == blockPos) {
            clearActiveBlockDamage();
        }
        return false;
    }

    // Choice 2A: Shoveling a snow-covered block scoops away the SnowPad FIRST without breaking the Roof/Stair/Block underneath!
    if (tryClearSnowPadAt(blockPos, faceNormal, /*withShovel=*/true)) {
        outBrokeBlock = false;
        return true;
    }

    // In Survival mode, Stone / Rock / Masonry / Ice CANNOT be mined with a Shovel — requires Pickaxe!
    if (activeGameMode_ == GameMode::Survival && isStoneMaterialBlock(curBlock)) {
        particleRng_ ^= (particleRng_ << 13U);
        particleRng_ ^= (particleRng_ >> 17U);
        particleRng_ ^= (particleRng_ << 5U);
        spawnVoronoiChipBurst(blockPos, faceNormal, curBlock, particleRng_, 2U, fractureShards_);
        showToast("STONE REQUIRES A PICKAXE", 2.0f);
        return false;
    }

    const u8 reqHits = shovelRequiredHitsForBlock(curBlock, shovelMetal);
    if (!activeBlockDamage_.has_value() ||
        activeBlockDamage_->blockPos != blockPos ||
        activeBlockDamage_->blockId != curBlock) {
        activeBlockDamage_ = ActiveBlockDamage{blockPos, faceNormal, curBlock, 0U, reqHits, 0.0f};
    } else {
        activeBlockDamage_->faceNormal = faceNormal;
    }

    activeBlockDamage_->requiredHits = reqHits;
    activeBlockDamage_->idleSec = 0.0f;
    if (activeBlockDamage_->hits < 255U) {
        ++activeBlockDamage_->hits;
    }

    if (activeBlockDamage_->hits >= reqHits) {
        clearActiveBlockDamage();
        outBrokeBlock = breakVoxelBlock(blockPos);
        return outBrokeBlock;
    }

    const f32 frac = static_cast<f32>(activeBlockDamage_->hits) / static_cast<f32>(std::max<u8>(1U, reqHits));
    buildCarvedVoronoiBlockMesh(blockPos, faceNormal, curBlock, frac, carvedBlockVerts_);

    particleRng_ ^= (particleRng_ << 13U);
    particleRng_ ^= (particleRng_ >> 17U);
    particleRng_ ^= (particleRng_ << 5U);
    spawnVoronoiChipBurst(blockPos, faceNormal, curBlock, particleRng_, 5U, fractureShards_);
    soundSystem_.emitPulse(glm::vec3{blockPos} + glm::vec3{0.5f}, 12.0f, SoundCategory::ToolWork, false);
    return true;
}

bool App::applySurvivalHandHitToBlock(
    const glm::ivec3& blockPos,
    const glm::ivec3& faceNormal,
    bool& outBrokeBlock) {
    outBrokeBlock = false;
    if (!world_) {
        return false;
    }
    if (activeGameMode_ != GameMode::Survival) {
        outBrokeBlock = breakVoxelBlock(blockPos);
        return outBrokeBlock;
    }

    const BlockId curBlock = world_->getBlock(blockPos.x, blockPos.y, blockPos.z);
    if (!isSolidBlock(curBlock)) {
        if (activeBlockDamage_.has_value() && activeBlockDamage_->blockPos == blockPos) {
            clearActiveBlockDamage();
        }
        return false;
    }

    if (tryClearSnowPadAt(blockPos, faceNormal, /*withShovel=*/false)) {
        outBrokeBlock = false;
        return true;
    }

    const u8 reqHits = survivalBareHandHitsToBreak(curBlock);
    if (reqHits == 0U) {
        // Hard stone / rock / brick / ice cannot be broken by hand in Survival!
        particleRng_ ^= (particleRng_ << 13U);
        particleRng_ ^= (particleRng_ >> 17U);
        particleRng_ ^= (particleRng_ << 5U);
        spawnVoronoiChipBurst(blockPos, faceNormal, curBlock, particleRng_, 2U, fractureShards_);
        showToast("STONE REQUIRES A PICKAXE", 2.0f);
        return false;
    }

    if (!activeBlockDamage_.has_value() ||
        activeBlockDamage_->blockPos != blockPos ||
        activeBlockDamage_->blockId != curBlock) {
        activeBlockDamage_ = ActiveBlockDamage{blockPos, faceNormal, curBlock, 0U, reqHits, 0.0f};
    } else {
        activeBlockDamage_->faceNormal = faceNormal;
    }

    activeBlockDamage_->requiredHits = reqHits;
    activeBlockDamage_->idleSec = 0.0f;
    if (activeBlockDamage_->hits < 255U) {
        ++activeBlockDamage_->hits;
    }

    if (activeBlockDamage_->hits >= reqHits) {
        clearActiveBlockDamage();
        outBrokeBlock = breakVoxelBlock(blockPos);
        return outBrokeBlock;
    }

    const f32 frac = static_cast<f32>(activeBlockDamage_->hits) / static_cast<f32>(std::max<u8>(1U, reqHits));
    buildCarvedVoronoiBlockMesh(blockPos, faceNormal, curBlock, frac, carvedBlockVerts_);

    particleRng_ ^= (particleRng_ << 13U);
    particleRng_ ^= (particleRng_ >> 17U);
    particleRng_ ^= (particleRng_ << 5U);
    spawnVoronoiChipBurst(blockPos, faceNormal, curBlock, particleRng_, 3U, fractureShards_);
    return true;
}

bool App::applyHoeTillAt(const glm::ivec3& blockPos, const glm::ivec3& faceNormal) {
    if (!world_) {
        return false;
    }
    const BlockId curBlock = world_->getBlock(blockPos.x, blockPos.y, blockPos.z);
    if (!isTillableSoilBlock(curBlock) || isSolidBlock(world_->getBlock(blockPos.x, blockPos.y + 1, blockPos.z))) {
        return false;
    }
    if (activeBlockDamage_.has_value() && activeBlockDamage_->blockPos == blockPos) {
        clearActiveBlockDamage();
    }
    const f32 bx = static_cast<f32>(blockPos.x) + 0.5f;
    const f32 bz = static_cast<f32>(blockPos.z) + 0.5f;
    const BiomeId b = world_->sampleBiomeAt(bx, bz);
    const bool nearW = isSoilNearWater(blockPos.x, blockPos.y, blockPos.z);
    const SoilData prevSoil = soilSystem_.getSoil(blockPos.x, blockPos.y, blockPos.z, curBlock, b, nearW);
    std::vector<CompletedChunkMesh> immediate;
    const BlockId farmId = isHalfYShifted(curBlock) ? makeHalfYShifted(BlockId::Farmland) : BlockId::Farmland;
    if (!world_->setBlock(blockPos.x, blockPos.y, blockPos.z, farmId, immediate)) {
        return false;
    }
    soilSystem_.setSoil(
        blockPos,
        prevSoil.nitrogen,
        prevSoil.phosphorus,
        prevSoil.potassium,
        prevSoil.ph,
        std::min(100.0f, prevSoil.moisture + 6.0f));
    clearPlantsInCell(blockPos + glm::ivec3{0, 1, 0}, static_cast<f32>(blockPos.y) + 0.85f, static_cast<f32>(blockPos.y) + 2.1f);
    applyImmediateChunkMeshes(immediate);

    // Burst crisp rich soil clods up as the hoe blade bites & drags the furrow!
    particleRng_ ^= (particleRng_ << 13U);
    particleRng_ ^= (particleRng_ >> 17U);
    particleRng_ ^= (particleRng_ << 5U);
    spawnVoronoiChipBurst(blockPos, faceNormal, BlockId::Dirt, particleRng_, 5U, fractureShards_);
    return true;
}

bool App::applyKnifeCutInFront() {
    if (!world_) {
        return false;
    }
    const glm::vec3 eyePos = playerEyePos();
    const glm::vec3 lookDir = playerLookDir();
    const auto blkHit = world_->raycastBlock(eyePos, lookDir, 10.0f);
    const f32 maxDist = blkHit.has_value() ? blkHit->distance : 10.0f;
    const auto plantHit = raycastPlant(eyePos, lookDir, maxDist);
    const f32 cropMaxDist = plantHit.has_value() ? plantHit->distance : maxDist;

    if (const auto cropHit = cropSystem_.raycast(eyePos, lookDir, cropMaxDist); cropHit.has_value()) {
        if (const auto removed = cropSystem_.removeAt(cropHit->soilPos); removed.has_value()) {
            particleRng_ ^= (particleRng_ << 13U);
            particleRng_ ^= (particleRng_ >> 17U);
            particleRng_ ^= (particleRng_ << 5U);
            spawnVoronoiChipBurst(cropHit->cropPos, glm::ivec3{0, 1, 0}, BlockId::OakLeaves, particleRng_, 4U, fractureShards_);
            if (removed->stage >= kRiceStageCount - 1U) {
                showToast("HARVESTED MATURE RICE! (STAGE 10/10)");
            } else {
                char buf[96]{};
                std::snprintf(
                    buf,
                    sizeof(buf),
                    "CUT RICE (STAGE %u/10 - %s)",
                    static_cast<unsigned>(removed->stage + 1U),
                    riceStageName(removed->stage));
                showToast(buf);
            }
            return true;
        }
    }

    if (plantHit.has_value()) {
        if (!plantHit->isLilyPad && PlantLayer::isHardCoralLayer(plantHit->layer) && activeGameMode_ == GameMode::Survival) {
            showToast("USE A PICKAXE TO HARVEST HARD CORAL", 2.0f);
            return false;
        }
        const glm::ivec3 bp = plantHit->blockPos;
        removePlant(*plantHit);
        particleRng_ ^= (particleRng_ << 13U);
        particleRng_ ^= (particleRng_ >> 17U);
        particleRng_ ^= (particleRng_ << 5U);
        const BlockId chipMat = (!plantHit->isLilyPad && PlantLayer::isHardCoralLayer(plantHit->layer))
            ? BlockId::Limestone
            : BlockId::OakLeaves;
        spawnVoronoiChipBurst(bp, glm::ivec3{0, 1, 0}, chipMat, particleRng_, 4U, fractureShards_);
        return true;
    }
    return false;
}

std::optional<App::GroundPropHit> App::raycastGroundProp(
    const glm::vec3& origin,
    const glm::vec3& dir,
    f32 maxDistance) const noexcept {
    const f32 len = glm::length(dir);
    if (len < 1e-6f || maxDistance <= 0.0f || columnGroundProps_.empty()) {
        return std::nullopt;
    }
    const glm::vec3 d = dir / len;
    const i32 baseCx = floorDiv(static_cast<i32>(std::floor(origin.x)), kChunkSize);
    const i32 baseCz = floorDiv(static_cast<i32>(std::floor(origin.z)), kChunkSize);

    std::optional<GroundPropHit> best;
    f32 bestDist = maxDistance;

    for (i32 dz = -1; dz <= 1; ++dz) {
        for (i32 dx = -1; dx <= 1; ++dx) {
            const ColumnCoord col{baseCx + dx, baseCz + dz};
            const auto it = columnGroundProps_.find(col);
            if (it == columnGroundProps_.end() || !registry_.valid(it->second)) {
                continue;
            }
            const auto& gp = registry_.get<const ColumnGroundProps>(it->second);
            for (std::size_t i = 0U; i < gp.props.size(); ++i) {
                const GroundPropData& p = gp.props[i];
                if (isFloraPropKind(p.kind) && p.scale.y < 0.02f) {
                    continue;
                }
                const f32 c = std::abs(std::cos(p.yawRad));
                const f32 s = std::abs(std::sin(p.yawRad));
                f32 baseHalfX = 0.17f;
                f32 baseHalfZ = 0.14f;
                f32 baseTopH = 0.16f;
                switch (p.kind) {
                    case GroundPropKind::Stick:               baseHalfX = 0.31f; baseHalfZ = 0.08f; baseTopH = 0.08f; break;
                    case GroundPropKind::BrainCoral:          baseHalfX = 0.44f; baseHalfZ = 0.42f; baseTopH = 0.54f; break;
                    case GroundPropKind::TableCoral:          baseHalfX = 0.58f; baseHalfZ = 0.58f; baseTopH = 0.72f; break;
                    case GroundPropKind::TubeSponge:          baseHalfX = 0.36f; baseHalfZ = 0.36f; baseTopH = 0.84f; break;
                    case GroundPropKind::GiantClam:           baseHalfX = 0.42f; baseHalfZ = 0.32f; baseTopH = 0.46f; break;
                    case GroundPropKind::SeaUrchin:           baseHalfX = 0.24f; baseHalfZ = 0.24f; baseTopH = 0.36f; break;
                    case GroundPropKind::Starfish:            baseHalfX = 0.32f; baseHalfZ = 0.32f; baseTopH = 0.10f; break;
                    case GroundPropKind::FloraBerryBush:      baseHalfX = 0.42f; baseHalfZ = 0.42f; baseTopH = 0.82f; break;
                    case GroundPropKind::FloraCactusTall:     baseHalfX = 0.36f; baseHalfZ = 0.36f; baseTopH = 1.95f; break;
                    case GroundPropKind::FloraCactusBarrel:   baseHalfX = 0.34f; baseHalfZ = 0.34f; baseTopH = 0.62f; break;
                    case GroundPropKind::FloraMushroomCap:    baseHalfX = 0.26f; baseHalfZ = 0.26f; baseTopH = 0.46f; break;
                    case GroundPropKind::FloraMushroomCluster:baseHalfX = 0.30f; baseHalfZ = 0.30f; baseTopH = 0.42f; break;
                    case GroundPropKind::FloraWoodyShrub:     baseHalfX = 0.44f; baseHalfZ = 0.44f; baseTopH = 0.90f; break;
                    case GroundPropKind::FloraAgaveRosette:   baseHalfX = 0.46f; baseHalfZ = 0.46f; baseTopH = 0.72f; break;
                    case GroundPropKind::FloraWildCrop:       baseHalfX = 0.36f; baseHalfZ = 0.36f; baseTopH = 0.88f; break;
                    default: break;
                }
                const f32 localHalfX = baseHalfX * std::max(0.5f, p.scale.x);
                const f32 localHalfZ = baseHalfZ * std::max(0.5f, p.scale.z);
                const f32 halfX = std::max(0.09f, c * localHalfX + s * localHalfZ);
                const f32 halfZ = std::max(0.09f, s * localHalfX + c * localHalfZ);
                const f32 topH = baseTopH * std::max(0.5f, p.scale.y);
                const glm::vec3 bMin{p.worldPos.x - halfX, p.worldPos.y, p.worldPos.z - halfZ};
                const glm::vec3 bMax{p.worldPos.x + halfX, p.worldPos.y + topH, p.worldPos.z + halfZ};

                f32 tNear = 0.0f;
                f32 tFar = bestDist;
                auto slabAxis = [&](f32 o, f32 dirComp, f32 minV, f32 maxV) noexcept -> bool {
                    if (std::abs(dirComp) < 1e-7f) return (o >= minV && o <= maxV);
                    f32 t0 = (minV - o) / dirComp;
                    f32 t1 = (maxV - o) / dirComp;
                    if (t0 > t1) std::swap(t0, t1);
                    tNear = std::max(tNear, t0);
                    tFar = std::min(tFar, t1);
                    return tNear <= tFar;
                };
                if (!slabAxis(origin.x, d.x, bMin.x, bMax.x)) continue;
                if (!slabAxis(origin.y, d.y, bMin.y, bMax.y)) continue;
                if (!slabAxis(origin.z, d.z, bMin.z, bMax.z)) continue;
                if (tNear < 0.0f || tNear >= bestDist) continue;
                bestDist = tNear;
                best = GroundPropHit{
                    col,
                    i,
                    glm::ivec3{
                        static_cast<i32>(std::floor(p.worldPos.x)),
                        static_cast<i32>(std::floor(p.worldPos.y)),
                        static_cast<i32>(std::floor(p.worldPos.z)),
                    },
                    bMin,
                    bMax,
                    tNear,
                    p.kind,
                    p.floraSpeciesId,
                    p.growthStage,
                    p.growthProgress01,
                    p.regrowingAfterHarvest,
                    p.daysUntilRipe,
                };
            }
        }
    }
    return best;
}

void App::clearGroundPropsInCell(const glm::ivec3& blockPos, f32 minY, f32 maxY) noexcept {
    const ColumnCoord col{
        floorDiv(blockPos.x, kChunkSize),
        floorDiv(blockPos.z, kChunkSize),
    };
    const auto it = columnGroundProps_.find(col);
    if (it == columnGroundProps_.end() || !registry_.valid(it->second)) {
        return;
    }
    auto& gp = registry_.get<ColumnGroundProps>(it->second);
    std::erase_if(gp.props, [&](const GroundPropData& p) noexcept {
        const i32 ix = static_cast<i32>(std::floor(p.worldPos.x));
        const i32 iz = static_cast<i32>(std::floor(p.worldPos.z));
        if (ix == blockPos.x && iz == blockPos.z && p.worldPos.y >= minY && p.worldPos.y <= maxY) {
            pickedGroundPropKeys_.insert(p.key);
            return true;
        }
        return false;
    });
}

GroundPlacementPreview App::evalHeldGroundPlacementPreview() const {
    GroundPlacementPreview empty{};
    if (!world_ || topDownMode_) {
        return empty;
    }
    const HotbarItem heldItem = activeHeldHotbarItem();
    if (!canPlaceItemOnGround(heldItem)) {
        return empty;
    }
    const glm::vec3 eyePos = playerEyePos();
    const glm::vec3 lookDir = playerLookDir();
    constexpr f32 kPlaceReach = 4.5f;
    const std::optional<BlockHit> hit = world_->raycastBlock(eyePos, lookDir, kPlaceReach);
    if (!hit.has_value()) {
        return empty;
    }
    const glm::vec3 hitPoint = eyePos + lookDir * hit->distance;
    const auto blockFn = [this](i32 bx, i32 by, i32 bz) noexcept {
        return world_->getBlock(bx, by, bz);
    };
    const auto surfaceTopFn = [this](const glm::ivec3& bp, BlockId blk) noexcept -> f32 {
        const f32 baseTop = static_cast<f32>(bp.y) + blockLocalBounds(blk).maxY;
        const f32 snowH = static_cast<f32>(world_->getSnowLevel(bp.x, bp.y, bp.z)) * 0.10f;
        return baseTop + snowH;
    };
    return groundStorage_.resolvePlacement(
        *hit,
        hitPoint,
        heldItem,
        -glm::radians(playerLookYawDeg_) + 1.5707963f,
        blockFn,
        surfaceTopFn);
}

bool App::tryPlaceHeldItemInWorld(bool showFailToast) {
    if (!world_ || topDownMode_) {
        return false;
    }
    const HotbarItem heldItem = activeHeldHotbarItem();
    if (!canPlaceItemOnGround(heldItem)) {
        if (showFailToast) {
            showToast("HOLD A TOOL OR ITEM TO PLACE / LEAN", 1.6f);
        }
        return false;
    }
    const GroundPlacementPreview preview = evalHeldGroundPlacementPreview();
    if (!preview.valid) {
        if (showFailToast && preview.failReason != nullptr && preview.failReason[0] != '\0') {
            showToast(preview.failReason, 1.8f);
        }
        return false;
    }
    const std::size_t colIdx = static_cast<std::size_t>(
        std::clamp(paintColorIndex_, 0, static_cast<i32>(kPaintPaletteCount) - 1));
    const PaintSwatch& sw = kPaintPalette[colIdx];
    const glm::vec3 tipCol = sw.isEraser() ? glm::vec3{0.82f, 0.84f, 0.88f} : glm::vec3{sw.toVec4()};

    const u64 placedId = groundStorage_.placeFromPreview(preview, heldItem, tipCol);
    if (placedId == 0ULL) {
        return false;
    }
    if (activeGameMode_ == GameMode::Survival) {
        consumeActiveHotbarItem();
    }
    startPlayerAction(PlayerActionAnim::GenericSwing, 0.26f);
    soundSystem_.emitPulse(preview.worldPos, 4.5f, SoundCategory::ToolWork, false);
    return true;
}

bool App::tryPickupPlacedGroundItem(u64 id, bool takeAll) {
    const PlacedGroundItem* found = groundStorage_.findById(id);
    if (found == nullptr) {
        return false;
    }
    const HotbarItem previewTake = takeAll
        ? found->item
        : (found->item.isResource()
            ? HotbarItem::fromResource(found->item.tool, 1U)
            : HotbarItem::fromTool(found->item.tool, found->item.metal, 1U));
    if (activeGameMode_ == GameMode::Survival) {
        if (!addItemToHotbar(previewTake)) {
            showToast("INVENTORY FULL", 1.3f);
            return false;
        }
    } else {
        (void)addItemToHotbar(previewTake);
    }
    const std::optional<HotbarItem> taken = takeAll
        ? groundStorage_.takeAllById(id)
        : groundStorage_.takeOneById(id);
    if (!taken.has_value()) {
        return false;
    }
    startPlayerAction(PlayerActionAnim::GenericSwing, 0.26f);
    char msg[96]{};
    if (taken->count > 1U) {
        std::snprintf(msg, sizeof(msg), "PICKED UP %uX %s", static_cast<unsigned>(taken->count), taken->displayName().c_str());
    } else {
        std::snprintf(msg, sizeof(msg), "PICKED UP %s", taken->displayName().c_str());
    }
    showToast(msg, 1.4f);
    return true;
}

bool App::tryPickupGroundItem() {
    if (!world_) {
        return false;
    }

    const glm::vec3 eyePos = playerEyePos();
    const glm::vec3 lookDir = playerLookDir();
    constexpr f32 kAimReach = 6.5f;
    const std::optional<BlockHit> blockHit = world_->raycastBlock(eyePos, lookDir, kAimReach);
    const f32 aimMaxDist = blockHit.has_value() ? blockHit->distance : kAimReach;

    // 0) Placed Vintage Story ground items, resource piles & wall-leaned tools take priority when aimed at!
    const bool shiftHeld = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0U;
    if (const auto giHit = groundStorage_.raycast(eyePos, lookDir, aimMaxDist + 0.08f); giHit.has_value()) {
        if (tryPickupPlacedGroundItem(giHit->id, shiftHeld)) {
            return true;
        }
    }

    const auto dlHit = raycastDroppedLog(eyePos, lookDir, aimMaxDist);
    const auto gpHit = raycastGroundProp(eyePos, lookDir, aimMaxDist);

    // 1) Aimed pickup: choose whichever is closer between a Dropped Log and a foraging Ground Prop (skip fixed 3D Reef Props!)
    const bool pickAimedProp = gpHit.has_value() && !isReefPropKind(gpHit->kind) &&
                               (!dlHit.has_value() || gpHit->distance < dlHit->distance);
    if (pickAimedProp) {
        const auto it = columnGroundProps_.find(gpHit->column);
        if (it != columnGroundProps_.end() && registry_.valid(it->second)) {
            auto& gp = registry_.get<ColumnGroundProps>(it->second);
            if (gpHit->index < gp.props.size()) {
                const GroundPropData picked = gp.props[gpHit->index];
                if (isFloraPropKind(picked.kind)) {
                    const FloraSpeciesDef* fdef = findTerrestrialFlora(picked.floraSpeciesId);
                    const char* fname = (fdef != nullptr) ? fdef->nameEn : "WILD FLORA";
                    const FloraGrowthStage st = static_cast<FloraGrowthStage>(picked.growthStage);
                    char floraMsg[144]{};
                    // Choice 1A: Strict ripeness gate — harvestable only when RIPE!
                    if (st != FloraGrowthStage::Ripe) {
                        if (st == FloraGrowthStage::Dormant) {
                            std::snprintf(floraMsg, sizeof(floraMsg), "%s IS DORMANT IN WINTER", fname);
                        } else if (picked.regrowingAfterHarvest && picked.daysUntilRipe > 0.05f) {
                            std::snprintf(
                                floraMsg,
                                sizeof(floraMsg),
                                "%s REGROWING  (%.1fD UNTIL RIPE)",
                                fname,
                                static_cast<double>(picked.daysUntilRipe));
                        } else {
                            std::snprintf(
                                floraMsg,
                                sizeof(floraMsg),
                                "%s IS STILL %s - WAIT UNTIL RIPE",
                                fname,
                                floraGrowthStageName(st));
                        }
                        showToast(floraMsg, 2.0f);
                        return false;
                    }

                    // Choice 3A: Yield stackable Wild Berries / Wild Mushroom / Wild Herbs (or Stick for non-edible shrubs)
                    ToolKind yieldTool = ToolKind::Stick;
                    u16 yieldQty = 1U;
                    if (fdef != nullptr && fdef->forageable && fdef->foodRestore > 0.0f) {
                        if (fdef->category == FloraCategory::BerryBush) {
                            yieldTool = ToolKind::WildBerry;
                            yieldQty = 2U;
                        } else if (fdef->category == FloraCategory::Cactus) {
                            yieldTool = ToolKind::WildBerry;
                            yieldQty = 1U;
                        } else if (fdef->category == FloraCategory::Mushroom) {
                            yieldTool = ToolKind::WildMushroom;
                            yieldQty = 1U;
                        } else {
                            yieldTool = ToolKind::WildHerb;
                            yieldQty = (fdef->category == FloraCategory::WildCrop) ? 2U : 1U;
                        }
                    }

                    if (!addItemToHotbar(HotbarItem::fromResource(yieldTool, yieldQty)) &&
                        activeGameMode_ == GameMode::Survival) {
                        showToast("HOTBAR FULL", 1.2f);
                        return false;
                    }

                    // Perennial bushes stay alive in place (berries disappear & regrow!); mushrooms/crops shrink & regrow!
                    const SeasonFrameState sf = seasonSystem_.evaluate();
                    floraGrowth_.recordHarvest(picked.key, sf);
                    floraGrowth_.applyToProps(gp.props, sf, weatherSystem_.state().wetness01);
                    startPlayerAction(PlayerActionAnim::GenericSwing, 0.28f);
                    std::snprintf(
                        floraMsg,
                        sizeof(floraMsg),
                        "PICKED %uX %s  (%s)",
                        static_cast<unsigned>(yieldQty),
                        toolKindName(yieldTool),
                        fname);
                    showToast(floraMsg, 2.2f);
                    return true;
                }
                ToolKind rk = ToolKind::Stick;
                const char* msg = "PICKED UP STICK";
                if (picked.kind == GroundPropKind::Cobblestone) {
                    rk = ToolKind::Cobblestone;
                    msg = "PICKED UP COBBLESTONE";
                } else if (picked.kind == GroundPropKind::Flint) {
                    rk = ToolKind::Flint;
                    msg = "PICKED UP FLINT";
                } else if (picked.kind == GroundPropKind::CopperBit) {
                    rk = ToolKind::CopperNugget;
                    msg = "PICKED UP COPPER NUGGET  (ORE VEIN BELOW)";
                }
                if (!addItemToHotbar(HotbarItem::fromResource(rk, 1U)) && activeGameMode_ == GameMode::Survival) {
                    showToast("HOTBAR FULL", 1.2f);
                    return false;
                }
                pickedGroundPropKeys_.insert(picked.key);
                gp.props[gpHit->index] = gp.props.back();
                gp.props.pop_back();
                startPlayerAction(PlayerActionAnim::GenericSwing, 0.28f);
                showToast(msg, (picked.kind == GroundPropKind::CopperBit) ? 2.4f : 1.5f);
                return true;
            }
        }
    }

    std::optional<std::size_t> pickLogIdx;
    if (dlHit.has_value()) {
        pickLogIdx = dlHit->index;
    } else {
        // 2) Ergonomic fallback at player's feet within 2.6m (checks both Dropped Logs & Cobblestone/Sticks!)
        const glm::vec3 footCenter = playerPos_ + glm::vec3{0.0f, 0.55f, 0.0f};
        f32 bestDistSq = 2.6f * 2.6f;
        for (std::size_t i = 0; i < droppedLogs_.size(); ++i) {
            const glm::vec3 diff = droppedLogs_[i].pos - footCenter;
            const f32 dSq = glm::dot(diff, diff);
            if (dSq < bestDistSq) {
                bestDistSq = dSq;
                pickLogIdx = i;
            }
        }

        std::optional<std::pair<ColumnCoord, std::size_t>> bestFootProp;
        const i32 pColX = floorDiv(static_cast<i32>(std::floor(playerPos_.x)), kChunkSize);
        const i32 pColZ = floorDiv(static_cast<i32>(std::floor(playerPos_.z)), kChunkSize);
        for (i32 dz = -1; dz <= 1; ++dz) {
            for (i32 dx = -1; dx <= 1; ++dx) {
                const ColumnCoord col{pColX + dx, pColZ + dz};
                const auto it = columnGroundProps_.find(col);
                if (it == columnGroundProps_.end() || !registry_.valid(it->second)) {
                    continue;
                }
                const auto& gp = registry_.get<const ColumnGroundProps>(it->second);
                for (std::size_t i = 0U; i < gp.props.size(); ++i) {
                    if (isReefPropKind(gp.props[i].kind) || isFloraPropKind(gp.props[i].kind)) {
                        continue;
                    }
                    const glm::vec3 diff = gp.props[i].worldPos - footCenter;
                    const f32 dSq = glm::dot(diff, diff);
                    if (dSq < bestDistSq) {
                        bestDistSq = dSq;
                        pickLogIdx.reset();
                        bestFootProp = {col, i};
                    }
                }
            }
        }

        if (bestFootProp.has_value()) {
            const auto it = columnGroundProps_.find(bestFootProp->first);
            if (it != columnGroundProps_.end() && registry_.valid(it->second)) {
                auto& gp = registry_.get<ColumnGroundProps>(it->second);
                const std::size_t idx = bestFootProp->second;
                if (idx < gp.props.size()) {
                    const GroundPropData picked = gp.props[idx];
                    ToolKind rk = ToolKind::Stick;
                    const char* msg = "PICKED UP STICK";
                    if (picked.kind == GroundPropKind::Cobblestone) {
                        rk = ToolKind::Cobblestone;
                        msg = "PICKED UP COBBLESTONE";
                    } else if (picked.kind == GroundPropKind::Flint) {
                        rk = ToolKind::Flint;
                        msg = "PICKED UP FLINT";
                    } else if (picked.kind == GroundPropKind::CopperBit) {
                        rk = ToolKind::CopperNugget;
                        msg = "PICKED UP COPPER NUGGET  (ORE VEIN BELOW)";
                    }
                    if (!addItemToHotbar(HotbarItem::fromResource(rk, 1U)) && activeGameMode_ == GameMode::Survival) {
                        showToast("HOTBAR FULL", 1.2f);
                        return false;
                    }
                    pickedGroundPropKeys_.insert(picked.key);
                    gp.props[idx] = gp.props.back();
                    gp.props.pop_back();
                    startPlayerAction(PlayerActionAnim::GenericSwing, 0.28f);
                    showToast(msg, (picked.kind == GroundPropKind::CopperBit) ? 2.4f : 1.5f);
                    return true;
                }
            }
        }
    }

    if (!pickLogIdx.has_value() || *pickLogIdx >= droppedLogs_.size()) {
        return false;
    }

    const u8 species = droppedLogs_[*pickLogIdx].species;
    const BlockId pickedLog = blockForLogSpecies(species);
    const HotbarItem logItem = HotbarItem::fromBlock(pickedLog, 1U);
    if (!addItemToHotbar(logItem) && activeGameMode_ == GameMode::Survival) {
        showToast("HOTBAR FULL", 1.2f);
        return false;
    }

    droppedLogs_[*pickLogIdx] = droppedLogs_.back();
    droppedLogs_.pop_back();
    startPlayerAction(PlayerActionAnim::GenericSwing, 0.28f);

    char buf[64]{};
    std::snprintf(buf, sizeof(buf), "PICKED UP %s LOG", logSpeciesUpperName(species));
    showToast(buf, 1.5f);
    return true;
}

void App::updateFallingTrees(f32 dt) {
    if (!world_ || dt <= 0.0f) {
        return;
    }
    const f32 stepDt = std::min(dt, 0.05f);

    // Decay short-lived 3D combat spark/parry bursts, floating damage numbers & HUD feedback flash
    playerCombatFeedbackFlash_ = std::max(0.0f, playerCombatFeedbackFlash_ - stepDt * 3.4f);
    for (std::size_t fi = 0U; fi < combatFlashes_.size(); ) {
        combatFlashes_[fi].ageSec += stepDt;
        if (combatFlashes_[fi].ageSec >= combatFlashes_[fi].durationSec) {
            combatFlashes_[fi] = combatFlashes_.back();
            combatFlashes_.pop_back();
        } else {
            ++fi;
        }
    }
    for (std::size_t pi = 0U; pi < damagePopups_.size(); ) {
        FloatingDamagePopup& dp = damagePopups_[pi];
        dp.ageSec += stepDt;
        if (dp.ageSec >= dp.maxAgeSec) {
            damagePopups_[pi] = std::move(damagePopups_.back());
            damagePopups_.pop_back();
        } else {
            dp.worldPos += dp.vel * stepDt;
            dp.vel.x *= std::exp(-4.5f * stepDt);
            dp.vel.z *= std::exp(-4.5f * stepDt);
            dp.vel.y -= 2.9f * stepDt;
            ++pi;
        }
    }

    auto view = registry_.view<TreeEntity>();
    for (const auto [te, tree] : view.each()) {
        (void)te;
        if (tree.shakeTimer > 0.0f) {
            tree.shakeTimer = std::max(0.0f, tree.shakeTimer - stepDt);
        }
        if (!tree.falling) {
            continue;
        }
        // Estimate ground landing angle along fall direction (~86 deg on flat ground)
        const f32 sampleDist = std::clamp(tree.treeHeight * 0.55f, 2.5f, 6.0f);
        const f32 landY = static_cast<f32>(world_->sampleSurfaceHeight(
            static_cast<i32>(std::floor(tree.basePos.x + tree.fallDirXZ.x * sampleDist)),
            static_cast<i32>(std::floor(tree.basePos.z + tree.fallDirXZ.y * sampleDist))) + 1);
        const f32 dropY = (tree.basePos.y + tree.chopCutY) - landY;
        const f32 maxFallAngle = std::clamp(1.50f + std::atan2(dropY, sampleDist) * 0.45f, 1.25f, 1.72f);

        if (tree.fallAngleRad < maxFallAngle) {
            // Accelerating gravity torque: slow initial crack -> dramatic accelerating crash!
            const f32 angAccel = 2.95f * std::sin(std::max(0.14f, tree.fallAngleRad)) + 0.62f;
            tree.fallAngVel += angAccel * stepDt;
            tree.fallAngleRad += tree.fallAngVel * stepDt;
            if (tree.fallAngleRad >= maxFallAngle) {
                tree.fallAngleRad = maxFallAngle;
                tree.fallAngVel = 0.0f;
                // Ground slam burst: wood + leaf Voronoi shards + subtle camera thud!
                const glm::vec3 slamPos{
                    tree.basePos.x + tree.fallDirXZ.x * std::min(tree.treeHeight * 0.45f, 3.6f),
                    landY + 0.4f,
                    tree.basePos.z + tree.fallDirXZ.y * std::min(tree.treeHeight * 0.45f, 3.6f),
                };
                const glm::ivec3 slamCell{
                    static_cast<i32>(std::floor(slamPos.x)),
                    static_cast<i32>(std::floor(slamPos.y)),
                    static_cast<i32>(std::floor(slamPos.z)),
                };
                particleRng_ ^= (particleRng_ << 13U);
                particleRng_ ^= (particleRng_ >> 17U);
                particleRng_ ^= (particleRng_ << 5U);
                const BlockId leafBlk = (tree.species == TreeSpecies::Pine || tree.species == TreeSpecies::Redwood || tree.species == TreeSpecies::Cypress)
                    ? BlockId::PineLeaves
                    : ((tree.species == TreeSpecies::Maple) ? BlockId::AutumnLeaves : BlockId::OakLeaves);
                spawnVoronoiBlockFracture(slamCell, leafBlk, particleRng_, fractureShards_);
                soundSystem_.emitPulse(slamPos, 34.0f, SoundCategory::TreeFall, false, 1.35f);
                const glm::vec3 toPlayer = playerPos_ - slamPos;
                if (glm::dot(toPlayer, toPlayer) < 16.0f * 16.0f) {
                    cameraPunchPitch_ = -1.8f;
                }
            }
        } else {
            tree.fallenRestTimer += stepDt;
            if (tree.fallenRestTimer >= 0.45f) {
                // Split fallen trunk into individual physical ground logs along the exact direction the tree fell!
                tree.falling = false;
                tree.stumpOnly = true;
                ++tree.visualVersion;

                const u8 sp = static_cast<u8>(tree.species);
                const i32 logCount = std::clamp(
                    static_cast<i32>(std::lround(tree.treeHeight * 0.36f + tree.baseTrunkRadius * 2.2f)),
                    3,
                    10);
                const f32 logScale = std::clamp(tree.baseTrunkRadius * 4.8f, 1.25f, 1.68f);
                const f32 spacing = 1.02f * logScale;
                const f32 baseYaw = std::atan2(tree.fallDirXZ.x, tree.fallDirXZ.y);
                const glm::vec2 perpXZ{-tree.fallDirXZ.y, tree.fallDirXZ.x};

                auto nextRand01 = [&]() noexcept -> f32 {
                    particleRng_ ^= (particleRng_ << 13U);
                    particleRng_ ^= (particleRng_ >> 17U);
                    particleRng_ ^= (particleRng_ << 5U);
                    return static_cast<f32>(particleRng_ & 0x00FFFFFFU) / 16777215.0f;
                };

                for (i32 li = 0; li < logCount; ++li) {
                    const f32 along = 1.15f + static_cast<f32>(li) * spacing;
                    const f32 latJitter = (nextRand01() - 0.5f) * 0.34f;
                    const f32 lx = tree.basePos.x + tree.fallDirXZ.x * along + perpXZ.x * latJitter;
                    const f32 lz = tree.basePos.z + tree.fallDirXZ.y * along + perpXZ.y * latJitter;
                    const i32 ix = static_cast<i32>(std::floor(lx));
                    const i32 iz = static_cast<i32>(std::floor(lz));
                    const i32 surfY = world_->sampleSurfaceHeight(ix, iz);
                    const BlockId topB = world_->getBlock(ix, surfY, iz);
                    const f32 groundY = static_cast<f32>(surfY) + (isSolidBlock(topB) ? blockTopHeight(topB) : 1.0f);

                    const f32 sideRoll = (nextRand01() - 0.5f) * 1.45f;
                    const f32 yawJit = (nextRand01() - 0.5f) * 0.32f;
                    droppedLogs_.push_back(DroppedLogEntity{
                        glm::vec3{lx, groundY + 0.14f, lz},
                        glm::vec3{
                            tree.fallDirXZ.x * 0.35f + perpXZ.x * sideRoll,
                            0.85f + nextRand01() * 0.80f,
                            tree.fallDirXZ.y * 0.35f + perpXZ.y * sideRoll,
                        },
                        baseYaw + yawJit,
                        sp,
                        logScale,
                    });
                }
            }
        }
    }

    // Advance ground settling & gentle roll physics for all dropped tree logs!
    for (DroppedLogEntity& dl : droppedLogs_) {
        if (glm::dot(dl.vel, dl.vel) < 1e-4f) {
            // Still verify ground support below in case a block underneath was broken
            const i32 ix = static_cast<i32>(std::floor(dl.pos.x));
            const i32 iy = static_cast<i32>(std::floor(dl.pos.y - 0.04f));
            const i32 iz = static_cast<i32>(std::floor(dl.pos.z));
            const BlockId below = world_->getBlock(ix, iy, iz);
            if (isSolidBlock(below) && dl.pos.y <= static_cast<f32>(iy) + blockTopHeight(below) + 0.04f) {
                continue;
            }
        }
        dl.vel.y = std::max(-24.0f, dl.vel.y - 18.5f * stepDt);
        dl.pos += dl.vel * stepDt;

        const i32 ix = static_cast<i32>(std::floor(dl.pos.x));
        const i32 iz = static_cast<i32>(std::floor(dl.pos.z));
        // Scan down a few voxels from current Y to find exact solid ground / slab top
        const i32 startY = static_cast<i32>(std::floor(dl.pos.y + 0.35f));
        f32 supportY = static_cast<f32>(world_->sampleSurfaceHeight(ix, iz) + 1);
        for (i32 sy = startY; sy >= startY - 4; --sy) {
            const BlockId b = world_->getBlock(ix, sy, iz);
            if (isSolidBlock(b)) {
                supportY = static_cast<f32>(sy) + blockTopHeight(b);
                break;
            }
        }
        if (dl.pos.y <= supportY) {
            dl.pos.y = supportY;
            if (dl.vel.y < -1.1f) {
                dl.vel.y = -dl.vel.y * 0.22f;
            } else {
                dl.vel.y = 0.0f;
            }
            const f32 damp = std::exp(-7.5f * stepDt);
            dl.vel.x *= damp;
            dl.vel.z *= damp;
            if (std::abs(dl.vel.x) < 0.03f && std::abs(dl.vel.z) < 0.03f && dl.vel.y == 0.0f) {
                dl.vel = glm::vec3{0.0f};
            }
        }
    }
    if (droppedLogs_.size() > 160U) {
        const std::size_t excess = droppedLogs_.size() - 160U;
        droppedLogs_.erase(droppedLogs_.begin(), droppedLogs_.begin() + static_cast<std::ptrdiff_t>(excess));
    }
}

bool App::breakVoxelBlock(const glm::ivec3& blockPos) {
    if (!world_) {
        return false;
    }
    const BlockId brokenBlock = world_->getBlock(blockPos.x, blockPos.y, blockPos.z);
    if (!isSolidBlock(brokenBlock)) {
        return false;
    }
    // Choice 2A: Clear accumulated SnowPad on first strike so players never accidentally smash roofs/stairs under snow!
    if (tryClearSnowPadAt(blockPos, glm::ivec3{0, 1, 0}, /*withShovel=*/true)) {
        return true;
    }
    std::vector<CompletedChunkMesh> immediate;
    if (!world_->setBlock(blockPos.x, blockPos.y, blockPos.z, BlockId::Air, immediate)) {
        return false;
    }
    applyImmediateChunkMeshes(immediate);
    paintOverlay_.clearBlock(blockPos);
    soilSystem_.clearSoilAt(blockPos);
    const f32 by = static_cast<f32>(blockPos.y);
    clearPlantsInCell(blockPos, by - 0.1f, by + 1.35f);
    clearGroundPropsInCell(blockPos, by - 0.1f, by + 1.35f);
    // Detach any wall/ground torches whose supporting block was just mined!
    for (std::size_t ti = 0U; ti < placedTorches_.size(); ) {
        if ((placedTorches_[ti].blockPos - placedTorches_[ti].attachNormal) == blockPos) {
            const PlacedTorchEntity detached = placedTorches_[ti];
            placedTorches_[ti] = placedTorches_.back();
            placedTorches_.pop_back();
            (void)addItemToHotbar(HotbarItem::fromTool(
                detached.lit ? ToolKind::TorchLit : ToolKind::TorchUnlit,
                MetalType::Flint,
                1U));
        } else {
            ++ti;
        }
    }
    // Detach any placed ground items, piles or wall-leaned tools whose supporting floor/wall block was mined!
    if (const std::vector<HotbarItem> detachedItems = groundStorage_.removeUnsupportedByBlock(blockPos); !detachedItems.empty()) {
        for (const HotbarItem& di : detachedItems) {
            (void)addItemToHotbar(di);
        }
    }
    particleRng_ ^= (particleRng_ << 13U);
    particleRng_ ^= (particleRng_ >> 17U);
    particleRng_ ^= (particleRng_ << 5U);
    spawnVoronoiBlockFracture(blockPos, brokenBlock, particleRng_, fractureShards_);
    soundSystem_.emitPulse(glm::vec3{blockPos} + glm::vec3{0.5f}, 16.0f, SoundCategory::ToolWork, false);
    if (baseBlock(brokenBlock) == BlockId::CopperOre) {
        // Choice 1A (Vintage Story style): mining Copper Ore yields 2-4 Copper Nuggets!
        particleRng_ ^= (particleRng_ << 13U);
        particleRng_ ^= (particleRng_ >> 17U);
        particleRng_ ^= (particleRng_ << 5U);
        const u16 nuggetQty = static_cast<u16>(2U + (particleRng_ % 3U));
        (void)addItemToHotbar(HotbarItem::fromResource(ToolKind::CopperNugget, nuggetQty));
        char mineBuf[64]{};
        std::snprintf(mineBuf, sizeof(mineBuf), "MINED %uX COPPER NUGGET", static_cast<unsigned>(nuggetQty));
        showToast(mineBuf, 1.8f);
    } else {
        const BlockId dropBlock = isWall(brokenBlock)
            ? baseBlock(brokenBlock)
            : canonicalItemBlock(brokenBlock);
        const HotbarItem brokenItem = HotbarItem::fromBlock(dropBlock, 1U);
        if (!brokenItem.isEmpty()) {
            addItemToHotbar(brokenItem);
        }
    }
    dynamicWater_.onBlockBroken(
        blockPos,
        [this](i32 bx, i32 by2, i32 bz) noexcept { return world_->getBlock(bx, by2, bz); },
        [this](f32 wx, f32 wz) { return world_->sampleWaterForce(wx, wz); });
    return true;
}

void App::updateCamera(f32 dt) {
    const bool* keys = SDL_GetKeyboardState(nullptr);
    if (!keys || !world_) {
        return;
    }
    const f32 stepDt = std::min(dt, 0.05f);

    // Decay short-lived 3D combat spark/parry bursts, floating damage numbers & HUD feedback flash
    playerCombatFeedbackFlash_ = std::max(0.0f, playerCombatFeedbackFlash_ - stepDt * 3.4f);
    for (std::size_t fi = 0U; fi < combatFlashes_.size(); ) {
        combatFlashes_[fi].ageSec += stepDt;
        if (combatFlashes_[fi].ageSec >= combatFlashes_[fi].durationSec) {
            combatFlashes_[fi] = combatFlashes_.back();
            combatFlashes_.pop_back();
        } else {
            ++fi;
        }
    }
    for (std::size_t pi = 0U; pi < damagePopups_.size(); ) {
        FloatingDamagePopup& dp = damagePopups_[pi];
        dp.ageSec += stepDt;
        if (dp.ageSec >= dp.maxAgeSec) {
            damagePopups_[pi] = std::move(damagePopups_.back());
            damagePopups_.pop_back();
        } else {
            dp.worldPos += dp.vel * stepDt;
            dp.vel.x *= std::exp(-4.5f * stepDt);
            dp.vel.z *= std::exp(-4.5f * stepDt);
            dp.vel.y -= 2.9f * stepDt;
            ++pi;
        }
    }
    if (topDownMode_) {
        lmbHeld_ = false;
        axePendingImpact_ = false;
        pickaxePendingImpact_ = false;
        shovelPendingImpact_ = false;
        hoePendingImpact_ = false;
        knifePendingImpact_ = false;
        clearActiveBlockDamage();
        const f32 panSpeed = (keys[SDL_SCANCODE_LSHIFT] ? 38.0f : 18.0f) * (topDownHeight_ / 28.0f);
        if (keys[SDL_SCANCODE_W]) topDownCenterXZ_.y -= panSpeed * stepDt;
        if (keys[SDL_SCANCODE_S]) topDownCenterXZ_.y += panSpeed * stepDt;
        if (keys[SDL_SCANCODE_A]) topDownCenterXZ_.x -= panSpeed * stepDt;
        if (keys[SDL_SCANCODE_D]) topDownCenterXZ_.x += panSpeed * stepDt;
        if (keys[SDL_SCANCODE_SPACE]) topDownHeight_ = std::clamp(topDownHeight_ + 20.0f * stepDt, 12.0f, 72.0f);
        if (keys[SDL_SCANCODE_LCTRL]) topDownHeight_ = std::clamp(topDownHeight_ - 20.0f * stepDt, 12.0f, 72.0f);
        syncCameraToPlayer();
        return;
    }

    // Smooth damped camera punch decay (tactile axe chop impact recoil in FPS)
    const f32 punchDecay = std::exp(-16.0f * stepDt);
    cameraPunchPitch_ *= punchDecay;
    cameraPunchYaw_ *= punchDecay;
    if (std::abs(cameraPunchPitch_) < 0.02f) cameraPunchPitch_ = 0.0f;
    if (std::abs(cameraPunchYaw_) < 0.02f) cameraPunchYaw_ = 0.0f;

    const HotbarItem activeSlotItem = activeHeldHotbarItem();
    const bool holdingAxeNow = activeSlotItem.isTool() && isAxeTool(activeSlotItem.tool);
    const bool holdingPickaxeNow = activeSlotItem.isTool() && isPickaxeTool(activeSlotItem.tool);
    const bool holdingShovelNow = activeSlotItem.isTool() && isShovelTool(activeSlotItem.tool);
    const bool holdingHoeNow = activeSlotItem.isTool() && isHoeTool(activeSlotItem.tool);
    const bool holdingKnifeNow = activeSlotItem.isTool() && isKnifeTool(activeSlotItem.tool);
    if (!holdingAxeNow && (playerActionAnim_ == PlayerActionAnim::AxeChop || playerActionAnim_ == PlayerActionAnim::AxeAttack)) {
        axePendingImpact_ = false;
        playerActionAnim_ = PlayerActionAnim::GenericSwing;
    }
    if (!holdingPickaxeNow && playerActionAnim_ == PlayerActionAnim::PickaxeMine) {
        pickaxePendingImpact_ = false;
        playerActionAnim_ = PlayerActionAnim::GenericSwing;
    }
    if (!holdingShovelNow && playerActionAnim_ == PlayerActionAnim::ShovelDig) {
        shovelPendingImpact_ = false;
        playerActionAnim_ = PlayerActionAnim::GenericSwing;
    }
    if (!holdingHoeNow && playerActionAnim_ == PlayerActionAnim::HoeTill) {
        hoePendingImpact_ = false;
        playerActionAnim_ = PlayerActionAnim::GenericSwing;
    }
    if (!holdingKnifeNow && playerActionAnim_ == PlayerActionAnim::KnifeCut) {
        knifePendingImpact_ = false;
        playerActionAnim_ = PlayerActionAnim::GenericSwing;
    }

    // Auto-clear partial 3D block fracture damage after 4.0s idle or if the block changed/vanished (3A)
    if (activeBlockDamage_.has_value()) {
        activeBlockDamage_->idleSec += stepDt;
        const BlockId liveB = world_->getBlock(
            activeBlockDamage_->blockPos.x,
            activeBlockDamage_->blockPos.y,
            activeBlockDamage_->blockPos.z);
        if (activeBlockDamage_->idleSec >= 4.0f || liveB != activeBlockDamage_->blockId || !isSolidBlock(liveB)) {
            clearActiveBlockDamage();
        }
    }

    if (lmbHeld_) {
        lmbHoldSec_ += stepDt;
    }

    // Advance player action animation with crisp Hit-Stop right at axe wood impact!
    if (playerHitStopTimer_ > 0.0f) {
        playerHitStopTimer_ = std::max(0.0f, playerHitStopTimer_ - stepDt);
    } else if (playerSwingTimer_ > 0.0f) {
        playerSwingTimer_ = std::max(0.0f, playerSwingTimer_ - stepDt);
        const f32 prog = 1.0f - (playerSwingTimer_ / std::max(0.05f, playerActionDuration_));
        if (playerActionAnim_ == PlayerActionAnim::AxeChop && axePendingImpact_ && prog >= 0.57f) {
            axePendingImpact_ = false;
            bool landedImpact = false;
            const glm::vec3 eyePos = playerEyePos();
            const glm::vec3 lookDir = playerLookDir();
            const MetalType axeMetal = isFlintOnlyTool(activeSlotItem.tool) ? MetalType::Flint : activeSlotItem.metal;
            if (axeImpactTreeEntity_ != entt::null) {
                const entt::entity targetTree = axeImpactTreeEntity_;
                const glm::vec3 targetPt = axeImpactTreePoint_;
                axeImpactTreeEntity_ = entt::null;
                // Re-check live tree aim first; fallback to original tree if still within chopping reach
                if (const auto liveTree = raycastTree(eyePos, lookDir, 7.5f); liveTree.has_value()) {
                    landedImpact = applyAxeChopToTree(liveTree->entity, liveTree->hitPoint, axeMetal);
                } else if (registry_.valid(targetTree) && registry_.all_of<TreeEntity>(targetTree)) {
                    const auto& tr = registry_.get<TreeEntity>(targetTree);
                    const glm::vec3 d = tr.basePos - playerPos_;
                    if (d.x * d.x + d.z * d.z <= 8.0f * 8.0f) {
                        landedImpact = applyAxeChopToTree(targetTree, targetPt, axeMetal);
                    }
                }
            } else if (axeImpactIsLogPile_) {
                if (const auto lpHit = raycastLogPile(eyePos, lookDir, 16.0f); lpHit.has_value()) {
                    const bool shiftHeld = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0U;
                    LogPileEntity& lp = logPiles_[lpHit->index];
                    if (shiftHeld || lp.count <= 1U) {
                        logPiles_[lpHit->index] = logPiles_.back();
                        logPiles_.pop_back();
                    } else {
                        --lp.count;
                    }
                    landedImpact = true;
                }
            } else {
                // Prefer live aimed wood block if still aiming at wood; otherwise chop original target if still in reach
                glm::ivec3 chopTarget = axeImpactBlockPos_;
                if (const auto liveHit = world_->raycastBlock(eyePos, lookDir, 16.0f);
                    liveHit.has_value() && isWoodBlock(liveHit->block)) {
                    chopTarget = liveHit->blockPos;
                }
                const glm::vec3 diff = (glm::vec3{chopTarget} + glm::vec3{0.5f}) - eyePos;
                if (glm::dot(diff, diff) <= 16.5f * 16.5f &&
                    isWoodBlock(world_->getBlock(chopTarget.x, chopTarget.y, chopTarget.z))) {
                    landedImpact = breakVoxelBlock(chopTarget);
                }
            }
            if (landedImpact) {
                playerHitStopTimer_ = 0.048f; // Tactile 48ms impact freeze as the axe bites into wood!
                cameraPunchPitch_ = -2.4f;
                cameraPunchYaw_ = -2.2f;
            }
        } else if (playerActionAnim_ == PlayerActionAnim::PickaxeMine && pickaxePendingImpact_ && prog >= 0.56f) {
            pickaxePendingImpact_ = false;
            const glm::vec3 eyePos = playerEyePos();
            const glm::vec3 lookDir = playerLookDir();
            glm::ivec3 mineTarget = pickaxeImpactBlockPos_;
            glm::ivec3 mineNormal = pickaxeImpactFaceNormal_;
            if (const auto liveHit = world_->raycastBlock(eyePos, lookDir, 16.0f); liveHit.has_value()) {
                mineTarget = liveHit->blockPos;
                mineNormal = liveHit->faceNormal;
            }
            const glm::vec3 diff = (glm::vec3{mineTarget} + glm::vec3{0.5f}) - eyePos;
            if (glm::dot(diff, diff) <= 16.5f * 16.5f) {
                bool brokeBlock = false;
                if (applyPickaxeHitToBlock(mineTarget, mineNormal, activeSlotItem.metal, brokeBlock)) {
                    playerHitStopTimer_ = brokeBlock ? 0.054f : 0.044f;
                    cameraPunchPitch_ = brokeBlock ? -2.8f : -2.1f;
                    cameraPunchYaw_ = 0.0f;
                }
            }
        } else if (playerActionAnim_ == PlayerActionAnim::ShovelDig && shovelPendingImpact_ && prog >= 0.46f) {
            shovelPendingImpact_ = false;
            const glm::vec3 eyePos = playerEyePos();
            const glm::vec3 lookDir = playerLookDir();
            glm::ivec3 digTarget = shovelImpactBlockPos_;
            glm::ivec3 digNormal = shovelImpactFaceNormal_;
            if (const auto liveHit = world_->raycastBlock(eyePos, lookDir, 16.0f); liveHit.has_value()) {
                digTarget = liveHit->blockPos;
                digNormal = liveHit->faceNormal;
            }
            const glm::vec3 diff = (glm::vec3{digTarget} + glm::vec3{0.5f}) - eyePos;
            if (glm::dot(diff, diff) <= 16.5f * 16.5f) {
                bool brokeBlock = false;
                if (applyShovelHitToBlock(digTarget, digNormal, activeSlotItem.metal, brokeBlock)) {
                    playerHitStopTimer_ = brokeBlock ? 0.036f : 0.028f;
                    cameraPunchPitch_ = brokeBlock ? -1.4f : -0.9f;
                    cameraPunchYaw_ = 0.5f;
                }
            }
        } else if (playerActionAnim_ == PlayerActionAnim::HoeTill && hoePendingImpact_ && prog >= 0.52f) {
            hoePendingImpact_ = false;
            const glm::vec3 eyePos = playerEyePos();
            const glm::vec3 lookDir = playerLookDir();
            glm::ivec3 hoeTarget = hoeImpactBlockPos_;
            glm::ivec3 hoeNormal = hoeImpactFaceNormal_;
            if (const auto liveHit = world_->raycastBlock(eyePos, lookDir, 16.0f); liveHit.has_value()) {
                hoeTarget = liveHit->blockPos;
                hoeNormal = liveHit->faceNormal;
            }
            const glm::vec3 diff = (glm::vec3{hoeTarget} + glm::vec3{0.5f}) - eyePos;
            if (glm::dot(diff, diff) <= 16.5f * 16.5f) {
                bool acted = false;
                if (hoeImpactIsTill_) {
                    acted = applyHoeTillAt(hoeTarget, hoeNormal);
                } else if (activeGameMode_ == GameMode::Survival) {
                    bool broke = false;
                    acted = applySurvivalHandHitToBlock(hoeTarget, hoeNormal, broke);
                } else {
                    acted = breakVoxelBlock(hoeTarget);
                }
                if (acted) {
                    playerHitStopTimer_ = 0.032f;
                    cameraPunchPitch_ = -1.6f;
                    cameraPunchYaw_ = 0.0f;
                }
            }
        } else if (playerActionAnim_ == PlayerActionAnim::KnifeCut && knifePendingImpact_ && prog >= 0.54f) {
            knifePendingImpact_ = false;
            if (applyKnifeCutInFront()) {
                playerHitStopTimer_ = 0.024f;
                cameraPunchPitch_ = -0.7f;
                cameraPunchYaw_ = -1.1f;
            }
        }
        if (playerSwingTimer_ <= 0.0f) {
            playerActionAnim_ = PlayerActionAnim::None;
            playerActionDuration_ = 0.32f;
            axePendingImpact_ = false;
            pickaxePendingImpact_ = false;
            shovelPendingImpact_ = false;
            hoePendingImpact_ = false;
            knifePendingImpact_ = false;
        }
    }

    // Continuous two-handed overhead mining while holding LMB with a Pickaxe
    if (lmbHeld_ && holdingPickaxeNow && mouseCaptured_ && !radialWheelOpen_ &&
        playerSwingTimer_ <= 0.0f && playerHitStopTimer_ <= 0.0f) {
        const glm::vec3 eyePos = playerEyePos();
        const glm::vec3 lookDir = playerLookDir();
        const auto hit = world_->raycastBlock(eyePos, lookDir, 16.0f);
        if (hit.has_value()) {
            startPlayerAction(PlayerActionAnim::PickaxeMine, 0.76f);
            pickaxePendingImpact_ = true;
            pickaxeImpactBlockPos_ = hit->blockPos;
            pickaxeImpactFaceNormal_ = hit->faceNormal;
        } else if (lmbHoldSec_ >= 0.22f) {
            startPlayerAction(PlayerActionAnim::PickaxeMine, 0.76f);
            pickaxePendingImpact_ = false;
        }
    }

    // Continuous Shovel digging while holding LMB
    if (lmbHeld_ && holdingShovelNow && mouseCaptured_ && !radialWheelOpen_ &&
        playerSwingTimer_ <= 0.0f && playerHitStopTimer_ <= 0.0f) {
        const glm::vec3 eyePos = playerEyePos();
        const glm::vec3 lookDir = playerLookDir();
        const auto hit = world_->raycastBlock(eyePos, lookDir, 16.0f);
        if (hit.has_value()) {
            startPlayerAction(PlayerActionAnim::ShovelDig, 0.62f);
            shovelPendingImpact_ = true;
            shovelImpactBlockPos_ = hit->blockPos;
            shovelImpactFaceNormal_ = hit->faceNormal;
        } else if (lmbHoldSec_ >= 0.22f) {
            startPlayerAction(PlayerActionAnim::ShovelDig, 0.62f);
            shovelPendingImpact_ = false;
        }
    }

    // Continuous Hoe chopping while holding LMB
    if (lmbHeld_ && holdingHoeNow && mouseCaptured_ && !radialWheelOpen_ &&
        playerSwingTimer_ <= 0.0f && playerHitStopTimer_ <= 0.0f) {
        const glm::vec3 eyePos = playerEyePos();
        const glm::vec3 lookDir = playerLookDir();
        const auto hit = world_->raycastBlock(eyePos, lookDir, 16.0f);
        if (hit.has_value()) {
            startPlayerAction(PlayerActionAnim::HoeTill, 0.64f);
            hoePendingImpact_ = true;
            hoeImpactIsTill_ = false;
            hoeImpactBlockPos_ = hit->blockPos;
            hoeImpactFaceNormal_ = hit->faceNormal;
        }
    }

    // Continuous Knife stalk-cutting while holding LMB over Cattails / Reeds / Grass / Rice!
    if (lmbHeld_ && holdingKnifeNow && mouseCaptured_ && !radialWheelOpen_ &&
        playerSwingTimer_ <= 0.0f && playerHitStopTimer_ <= 0.0f) {
        const glm::vec3 eyePos = playerEyePos();
        const glm::vec3 lookDir = playerLookDir();
        const auto blkHit = world_->raycastBlock(eyePos, lookDir, 10.0f);
        const f32 maxD = blkHit.has_value() ? blkHit->distance : 10.0f;
        const auto plantHit = raycastPlant(eyePos, lookDir, maxD);
        const f32 cropMaxD = plantHit.has_value() ? plantHit->distance : maxD;
        const auto cropHit = cropSystem_.raycast(eyePos, lookDir, cropMaxD);
        if (cropHit.has_value() || plantHit.has_value()) {
            startPlayerAction(PlayerActionAnim::KnifeCut, 0.52f);
            knifePendingImpact_ = true;
        }
    }

    // Continuous two-handed wood chopping while holding LMB with an Axe (or heavy chop if held > 0.22s!)
    if (lmbHeld_ && holdingAxeNow && mouseCaptured_ && !radialWheelOpen_ &&
        playerSwingTimer_ <= 0.0f && playerHitStopTimer_ <= 0.0f) {
        const glm::vec3 eyePos = playerEyePos();
        const glm::vec3 lookDir = playerLookDir();
        const auto hit = world_->raycastBlock(eyePos, lookDir, 16.0f);
        const f32 lpMax = hit.has_value() ? hit->distance : 16.0f;
        const auto lpHit = raycastLogPile(eyePos, lookDir, lpMax);
        const f32 trMax = std::min(7.5f, lpHit.has_value() ? lpHit->distance : lpMax);
        const auto trHit = raycastTree(eyePos, lookDir, trMax);
        if (trHit.has_value()) {
            startPlayerAction(PlayerActionAnim::AxeChop, 0.78f);
            axePendingImpact_ = true;
            axeImpactIsLogPile_ = false;
            axeImpactTreeEntity_ = trHit->entity;
            axeImpactTreePoint_ = trHit->hitPoint;
        } else if (lpHit.has_value()) {
            startPlayerAction(PlayerActionAnim::AxeChop, 0.78f);
            axePendingImpact_ = true;
            axeImpactIsLogPile_ = true;
            axeImpactBlockPos_ = lpHit->blockPos;
        } else if (hit.has_value() && isWoodBlock(hit->block)) {
            startPlayerAction(PlayerActionAnim::AxeChop, 0.78f);
            axePendingImpact_ = true;
            axeImpactIsLogPile_ = false;
            axeImpactBlockPos_ = hit->blockPos;
        } else if (lmbHoldSec_ >= 0.22f) {
            // Holding LMB in air also performs the two-handed heavy chop cleanly!
            startPlayerAction(PlayerActionAnim::AxeChop, 0.78f);
        }
    }

    // Continuous bare-hand / non-specialized digging while holding LMB in Survival mode!
    const HotbarItem heldForDig = activeHeldHotbarItem();
    const bool holdingFishingRodNow = heldForDig.isTool() && heldForDig.tool == ToolKind::FishingRod;
    const bool holdingPaintbrushNow = heldForDig.isTool() && heldForDig.tool == ToolKind::Paintbrush;
    if (holdingPaintbrushNow && lmbHeld_ && mouseCaptured_ && !paintMenuOpen_ && !radialWheelOpen_) {
        if (applyPaintAtCrosshair(true) && playerSwingTimer_ <= 0.04f) {
            startPlayerAction(PlayerActionAnim::GenericSwing, 0.16f);
        }
    } else if (!lmbHeld_) {
        hasLastPaintDrag_ = false;
    }
    if (lmbHeld_ && activeGameMode_ == GameMode::Survival &&
        !holdingPickaxeNow && !holdingShovelNow && !holdingHoeNow && !holdingKnifeNow &&
        !holdingAxeNow && !holdingFishingRodNow && !holdingPaintbrushNow &&
        mouseCaptured_ && !radialWheelOpen_ && !paintMenuOpen_ &&
        playerSwingTimer_ <= 0.0f && playerHitStopTimer_ <= 0.0f) {
        const glm::vec3 eyePos = playerEyePos();
        const glm::vec3 lookDir = playerLookDir();
        const auto hit = world_->raycastBlock(eyePos, lookDir, 16.0f);
        if (hit.has_value()) {
            startPlayerAction(PlayerActionAnim::GenericSwing, 0.40f);
            bool broke = false;
            applySurvivalHandHitToBlock(hit->blockPos, hit->faceNormal, broke);
        }
    }

    const f32 yawRad = glm::radians(playerLookYawDeg_);
    const glm::vec3 horizFwd{std::cos(yawRad), 0.0f, std::sin(yawRad)};
    const glm::vec3 horizRight{-horizFwd.z, 0.0f, horizFwd.x};
    const bool ctrlHeld = keys[SDL_SCANCODE_LCTRL] || keys[SDL_SCANCODE_RCTRL];
    const bool shiftHeld = keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT];

    glm::vec3 wishDir{0.0f};
    if (keys[SDL_SCANCODE_W]) wishDir += horizFwd;
    if (keys[SDL_SCANCODE_S]) wishDir -= horizFwd;
    if (keys[SDL_SCANCODE_D]) wishDir += horizRight;
    if (keys[SDL_SCANCODE_A]) wishDir -= horizRight;

    const bool hasHorizInput = glm::dot(wishDir, wishDir) > 1e-4f;
    if (hasHorizInput) {
        wishDir = glm::normalize(wishDir);
    }

    // Resolve unified Macro + Dynamic water state for Swimming, 3D Diving, Buoyancy & Oxygen
    climbCooldownSec_ = std::max(0.0f, climbCooldownSec_ - stepDt);
    const PlayerWaterSample water = samplePlayerWaterState();
    playerInWater_ = water.inWater && !playerFlyMode_;
    playerEyesUnderwater_ = water.eyesUnderwater && !playerFlyMode_;

    // Auto-catch ledge when holding [Space] + moving/facing a ledge while airborne or swimming near a shoreline slab/bank!
    if (!playerFlyMode_ && !playerClimbing_ && keys[SDL_SCANCODE_SPACE] &&
        ((!playerOnGround_ && playerVel_.y < 5.6f) ||
         (water.canSwim && (!playerDiving_ || water.submergeDepth <= 1.55f))) &&
        (hasHorizInput || keys[SDL_SCANCODE_W])) {
        const glm::vec3 climbDir = hasHorizInput ? wishDir : horizFwd;
        (void)tryStartLedgeClimb(climbDir, false);
    }

    // Splash burst + expanding ripple ring on water entry, exit, or dive surfacing!
    auto emitWaterRipple = [&](f32 wx, f32 wz, f32 strength) noexcept {
        waterRipples_[waterRippleCursor_] = glm::vec4{wx, wz, elapsedSec_, std::clamp(strength, 0.15f, 1.40f)};
        waterRippleCursor_ = (waterRippleCursor_ + 1U) % static_cast<u32>(PlayerRenderState::kMaxWaterRipples);
        waterRippleCount_ = std::min(waterRippleCount_ + 1U, static_cast<u32>(PlayerRenderState::kMaxWaterRipples));
        lastWaterRipplePosXZ_ = glm::vec2{wx, wz};
        waterRippleTimer_ = 0.0f;
    };

    if (playerInWater_ != wasInWater_ && !playerFlyMode_) {
        const f32 impactSpd = std::abs(playerVel_.y);
        emitWaterRipple(playerPos_.x, playerPos_.z, std::clamp(0.78f + impactSpd * 0.11f, 0.78f, 1.35f));
        if (playerInWater_) {
            soundSystem_.emitPulse(
                glm::vec3{playerPos_.x, water.waterSurfaceY, playerPos_.z},
                std::clamp(8.5f + impactSpd * 1.65f, 8.5f, 18.0f),
                SoundCategory::WaterSplash,
                false);
        }
        if (impactSpd > 1.2f || water.submergeDepth > 0.45f) {
            const int cnt = std::clamp(static_cast<int>(6.0f + impactSpd * 1.8f), 6, 20);
            for (int k = 0; k < cnt; ++k) {
                particleRng_ ^= (particleRng_ << 13U);
                particleRng_ ^= (particleRng_ >> 17U);
                particleRng_ ^= (particleRng_ << 5U);
                const f32 r0 = static_cast<f32>(particleRng_ & 0xFFFFU) / 65536.0f;
                const f32 r1 = static_cast<f32>((particleRng_ >> 16U) & 0xFFFFU) / 65536.0f;
                const f32 ang = r0 * 6.2831853f;
                const f32 radSpd = 0.8f + 1.8f * r1;
                waterBubbles_.push_back(WaterBubble{
                    glm::vec3{playerPos_.x + std::cos(ang) * 0.25f, water.waterSurfaceY + 0.04f, playerPos_.z + std::sin(ang) * 0.25f},
                    glm::vec3{std::cos(ang) * radSpd, 1.4f + 2.2f * r1, std::sin(ang) * radSpd},
                    0.0f, 0.45f + 0.25f * r0, 0.075f + 0.04f * r1, water.waterSurfaceY, true,
                });
            }
        }
        wasInWater_ = playerInWater_;
    }
    if (wasEyesUnderwater_ && !playerEyesUnderwater_ && playerInWater_ && !playerFlyMode_) {
        emitWaterRipple(playerPos_.x, playerPos_.z, 1.05f);
    }
    wasEyesUnderwater_ = playerEyesUnderwater_;

    // Resolve effective movement stance with ceiling clearance protection:
    //   Water (>= 0.85m deep) -> Swimming (Surface) or Diving (3D Look-Swim!)
    //   Ctrl  = Sprint (cancels Crouch/Prone if headroom allows)
    //   Shift = Sneak (Hold, quiet + ledge edge-guard) / Dive Down in water
    //   X     = Crouch (Toggle, 1.28m hitbox)
    //   Z     = Prone  (Toggle, 0.62m hitbox)
    bool sprinting = false;
    if (playerFlyMode_) {
        playerToggleStance_ = PlayerStance::Standing;
        playerStance_ = PlayerStance::Standing;
        playerSwimming_ = false;
        playerDiving_ = false;
        playerClimbing_ = false;
        playerCurrentHeight_ = 1.78f;
        sprinting = ctrlHeld;
    } else if (playerClimbing_) {
        playerSwimming_ = false;
        playerDiving_ = false;
        playerStance_ = PlayerStance::Climbing;
        playerCurrentHeight_ = climbFinishCrouch_ ? 1.28f : 1.78f;
    } else if (water.canSwim) {
        playerSwimming_ = true;
        playerToggleStance_ = PlayerStance::Standing;

        // Choice 1A: Enter Diving via [Shift], looking down + [W+Ctrl], or when eyes are underwater / roof overhead!
        const bool diveTrigger =
            shiftHeld ||
            (playerLookPitchDeg_ < -22.0f && keys[SDL_SCANCODE_W] && ctrlHeld) ||
            (water.eyesUnderwater && water.submergeDepth > 1.42f);
        if (diveTrigger) {
            playerDiving_ = true;
        } else if (playerDiving_) {
            const bool wantSurface =
                (water.submergeDepth <= 1.38f) &&
                !shiftHeld &&
                !(playerLookPitchDeg_ < -16.0f && keys[SDL_SCANCODE_W] && ctrlHeld) &&
                !playerCollidesAt(playerPos_, 1.48f);
            if (wantSurface) {
                playerDiving_ = false;
            }
        }

        // Safety unstick: if feet grazed a submerged slab lip, lift cleanly onto top of the slab
        // BEFORE testing overhead ceiling clearance so slabs NEVER trap the player in Diving mode!
        if (playerCollidesAt(playerPos_, 0.82f) && !playerCollidesAt(playerPos_ + glm::vec3{0.0f, 0.62f, 0.0f}, 0.82f)) {
            f32 lo = playerPos_.y;
            f32 hi = playerPos_.y + 0.62f;
            for (int it = 0; it < 7; ++it) {
                const f32 mid = 0.5f * (lo + hi);
                if (playerCollidesAt(glm::vec3{playerPos_.x, mid, playerPos_.z}, 0.82f)) {
                    lo = mid;
                } else {
                    hi = mid;
                }
            }
            playerPos_.y = hi;
        }

        // Enforce 0.82m compact hitbox ONLY when there is a real overhead ceiling (not a riverbed slab!)
        if (!playerDiving_ && playerCollidesAt(playerPos_, 1.48f)) {
            if (!playerCollidesAt(playerPos_ + glm::vec3{0.0f, 0.62f, 0.0f}, 1.48f)) {
                f32 lo = playerPos_.y;
                f32 hi = playerPos_.y + 0.62f;
                for (int it = 0; it < 7; ++it) {
                    const f32 mid = 0.5f * (lo + hi);
                    if (playerCollidesAt(glm::vec3{playerPos_.x, mid, playerPos_.z}, 1.48f)) {
                        lo = mid;
                    } else {
                        hi = mid;
                    }
                }
                playerPos_.y = hi;
            } else {
                playerDiving_ = true;
            }
        }
        playerStance_ = playerDiving_ ? PlayerStance::Diving : PlayerStance::Swimming;
        playerCurrentHeight_ = playerDiving_ ? 0.82f : 1.48f;
        sprinting = ctrlHeld && (hasHorizInput || keys[SDL_SCANCODE_W] || keys[SDL_SCANCODE_S]);
    } else {
        playerSwimming_ = false;
        playerDiving_ = false;
        if (ctrlHeld && hasHorizInput &&
            (playerToggleStance_ == PlayerStance::Crouching || playerToggleStance_ == PlayerStance::Prone)) {
            if (!playerCollidesAt(playerPos_, 1.78f)) {
                playerToggleStance_ = PlayerStance::Standing;
            }
        }

        PlayerStance desiredStance = playerToggleStance_;
        if (desiredStance == PlayerStance::Standing && shiftHeld) {
            desiredStance = PlayerStance::Sneaking;
        }

        auto stanceHitboxHeight = [](PlayerStance st) noexcept -> f32 {
            switch (st) {
            case PlayerStance::Prone:     return 0.62f;
            case PlayerStance::Crouching: return 1.28f;
            case PlayerStance::Sneaking:  return 1.58f;
            case PlayerStance::Swimming:  return 1.48f;
            case PlayerStance::Diving:    return 0.82f;
            case PlayerStance::Climbing:  return 1.78f;
            case PlayerStance::Standing:  break;
            }
            return 1.78f;
        };

        // Enforce ceiling headroom: never expand hitbox into solid blocks/trees overhead
        PlayerStance resolvedStance = desiredStance;
        const f32 desiredH = stanceHitboxHeight(desiredStance);
        if (desiredH > playerCurrentHeight_ + 1e-3f && playerCollidesAt(playerPos_, desiredH)) {
            if (desiredStance == PlayerStance::Standing && !playerCollidesAt(playerPos_, 1.58f)) {
                resolvedStance = PlayerStance::Sneaking;
            } else if (!playerCollidesAt(playerPos_, 1.28f)) {
                resolvedStance = PlayerStance::Crouching;
            } else {
                resolvedStance = PlayerStance::Prone;
            }
        }
        playerStance_ = resolvedStance;
        playerCurrentHeight_ = stanceHitboxHeight(playerStance_);
        sprinting = ctrlHeld && (playerStance_ == PlayerStance::Standing) && !shiftHeld;
    }

    if (playerFlyMode_) {
        glm::vec3 flyMove = wishDir;
        if (keys[SDL_SCANCODE_SPACE]) flyMove.y += 1.0f;
        if (shiftHeld) flyMove.y -= 1.0f;
        const f32 flySpeed = sprinting ? 72.0f : 20.0f;
        if (glm::dot(flyMove, flyMove) > 1e-4f) {
            playerVel_ = glm::normalize(flyMove) * flySpeed;
        } else {
            playerVel_ *= std::exp(-12.0f * stepDt);
        }
        playerPos_ += playerVel_ * stepDt;
        playerOnGround_ = false;
    } else if (playerClimbing_) {
        // -------------------------------------------------------------------
        // Two-Phase 2-Block Ledge Climb / Mantle Trajectory (Pull-Up -> Top-Out!)
        // -------------------------------------------------------------------
        climbElapsedSec_ += stepDt;
        const f32 p = std::clamp(climbElapsedSec_ / std::max(0.10f, climbDurationSec_), 0.0f, 1.0f);
        playerClimbProgress01_ = p;

        auto smooth01 = [](f32 x) noexcept -> f32 {
            const f32 t = std::clamp(x, 0.0f, 1.0f);
            return t * t * (3.0f - 2.0f * t);
        };
        // Phase 1 (0.00..0.52): vertical pull-up close to wall face; Phase 2 (0.48..1.00): press & vault onto top!
        const f32 yBlend = smooth01(p / 0.72f);
        const f32 crestArc = 0.065f * std::sin(std::clamp((p - 0.35f) / 0.65f, 0.0f, 1.0f) * 3.14159265f);
        const f32 xzBlend = 0.14f * smooth01(p / 0.48f) + 0.86f * smooth01((p - 0.46f) / 0.50f);

        playerPos_.x = climbStartPos_.x + (climbEndPos_.x - climbStartPos_.x) * xzBlend;
        playerPos_.z = climbStartPos_.z + (climbEndPos_.z - climbStartPos_.z) * xzBlend;
        playerPos_.y = climbStartPos_.y + (climbEndPos_.y - climbStartPos_.y) * yBlend + crestArc;
        playerVel_ = glm::vec3{0.0f};
        playerOnGround_ = false;
        wasAirborne_ = false;
        fallStartY_ = playerPos_.y;

        if (p >= 1.0f) {
            playerPos_ = climbEndPos_;
            playerClimbing_ = false;
            playerOnGround_ = true;
            climbCooldownSec_ = 0.20f;
            if (climbFinishCrouch_) {
                playerToggleStance_ = PlayerStance::Crouching;
                playerStance_ = PlayerStance::Crouching;
            } else {
                playerStance_ = PlayerStance::Standing;
            }
            if (hasHorizInput) {
                playerVel_.x = wishDir.x * 2.4f;
                playerVel_.z = wishDir.z * 2.4f;
            }
        }
    } else if (playerSwimming_) {
        // -------------------------------------------------------------------
        // Full Swimming & 3D Look-Diving Physics (Buoyancy + River Current + Shoreline Vault!)
        // -------------------------------------------------------------------
        const glm::vec3 look3D = playerLookDir();
        if (playerDiving_) {
            glm::vec3 diveDir{0.0f};
            if (keys[SDL_SCANCODE_W]) diveDir += look3D;
            if (keys[SDL_SCANCODE_S]) diveDir -= look3D;
            if (keys[SDL_SCANCODE_D]) diveDir += horizRight;
            if (keys[SDL_SCANCODE_A]) diveDir -= horizRight;
            if (keys[SDL_SCANCODE_SPACE]) diveDir.y += 1.0f;
            if (shiftHeld) diveDir.y -= 1.0f;
            const f32 diveSpeed = sprinting ? 5.2f : 3.4f;
            glm::vec3 targetVel{0.0f, -0.15f, 0.0f}; // Gentle neutral buoyancy underwater
            if (glm::dot(diveDir, diveDir) > 1e-4f) {
                targetVel = glm::normalize(diveDir) * diveSpeed;
            }
            targetVel.x += water.flowVelXZ.x * 0.45f;
            targetVel.z += water.flowVelXZ.y * 0.45f;
            const f32 drag = 1.0f - std::exp(-5.6f * stepDt);
            playerVel_ += (targetVel - playerVel_) * drag;
        } else {
            // Surface Swimming: horizontal freestyle + smooth wave buoyancy keeping head cleanly above water!
            const f32 swimSpeed = sprinting ? 5.0f : 3.35f;
            glm::vec2 targetXZ = hasHorizInput ? glm::vec2{wishDir.x, wishDir.z} * swimSpeed : glm::vec2{0.0f};
            targetXZ += water.flowVelXZ * 0.55f;
            const f32 dragXZ = 1.0f - std::exp(-6.4f * stepDt);
            playerVel_.x += (targetXZ.x - playerVel_.x) * dragXZ;
            playerVel_.z += (targetXZ.y - playerVel_.z) * dragXZ;

            const f32 targetFeetY = water.waterSurfaceY - 1.24f;
            const f32 buoyErr = targetFeetY - playerPos_.y;
            f32 targetVy = std::clamp(buoyErr * 5.2f, -3.5f, 4.2f);
            if (keys[SDL_SCANCODE_SPACE]) {
                // Shoreline climb-out vault if pushing against a shoreline slab / riverbank / dock edge!
                const glm::vec3 probeDir = hasHorizInput ? wishDir : horizFwd;
                const glm::vec3 bankProbeNear = playerPos_ + probeDir * 0.42f;
                const glm::vec3 bankProbeFar  = playerPos_ + probeDir * 0.62f;
                const bool againstBank = (hasHorizInput || keys[SDL_SCANCODE_W]) &&
                    ((playerCollidesAt(bankProbeNear, 1.48f) && !playerCollidesAt(bankProbeNear + glm::vec3{0.0f, 1.25f, 0.0f}, 1.48f)) ||
                     (playerCollidesAt(bankProbeFar,  1.48f) && !playerCollidesAt(bankProbeFar  + glm::vec3{0.0f, 1.25f, 0.0f}, 1.48f)));
                if (againstBank) {
                    playerVel_.y = 6.8f;
                    targetVy = 6.8f;
                } else {
                    targetVy = 3.2f;
                }
            }
            const f32 dragY = 1.0f - std::exp(-7.2f * stepDt);
            playerVel_.y += (targetVy - playerVel_.y) * dragY;
        }

        // Exact collision-free step-up over submerged/shoreline 0.5m slabs (works for BOTH surface swimming AND diving!)
        // Never moves X/Z into a slab while leaving Y stuck inside it!
        auto trySwimStepXZ = [&](const glm::vec3& candPos, f32& outNewY) noexcept -> bool {
            constexpr f32 kMaxSwimStep = 0.62f;
            if (playerCollidesAt(candPos + glm::vec3{0.0f, kMaxSwimStep, 0.0f})) {
                return false;
            }
            f32 lo = candPos.y;
            f32 hi = candPos.y + kMaxSwimStep;
            for (int it = 0; it < 7; ++it) {
                const f32 mid = 0.5f * (lo + hi);
                if (playerCollidesAt(glm::vec3{candPos.x, mid, candPos.z})) {
                    lo = mid;
                } else {
                    hi = mid;
                }
            }
            if (playerCollidesAt(glm::vec3{candPos.x, hi, candPos.z})) {
                return false;
            }
            outNewY = hi;
            return true;
        };

        // Axis-separated 3D AABB collision inside water (glides smoothly over riverbed slabs & 1-block underwater caves!)
        const glm::vec3 tryX{playerPos_.x + playerVel_.x * stepDt, playerPos_.y, playerPos_.z};
        f32 stepY = playerPos_.y;
        if (!playerCollidesAt(tryX)) {
            playerPos_.x = tryX.x;
        } else if (trySwimStepXZ(tryX, stepY)) {
            const f32 rise = stepY - playerPos_.y;
            playerPos_.x = tryX.x;
            playerPos_.y = stepY;
            if (rise > 0.005f) {
                playerStepVisualOffsetY_ = std::clamp(playerStepVisualOffsetY_ - rise, -0.65f, 0.55f);
            }
        } else {
            playerVel_.x = 0.0f;
        }

        const glm::vec3 tryZ{playerPos_.x, playerPos_.y, playerPos_.z + playerVel_.z * stepDt};
        if (!playerCollidesAt(tryZ)) {
            playerPos_.z = tryZ.z;
        } else if (trySwimStepXZ(tryZ, stepY)) {
            const f32 rise = stepY - playerPos_.y;
            playerPos_.z = tryZ.z;
            playerPos_.y = stepY;
            if (rise > 0.005f) {
                playerStepVisualOffsetY_ = std::clamp(playerStepVisualOffsetY_ - rise, -0.65f, 0.55f);
            }
        } else {
            playerVel_.z = 0.0f;
        }

        const f32 dy = playerVel_.y * stepDt;
        const glm::vec3 tryY{playerPos_.x, playerPos_.y + dy, playerPos_.z};
        if (!playerCollidesAt(tryY)) {
            playerPos_.y = tryY.y;
            playerOnGround_ = false;
        } else {
            if (dy < 0.0f) {
                f32 lo = tryY.y;
                f32 hi = playerPos_.y;
                for (int it = 0; it < 6; ++it) {
                    const f32 mid = 0.5f * (lo + hi);
                    if (playerCollidesAt(glm::vec3{playerPos_.x, mid, playerPos_.z})) {
                        lo = mid;
                    } else {
                        hi = mid;
                    }
                }
                playerPos_.y = hi;
                playerOnGround_ = true;
            }
            playerVel_.y = 0.0f;
        }

        // Prevent surfacing higher than normal waterline unless executing a shoreline jump!
        if (!keys[SDL_SCANCODE_SPACE] && playerPos_.y > water.waterSurfaceY - 1.05f && playerVel_.y > 0.0f) {
            playerVel_.y *= std::exp(-8.0f * stepDt);
        }
    } else {
        f32 targetSpeed = 4.6f;
        if (sprinting) {
            targetSpeed = 7.6f;
        } else if (playerStance_ == PlayerStance::Sneaking) {
            targetSpeed = 2.1f;
        } else if (playerStance_ == PlayerStance::Crouching) {
            targetSpeed = 1.8f;
        } else if (playerStance_ == PlayerStance::Prone) {
            targetSpeed = 1.15f;
        }
        // Mild shallow-wading drag & gentle river flow push when ankle/knee-deep in water
        if (water.inWater) {
            targetSpeed *= 0.84f;
        }
        glm::vec2 targetXZ = hasHorizInput ? glm::vec2{wishDir.x, wishDir.z} * targetSpeed : glm::vec2{0.0f};
        if (water.inWater) {
            targetXZ += water.flowVelXZ * 0.35f;
        }
        const f32 accel = playerOnGround_ ? 16.0f : 5.5f;
        const f32 blend = 1.0f - std::exp(-accel * stepDt);
        playerVel_.x += (targetXZ.x - playerVel_.x) * blend;
        playerVel_.z += (targetXZ.y - playerVel_.z) * blend;

        // Climbable Medieval Scaffolding: touching a Scaffold lets you climb smoothly upward with [Space] or descend with [Shift]!
        bool touchingScaffold = false;
        if (world_) {
            constexpr std::array<glm::vec2, 5> kCheckOffsets{{
                {0.0f, 0.0f}, {0.48f, 0.0f}, {-0.48f, 0.0f}, {0.0f, 0.48f}, {0.0f, -0.48f}
            }};
            for (const glm::vec2& off : kCheckOffsets) {
                const i32 sx = static_cast<i32>(std::floor(playerPos_.x + off.x));
                const i32 sz = static_cast<i32>(std::floor(playerPos_.z + off.y));
                const i32 sy0 = static_cast<i32>(std::floor(playerPos_.y + 0.15f));
                const i32 sy1 = static_cast<i32>(std::floor(playerPos_.y + std::min(1.05f, playerCurrentHeight_)));
                if (isScaffold(world_->getBlock(sx, sy0, sz)) || isScaffold(world_->getBlock(sx, sy1, sz))) {
                    touchingScaffold = true;
                    break;
                }
            }
        }
        if (touchingScaffold && keys[SDL_SCANCODE_SPACE]) {
            playerVel_.y = 4.6f;
            playerOnGround_ = false;
        } else if (touchingScaffold && shiftHeld) {
            playerVel_.y = std::max(playerVel_.y, -2.6f);
        } else {
            // Gravity
            playerVel_.y = std::max(-48.0f, playerVel_.y - 24.0f * stepDt);
        }

        const bool wasOnGroundBeforeMove = playerOnGround_;
        const bool canStepUp =
            (playerOnGround_ || (playerVel_.y <= 0.6f && playerCollidesAt(playerPos_ - glm::vec3{0.0f, 0.10f, 0.0f}))) &&
            playerStance_ != PlayerStance::Prone;
        const bool edgeGuardActive =
            (playerStance_ == PlayerStance::Sneaking) &&
            playerOnGround_ &&
            playerHasGroundSupportAt(playerPos_);

        // Exact 8-step binary-search slab/stair step-up (zero coarse 0.02m gaps, zero ground-flicker!)
        auto tryLandStepXZ = [&](const glm::vec3& candPos, f32& outNewY) noexcept -> bool {
            constexpr f32 kMaxStep = 0.58f;
            if (!canStepUp || playerCollidesAt(candPos + glm::vec3{0.0f, kMaxStep, 0.0f})) {
                return false;
            }
            f32 lo = candPos.y;
            f32 hi = candPos.y + kMaxStep;
            for (int it = 0; it < 8; ++it) {
                const f32 mid = 0.5f * (lo + hi);
                if (playerCollidesAt(glm::vec3{candPos.x, mid, candPos.z})) {
                    lo = mid;
                } else {
                    hi = mid;
                }
            }
            if (playerCollidesAt(glm::vec3{candPos.x, hi, candPos.z})) {
                return false;
            }
            outNewY = hi;
            return true;
        };

        bool steppedUpThisTick = false;
        const f32 moveDx = playerVel_.x * stepDt;
        const f32 moveDz = playerVel_.z * stepDt;
        bool movedX = false;
        bool movedZ = false;

        // Move X with smooth Slab/Stair step-up & Sneak ledge edge-guard
        const glm::vec3 tryX{playerPos_.x + moveDx, playerPos_.y, playerPos_.z};
        f32 landStepY = playerPos_.y;
        if (!playerCollidesAt(tryX)) {
            if (edgeGuardActive && !playerHasGroundSupportAt(tryX)) {
                playerVel_.x = 0.0f;
            } else {
                playerPos_.x = tryX.x;
                movedX = true;
            }
        } else if (tryLandStepXZ(tryX, landStepY)) {
            const f32 rise = landStepY - playerPos_.y;
            playerPos_.x = tryX.x;
            playerPos_.y = landStepY;
            if (rise > 0.005f) {
                playerStepVisualOffsetY_ = std::clamp(playerStepVisualOffsetY_ - rise, -0.65f, 0.55f);
            }
            playerOnGround_ = true;
            steppedUpThisTick = true;
            movedX = true;
        }

        // Move Z with smooth Slab/Stair step-up & Sneak ledge edge-guard
        const glm::vec3 tryZ{playerPos_.x, playerPos_.y, playerPos_.z + moveDz};
        if (!playerCollidesAt(tryZ)) {
            if (edgeGuardActive && !playerHasGroundSupportAt(tryZ)) {
                playerVel_.z = 0.0f;
            } else {
                playerPos_.z = tryZ.z;
                movedZ = true;
            }
        } else if (tryLandStepXZ(tryZ, landStepY)) {
            const f32 rise = landStepY - playerPos_.y;
            playerPos_.z = tryZ.z;
            playerPos_.y = landStepY;
            if (rise > 0.005f) {
                playerStepVisualOffsetY_ = std::clamp(playerStepVisualOffsetY_ - rise, -0.65f, 0.55f);
            }
            playerOnGround_ = true;
            steppedUpThisTick = true;
            movedZ = true;
        }

        // Diagonal inside-corner slab step-up fallback (when walking 45 deg into a two-slab corner!)
        if (!movedX && !movedZ && canStepUp && (std::abs(moveDx) > 1e-6f && std::abs(moveDz) > 1e-6f)) {
            const glm::vec3 tryXZ{playerPos_.x + moveDx, playerPos_.y, playerPos_.z + moveDz};
            if (tryLandStepXZ(tryXZ, landStepY)) {
                const f32 rise = landStepY - playerPos_.y;
                playerPos_.x = tryXZ.x;
                playerPos_.z = tryXZ.z;
                playerPos_.y = landStepY;
                if (rise > 0.005f) {
                    playerStepVisualOffsetY_ = std::clamp(playerStepVisualOffsetY_ - rise, -0.65f, 0.55f);
                }
                playerOnGround_ = true;
                steppedUpThisTick = true;
                movedX = true;
                movedZ = true;
            }
        }
        if (!movedX) playerVel_.x = 0.0f;
        if (!movedZ) playerVel_.z = 0.0f;

        // Smooth Slab/Stair Step-Down: when walking off a 0.5m slab (not jumping!), glide cleanly down
        // onto the lower slab/ground so walking downhill stays grounded with zero choppy micro-bouncing!
        if (wasOnGroundBeforeMove && !steppedUpThisTick && !touchingScaffold &&
            playerVel_.y <= 0.0f && !keys[SDL_SCANCODE_SPACE] && (movedX || movedZ)) {
            constexpr f32 kMaxStepDown = 0.56f;
            if (!playerCollidesAt(playerPos_ - glm::vec3{0.0f, 0.02f, 0.0f}) &&
                playerCollidesAt(playerPos_ - glm::vec3{0.0f, kMaxStepDown, 0.0f})) {
                f32 lo = playerPos_.y - kMaxStepDown;
                f32 hi = playerPos_.y;
                for (int it = 0; it < 8; ++it) {
                    const f32 mid = 0.5f * (lo + hi);
                    if (playerCollidesAt(glm::vec3{playerPos_.x, mid, playerPos_.z})) {
                        lo = mid;
                    } else {
                        hi = mid;
                    }
                }
                const f32 drop = playerPos_.y - hi;
                if (drop > 0.005f && drop <= kMaxStepDown + 0.01f) {
                    playerPos_.y = hi;
                    playerStepVisualOffsetY_ = std::clamp(playerStepVisualOffsetY_ + drop, -0.65f, 0.55f);
                    playerVel_.y = 0.0f;
                    playerOnGround_ = true;
                }
            }
        }

        // Move Y (ground landing / ceiling bump)
        const f32 dy = playerVel_.y * stepDt;
        const glm::vec3 tryY{playerPos_.x, playerPos_.y + dy, playerPos_.z};
        if (!playerCollidesAt(tryY)) {
            if (!steppedUpThisTick) {
                playerPos_.y = tryY.y;
                playerOnGround_ = false;
            }
        } else {
            if (dy < 0.0f) {
                const bool wasOnGroundBeforeLand = playerOnGround_;
                const f32 impactVy = -playerVel_.y;
                // Binary-search exact landing height onto Full Block or 0.5m Slab
                f32 lo = tryY.y;
                f32 hi = playerPos_.y;
                for (int it = 0; it < 7; ++it) {
                    const f32 mid = 0.5f * (lo + hi);
                    if (playerCollidesAt(glm::vec3{playerPos_.x, mid, playerPos_.z})) {
                        lo = mid;
                    } else {
                        hi = mid;
                    }
                }
                playerPos_.y = hi;
                playerOnGround_ = true;
                if (!wasOnGroundBeforeLand && impactVy > 4.2f && !playerInWater_) {
                    const f32 landRadius = std::clamp(7.0f + (impactVy - 4.2f) * 1.45f, 7.0f, 17.5f);
                    soundSystem_.emitPulse(playerPos_, landRadius, SoundCategory::Landing, false);
                }
            }
            playerVel_.y = 0.0f;
        }

        // Safety floor ONLY if the column underneath hasn't streamed yet (NEVER snap over loaded river gorges, ravines, or caves!)
        const i32 pBlockX = static_cast<i32>(std::floor(playerPos_.x));
        const i32 pBlockZ = static_cast<i32>(std::floor(playerPos_.z));
        const ColumnCoord pCol{floorDiv(pBlockX, kChunkSize), floorDiv(pBlockZ, kChunkSize)};
        if (!world_->cachedColumns().contains(pCol)) {
            const WaterForceSample pWs = world_->sampleWaterForce(playerPos_.x, playerPos_.z);
            f32 safeGroundY = static_cast<f32>(world_->sampleSurfaceHeight(pBlockX, pBlockZ));
            if (pWs.bankBlend > 0.01f) {
                safeGroundY = std::min(safeGroundY, pWs.carvedBedY);
            }
            if (playerPos_.y < safeGroundY - 6.0f) {
                playerPos_.y = (pWs.hasWater ? std::max(safeGroundY + 1.0f, pWs.waterSurfaceY - 0.8f) : (safeGroundY + 1.05f));
                playerVel_.y = 0.0f;
                playerOnGround_ = !pWs.hasWater;
            }
        }
    }

    // Smooth body yaw follow & animation state
    auto wrapAngleDeg = [](f32 a) noexcept -> f32 {
        while (a > 180.0f) a -= 360.0f;
        while (a < -180.0f) a += 360.0f;
        return a;
    };
    const f32 horizSpeed = std::sqrt(playerVel_.x * playerVel_.x + playerVel_.z * playerVel_.z);
    if (playerClimbing_) {
        const f32 climbYawDiff = wrapAngleDeg(climbYawDeg_ - playerBodyYawDeg_);
        playerBodyYawDeg_ += climbYawDiff * (1.0f - std::exp(-18.0f * stepDt));
    } else {
        const f32 yawDiff = wrapAngleDeg(playerLookYawDeg_ - playerBodyYawDeg_);
        if (horizSpeed > 0.25f || cameraMode_ == CameraMode::FirstPerson) {
            const f32 followRate = (cameraMode_ == CameraMode::FirstPerson) ? 14.0f : 10.0f;
            playerBodyYawDeg_ += yawDiff * (1.0f - std::exp(-followRate * stepDt));
        } else if (std::abs(yawDiff) > 48.0f) {
            const f32 excess = (yawDiff > 0.0f) ? (yawDiff - 48.0f) : (yawDiff + 48.0f);
            playerBodyYawDeg_ += excess * (1.0f - std::exp(-9.0f * stepDt));
        }
    }

    // Smooth eye height & stance blend weights (Stand <-> Sneak <-> Crouch <-> Prone <-> Swim <-> Dive <-> Climb)
    f32 targetEyeH = 1.62f;
    f32 stanceLocoNorm = 4.4f;
    if (playerStance_ == PlayerStance::Climbing) {
        const f32 heaveDip = 0.16f * std::sin(playerClimbProgress01_ * 3.14159265f);
        targetEyeH = climbFinishCrouch_ ? 1.12f : (1.56f - heaveDip);
    } else if (playerStance_ == PlayerStance::Diving) {
        targetEyeH = 0.62f;
        stanceLocoNorm = 3.2f;
    } else if (playerStance_ == PlayerStance::Swimming) {
        targetEyeH = 1.34f;
        stanceLocoNorm = 3.1f;
    } else if (playerStance_ == PlayerStance::Sneaking) {
        targetEyeH = 1.42f;
        stanceLocoNorm = 1.95f;
    } else if (playerStance_ == PlayerStance::Crouching) {
        targetEyeH = 1.12f;
        stanceLocoNorm = 1.65f;
    } else if (playerStance_ == PlayerStance::Prone) {
        targetEyeH = 0.42f;
        stanceLocoNorm = 1.05f;
    }
    const f32 stanceBlendRate = 1.0f - std::exp(-10.5f * stepDt);
    playerCurrentEyeHeight_ += (targetEyeH - playerCurrentEyeHeight_) * stanceBlendRate;
    playerSneakBlend_ += ((playerStance_ == PlayerStance::Sneaking ? 1.0f : 0.0f) - playerSneakBlend_) * stanceBlendRate;
    playerCrouchBlend_ += ((playerStance_ == PlayerStance::Crouching ? 1.0f : 0.0f) - playerCrouchBlend_) * stanceBlendRate;
    playerProneBlend_ += ((playerStance_ == PlayerStance::Prone ? 1.0f : 0.0f) - playerProneBlend_) * stanceBlendRate;
    playerSwimBlend_ += ((playerSwimming_ ? 1.0f : 0.0f) - playerSwimBlend_) * (1.0f - std::exp(-8.5f * stepDt));
    playerDiveBlend_ += ((playerDiving_ ? 1.0f : 0.0f) - playerDiveBlend_) * (1.0f - std::exp(-7.5f * stepDt));
    playerClimbBlend_ += ((playerClimbing_ ? 1.0f : 0.0f) - playerClimbBlend_) *
        (1.0f - std::exp((playerClimbing_ ? -24.0f : -16.0f) * stepDt));

    // Dynamic 3D dive body tilt (angles pelvis downward when diving deep, upward when surging to surface!)
    const f32 swimSpeed3D = glm::length(playerVel_);
    f32 desiredSwimPitch = 0.0f;
    if (playerDiving_ && swimSpeed3D > 0.35f) {
        desiredSwimPitch = std::clamp(
            glm::degrees(std::atan2(playerVel_.y, std::max(0.45f, horizSpeed))) * 0.65f,
            -34.0f,
            34.0f);
    }
    playerSwimPitchDeg_ += (desiredSwimPitch - playerSwimPitchDeg_) * (1.0f - std::exp(-8.0f * stepDt));

    const f32 locoSpeedVal = playerDiving_ ? swimSpeed3D : horizSpeed;
    const f32 targetLoco = std::clamp(locoSpeedVal / stanceLocoNorm, 0.0f, 1.0f);
    playerLocomotion01_ += (targetLoco - playerLocomotion01_) * (1.0f - std::exp(-10.0f * stepDt));
    playerIsRunning_ = sprinting && (horizSpeed > (playerSwimming_ ? 3.8f : 5.4f));
    const f32 animRate = playerSwimming_
        ? (playerIsRunning_ ? 1.24f : 0.95f)
        : (playerIsRunning_ ? 1.18f : ((playerStance_ == PlayerStance::Standing) ? 1.0f : 0.96f));
    playerAnimTimeSec_ += stepDt * animRate;

    // Oxygen / Breath System (~28s underwater hold -> Survival drowning) & Underwater Air Bubbles!
    const bool atWaterSurface = playerInWater_ && !playerFlyMode_ && (!playerDiving_ || water.submergeDepth < 1.65f);
    const f32 targetCollar = atWaterSurface ? std::clamp(water.submergeDepth * 2.2f, 0.35f, 1.0f) : 0.0f;
    playerWaterCollar01_ += (targetCollar - playerWaterCollar01_) * (1.0f - std::exp(-8.0f * stepDt));
    if (atWaterSurface) {
        waterRippleTimer_ += stepDt;
        const glm::vec2 curXZ{playerPos_.x, playerPos_.z};
        const f32 movedDist = glm::length(curXZ - lastWaterRipplePosXZ_);
        if (horizSpeed > 0.35f) {
            if (movedDist >= 0.56f || waterRippleTimer_ >= 0.30f) {
                emitWaterRipple(curXZ.x, curXZ.y, std::clamp(0.46f + horizSpeed * 0.11f, 0.46f, 1.05f));
            }
        } else if (waterRippleTimer_ >= 0.85f) {
            emitWaterRipple(curXZ.x, curXZ.y, 0.42f);
        }
    }

    if (playerEyesUnderwater_ && !playerFlyMode_) {
        playerOxygen_ = std::max(0.0f, playerOxygen_ - (100.0f / 28.0f) * stepDt);
    } else {
        playerOxygen_ = std::min(100.0f, playerOxygen_ + 45.0f * stepDt);
    }

    // Spawn rising air bubbles while underwater or kicking through water
    if (playerSwimming_ || playerEyesUnderwater_) {
        waterBubbleAccum_ += stepDt;
        const f32 bubbleInterval = playerEyesUnderwater_ ? 0.14f : (horizSpeed > 0.8f ? 0.18f : 0.45f);
        while (waterBubbleAccum_ >= bubbleInterval) {
            waterBubbleAccum_ -= bubbleInterval;
            particleRng_ ^= (particleRng_ << 13U);
            particleRng_ ^= (particleRng_ >> 17U);
            particleRng_ ^= (particleRng_ << 5U);
            const f32 r0 = static_cast<f32>(particleRng_ & 0xFFFFU) / 65536.0f;
            const f32 r1 = static_cast<f32>((particleRng_ >> 16U) & 0xFFFFU) / 65536.0f;
            const glm::vec3 bPos = playerEyesUnderwater_
                ? (playerEyePos() + playerLookDir() * 0.25f + glm::vec3{(r0 - 0.5f) * 0.26f, -0.05f, (r1 - 0.5f) * 0.26f})
                : (playerPos_ + glm::vec3{(r0 - 0.5f) * 0.65f, 0.55f + 0.45f * r1, (r1 - 0.5f) * 0.65f});
            if (bPos.y < water.waterSurfaceY - 0.05f) {
                waterBubbles_.push_back(WaterBubble{
                    bPos,
                    glm::vec3{(r0 - 0.5f) * 0.22f, 0.95f + 0.55f * r1, (r1 - 0.5f) * 0.22f},
                    0.0f, 1.8f + 1.0f * r0, 0.045f + 0.035f * r1, water.waterSurfaceY, false,
                });
            }
        }
    }
    for (std::size_t bi = 0U; bi < waterBubbles_.size(); ) {
        WaterBubble& b = waterBubbles_[bi];
        b.age += stepDt;
        if (b.isSplash) {
            b.vel.y -= 11.5f * stepDt;
            b.pos += b.vel * stepDt;
            if (b.age >= b.maxAge || (b.vel.y < 0.0f && b.pos.y < b.surfaceY - 0.08f)) {
                waterBubbles_[bi] = waterBubbles_.back();
                waterBubbles_.pop_back();
                continue;
            }
        } else {
            b.pos.x += (b.vel.x + std::sin(b.age * 7.0f + b.size * 60.0f) * 0.14f) * stepDt;
            b.pos.z += (b.vel.z + std::cos(b.age * 6.3f + b.size * 60.0f) * 0.14f) * stepDt;
            b.pos.y += b.vel.y * stepDt;
            if (b.age >= b.maxAge || b.pos.y >= b.surfaceY) {
                waterBubbles_[bi] = waterBubbles_.back();
                waterBubbles_.pop_back();
                continue;
            }
        }
        ++bi;
    }

    // Survival Mode Vitals: Fall Damage, Drowning, Hunger Drain / Natural Regen, Starvation & Thermal Exposure
    if (damageFlashAlpha_ > 0.0f) {
        damageFlashAlpha_ = std::max(0.0f, damageFlashAlpha_ - stepDt * 2.4f);
    }
    if (activeGameMode_ == GameMode::Survival && !config_.smokeTest && gameState_ == GameState::Playing) {
        const bool inDeepWater = water.inWater && (water.submergeDepth > 0.35f || playerSwimming_);
        // Geothermal Sulfide Acid Pool hazard: Acid Burn damage in Survival + rising sulfur steam bubbles!
        if (world_ && water.inWater && water.submergeDepth > 0.10f) {
            const WaterForceSample feetWs = world_->sampleWaterForce(playerPos_.x, playerPos_.z);
            if (feetWs.poolType == WaterPoolType::SulfideAcid) {
                applySurvivalDamage(8.5f * stepDt, "DISSOLVED IN SULFIDE ACID POOL");
                if (waterBubbles_.size() < 96U && std::fmod(elapsedSec_ * 12.0f, 1.0f) < stepDt * 12.0f) {
                    const f32 ang = std::fmod(elapsedSec_ * 7.3f, 6.2831853f);
                    waterBubbles_.push_back(WaterBubble{
                        glm::vec3{playerPos_.x + std::cos(ang) * 0.45f, feetWs.waterSurfaceY + 0.08f, playerPos_.z + std::sin(ang) * 0.45f},
                        glm::vec3{std::cos(ang) * 0.15f, 1.45f, std::sin(ang) * 0.15f},
                        0.0f,
                        1.15f,
                        0.12f,
                        feetWs.waterSurfaceY + 2.4f,
                    });
                }
            }
        }
        if (playerEyesUnderwater_ && playerOxygen_ <= 0.01f) {
            applySurvivalDamage(6.0f * stepDt, "DROWNED UNDERWATER");
        }
        if (!playerOnGround_) {
            if (!wasAirborne_) {
                wasAirborne_ = true;
                fallStartY_ = playerPos_.y;
            } else {
                fallStartY_ = std::max(fallStartY_, playerPos_.y);
            }
            if (inDeepWater) {
                fallStartY_ = playerPos_.y;
            }
        } else if (wasAirborne_) {
            wasAirborne_ = false;
            const f32 fallDist = fallStartY_ - playerPos_.y;
            if (fallDist > 3.8f && !inDeepWater) {
                applySurvivalDamage((fallDist - 3.8f) * 8.5f, "FELL FROM A HIGH PLACE");
            }
        }

        f32 hungerDrain = (horizSpeed > 0.4f) ? 0.08f : 0.025f;
        if (playerIsRunning_) {
            hungerDrain = 0.22f;
        } else if (playerStance_ == PlayerStance::Sneaking && horizSpeed > 0.2f) {
            hungerDrain = 0.05f;
        } else if (playerStance_ == PlayerStance::Crouching && horizSpeed > 0.2f) {
            hungerDrain = 0.04f;
        } else if (playerStance_ == PlayerStance::Prone && horizSpeed > 0.2f) {
            hungerDrain = 0.06f;
        }
        playerHunger_ = std::max(0.0f, playerHunger_ - hungerDrain * stepDt);

        if (playerHunger_ >= 75.0f && playerHealth_ > 0.0f && playerHealth_ < 100.0f) {
            playerHealth_ = std::min(100.0f, playerHealth_ + 1.2f * stepDt);
        } else if (playerHunger_ <= 0.01f) {
            applySurvivalDamage(1.8f * stepDt, "STARVED TO DEATH");
        }

        if (thermoSmoothedInit_) {
            if (smoothedFeelsLikeC_ < -5.0f) {
                applySurvivalDamage(1.6f * stepDt, "FROZE TO DEATH (HYPOTHERMIA)");
            } else if (smoothedFeelsLikeC_ > 46.0f) {
                applySurvivalDamage(1.4f * stepDt, "OVERHEATED (HEATSTROKE)");
            }
        }
    }

    // Smoothly decay visual slab step-up/step-down vertical offset so camera & character glide across slabs/stairs!
    if (playerClimbing_ || playerFlyMode_) {
        playerStepVisualOffsetY_ = 0.0f;
    } else if (std::abs(playerStepVisualOffsetY_) > 1e-4f) {
        playerStepVisualOffsetY_ *= std::exp(-16.5f * stepDt);
        if (std::abs(playerStepVisualOffsetY_) < 1e-4f) {
            playerStepVisualOffsetY_ = 0.0f;
        }
    }

    syncCameraToPlayer();
}

HotbarItem App::activeHeldHotbarItem() const noexcept {
    if (hotbar_.slots.empty() || toolHolstered_ || equipAnimPhase_ != EquipAnimPhase::None) {
        return HotbarItem{};
    }
    return hotbar_.slots[std::min(hotbar_.selectedSlot, hotbar_.slots.size() - 1U)];
}

u8 App::holsterShoulderForSlot(std::size_t slotIdx) const noexcept {
    return (slotIdx == backHolster_.hotbarSlot[1]) ? 1U : 0U;
}

void App::selectHotbarSlot(std::size_t newSlot, bool allowToggleHolster) {
    if (hotbar_.slots.empty()) {
        return;
    }
    const std::size_t targetSlot = std::min<std::size_t>(newSlot, hotbar_.slots.size() - 1U);
    backHolster_ = resolveSmartBackHolsterSlots(hotbar_.slots, backHolster_);

    const std::size_t prevSlot = std::min<std::size_t>(hotbar_.selectedSlot, hotbar_.slots.size() - 1U);
    bool wasHoldingTool = false;
    HotbarItem prevToolItem{};
    std::size_t prevToolSlot = BackHolsterAssignment::kNone;
    if (equipAnimPhase_ != EquipAnimPhase::None) {
        if (equipVisualInHand_ && equipVisualHeldItem_.isTool()) {
            wasHoldingTool = true;
            prevToolItem = equipVisualHeldItem_;
            prevToolSlot = equipVisualHeldSlot_;
        }
    } else if (!toolHolstered_ && hotbar_.slots[prevSlot].isTool()) {
        wasHoldingTool = true;
        prevToolItem = hotbar_.slots[prevSlot];
        prevToolSlot = prevSlot;
    }

    auto cancelCombatOnSwap = [&]() noexcept {
        lmbHeld_ = false;
        rmbHeld_ = false;
        combatLmbPressed_ = false;
        combatLmbReleased_ = false;
        combatStabPulse_ = false;
        playerSwingTimer_ = 0.0f;
        if (playerCombat_.state != CombatState::Idle && playerCombat_.state != CombatState::Stagger) {
            playerCombat_.state = CombatState::Idle;
            playerCombat_.activeAttack = MeleeAttackKind::None;
            playerCombat_.chargeRatio = 0.0f;
        }
    };

    auto startDraw = [&](std::size_t slotIdx, f32 durSec) noexcept {
        equipAnimPhase_ = EquipAnimPhase::Drawing;
        equipAnimTimerSec_ = 0.0f;
        equipAnimDurationSec_ = durSec;
        equipAnimHolsterSlot_ = holsterShoulderForSlot(slotIdx);
        equipVisualHeldItem_ = hotbar_.slots[slotIdx];
        equipVisualHeldSlot_ = slotIdx;
        equipVisualInHand_ = false;
        equipHandoffDone_ = false;
        equipDrawAfterHolster_ = false;
        equipDrawTargetSlot_ = slotIdx;
    };

    auto startHolster = [&](const HotbarItem& item, std::size_t slotIdx, f32 durSec, bool chainDraw, std::size_t nextSlot) noexcept {
        equipAnimPhase_ = EquipAnimPhase::Holstering;
        equipAnimTimerSec_ = 0.0f;
        equipAnimDurationSec_ = durSec;
        equipAnimHolsterSlot_ = holsterShoulderForSlot(slotIdx);
        equipVisualHeldItem_ = item;
        equipVisualHeldSlot_ = slotIdx;
        equipVisualInHand_ = true;
        equipHandoffDone_ = false;
        equipDrawAfterHolster_ = chainDraw;
        equipDrawTargetSlot_ = nextSlot;
    };

    // Quick-Holster Toggle: pressing the same tool slot key again sheathes/unsheathes smoothly!
    if (targetSlot == prevSlot) {
        if (allowToggleHolster && hotbar_.slots[targetSlot].isTool()) {
            cancelCombatOnSwap();
            if (!toolHolstered_) {
                toolHolstered_ = true;
                if (wasHoldingTool) {
                    startHolster(prevToolItem, prevToolSlot, 0.28f, false, targetSlot);
                } else {
                    equipAnimPhase_ = EquipAnimPhase::None;
                }
            } else {
                toolHolstered_ = false;
                startDraw(targetSlot, 0.32f);
            }
        }
        return;
    }

    hotbar_.selectedSlot = targetSlot;
    toolHolstered_ = false;
    const bool targetIsTool = hotbar_.slots[targetSlot].isTool();
    if (wasHoldingTool || targetIsTool) {
        cancelCombatOnSwap();
    }

    if (wasHoldingTool && targetIsTool) {
        // Seamless 2-stage swap: sheath old tool onto back -> draw new tool off back!
        startHolster(prevToolItem, prevToolSlot, 0.23f, true, targetSlot);
    } else if (wasHoldingTool && !targetIsTool) {
        startHolster(prevToolItem, prevToolSlot, 0.28f, false, targetSlot);
    } else if (!wasHoldingTool && targetIsTool) {
        startDraw(targetSlot, 0.32f);
    } else {
        equipAnimPhase_ = EquipAnimPhase::None;
    }
}

void App::updateWeaponEquipAnim(f32 dt) {
    backHolster_ = resolveSmartBackHolsterSlots(hotbar_.slots, backHolster_);
    if (toolHolstered_ && !hotbar_.slots[std::min(hotbar_.selectedSlot, hotbar_.slots.size() - 1U)].isTool()) {
        toolHolstered_ = false;
    }
    if (equipAnimPhase_ == EquipAnimPhase::None || dt <= 0.0f) {
        return;
    }
    equipAnimTimerSec_ += std::min(dt, 0.05f);
    const f32 dur = std::max(0.05f, equipAnimDurationSec_);
    const f32 p = std::clamp(equipAnimTimerSec_ / dur, 0.0f, 1.0f);

    // Exact midpoint handoff (t = 0.50) right when the player's palm meets the back-mounted hilt!
    if (p >= 0.50f && !equipHandoffDone_) {
        equipHandoffDone_ = true;
        if (equipAnimPhase_ == EquipAnimPhase::Holstering) {
            equipVisualInHand_ = false;
        } else if (equipAnimPhase_ == EquipAnimPhase::Drawing) {
            equipVisualInHand_ = true;
        }
    }

    if (p >= 1.0f) {
        if (equipAnimPhase_ == EquipAnimPhase::Holstering && equipDrawAfterHolster_) {
            const std::size_t dst = std::min<std::size_t>(equipDrawTargetSlot_, hotbar_.slots.size() - 1U);
            if (dst == hotbar_.selectedSlot && !toolHolstered_ && hotbar_.slots[dst].isTool()) {
                equipAnimPhase_ = EquipAnimPhase::Drawing;
                equipAnimTimerSec_ = 0.0f;
                equipAnimDurationSec_ = 0.30f;
                equipAnimHolsterSlot_ = holsterShoulderForSlot(dst);
                equipVisualHeldItem_ = hotbar_.slots[dst];
                equipVisualHeldSlot_ = dst;
                equipVisualInHand_ = false;
                equipHandoffDone_ = false;
                equipDrawAfterHolster_ = false;
                return;
            }
        }
        equipAnimPhase_ = EquipAnimPhase::None;
        equipAnimTimerSec_ = 0.0f;
        equipDrawAfterHolster_ = false;
    }
}

const WeaponMeleeConfig* App::activePlayerMeleeWeapon() const noexcept {
    const HotbarItem item = activeHeldHotbarItem();
    if (!item.isTool()) {
        return nullptr;
    }
    switch (item.tool) {
    case ToolKind::MetalSword:
        return meleeDb_.findWeapon("longsword");
    case ToolKind::MetalAxe:
    case ToolKind::FlintAxe:
        return meleeDb_.findWeapon("battle_axe");
    case ToolKind::FlintKnife:
        return meleeDb_.findWeapon("stone_spear");
    default:
        return nullptr;
    }
}

const ShieldConfig* App::activePlayerCombatShield() const noexcept {
    if (playerShieldMode_ == 1U) {
        return meleeDb_.findShield("wooden_shield");
    }
    if (playerShieldMode_ == 2U) {
        return meleeDb_.findShield("iron_shield");
    }
    return nullptr;
}

void App::openConsole(bool prefillSlash) {
    consoleOpen_ = true;
    consoleIgnoreFirstText_ = prefillSlash;
    consoleInput_ = prefillSlash ? "/" : "";
    consoleTabActive_ = false;
    consoleTabMatches_.clear();
    consoleTabLabels_.clear();
    consoleTabIdx_ = 0U;
    consoleTabHint_.clear();
    consoleHistoryIdx_ = -1;
    lmbHeld_ = false;
    rmbHeld_ = false;
    mouseCaptured_ = false;
    SDL_SetWindowRelativeMouseMode(window_.get(), false);
    SDL_StartTextInput(window_.get());
}

void App::closeConsole() {
    consoleOpen_ = false;
    consoleIgnoreFirstText_ = false;
    consoleTabActive_ = false;
    consoleTabMatches_.clear();
    consoleTabLabels_.clear();
    consoleTabIdx_ = 0U;
    consoleTabHint_.clear();
    SDL_StopTextInput(window_.get());
    if (gameState_ == GameState::Playing && !topDownMode_) {
        mouseCaptured_ = true;
        SDL_SetWindowRelativeMouseMode(window_.get(), true);
    }
}

void App::openPaintMenu() {
    paintMenuOpen_ = true;
    paintDraggingOpacity_ = false;
    lmbHeld_ = false;
    rmbHeld_ = false;
    hasLastPaintDrag_ = false;
    mouseCaptured_ = false;
    SDL_SetWindowRelativeMouseMode(window_.get(), false);
}

void App::closePaintMenu() {
    paintMenuOpen_ = false;
    paintDraggingOpacity_ = false;
    if (gameState_ == GameState::Playing && !topDownMode_ && !consoleOpen_) {
        mouseCaptured_ = true;
        SDL_SetWindowRelativeMouseMode(window_.get(), true);
    }
}

bool App::applyPaintAtCrosshair(bool isDrag) {
    if (!world_) {
        return false;
    }
    const glm::vec3 eyePos = playerEyePos();
    const glm::vec3 lookDir = playerLookDir();
    const auto hit = world_->raycastBlock(eyePos, lookDir, 16.0f);
    if (!hit.has_value() || !isSolidBlock(hit->block)) {
        return false;
    }
    const u8 faceDir = faceDirFromNormal(hit->faceNormal);
    if (faceDir >= 6U) {
        return false;
    }
    const BlockLocalBounds b = blockLocalBounds(hit->block);
    const glm::vec3 hitWorld = eyePos + lookDir * hit->distance;
    const glm::vec3 localHit = hitWorld - glm::vec3{
        static_cast<f32>(hit->blockPos.x),
        static_cast<f32>(hit->blockPos.y),
        static_cast<f32>(hit->blockPos.z),
    };
    i32 px = 0;
    i32 py = 0;
    hitPointToPaintPixel(localHit, b, faceDir, px, py);

    if (isDrag && hasLastPaintDrag_ &&
        lastPaintDragBlock_ == hit->blockPos &&
        lastPaintDragFace_ == faceDir &&
        lastPaintDragPx_ == px &&
        lastPaintDragPy_ == py) {
        return false;
    }
    hasLastPaintDrag_ = true;
    lastPaintDragBlock_ = hit->blockPos;
    lastPaintDragFace_ = faceDir;
    lastPaintDragPx_ = px;
    lastPaintDragPy_ = py;

    const std::size_t colIdx = static_cast<std::size_t>(
        std::clamp(paintColorIndex_, 0, static_cast<i32>(kPaintPaletteCount) - 1));
    const u32 rgba = kPaintPalette[colIdx].packRgbaWithOpacity(paintOpacity_);
    const bool changed = paintOverlay_.applyBrush(hit->blockPos, faceDir, px, py, paintBrushMode_, rgba);
    if (changed) {
        syncPaintOverlayGpu();
    }
    return changed;
}

void App::pickPaintColorAtCrosshair() {
    if (!world_) {
        return;
    }
    const glm::vec3 eyePos = playerEyePos();
    const glm::vec3 lookDir = playerLookDir();
    const auto hit = world_->raycastBlock(eyePos, lookDir, 16.0f);
    if (!hit.has_value() || !isSolidBlock(hit->block)) {
        return;
    }
    const u8 faceDir = faceDirFromNormal(hit->faceNormal);
    if (faceDir >= 6U) {
        return;
    }
    const BlockLocalBounds b = blockLocalBounds(hit->block);
    const glm::vec3 hitWorld = eyePos + lookDir * hit->distance;
    const glm::vec3 localHit = hitWorld - glm::vec3{
        static_cast<f32>(hit->blockPos.x),
        static_cast<f32>(hit->blockPos.y),
        static_cast<f32>(hit->blockPos.z),
    };
    i32 px = 0;
    i32 py = 0;
    hitPointToPaintPixel(localHit, b, faceDir, px, py);
    const u32 sampled = paintOverlay_.samplePixel(hit->blockPos, faceDir, px, py);
    paintColorIndex_ = PaintOverlaySystem::nearestPaletteIndex(sampled);
    const PaintSwatch& sw = kPaintPalette[static_cast<std::size_t>(paintColorIndex_)];
    if (!sw.isEraser()) {
        const f32 sampledOp = static_cast<f32>((sampled >> 24U) & 0xFFU) / 255.0f;
        paintOpacity_ = std::clamp(std::round(sampledOp * 100.0f) / 100.0f, 0.10f, 1.0f);
    }
    char buf[96]{};
    if (sw.isEraser()) {
        std::snprintf(buf, sizeof(buf), "PICKED COLOR: %s", sw.name);
    } else {
        std::snprintf(buf, sizeof(buf), "PICKED COLOR: %s (%d%%)", sw.name, static_cast<i32>(std::lround(paintOpacity_ * 100.0f)));
    }
    showToast(buf, 1.4f);
}

void App::syncPaintOverlayGpu() {
    if (!renderer_ || !world_) {
        return;
    }
    if (uploadedPaintOverlayVersion_ == paintOverlay_.version()) {
        return;
    }
    const PaintOverlayMeshData mesh = paintOverlay_.buildMesh(
        [this](i32 bx, i32 by, i32 bz) noexcept -> BlockId {
            return world_->getBlock(bx, by, bz);
        });
    renderer_->updatePaintOverlayMesh(mesh);
    uploadedPaintOverlayVersion_ = paintOverlay_.version();
}

void App::pushConsoleLog(std::string line) {
    consoleLog_.push_back(std::move(line));
    if (consoleLog_.size() > 6U) {
        consoleLog_.erase(consoleLog_.begin());
    }
    consoleLogTimerSec_ = 6.5f;
}

void App::executeConsoleCommand(std::string_view raw) {
    std::string trimmed(raw);
    while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.front()))) {
        trimmed.erase(trimmed.begin());
    }
    while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.back()))) {
        trimmed.pop_back();
    }
    if (trimmed.empty()) {
        return;
    }
    if (consoleHistory_.empty() || consoleHistory_.back() != trimmed) {
        consoleHistory_.push_back(trimmed);
        if (consoleHistory_.size() > 32U) {
            consoleHistory_.erase(consoleHistory_.begin());
        }
    }

    std::string cleaned = trimmed;
    if (!cleaned.empty() && cleaned.front() == '/') {
        cleaned.erase(cleaned.begin());
    }
    std::vector<std::string> tokens;
    {
        std::string cur;
        for (char c : cleaned) {
            if (std::isspace(static_cast<unsigned char>(c))) {
                if (!cur.empty()) {
                    tokens.push_back(std::move(cur));
                    cur.clear();
                }
            } else {
                cur.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
            }
        }
        if (!cur.empty()) {
            tokens.push_back(std::move(cur));
        }
    }
    if (tokens.empty()) {
        return;
    }

    const std::string& cmd = tokens[0];
    if (cmd == "summon") {
        if (tokens.size() < 2U) {
            pushConsoleLog("USAGE: summon skeleton_warrior [count] | summon clear");
            return;
        }
        const std::string& target = tokens[1];
        if (target == "clear") {
            const std::size_t n = skeletons_.size();
            const std::size_t d = skeletonDebris_.size();
            skeletons_.clear();
            skeletonDebris_.clear();
            char buf[96]{};
            std::snprintf(buf, sizeof(buf), "CLEARED %zu MOB(S) AND %zu BONE DEBRIS", n, d);
            pushConsoleLog(buf);
            showToast(buf, 2.5f);
            return;
        }
        if (target == "skeleton_warrior" || target == "skeleton") {
            int count = 1;
            if (tokens.size() >= 3U) {
                count = std::clamp(std::atoi(tokens[2].c_str()), 1, 10);
            }
            for (int i = 0; i < count; ++i) {
                const f32 spread = (count == 1)
                    ? 0.0f
                    : (-1.4f * static_cast<f32>(count - 1) * 0.5f + 1.4f * static_cast<f32>(i));
                spawnSkeletonInFrontOfPlayer(4.5f + 0.35f * static_cast<f32>(i % 2), spread);
            }
            char buf[96]{};
            std::snprintf(buf, sizeof(buf), "SUMMONED %d SKELETON_WARRIOR", count);
            pushConsoleLog(buf);
            showToast(buf, 2.8f);
            return;
        }
        if (target == "bird") {
            if (tokens.size() >= 3U && tokens[2] == "clear") {
                const std::size_t prev = birdSystem_.birdCount();
                birdSystem_.clear();
                char buf[96]{};
                std::snprintf(buf, sizeof(buf), "CLEARED %zu BIRD(S)", prev);
                pushConsoleLog(buf);
                showToast(buf, 2.2f);
                return;
            }
            BirdSpecies sp = BirdSpecies::ForestRobin;
            if (tokens.size() >= 3U) {
                if (const auto found = findBirdSpeciesByToken(tokens[2]); found.has_value()) {
                    sp = *found;
                } else {
                    pushConsoleLog("UNKNOWN BIRD: " + tokens[2] + " (TRY: robin|jay|cardinal|raven|kingfisher|eagle|hawk|seagull|albatross|duck|owl)");
                    return;
                }
            }
            if (world_) {
                const f32 yawRad = glm::radians(playerLookYawDeg_);
                const glm::vec3 fwd{std::cos(yawRad), 0.0f, std::sin(yawRad)};
                const glm::vec3 spawnPos = playerPos_ + fwd * 8.0f + glm::vec3{0.0f, 3.0f, 0.0f};
                auto surfFn = [this](f32 wx, f32 wz) noexcept -> BirdSurfaceSample {
                    BirdSurfaceSample s{};
                    const i32 ix = static_cast<i32>(std::floor(wx));
                    const i32 iz = static_cast<i32>(std::floor(wz));
                    s.groundY = static_cast<f32>(world_->sampleSurfaceHeight(ix, iz) + 1);
                    s.biome = world_->sampleBiomeAt(wx, wz);
                    const WaterForceSample ws = world_->sampleWaterForce(wx, wz);
                    s.hasWater = ws.hasWater;
                    s.waterSurfaceY = ws.waterSurfaceY;
                    s.waterDepth = ws.depth;
                    s.flowSpeedMs = std::hypot(ws.flowVelocity.x, ws.flowVelocity.z);
                    s.isRiver = ws.isRiver;
                    s.poolType = ws.poolType;
                    return s;
                };
                const SkyFrameState sk = skyCycle_.evaluate();
                (void)birdSystem_.trySpawnFlockAt(sp, spawnPos, sk.nightVisibility, surfFn, birdTreePerches_);
                char buf[96]{};
                std::snprintf(buf, sizeof(buf), "SUMMONED %s FLOCK", birdSpeciesDef(sp).name);
                pushConsoleLog(buf);
                showToast(buf, 2.5f);
            }
            return;
        }
        pushConsoleLog("UNKNOWN ENTITY: " + target + " (TRY: skeleton_warrior | bird)");
        return;
    }
    if (cmd == "shield") {
        const std::string arg = (tokens.size() >= 2U) ? tokens[1] : "";
        if (arg == "none" || arg == "off" || arg == "0") {
            playerShieldMode_ = 0U;
            playerCombat_.shieldDurability = 0.0f;
            playerCombat_.shieldBrokenCooldownSec = 0.0f;
            pushConsoleLog("SHIELD UNEQUIPPED (WEAPON GUARD ONLY)");
            showToast("SHIELD UNEQUIPPED", 2.4f);
        } else if (arg == "wooden" || arg == "wood" || arg == "wooden_shield" || arg == "1") {
            playerShieldMode_ = 1U;
            if (const ShieldConfig* sh = activePlayerCombatShield()) {
                playerCombat_.shieldDurability = sh->maxDurability;
                playerCombat_.shieldBrokenCooldownSec = 0.0f;
            }
            pushConsoleLog("EQUIPPED WOODEN SHIELD (TIER 1 | DUR 120)");
            showToast("EQUIPPED WOODEN SHIELD", 2.4f);
        } else if (arg == "iron" || arg == "iron_shield" || arg == "heavy" || arg == "2") {
            playerShieldMode_ = 2U;
            if (const ShieldConfig* sh = activePlayerCombatShield()) {
                playerCombat_.shieldDurability = sh->maxDurability;
                playerCombat_.shieldBrokenCooldownSec = 0.0f;
            }
            pushConsoleLog("EQUIPPED HEAVY IRON SHIELD (TIER 3 | DUR 320)");
            showToast("EQUIPPED HEAVY IRON SHIELD", 2.4f);
        } else {
            pushConsoleLog("USAGE: shield none | shield wooden | shield iron");
        }
        return;
    }
    if (cmd == "biomes") {
        pushConsoleLog("36 BIOMES: ocean, deep-ocean, beach, rocky-coast, lake, swamp, meadow, flower-valley,");
        pushConsoleLog("  temperate-forest, autumn-forest, redwood-forest, taiga, highland-moor, alpine-tundra,");
        pushConsoleLog("  snow-peaks, savanna, desert, badlands, tropical-rainforest, bamboo-forest, mangrove-swamp,");
        pushConsoleLog("  coral-reef, cherry-blossom-grove, birch-forest, mediterranean-hills, steppe-prairie,");
        pushConsoleLog("  polar-tundra, glacier-ice-sheet, frozen-ocean, red-desert, salt-flats, desert-oasis,");
        pushConsoleLog("  volcanic-wasteland, geothermal-springs, karst-peaks, chalk-cliffs");
        pushConsoleLog("USE: /locate <name>  OR  /tpbiome <name>");
        return;
    }
    if (cmd == "locate" || cmd == "tpbiome") {
        if (tokens.size() < 2U) {
            pushConsoleLog("USAGE: /locate <biome>  OR  /tpbiome <biome>  (SEE /biomes)");
            return;
        }
        std::string query;
        for (std::size_t ti = 1U; ti < tokens.size(); ++ti) {
            for (const char ch : tokens[ti]) {
                if (ch != '-' && ch != '_' && ch != ' ') {
                    query.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
                }
            }
        }
        std::optional<BiomeId> matched;
        if (query == "jungle") matched = BiomeId::TropicalRainforest;
        else if (query == "sakura") matched = BiomeId::CherryBlossomGrove;
        else if (query == "bamboo") matched = BiomeId::BambooForest;
        else if (query == "mangrove") matched = BiomeId::MangroveSwamp;
        else if (query == "coral" || query == "reef") matched = BiomeId::CoralReef;
        else if (query == "geyser" || query == "hotsprings") matched = BiomeId::GeothermalSprings;
        else if (query == "volcano" || query == "volcanic") matched = BiomeId::VolcanicWasteland;
        else if (query == "salt" || query == "salar") matched = BiomeId::SaltFlats;
        else if (query == "oasis") matched = BiomeId::DesertOasis;
        else if (query == "glacier") matched = BiomeId::GlacierIceSheet;
        else if (query == "karst") matched = BiomeId::KarstPeaks;
        else if (query == "chalk") matched = BiomeId::ChalkCliffs;
        else {
            for (std::size_t bi = 0U; bi < kBiomeCount; ++bi) {
                const BiomeId b = static_cast<BiomeId>(bi);
                std::string bn;
                for (const char ch : std::string_view{biomeName(b)}) {
                    if (ch != ' ' && ch != '-' && ch != '_') {
                        bn.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
                    }
                }
                if (bn == query || bn.find(query) != std::string::npos) {
                    matched = b;
                    break;
                }
            }
        }
        if (!matched.has_value()) {
            pushConsoleLog("UNKNOWN BIOME. TYPE /biomes TO LIST ALL 36 BIOMES.");
            return;
        }
        const BiomeId targetB = *matched;
        bool foundSpot = false;
        f32 foundX = playerPos_.x;
        f32 foundZ = playerPos_.z;
        f32 bestDistSq = 1e30f;

        // 1. Fast local radial check within 6 km around player (stays inside 1-2 cached continent tiles!)
        for (i32 ring = 1; ring <= 80 && !foundSpot; ++ring) {
            const i32 r = ring * 72;
            const i32 samples = std::min(72, std::max(8, ring * 6));
            for (i32 k = 0; k < samples; ++k) {
                const f32 ang = (static_cast<f32>(k) / static_cast<f32>(samples)) * 6.2831853f;
                const f32 wx = std::floor(playerPos_.x + std::cos(ang) * static_cast<f32>(r)) + 0.5f;
                const f32 wz = std::floor(playerPos_.z + std::sin(ang) * static_cast<f32>(r)) + 0.5f;
                if (world_->sampleBiomeAt(wx, wz) == targetB) {
                    foundX = wx;
                    foundZ = wz;
                    foundSpot = true;
                    break;
                }
            }
        }
        // 2. Tile-by-tile scan across the 3x3 continent neighborhood (9 tiles <= 16 LRU cache -> ZERO thrashing!)
        if (!foundSpot) {
            const ContinentCellKey baseCell = ContinentWorld::worldToContinentCell(playerPos_.x, playerPos_.z);
            static constexpr std::array<std::pair<i32, i32>, 9> kTileOffsets{{
                {0, 0}, {1, 0}, {-1, 0}, {0, 1}, {0, -1},
                {1, 1}, {-1, 1}, {1, -1}, {-1, -1}
            }};
            constexpr f32 kHalfCore = 0.5f * ContinentWorld::kContinentCoreM;
            for (const auto [dcx, dcz] : kTileOffsets) {
                const f32 centerX = static_cast<f32>(baseCell.cx + dcx) * ContinentWorld::kContinentCoreM;
                const f32 centerZ = static_cast<f32>(baseCell.cz + dcz) * ContinentWorld::kContinentCoreM;
                for (f32 oz = -kHalfCore + 128.0f; oz < kHalfCore - 128.0f; oz += 128.0f) {
                    for (f32 ox = -kHalfCore + 128.0f; ox < kHalfCore - 128.0f; ox += 128.0f) {
                        const f32 wx = centerX + ox;
                        const f32 wz = centerZ + oz;
                        if (world_->sampleBiomeAt(wx, wz) == targetB) {
                            const f32 dx = wx - playerPos_.x;
                            const f32 dz = wz - playerPos_.z;
                            const f32 d2 = dx * dx + dz * dz;
                            if (d2 < bestDistSq) {
                                bestDistSq = d2;
                                foundX = wx;
                                foundZ = wz;
                                foundSpot = true;
                            }
                        }
                    }
                }
                if (foundSpot) {
                    break;
                }
            }
        }
        if (!foundSpot) {
            char buf[96]{};
            std::snprintf(buf, sizeof(buf), "BIOME %s NOT FOUND WITHIN 28 KM", biomeName(targetB));
            pushConsoleLog(buf);
            return;
        }
        const i32 sy = world_->sampleSurfaceHeight(static_cast<i32>(foundX), static_cast<i32>(foundZ));
        const WaterForceSample ws = world_->sampleWaterForce(foundX, foundZ);
        const f32 safeY = (ws.hasWater ? std::max(static_cast<f32>(sy), ws.waterSurfaceY) : static_cast<f32>(sy)) + 2.5f;
        const f32 distM = std::hypot(foundX - playerPos_.x, foundZ - playerPos_.z);
        char buf[128]{};
        if (cmd == "tpbiome") {
            playerPos_ = glm::vec3{foundX, safeY + 8.0f, foundZ};
            playerVel_ = glm::vec3{0.0f};
            playerFlyMode_ = true;
            syncCameraToPlayer();
            std::snprintf(buf, sizeof(buf), "TELEPORTED TO %s (X=%.0f, Y=%.0f, Z=%.0f, %.0fm)",
                          biomeName(targetB), static_cast<double>(foundX), static_cast<double>(safeY),
                          static_cast<double>(foundZ), static_cast<double>(distM));
            pushConsoleLog(buf);
            showToast(biomeName(targetB), 2.4f);
        } else {
            std::snprintf(buf, sizeof(buf), "NEAREST %s AT X=%.0f Y=%.0f Z=%.0f (%.0fm AWAY)",
                          biomeName(targetB), static_cast<double>(foundX), static_cast<double>(safeY),
                          static_cast<double>(foundZ), static_cast<double>(distM));
            pushConsoleLog(buf);
        }
        return;
    }
    if (cmd == "time") {
        if (tokens.size() < 2U) {
            pushConsoleLog("USAGE: time day|night|dawn|dusk|toggle|pause|resume|skip [sec]");
            return;
        }
        if (tokens[1] == "day")         { skyCycle_.setTimeOfDay01(0.32f); pushConsoleLog("TIME SET TO DAY"); }
        else if (tokens[1] == "night")  { skyCycle_.setTimeOfDay01(0.84f); pushConsoleLog("TIME SET TO NIGHT"); }
        else if (tokens[1] == "dawn")   { skyCycle_.setTimeOfDay01(0.06f); pushConsoleLog("TIME SET TO DAWN"); }
        else if (tokens[1] == "dusk")   { skyCycle_.setTimeOfDay01(0.56f); pushConsoleLog("TIME SET TO DUSK"); }
        else if (tokens[1] == "toggle") { skyCycle_.toggleDayNight(); pushConsoleLog("TOGGLED DAY / NIGHT"); }
        else if (tokens[1] == "pause")  { skyCycle_.togglePause(); pushConsoleLog(skyCycle_.isPaused() ? "TIME PAUSED" : "TIME RESUMED"); }
        else if (tokens[1] == "resume") { skyCycle_.setPaused(false); pushConsoleLog("TIME RESUMED"); }
        else if (tokens[1] == "skip") {
            const f32 sec = (tokens.size() >= 3U) ? std::clamp(static_cast<f32>(std::atof(tokens[2].c_str())), -600.0f, 600.0f) : 12.0f;
            const f32 dDays = skyCycle_.skipSeconds(sec);
            seasonSystem_.advanceDays(dDays);
            refreshLoadedFloraGrowth();
            char buf[64]{};
            std::snprintf(buf, sizeof(buf), "SKIPPED TIME BY %.1f SEC", static_cast<double>(sec));
            pushConsoleLog(buf);
        } else {
            pushConsoleLog("USAGE: time day|night|dawn|dusk|toggle|pause|resume|skip [sec]");
        }
        return;
    }
    if (cmd == "season") {
        if (tokens.size() < 2U || tokens[1] == "info") {
            const SeasonFrameState sf = seasonSystem_.evaluate();
            char buf[160]{};
            std::snprintf(
                buf,
                sizeof(buf),
                "%s  DAY %d/%d  YR %d | SAKURA %.0f%% | AUTUMN %.0f%% | DROP %.0f%% | TEMP %+.1fC | SPEED %.1fX",
                subSeasonLabel(sf),
                sf.dayInSeason,
                sf.daysPerSeason,
                sf.yearNumber,
                static_cast<double>(sf.sakuraBloom01 * 100.0f),
                static_cast<double>(sf.autumnColor01 * 100.0f),
                static_cast<double>(sf.leafDrop01 * 100.0f),
                static_cast<double>(sf.tempOffsetC),
                static_cast<double>(seasonSystem_.timeScale()));
            pushConsoleLog(buf);
            return;
        }
        if (tokens[1] == "spring") {
            seasonSystem_.setSeason(SeasonId::Spring, 0.35f);
            seasonalParticles_.clear();
            refreshLoadedFloraGrowth();
            pushConsoleLog("SEASON SET TO SPRING (SAKURA BLOSSOM PEAK)");
        } else if (tokens[1] == "summer") {
            seasonSystem_.setSeason(SeasonId::Summer, 0.45f);
            seasonalParticles_.clear();
            refreshLoadedFloraGrowth();
            pushConsoleLog("SEASON SET TO SUMMER (LUSH GREEN FOREST)");
        } else if (tokens[1] == "autumn" || tokens[1] == "fall") {
            seasonSystem_.setSeason(SeasonId::Autumn, 0.55f);
            seasonalParticles_.clear();
            refreshLoadedFloraGrowth();
            pushConsoleLog("SEASON SET TO AUTUMN (GOLDEN & CRIMSON FOLIAGE)");
        } else if (tokens[1] == "winter") {
            seasonSystem_.setSeason(SeasonId::Winter, 0.50f);
            seasonalParticles_.clear();
            refreshLoadedFloraGrowth();
            pushConsoleLog("SEASON SET TO WINTER (BARE BRANCHES, FROST & SNOW)");
        } else if (tokens[1] == "next") {
            seasonSystem_.nextSeason();
            seasonalParticles_.clear();
            refreshLoadedFloraGrowth();
            const SeasonFrameState sf = seasonSystem_.evaluate();
            char buf[64]{};
            std::snprintf(buf, sizeof(buf), "SEASON ADVANCED TO %s (YR %d)", seasonName(sf.season), sf.yearNumber);
            pushConsoleLog(buf);
        } else if (tokens[1] == "day" && tokens.size() >= 3U) {
            const f32 d = static_cast<f32>(std::atof(tokens[2].c_str()));
            seasonSystem_.restore(d, seasonSystem_.yearNumber());
            seasonalParticles_.clear();
            refreshLoadedFloraGrowth();
            const SeasonFrameState sf = seasonSystem_.evaluate();
            char buf[80]{};
            std::snprintf(buf, sizeof(buf), "CALENDAR SET TO %s DAY %d/%d", seasonName(sf.season), sf.dayInSeason, sf.daysPerSeason);
            pushConsoleLog(buf);
        } else if (tokens[1] == "speed" && tokens.size() >= 3U) {
            const f32 sp = static_cast<f32>(std::atof(tokens[2].c_str()));
            seasonSystem_.setTimeScale(sp);
            char buf[64]{};
            std::snprintf(buf, sizeof(buf), "SEASON SPEED SET TO %.1fX", static_cast<double>(seasonSystem_.timeScale()));
            pushConsoleLog(buf);
        } else {
            pushConsoleLog("USAGE: season [info|spring|summer|autumn|winter|next|day <n>|speed <mult>]");
        }
        return;
    }
    if (cmd == "weather") {
        const WeatherFrameState& ws = weatherSystem_.state();
        if (tokens.size() < 2U || tokens[1] == "info" || tokens[1] == "status") {
            const BiomeId b = world_ ? world_->sampleBiomeAt(playerPos_.x, playerPos_.z) : BiomeId::Meadow;
            const LocalPrecipKind lp = WeatherSystem::resolveLocalPrecip(b, smoothedAirTempC_, ws.precipIntensity01);
            char buf[160]{};
            std::snprintf(
                buf,
                sizeof(buf),
                "WEATHER: %s (%s) | CLOUD %.0f%% | PRECIP %.0f%% | WET %.0f%% | TEMP %.1fC",
                localPrecipHudLabel(lp, ws),
                ws.manualOverride ? "MANUAL" : "AUTO",
                static_cast<double>(ws.cloudCover01 * 100.0f),
                static_cast<double>(ws.precipIntensity01 * 100.0f),
                static_cast<double>(ws.wetness01 * 100.0f),
                static_cast<double>(smoothedAirTempC_));
            pushConsoleLog(buf);
            return;
        }
        if (tokens[1] == "auto") {
            weatherSystem_.clearOverride();
            pushConsoleLog("WEATHER SET TO AUTOMATIC DYNAMIC CYCLE");
            return;
        }
        if (const auto parsed = WeatherSystem::parseWeatherToken(tokens[1]); parsed.has_value()) {
            const bool wantSnowSeasonHint = (tokens[1] == "snow" || tokens[1] == "heavysnow" || tokens[1] == "blizzard");
            weatherSystem_.setManualWeather(*parsed, /*immediate=*/true);
            const BiomeId b = world_ ? world_->sampleBiomeAt(playerPos_.x, playerPos_.z) : BiomeId::Meadow;
            const LocalPrecipKind lp = WeatherSystem::resolveLocalPrecip(b, smoothedAirTempC_, weatherSystem_.state().precipIntensity01);
            char buf[160]{};
            if (wantSnowSeasonHint && lp != LocalPrecipKind::Snow && lp != LocalPrecipKind::Sleet) {
                std::snprintf(
                    buf,
                    sizeof(buf),
                    "WEATHER SET TO %s (LOCAL TEMP %.1fC -> RAIN; USE /season winter OR HIGH PEAKS FOR SNOW)",
                    weatherKindName(*parsed),
                    static_cast<double>(smoothedAirTempC_));
            } else {
                std::snprintf(
                    buf,
                    sizeof(buf),
                    "WEATHER SET TO %s (%s)",
                    weatherKindName(*parsed),
                    localPrecipHudLabel(lp, weatherSystem_.state()));
            }
            pushConsoleLog(buf);
        } else {
            pushConsoleLog("USAGE: weather [info|auto|clear|overcast|light|rain|storm|snow|blizzard]");
        }
        return;
    }
    if (cmd == "snowpad") {
        if (!world_) {
            pushConsoleLog("NO ACTIVE WORLD");
            return;
        }
        if (tokens.size() >= 4U && tokens[1] == "fill") {
            const i32 rad = std::clamp(std::atoi(tokens[2].c_str()), 1, 20);
            const i32 pct = std::clamp(std::atoi(tokens[3].c_str()), 0, 100);
            const u8 lvl = static_cast<u8>(std::clamp((pct + 5) / 10, 0, 10));
            const i32 px = static_cast<i32>(std::floor(playerPos_.x));
            const i32 pz = static_cast<i32>(std::floor(playerPos_.z));
            const i32 minY = static_cast<i32>(std::floor(playerPos_.y)) - 12;
            const i32 maxY = static_cast<i32>(std::floor(playerPos_.y)) + 20;
            std::vector<SavedSnowPad> batch;
            for (i32 dz = -rad; dz <= rad; ++dz) {
                for (i32 dx = -rad; dx <= rad; ++dx) {
                    if (dx * dx + dz * dz > rad * rad) continue;
                    const auto topY = world_->findHighestSolidY(px + dx, pz + dz, minY, maxY);
                    if (!topY.has_value()) continue;
                    const BlockId blk = world_->getBlock(px + dx, *topY, pz + dz);
                    if (!isSolidBlock(blk) || isLeafBlock(blk) || isScaffold(blk)) continue;
                    batch.push_back(SavedSnowPad{px + dx, *topY, pz + dz, lvl});
                }
            }
            std::vector<CompletedChunkMesh> immediate;
            world_->applySnowPadBatch(batch, immediate, /*promoteFullBlockAt100=*/true);
            applyImmediateChunkMeshes(immediate);
            char buf[96]{};
            std::snprintf(buf, sizeof(buf), "APPLIED SNOW PAD %u%% TO %zu SURFACE BLOCKS", static_cast<unsigned>(lvl * 10U), batch.size());
            pushConsoleLog(buf);
            return;
        }
        if (tokens.size() >= 2U) {
            const i32 pct = std::clamp(std::atoi(tokens[1].c_str()), 0, 100);
            const u8 lvl = static_cast<u8>(std::clamp((pct + 5) / 10, 0, 10));
            const auto hit = world_->raycastBlock(playerEyePos(), playerLookDir(), 16.0f);
            if (!hit.has_value()) {
                pushConsoleLog("LOOK AT A SOLID BLOCK TO SET ITS SNOW PAD (OR USE: snowpad fill <r> <pct>)");
                return;
            }
            std::vector<CompletedChunkMesh> immediate;
            (void)world_->setSnowLevel(hit->blockPos.x, hit->blockPos.y, hit->blockPos.z, lvl, immediate, /*promoteFullBlockAt100=*/true);
            applyImmediateChunkMeshes(immediate);
            char buf[96]{};
            std::snprintf(
                buf,
                sizeof(buf),
                "SET SNOW PAD %u%% ON (%d,%d,%d)",
                static_cast<unsigned>(lvl * 10U),
                hit->blockPos.x,
                hit->blockPos.y,
                hit->blockPos.z);
            pushConsoleLog(buf);
            return;
        }
        pushConsoleLog("USAGE: snowpad <0..100> | snowpad fill <radius> <0..100>");
        return;
    }
    if (cmd == "vsync") {
        const std::string arg = (tokens.size() >= 2U) ? tokens[1] : "cycle";
        i32 req = vsyncMode_;
        if (arg == "off" || arg == "0") {
            req = 0;
        } else if (arg == "adaptive" || arg == "-1") {
            req = -1;
        } else if (arg == "on" || arg == "1") {
            req = 1;
        } else if (arg == "cycle") {
            req = (vsyncMode_ == 0) ? -1 : ((vsyncMode_ == -1) ? 1 : 0);
        } else {
            pushConsoleLog("USAGE: vsync off | adaptive | on | cycle");
            return;
        }
        vsyncMode_ = renderer_ ? renderer_->setVsyncMode(req) : req;
        const char* lbl = (vsyncMode_ == 0) ? "VSYNC: OFF (UNCAPPED)"
            : ((vsyncMode_ == -1) ? "VSYNC: ADAPTIVE" : "VSYNC: ON");
        pushConsoleLog(lbl);
        showToast(lbl, 2.2f);
        return;
    }

    auto toggleBoolArg = [](const std::vector<std::string>& toks, std::size_t idx, bool cur) noexcept -> bool {
        if (toks.size() <= idx) return !cur;
        if (toks[idx] == "on" || toks[idx] == "1" || toks[idx] == "true") return true;
        if (toks[idx] == "off" || toks[idx] == "0" || toks[idx] == "false") return false;
        return !cur;
    };
    auto handleDebugSub = [&](const std::string& sub, std::size_t argIdx) {
        if (sub == "wind") {
            showWindVectors_ = toggleBoolArg(tokens, argIdx, showWindVectors_);
            const char* msg = showWindVectors_ ? "DEBUG WIND VECTORS: ON" : "DEBUG WIND VECTORS: OFF";
            pushConsoleLog(msg);
            showToast(msg, 2.2f);
        } else if (sub == "thermal") {
            showThermalDebug_ = toggleBoolArg(tokens, argIdx, showThermalDebug_);
            const char* msg = showThermalDebug_ ? "DEBUG THERMAL HEATMAP: ON" : "DEBUG THERMAL HEATMAP: OFF";
            pushConsoleLog(msg);
            showToast(msg, 2.2f);
        } else if (sub == "sound") {
            showSoundDebug_ = toggleBoolArg(tokens, argIdx, showSoundDebug_);
            const char* msg = showSoundDebug_ ? "DEBUG SOUND OVERLAY: ON" : "DEBUG SOUND OVERLAY: OFF";
            pushConsoleLog(msg);
            showToast(msg, 2.2f);
        } else if (sub == "heat") {
            if (tokens.size() > argIdx && tokens[argIdx] == "clear") {
                thermoSystem_.clearEmitters();
                pushConsoleLog("CLEARED ALL DEBUG HEAT EMITTERS");
                showToast("CLEARED HEAT EMITTERS", 2.2f);
            } else if (world_) {
                const f32 tempC = (tokens.size() > argIdx)
                    ? std::clamp(static_cast<f32>(std::atof(tokens[argIdx].c_str())), 30.0f, 600.0f)
                    : 170.0f;
                const glm::vec3 eyePos = playerEyePos();
                const glm::vec3 lookDir = playerLookDir();
                const auto hit = world_->raycastBlock(eyePos, lookDir, 24.0f);
                glm::ivec3 placePos{
                    static_cast<i32>(std::floor(eyePos.x + lookDir.x * 4.0f)),
                    static_cast<i32>(std::floor(eyePos.y + lookDir.y * 4.0f)),
                    static_cast<i32>(std::floor(eyePos.z + lookDir.z * 4.0f)),
                };
                if (hit.has_value()) {
                    placePos = hit->blockPos + hit->faceNormal;
                }
                thermoSystem_.addEmitter(HeatEmitter{placePos, tempC, 0.85f});
                char buf[96]{};
                std::snprintf(buf, sizeof(buf), "PLACED HEAT EMITTER (%.0f C) AT (%d,%d,%d)", static_cast<double>(tempC), placePos.x, placePos.y, placePos.z);
                pushConsoleLog(buf);
                showToast(buf, 2.4f);
            }
        } else if (sub == "off" || sub == "clear") {
            showWindVectors_ = false;
            showThermalDebug_ = false;
            showSoundDebug_ = false;
            pushConsoleLog("ALL VISUAL DEBUG OVERLAYS: OFF");
            showToast("DEBUG OVERLAYS OFF", 2.0f);
        } else {
            pushConsoleLog("USAGE: debug wind|thermal|sound [on|off] | debug heat [tempC|clear] | debug off");
        }
    };
    if (cmd == "sound_ring") {
        if (tokens.size() < 2U) {
            if (soundRingMode_ == SoundRingMode::Always) soundRingMode_ = SoundRingMode::SneakOnly;
            else if (soundRingMode_ == SoundRingMode::SneakOnly) soundRingMode_ = SoundRingMode::Off;
            else soundRingMode_ = SoundRingMode::Always;
        } else if (tokens[1] == "on" || tokens[1] == "always" || tokens[1] == "1") {
            soundRingMode_ = SoundRingMode::Always;
        } else if (tokens[1] == "sneak" || tokens[1] == "stealth") {
            soundRingMode_ = SoundRingMode::SneakOnly;
        } else if (tokens[1] == "off" || tokens[1] == "0") {
            soundRingMode_ = SoundRingMode::Off;
        } else {
            pushConsoleLog("USAGE: sound_ring [on|sneak|off]");
            return;
        }
        const char* msg = (soundRingMode_ == SoundRingMode::Always) ? "3D SOUND RING: ON"
            : ((soundRingMode_ == SoundRingMode::SneakOnly) ? "3D SOUND RING: SNEAK ONLY" : "3D SOUND RING: OFF");
        pushConsoleLog(msg);
        showToast(msg, 2.2f);
        return;
    }
    if (cmd == "debug") {
        if (tokens.size() < 2U) {
            pushConsoleLog("USAGE: debug wind|thermal|sound [on|off] | debug heat [tempC|clear] | debug off");
            return;
        }
        handleDebugSub(tokens[1], 2U);
        return;
    }
    if (cmd == "wind" || cmd == "thermal" || cmd == "heat") {
        handleDebugSub(cmd, 1U);
        return;
    }
    if (cmd == "fish_stats") {
        std::size_t freshCnt = 0U;
        std::size_t saltCnt = 0U;
        for (const FishEntityState& f : fishSystem_.fish()) {
            if (fishSpeciesDef(f.species).isSaltwater) ++saltCnt;
            else ++freshCnt;
        }
        char buf[160]{};
        std::snprintf(
            buf,
            sizeof(buf),
            "ACTIVE FISH: %zu / %zu (%zu FRESH | %zu OCEAN | %zu SPECIES)",
            fishSystem_.fishCount(),
            FishSystem::kMaxActiveFish,
            freshCnt,
            saltCnt,
            kFishSpeciesCount);
        pushConsoleLog(buf);
        showToast(buf, 2.8f);
        return;
    }
    if (cmd == "bird_stats") {
        const BirdStateSummary bs = birdSystem_.summarizeStates();
        char buf[160]{};
        std::snprintf(
            buf,
            sizeof(buf),
            "BIRDS: %zu / %zu (FLY %zu | PERCH %zu | GROUND %zu | SWIM %zu | SLEEP %zu)",
            bs.total,
            BirdSystem::kMaxActiveBirds,
            bs.flying,
            bs.perched,
            bs.ground,
            bs.swimming,
            bs.sleeping);
        pushConsoleLog(buf);
        showToast(buf, 3.0f);
        return;
    }
    if (cmd == "flora_grow") {
        if (tokens.size() >= 2U && tokens[1] == "ripe") {
            floraGrowth_.setForceAllRipe(true);
            refreshLoadedFloraGrowth();
            pushConsoleLog("FLORA GROWTH: ALL 3D FLORA FORCED TO RIPE FRUITING STAGE");
            showToast("ALL 3D FLORA RIPENED", 2.4f);
        } else if (tokens.size() >= 2U && tokens[1] == "reset") {
            floraGrowth_.resetDebugGrowth();
            refreshLoadedFloraGrowth();
            pushConsoleLog("FLORA GROWTH: RESET TO NATURAL SEASONAL CYCLE");
            showToast("FLORA GROWTH RESET", 2.0f);
        } else {
            const f32 addDays = (tokens.size() >= 2U)
                ? std::clamp(static_cast<f32>(std::atof(tokens[1].c_str())), 0.25f, 48.0f)
                : 3.0f;
            floraGrowth_.addDebugDays(addDays);
            refreshLoadedFloraGrowth();
            char buf[96]{};
            std::snprintf(buf, sizeof(buf), "FLORA GROWTH ADVANCED BY +%.1f GAME DAYS", static_cast<double>(addDays));
            pushConsoleLog(buf);
            showToast(buf, 2.4f);
        }
        return;
    }
    if (cmd == "flora_stats") {
        std::size_t loadedTier1 = 0U;
        FloraStageSummary stSum{};
        for (const auto& [col, e] : columnGrass_) {
            (void)col;
            if (!registry_.valid(e)) continue;
            const auto& gd = registry_.get<const ColumnGrassData>(e);
            for (const GrassInstanceData& inst : gd.instances) {
                if (inst.heightYawVar.z >= static_cast<f32>(PlantLayer::kTerrestrialStart) - 0.5f) {
                    ++loadedTier1;
                }
            }
        }
        for (const auto& [col, e] : columnGroundProps_) {
            (void)col;
            if (!registry_.valid(e)) continue;
            const auto& gp = registry_.get<const ColumnGroundProps>(e);
            for (const GroundPropData& prop : gp.props) {
                if (!isFloraPropKind(prop.kind)) continue;
                ++stSum.total;
                switch (static_cast<FloraGrowthStage>(prop.growthStage)) {
                    case FloraGrowthStage::Sprout:    ++stSum.sprout; break;
                    case FloraGrowthStage::Growing:   ++stSum.growing; break;
                    case FloraGrowthStage::Leafy:     ++stSum.leafy; break;
                    case FloraGrowthStage::Flowering: ++stSum.flowering; break;
                    case FloraGrowthStage::Ripe:      ++stSum.ripe; break;
                    case FloraGrowthStage::Dormant:   ++stSum.dormant; break;
                }
            }
        }
        const BiomeId curB = world_
            ? world_->sampleBiomeAt(playerPos_.x, playerPos_.z)
            : BiomeId::TemperateForest;
        const std::size_t nativeT1 = biomeFloraCandidates(curB, FloraTier::Tier1Card).size();
        const std::size_t nativeT2 = biomeFloraCandidates(curB, FloraTier::Tier2Prop3D).size();
        char buf[224]{};
        std::snprintf(
            buf,
            sizeof(buf),
            "FLORA: %zu+40=%zu SP | %s (%zu T1/%zu 3D) | LOADED: %zu T1, %zu 3D [SPR %zu GROW %zu LEAF %zu BLM %zu RIPE %zu DRM %zu]",
            kTerrestrialFloraCount,
            kTerrestrialFloraCount + 40U,
            biomeName(curB),
            nativeT1,
            nativeT2,
            loadedTier1,
            stSum.total,
            stSum.sprout,
            stSum.growing,
            stSum.leafy,
            stSum.flowering,
            stSum.ripe,
            stSum.dormant);
        pushConsoleLog(buf);
        showToast(buf, 4.0f);
        return;
    }
    if (cmd == "help") {
        pushConsoleLog("COMMANDS: summon skeleton_warrior|bird [type] | fish_stats | bird_stats | flora_stats | flora_grow [days|ripe|reset]");
        pushConsoleLog("          shield none|wooden|iron | time day|night|pause|skip [s]");
        pushConsoleLog("          sound_ring on|sneak|off | debug wind|thermal|sound|heat|off | vsync");
        return;
    }
    pushConsoleLog("UNKNOWN COMMAND: " + cmd + " (TYPE 'help')");
}

void App::spawnSkeletonInFrontOfPlayer(f32 distMeters, f32 lateralOffset) {
    if (!world_) {
        return;
    }
    constexpr f32 kSkelHeight = 1.85f;
    const f32 yawRad = glm::radians(playerLookYawDeg_);
    const glm::vec3 fwd{std::cos(yawRad), 0.0f, std::sin(yawRad)};
    const glm::vec3 right{-fwd.z, 0.0f, fwd.x};
    const glm::vec3 spawnXZ = playerPos_ + fwd * distMeters + right * lateralOffset;
    const i32 gx = static_cast<i32>(std::floor(spawnXZ.x));
    const i32 gz = static_cast<i32>(std::floor(spawnXZ.z));

    // Scan actual carved voxel blocks (never uncarved sampleSurfaceHeight!) so skeletons land
    // cleanly on riverbanks, riverbeds, 0.5m smooth slabs, stairs, caves, and dug terrain.
    f32 spawnY = playerPos_.y + 0.05f;
    bool foundGround = false;
    const i32 startY = static_cast<i32>(std::floor(playerPos_.y)) + 4;
    for (i32 y = startY; y >= startY - 24; --y) {
        const BlockId b = world_->getBlock(gx, y, gz);
        if (!isSolidBlock(b)) {
            continue;
        }
        const f32 topY = static_cast<f32>(y) + blockLocalBounds(b).maxY;
        const glm::vec3 cand{spawnXZ.x, topY + 0.01f, spawnXZ.z};
        if (!playerCollidesAt(cand, kSkelHeight)) {
            // Settle flush onto slanted/partial geometry (stairs, roofs, slabs)
            f32 lo = static_cast<f32>(y);
            f32 hi = cand.y;
            for (int it = 0; it < 6; ++it) {
                const f32 mid = 0.5f * (lo + hi);
                if (playerCollidesAt(glm::vec3{spawnXZ.x, mid, spawnXZ.z}, kSkelHeight)) {
                    lo = mid;
                } else {
                    hi = mid;
                }
            }
            spawnY = hi;
            foundGround = true;
            break;
        }
    }

    SkeletonNpc sk{};
    sk.id = nextSkeletonId_++;
    sk.pos = glm::vec3{spawnXZ.x, spawnY, spawnXZ.z};
    sk.onGround = foundGround;
    sk.yawDeg = playerLookYawDeg_ + 180.0f;
    sk.hp = 260.0f;
    sk.maxHp = 260.0f;
    sk.weaponId = (skeletons_.size() % 2U == 0U) ? "longsword" : "battle_axe";
    sk.shieldId = "wooden_shield";
    if (const ShieldConfig* sh = meleeDb_.findShield(sk.shieldId)) {
        sk.combat.shieldDurability = sh->maxDurability;
    }
    skeletons_.push_back(std::move(sk));
}

void App::updateMeleeCombatAndSkeletons(f32 dt) {
    if (dt <= 0.0f || !world_) {
        combatLmbPressed_ = false;
        combatLmbReleased_ = false;
        combatStabPulse_ = false;
        return;
    }
    const f32 stepDt = std::min(dt, 0.05f);

    // Decay short-lived 3D combat spark/parry bursts, floating damage numbers & HUD feedback flash
    playerCombatFeedbackFlash_ = std::max(0.0f, playerCombatFeedbackFlash_ - stepDt * 3.4f);
    for (std::size_t fi = 0U; fi < combatFlashes_.size(); ) {
        combatFlashes_[fi].ageSec += stepDt;
        if (combatFlashes_[fi].ageSec >= combatFlashes_[fi].durationSec) {
            combatFlashes_[fi] = combatFlashes_.back();
            combatFlashes_.pop_back();
        } else {
            ++fi;
        }
    }
    for (std::size_t pi = 0U; pi < damagePopups_.size(); ) {
        FloatingDamagePopup& dp = damagePopups_[pi];
        dp.ageSec += stepDt;
        if (dp.ageSec >= dp.maxAgeSec) {
            damagePopups_[pi] = std::move(damagePopups_.back());
            damagePopups_.pop_back();
        } else {
            dp.worldPos += dp.vel * stepDt;
            dp.vel.x *= std::exp(-4.5f * stepDt);
            dp.vel.z *= std::exp(-4.5f * stepDt);
            dp.vel.y -= 2.9f * stepDt;
            ++pi;
        }
    }

    // Helper: ray-vs-vertical-capsule intersection for Skeleton hitboxes
    auto raycastSkeletonCapsule = [&](
        const glm::vec3& origin,
        const glm::vec3& dir,
        f32 maxDist,
        f32 extraRadius,
        u64& outId,
        f32& outDist,
        glm::vec3& outPt) noexcept -> bool {
        bool found = false;
        f32 bestT = maxDist;
        const f32 capR = 0.42f + extraRadius;
        for (const SkeletonNpc& sk : skeletons_) {
            if (sk.hp <= 0.0f) continue;
            // Test 3 vertical spheres along skeleton torso/head/pelvis (0.45m, 1.05m, 1.60m)
            for (const f32 hOff : {0.48f, 1.05f, 1.58f}) {
                const glm::vec3 center = sk.pos + glm::vec3{0.0f, hOff, 0.0f};
                const glm::vec3 oc = origin - center;
                const f32 b = glm::dot(oc, dir);
                const f32 c = glm::dot(oc, oc) - capR * capR;
                const f32 disc = b * b - c;
                if (disc < 0.0f) continue;
                const f32 t = -b - std::sqrt(disc);
                if (t >= 0.0f && t <= bestT) {
                    bestT = t;
                    outId = sk.id;
                    outDist = t;
                    outPt = origin + dir * t;
                    found = true;
                }
            }
        }
        return found;
    };

    // -----------------------------------------------------------------------
    // 1) Update Player Melee Combat FSM (Data-Oriented, Shared with NPCs)
    // -----------------------------------------------------------------------
    const WeaponMeleeConfig* pWeapon = activePlayerMeleeWeapon();
    const ShieldConfig* pShield = activePlayerCombatShield();
    const HotbarItem& activeSlot = hotbar_.slots[std::min(hotbar_.selectedSlot, hotbar_.slots.size() - 1U)];
    const bool holdingSword = activeSlot.isTool() && activeSlot.tool == ToolKind::MetalSword;

    if (pWeapon != nullptr && mouseCaptured_ && !radialWheelOpen_ && !topDownMode_) {
        CombatInput pInput{};
        pInput.lmbPressed  = combatLmbPressed_;
        pInput.lmbReleased = combatLmbReleased_;
        pInput.lmbHeld     = lmbHeld_ && (holdingSword || playerCombat_.state == CombatState::Windup);
        pInput.stabPulse   = combatStabPulse_;
        pInput.rmbHeld     = rmbHeld_;

        const glm::vec3 eyePos = playerEyePos();
        const glm::vec3 lookDir = playerLookDir();
        const f32 yawRad = glm::radians(playerLookYawDeg_);
        const glm::vec3 rightDir{-std::sin(yawRad), 0.0f, std::cos(yawRad)};

        CombatWorldHooks pHooks{};
        pHooks.sweepSlashArc = [&](f32 rangeMeters, f32 arcDeg, f32 sphereRadius) -> SweepHitQueryResult {
            SweepHitQueryResult res{};
            const f32 halfArcRad = glm::radians(arcDeg * 0.5f);
            constexpr int kArcSamples = 5;
            bool wallHit = false;
            f32 closestWallDist = rangeMeters + 1.0f;
            glm::vec3 closestWallPt{0.0f};
            bool targetHit = false;
            f32 closestTargetDist = rangeMeters + 1.0f;
            u64 closestTargetId = 0ULL;
            glm::vec3 closestTargetPt{0.0f};

            for (int si = 0; si < kArcSamples; ++si) {
                const f32 frac = -1.0f + 2.0f * (static_cast<f32>(si) / static_cast<f32>(kArcSamples - 1));
                const f32 ang = frac * halfArcRad;
                const glm::vec3 rayDir = glm::normalize(lookDir * std::cos(ang) + rightDir * std::sin(ang));

                if (const auto wHit = world_->raycastBlock(eyePos, rayDir, rangeMeters); wHit.has_value()) {
                    if (wHit->distance < closestWallDist) {
                        wallHit = true;
                        closestWallDist = wHit->distance;
                        closestWallPt = eyePos + rayDir * wHit->distance;
                    }
                }
                u64 skId = 0ULL;
                f32 skDist = 0.0f;
                glm::vec3 skPt{0.0f};
                if (raycastSkeletonCapsule(eyePos, rayDir, rangeMeters, sphereRadius, skId, skDist, skPt)) {
                    if (skDist < closestTargetDist) {
                        targetHit = true;
                        closestTargetDist = skDist;
                        closestTargetId = skId;
                        closestTargetPt = skPt;
                    }
                }
            }

            // Narrow Mine-Tunnel Wall Clank: if an outer/inner arc ray strikes a solid wall closer than any enemy!
            if (wallHit && (!targetHit || closestWallDist < closestTargetDist - 0.08f)) {
                res.hitWallFirst = true;
                res.hitDistance = closestWallDist;
                res.hitPoint = closestWallPt;
                return res;
            }
            if (targetHit) {
                res.hitTarget = true;
                res.targetEntityId = closestTargetId;
                res.hitDistance = closestTargetDist;
                res.hitPoint = closestTargetPt;
            }
            return res;
        };

        pHooks.sphereCastStab = [&](f32 rangeMeters, f32 sphereRadius) -> SweepHitQueryResult {
            SweepHitQueryResult res{};
            // Stab: Single center SphereCast (can_clank = false -> tunnel king!)
            f32 maxT = rangeMeters;
            if (const auto wHit = world_->raycastBlock(eyePos, lookDir, rangeMeters); wHit.has_value()) {
                maxT = wHit->distance;
            }
            u64 skId = 0ULL;
            f32 skDist = 0.0f;
            glm::vec3 skPt{0.0f};
            if (raycastSkeletonCapsule(eyePos, lookDir, maxT, sphereRadius, skId, skDist, skPt)) {
                res.hitTarget = true;
                res.targetEntityId = skId;
                res.hitDistance = skDist;
                res.hitPoint = skPt;
            }
            return res;
        };

        const CombatStepEvents ev = updateCombat(stepDt, pInput, *pWeapon, pShield, pHooks, playerCombat_);
        if (ev.wallClanked) {
            soundSystem_.emitPulse(ev.impactPoint, 19.0f, SoundCategory::Combat, false);
            cameraPunchPitch_ += 3.8f;
            cameraPunchYaw_ += -4.5f;
            combatFlashes_.push_back(CombatFlashBurst{
                ev.impactPoint, glm::vec3{1.0f, 0.62f, 0.18f}, 0.0f, 0.24f, 0.75f});
            playerCombatFeedbackFlash_ = 0.85f;
            playerCombatFeedbackColor_ = glm::vec3{1.0f, 0.62f, 0.18f};
            showToast("WALL CLANK! (0 DMG) - USE STAB [Q / MMB] IN NARROW TUNNELS", 2.6f);
        }
        if (ev.targetHit) {
            soundSystem_.emitPulse(
                ev.impactPoint,
                (ev.attackClass == AttackClass::HeavyCharged) ? 15.0f : 11.0f,
                SoundCategory::Combat,
                false);
            playerHitStopTimer_ = std::max(playerHitStopTimer_, playerCombat_.hitstopTimerSec);
            const f32 heavyScale = (ev.attackClass == AttackClass::HeavyCharged) ? 1.75f : 1.0f;
            if (ev.attackClass == AttackClass::MeleeStab) {
                cameraPunchPitch_ += 1.4f;
            } else {
                switch (playerCombat_.slashComboStep & 3U) {
                case 1U: // Low-Left -> High-Right backhand kick
                    cameraPunchPitch_ += 1.2f * heavyScale;
                    cameraPunchYaw_   += 2.2f * heavyScale;
                    break;
                case 2U: // Wide horizontal right -> left sweep
                    cameraPunchYaw_   -= 2.6f * heavyScale;
                    break;
                case 3U: // Overhead vertical chop smash
                    cameraPunchPitch_ -= 2.8f * heavyScale;
                    break;
                default: // High-Right -> Low-Left diagonal cleave
                    cameraPunchPitch_ -= 1.6f * heavyScale;
                    cameraPunchYaw_   -= 1.6f * heavyScale;
                    break;
                }
            }

            for (SkeletonNpc& sk : skeletons_) {
                if (sk.id != ev.targetEntityId) continue;
                const WeaponMeleeConfig* skWeapon = meleeDb_.findWeapon(sk.weaponId);
                const ShieldConfig* skShield = meleeDb_.findShield(sk.shieldId);
                if (!skWeapon) break;

                const f32 skYawRad = glm::radians(sk.yawDeg);
                const glm::vec2 skFwd{std::cos(skYawRad), std::sin(skYawRad)};
                glm::vec2 toPlayer{playerPos_.x - sk.pos.x, playerPos_.z - sk.pos.z};
                const f32 toPLen = glm::length(toPlayer);
                if (toPLen > 1e-4f) toPlayer /= toPLen;
                const bool facingPlayer = (glm::dot(skFwd, toPlayer) > 0.25f);

                const IncomingAttack incoming{
                    ev.attackClass,
                    ev.effectiveTier,
                    ev.resolvedDamage,
                    ev.resolvedStaminaDamage,
                    facingPlayer,
                };
                const DefenderGuardSnapshot defSnap{
                    sk.combat.state == CombatState::Block,
                    sk.combat.blockHeldSec,
                    sk.combat.stamina,
                    skWeapon,
                    skShield,
                    sk.combat.shieldDurability,
                    sk.combat.shieldBrokenCooldownSec > 0.0f,
                };
                const DefenseOutcome outcome = resolveDefense(incoming, defSnap);
                applyDefenseOutcome(outcome, *skWeapon, sk.combat, &playerCombat_);

                sk.hp = std::max(0.0f, sk.hp - outcome.finalHpDamage);
                sk.hitFlashSec = (outcome.finalHpDamage > 0.1f) ? 0.16f : 0.08f;
                const glm::vec2 kbDir = (toPLen > 1e-4f) ? -toPlayer : glm::vec2{0.0f, 0.0f};
                const f32 kbMag = (outcome.result == DefenseResult::Parried) ? 0.6f
                    : ((ev.attackClass == AttackClass::HeavyCharged) ? 5.2f : 3.2f);
                sk.vel.x += kbDir.x * kbMag;
                sk.vel.z += kbDir.y * kbMag;
                if (outcome.finalHpDamage > 0.1f) {
                    sk.lastHitDir = glm::vec3{kbDir.x, 0.35f, kbDir.y};
                    sk.lastHitPower = (ev.attackClass == AttackClass::HeavyCharged) ? 1.55f : 1.0f;
                }

                char msg[128]{};
                char dmgPopup[32]{};
                const glm::vec3 popupAnchor = ev.impactPoint + glm::vec3{0.0f, 0.24f, 0.0f};
                if (outcome.result == DefenseResult::Parried) {
                    cameraPunchPitch_ += 4.5f;
                    combatFlashes_.push_back(CombatFlashBurst{
                        ev.impactPoint, glm::vec3{1.0f, 0.88f, 0.30f}, 0.0f, 0.28f, 1.05f});
                    spawnFloatingDamagePopup(popupAnchor, "PARRIED!", glm::vec3{1.0f, 0.90f, 0.32f}, 2.9f);
                    std::snprintf(msg, sizeof(msg), "SKELETON PARRIED YOUR STRIKE! (STAGGERED)");
                } else if (outcome.result == DefenseResult::GuardBroken) {
                    combatFlashes_.push_back(CombatFlashBurst{
                        ev.impactPoint, glm::vec3{1.0f, 0.32f, 0.16f}, 0.0f, 0.30f, 1.10f});
                    std::snprintf(dmgPopup, sizeof(dmgPopup), "-%.0f BREAK!", outcome.finalHpDamage);
                    spawnFloatingDamagePopup(popupAnchor, dmgPopup, glm::vec3{1.0f, 0.32f, 0.22f}, 3.2f);
                    std::snprintf(msg, sizeof(msg), "GUARD BROKEN! (-%.0f HP%s)",
                        outcome.finalHpDamage, outcome.shieldJustBroke ? " | SHIELD SHATTERED" : "");
                } else if (outcome.result == DefenseResult::Blocked) {
                    combatFlashes_.push_back(CombatFlashBurst{
                        ev.impactPoint, glm::vec3{0.72f, 0.86f, 1.0f}, 0.0f, 0.20f, 0.68f});
                    spawnFloatingDamagePopup(popupAnchor, "0 BLOCK", glm::vec3{0.76f, 0.88f, 1.0f}, 2.2f);
                    std::snprintf(msg, sizeof(msg), "SKELETON BLOCKED (SHIELD %.0f)", sk.combat.shieldDurability);
                } else if (outcome.result == DefenseResult::ChipHit) {
                    combatFlashes_.push_back(CombatFlashBurst{
                        ev.impactPoint, glm::vec3{1.0f, 0.56f, 0.22f}, 0.0f, 0.22f, 0.72f});
                    std::snprintf(dmgPopup, sizeof(dmgPopup), "-%.0f", outcome.finalHpDamage);
                    spawnFloatingDamagePopup(popupAnchor, dmgPopup, glm::vec3{1.0f, 0.64f, 0.26f}, 2.5f);
                    std::snprintf(msg, sizeof(msg), "CHIP HIT -%.0f HP (HP %.0f/%.0f)", outcome.finalHpDamage, sk.hp, sk.maxHp);
                } else {
                    combatFlashes_.push_back(CombatFlashBurst{
                        ev.impactPoint, glm::vec3{1.0f, 0.94f, 0.82f}, 0.0f, 0.18f, 0.60f});
                    const bool isHeavyHit = (ev.attackClass == AttackClass::HeavyCharged);
                    std::snprintf(dmgPopup, sizeof(dmgPopup), isHeavyHit ? "-%.0f!" : "-%.0f", outcome.finalHpDamage);
                    spawnFloatingDamagePopup(
                        popupAnchor,
                        dmgPopup,
                        isHeavyHit ? glm::vec3{1.0f, 0.86f, 0.28f} : glm::vec3{1.0f, 0.98f, 0.94f},
                        isHeavyHit ? 3.5f : 2.8f);
                    const char* kindLbl = (ev.attackClass == AttackClass::MeleeStab) ? "STAB"
                        : (isHeavyHit ? "HEAVY SLASH" : "SLASH");
                    std::snprintf(msg, sizeof(msg), "%s HIT -%.0f HP (SKELETON %.0f/%.0f)", kindLbl, outcome.finalHpDamage, sk.hp, sk.maxHp);
                }
                showToast(msg, 2.2f);
                break;
            }
        }
    } else {
        // Recover stamina passively when unarmed
        playerCombat_.stamina = std::min(playerCombat_.maxStamina, playerCombat_.stamina + 20.0f * stepDt);
        if (playerCombat_.state != CombatState::Idle) {
            playerCombat_.state = CombatState::Idle;
            playerCombat_.activeAttack = MeleeAttackKind::None;
            playerCombat_.chargeRatio = 0.0f;
        }
    }

    // Smooth continuous upper-body combat animation state blender (zero snaps across all 8 states!)
    updateCombatAnimPose(stepDt, playerCombat_, playerAnimTimeSec_, holdingSword, playerCombatPose_);

    combatLmbPressed_ = false;
    combatLmbReleased_ = false;
    combatStabPulse_ = false;

    // -----------------------------------------------------------------------
    // 2) Update Skeleton Combat NPCs using the EXACT SAME Melee FSM!
    // -----------------------------------------------------------------------
    for (std::size_t i = 0U; i < skeletons_.size(); ) {
        SkeletonNpc& sk = skeletons_[i];
        if (sk.hp <= 0.0f) {
            spawnSkeletonDeathDebris(sk);
            showToast("SKELETON WARRIOR SHATTERED!", 2.6f);
            skeletons_[i] = std::move(skeletons_.back());
            skeletons_.pop_back();
            continue;
        }

        sk.hitFlashSec = std::max(0.0f, sk.hitFlashSec - stepDt);
        sk.animTimeSec += stepDt;

        const glm::vec2 toPlayerXZ{playerPos_.x - sk.pos.x, playerPos_.z - sk.pos.z};
        const f32 distXZ = glm::length(toPlayerXZ);
        const f32 targetYawDeg = (distXZ > 1e-3f)
            ? glm::degrees(std::atan2(toPlayerXZ.y, toPlayerXZ.x))
            : sk.yawDeg;
        f32 yawErr = targetYawDeg - sk.yawDeg;
        while (yawErr > 180.0f) yawErr -= 360.0f;
        while (yawErr < -180.0f) yawErr += 360.0f;
        sk.yawDeg += yawErr * (1.0f - std::exp(-7.0f * stepDt));

        // Movement: approach player to melee range (~2.0m) unless staggered/blocking/attacking
        const bool canMove = (sk.combat.state == CombatState::Idle || sk.combat.state == CombatState::Block);
        const f32 desiredSpeed = (canMove && distXZ > 2.05f && distXZ < 28.0f)
            ? ((sk.combat.state == CombatState::Block) ? 1.2f : 2.55f)
            : 0.0f;
        const glm::vec2 dirXZ = (distXZ > 1e-3f) ? (toPlayerXZ / distXZ) : glm::vec2{0.0f};
        sk.vel.x += (dirXZ.x * desiredSpeed - sk.vel.x) * (1.0f - std::exp(-8.0f * stepDt));
        sk.vel.z += (dirXZ.y * desiredSpeed - sk.vel.z) * (1.0f - std::exp(-8.0f * stepDt));

        constexpr f32 kSkelHeight = 1.85f;

        // Horizontal movement along X & Z separately using exact voxel/slab/stair/roof/tree AABB collision!
        // Supports smooth 0.5m slab AND 1.0m block step-up with exact binary-search landing on the true surface.
        auto moveSkelAxis = [&](f32 dx, f32 dz) noexcept {
            const glm::vec3 tryPos{sk.pos.x + dx, sk.pos.y, sk.pos.z + dz};
            if (!playerCollidesAt(tryPos, kSkelHeight)) {
                sk.pos.x = tryPos.x;
                sk.pos.z = tryPos.z;
                return;
            }
            if (sk.onGround) {
                for (const f32 stepH : {0.55f, 1.05f}) {
                    const glm::vec3 stepped{tryPos.x, tryPos.y + stepH, tryPos.z};
                    if (!playerCollidesAt(stepped, kSkelHeight)) {
                        sk.pos.x = stepped.x;
                        sk.pos.z = stepped.z;
                        f32 lo = tryPos.y;
                        f32 hi = stepped.y;
                        for (int it = 0; it < 6; ++it) {
                            const f32 mid = 0.5f * (lo + hi);
                            if (playerCollidesAt(glm::vec3{sk.pos.x, mid, sk.pos.z}, kSkelHeight)) {
                                lo = mid;
                            } else {
                                hi = mid;
                            }
                        }
                        sk.pos.y = hi;
                        return;
                    }
                }
            }
            if (dx != 0.0f) sk.vel.x = 0.0f;
            if (dz != 0.0f) sk.vel.z = 0.0f;
        };

        moveSkelAxis(sk.vel.x * stepDt, 0.0f);
        moveSkelAxis(0.0f, sk.vel.z * stepDt);

        // If a freshly placed block overlapped the skeleton's feet, gently lift it onto the top
        if (playerCollidesAt(sk.pos, kSkelHeight) &&
            !playerCollidesAt(sk.pos + glm::vec3{0.0f, 1.05f, 0.0f}, kSkelHeight)) {
            f32 lo = sk.pos.y;
            f32 hi = sk.pos.y + 1.05f;
            for (int it = 0; it < 6; ++it) {
                const f32 mid = 0.5f * (lo + hi);
                if (playerCollidesAt(glm::vec3{sk.pos.x, mid, sk.pos.z}, kSkelHeight)) {
                    lo = mid;
                } else {
                    hi = mid;
                }
            }
            sk.pos.y = hi;
        }

        // True gravity + exact binary-search landing onto real carved blocks, 0.5m slabs, stairs, & riverbeds!
        // (NEVER clamp to uncarved sampleSurfaceHeight — rivers, lakes, caves, and dug holes sit below it!)
        const i32 skColX = floorDiv(static_cast<i32>(std::floor(sk.pos.x)), kChunkSize);
        const i32 skColZ = floorDiv(static_cast<i32>(std::floor(sk.pos.z)), kChunkSize);
        const bool colLoaded = world_->cachedColumns().contains(ColumnCoord{skColX, skColZ});
        if (!colLoaded) {
            sk.vel.y = 0.0f;
        } else {
            sk.vel.y = std::max(-32.0f, sk.vel.y - 24.0f * stepDt);
            const f32 dy = sk.vel.y * stepDt;
            const glm::vec3 tryY{sk.pos.x, sk.pos.y + dy, sk.pos.z};
            if (!playerCollidesAt(tryY, kSkelHeight)) {
                sk.pos.y = tryY.y;
                sk.onGround = false;
            } else {
                if (dy < 0.0f) {
                    f32 lo = tryY.y;
                    f32 hi = sk.pos.y;
                    for (int it = 0; it < 6; ++it) {
                        const f32 mid = 0.5f * (lo + hi);
                        if (playerCollidesAt(glm::vec3{sk.pos.x, mid, sk.pos.z}, kSkelHeight)) {
                            lo = mid;
                        } else {
                            hi = mid;
                        }
                    }
                    sk.pos.y = hi;
                    sk.onGround = true;
                }
                sk.vel.y = 0.0f;
            }
            if (sk.pos.y < -64.0f) {
                sk.hp = 0.0f;
            }
        }

        // AI Tactical Brain feeding standard 3-button CombatInput into updateCombat(...)
        CombatInput aiInput{};
        sk.aiTimerSec += stepDt;
        if (distXZ <= 2.65f && std::abs(playerPos_.y - sk.pos.y) < 1.8f) {
            // Cycle: [0] Block stance (1.4s) -> [1] Normal Slash -> [2] Heavy Charged Slash -> [3] Stab!
            if (sk.aiPhase == 0U) {
                aiInput.rmbHeld = true;
                if (sk.aiTimerSec >= 1.35f) {
                    sk.aiPhase = 1U;
                    sk.aiTimerSec = 0.0f;
                }
            } else if (sk.aiPhase == 1U) {
                if (sk.combat.state == CombatState::Idle) {
                    aiInput.lmbPressed = true;
                } else if (sk.combat.state == CombatState::Windup) {
                    aiInput.lmbReleased = true;
                }
                if (sk.aiTimerSec >= 1.15f && sk.combat.state == CombatState::Idle) {
                    sk.aiPhase = 2U;
                    sk.aiTimerSec = 0.0f;
                }
            } else if (sk.aiPhase == 2U) {
                if (sk.combat.state == CombatState::Idle) {
                    aiInput.lmbPressed = true;
                    aiInput.lmbHeld = true;
                } else if (sk.combat.state == CombatState::Windup) {
                    if (sk.combat.chargeRatio < 0.72f) {
                        aiInput.lmbHeld = true;
                    } else {
                        aiInput.lmbReleased = true;
                    }
                }
                if (sk.aiTimerSec >= 1.75f && sk.combat.state == CombatState::Idle) {
                    sk.aiPhase = 3U;
                    sk.aiTimerSec = 0.0f;
                }
            } else {
                if (sk.combat.state == CombatState::Idle) {
                    aiInput.stabPulse = true;
                }
                if (sk.aiTimerSec >= 1.10f && sk.combat.state == CombatState::Idle) {
                    sk.aiPhase = 0U;
                    sk.aiTimerSec = 0.0f;
                }
            }
        } else {
            sk.aiTimerSec = 0.0f;
        }

        const WeaponMeleeConfig* skWeapon = meleeDb_.findWeapon(sk.weaponId);
        const ShieldConfig* skShield = meleeDb_.findShield(sk.shieldId);
        if (skWeapon != nullptr) {
            const glm::vec3 skEye = sk.pos + glm::vec3{0.0f, 1.45f, 0.0f};
            const f32 skYawRad = glm::radians(sk.yawDeg);
            const glm::vec3 skFwd{std::cos(skYawRad), 0.0f, std::sin(skYawRad)};
            const glm::vec3 skRight{-skFwd.z, 0.0f, skFwd.x};

            CombatWorldHooks aiHooks{};
            aiHooks.sweepSlashArc = [&](f32 rangeMeters, f32 arcDeg, f32) -> SweepHitQueryResult {
                SweepHitQueryResult r{};
                const f32 halfArc = glm::radians(arcDeg * 0.5f);
                const glm::vec3 toP = (playerPos_ + glm::vec3{0.0f, 1.0f, 0.0f}) - skEye;
                const f32 dP = glm::length(toP);
                const bool pInRange = (dP <= rangeMeters + 0.35f) && (dP > 1e-4f) &&
                                      (glm::dot(toP / dP, skFwd) >= std::cos(halfArc + 0.25f));
                // Check outer arc rays for wall clank on NPC too!
                for (const f32 s : {-0.8f, 0.8f}) {
                    const glm::vec3 rd = glm::normalize(skFwd * std::cos(s * halfArc) + skRight * std::sin(s * halfArc));
                    if (const auto wh = world_->raycastBlock(skEye, rd, rangeMeters * 0.85f); wh.has_value()) {
                        if (!pInRange || wh->distance < dP - 0.15f) {
                            r.hitWallFirst = true;
                            r.hitDistance = wh->distance;
                            r.hitPoint = skEye + rd * wh->distance;
                            return r;
                        }
                    }
                }
                if (pInRange) {
                    r.hitTarget = true;
                    r.targetEntityId = 1ULL; // Player
                    r.hitDistance = dP;
                    r.hitPoint = playerPos_ + glm::vec3{0.0f, 1.0f, 0.0f};
                }
                return r;
            };
            aiHooks.sphereCastStab = [&](f32 rangeMeters, f32) -> SweepHitQueryResult {
                SweepHitQueryResult r{};
                const glm::vec3 toP = (playerPos_ + glm::vec3{0.0f, 1.0f, 0.0f}) - skEye;
                const f32 dP = glm::length(toP);
                if (dP <= rangeMeters + 0.30f && dP > 1e-4f && glm::dot(toP / dP, skFwd) > 0.72f) {
                    r.hitTarget = true;
                    r.targetEntityId = 1ULL;
                    r.hitDistance = dP;
                    r.hitPoint = playerPos_ + glm::vec3{0.0f, 1.0f, 0.0f};
                }
                return r;
            };

            const CombatStepEvents aiEv = updateCombat(stepDt, aiInput, *skWeapon, skShield, aiHooks, sk.combat);
            updateCombatAnimPose(stepDt, sk.combat, sk.animTimeSec, true, sk.animPose);
            if (aiEv.targetHit) {
                const WeaponMeleeConfig* defW = pWeapon ? pWeapon : meleeDb_.findWeapon("longsword");
                const f32 pYawRad = glm::radians(playerLookYawDeg_);
                const glm::vec2 pFwd{std::cos(pYawRad), std::sin(pYawRad)};
                glm::vec2 toSk{sk.pos.x - playerPos_.x, sk.pos.z - playerPos_.z};
                const f32 toSkLen = glm::length(toSk);
                if (toSkLen > 1e-4f) toSk /= toSkLen;
                const bool playerFacing = (glm::dot(pFwd, toSk) > 0.25f);

                const IncomingAttack inc{
                    aiEv.attackClass,
                    aiEv.effectiveTier,
                    aiEv.resolvedDamage,
                    aiEv.resolvedStaminaDamage,
                    playerFacing,
                };
                const DefenderGuardSnapshot pDef{
                    playerCombat_.state == CombatState::Block,
                    playerCombat_.blockHeldSec,
                    playerCombat_.stamina,
                    defW,
                    pShield,
                    playerCombat_.shieldDurability,
                    playerCombat_.shieldBrokenCooldownSec > 0.0f,
                };
                const DefenseOutcome res = resolveDefense(inc, pDef);
                if (defW != nullptr) {
                    applyDefenseOutcome(res, *defW, playerCombat_, &sk.combat);
                }

                const glm::vec3 clashPt = 0.5f * (playerEyePos() + sk.pos + glm::vec3{0.0f, 1.35f, 0.0f});
                char fb[128]{};
                if (res.result == DefenseResult::Parried) {
                    cameraPunchPitch_ -= 2.2f;
                    combatFlashes_.push_back(CombatFlashBurst{
                        clashPt, glm::vec3{1.0f, 0.90f, 0.34f}, 0.0f, 0.32f, 1.25f});
                    spawnFloatingDamagePopup(clashPt + glm::vec3{0.0f, 0.25f, 0.0f}, "PARRY!", glm::vec3{1.0f, 0.92f, 0.34f}, 3.2f);
                    playerCombatFeedbackFlash_ = 1.0f;
                    playerCombatFeedbackColor_ = glm::vec3{1.0f, 0.90f, 0.34f};
                    std::snprintf(fb, sizeof(fb), "PARRIED! SKELETON STAGGERED - COUNTER NOW!");
                } else if (res.result == DefenseResult::Blocked) {
                    cameraPunchPitch_ += 1.6f;
                    combatFlashes_.push_back(CombatFlashBurst{
                        clashPt, glm::vec3{0.72f, 0.88f, 1.0f}, 0.0f, 0.22f, 0.80f});
                    playerCombatFeedbackFlash_ = 0.65f;
                    playerCombatFeedbackColor_ = glm::vec3{0.76f, 0.90f, 1.0f};
                    std::snprintf(fb, sizeof(fb), "BLOCKED! (STAMINA %.0f%s)",
                        playerCombat_.stamina, pShield ? " | SHIELD INTACT" : "");
                } else if (res.result == DefenseResult::GuardBroken) {
                    cameraPunchPitch_ += 5.0f;
                    damageFlashAlpha_ = 0.65f;
                    combatFlashes_.push_back(CombatFlashBurst{
                        clashPt, glm::vec3{1.0f, 0.26f, 0.16f}, 0.0f, 0.32f, 1.15f});
                    playerCombatFeedbackFlash_ = 0.95f;
                    playerCombatFeedbackColor_ = glm::vec3{1.0f, 0.28f, 0.16f};
                    if (activeGameMode_ == GameMode::Survival && res.finalHpDamage > 0.0f) {
                        applySurvivalDamage(res.finalHpDamage, "SLAIN BY SKELETON WARRIOR");
                    }
                    std::snprintf(fb, sizeof(fb), "GUARD BROKEN! (-%.0f HP%s)",
                        res.finalHpDamage, res.shieldJustBroke ? " | SHIELD SHATTERED!" : "");
                } else if (res.result == DefenseResult::ChipHit) {
                    cameraPunchPitch_ += 2.8f;
                    damageFlashAlpha_ = 0.42f;
                    combatFlashes_.push_back(CombatFlashBurst{
                        clashPt, glm::vec3{1.0f, 0.56f, 0.20f}, 0.0f, 0.24f, 0.85f});
                    playerCombatFeedbackFlash_ = 0.70f;
                    playerCombatFeedbackColor_ = glm::vec3{1.0f, 0.58f, 0.22f};
                    if (activeGameMode_ == GameMode::Survival && res.finalHpDamage > 0.0f) {
                        applySurvivalDamage(res.finalHpDamage, "SLAIN BY SKELETON WARRIOR");
                    }
                    std::snprintf(fb, sizeof(fb), "CHIP HIT -%.0f HP!", res.finalHpDamage);
                } else {
                    cameraPunchPitch_ += 3.6f;
                    damageFlashAlpha_ = 0.72f;
                    if (activeGameMode_ == GameMode::Survival && res.finalHpDamage > 0.0f) {
                        applySurvivalDamage(res.finalHpDamage, "SLAIN BY SKELETON WARRIOR");
                    }
                    std::snprintf(fb, sizeof(fb), "SKELETON HIT YOU -%.0f HP!", res.finalHpDamage);
                }
                showToast(fb, 2.4f);
            }
        }

        ++i;
    }

    // -----------------------------------------------------------------------
    // 3) Simulate Shattered Skeleton Bone & Sword Debris Scattering on Ground
    // -----------------------------------------------------------------------
    updateSkeletonDebris(stepDt);
}

void App::spawnFloatingDamagePopup(
    const glm::vec3& worldPos,
    std::string text,
    const glm::vec3& rgb,
    f32 baseScale) {
    auto nextRand = [&]() noexcept -> f32 {
        particleRng_ ^= (particleRng_ << 13U);
        particleRng_ ^= (particleRng_ >> 17U);
        particleRng_ ^= (particleRng_ << 5U);
        return static_cast<f32>(particleRng_ & 0x00FFFFFFU) / static_cast<f32>(0x01000000U);
    };
    const f32 ang = nextRand() * 6.2831853f;
    const f32 sideSpd = 0.55f + 0.65f * nextRand();
    damagePopups_.push_back(FloatingDamagePopup{
        worldPos + glm::vec3{(nextRand() - 0.5f) * 0.24f, 0.06f * nextRand(), (nextRand() - 0.5f) * 0.24f},
        glm::vec3{std::cos(ang) * sideSpd, 1.75f + 0.45f * nextRand(), std::sin(ang) * sideSpd},
        std::move(text),
        rgb,
        baseScale,
        0.0f,
        0.95f,
    });
    if (damagePopups_.size() > 48U) {
        damagePopups_.erase(damagePopups_.begin());
    }
}

std::optional<f32> App::sampleDebrisGroundY(f32 wx, f32 wy, f32 wz) const noexcept {
    if (!world_) {
        return std::nullopt;
    }
    const i32 gx = static_cast<i32>(std::floor(wx));
    const i32 gz = static_cast<i32>(std::floor(wz));
    const i32 startY = static_cast<i32>(std::floor(wy + 0.15f));
    const f32 lx = std::clamp(wx - static_cast<f32>(gx), 0.0f, 1.0f);
    const f32 lz = std::clamp(wz - static_cast<f32>(gz), 0.0f, 1.0f);

    for (i32 y = startY + 1; y >= startY - 3; --y) {
        const BlockId b = world_->getBlock(gx, y, gz);
        if (!isSolidBlock(b)) {
            continue;
        }
        f32 topY = static_cast<f32>(y) + blockLocalBounds(b).maxY;
        if (isRoof(b)) {
            const CornerKind ck = resolveDirectionalCorner(
                b,
                world_->getBlock(gx, y, gz - 1),
                world_->getBlock(gx, y, gz + 1),
                world_->getBlock(gx - 1, y, gz),
                world_->getBlock(gx + 1, y, gz));
            topY = static_cast<f32>(y) + blockYOffset(b) + roofSurfaceY(blockShape(b), ck, lx, lz);
        } else if (isStair(b)) {
            const BlockId bN = world_->getBlock(gx, y, gz - 1);
            const BlockId bS = world_->getBlock(gx, y, gz + 1);
            const BlockId bW = world_->getBlock(gx - 1, y, gz);
            const BlockId bE = world_->getBlock(gx + 1, y, gz);
            const BlockBoxList boxes = resolveStairCollisionBoxes(b, resolveDirectionalCorner(b, bN, bS, bW, bE));
            f32 bestH = -1.0f;
            for (u8 bi = 0U; bi < boxes.count; ++bi) {
                const BlockLocalBounds& bb = boxes.boxes[bi];
                if (lx >= bb.minX - 0.02f && lx <= bb.maxX + 0.02f &&
                    lz >= bb.minZ - 0.02f && lz <= bb.maxZ + 0.02f) {
                    bestH = std::max(bestH, bb.maxY);
                }
            }
            topY = static_cast<f32>(y) + bestH;
        }
        if (topY <= wy + 0.35f) {
            return topY;
        }
    }
    return std::nullopt;
}

void App::spawnSkeletonDeathDebris(const SkeletonNpc& sk) {
    if (!renderer_) {
        return;
    }
    const f32 horizSpd = std::sqrt(sk.vel.x * sk.vel.x + sk.vel.z * sk.vel.z);
    const f32 stateProg = (sk.combat.stateDurationSec > 1e-4f)
        ? std::clamp(sk.combat.stateTimerSec / sk.combat.stateDurationSec, 0.0f, 1.0f)
        : 0.0f;
    const SkeletonRenderInstance snap{
        sk.pos,
        -glm::radians(sk.yawDeg) - 1.5707963f,
        0.0f,
        sk.maxHp,
        0.0f,
        sk.animTimeSec,
        std::clamp(horizSpd / 2.6f, 0.0f, 1.0f),
        0.0f,
        sk.combat.state,
        sk.combat.activeAttack,
        stateProg,
        sk.combat.chargeRatio,
        0.0f,
        false,
        sk.animPose,
    };

    const std::vector<SkeletonBoneSpawnTransform> pieces = renderer_->captureSkeletonDeathPieces(snap);
    if (pieces.empty()) {
        return;
    }

    auto nextRand01 = [&]() noexcept -> f32 {
        particleRng_ ^= (particleRng_ << 13U);
        particleRng_ ^= (particleRng_ >> 17U);
        particleRng_ ^= (particleRng_ << 5U);
        return static_cast<f32>(particleRng_ & 0x00FFFFFFU) / static_cast<f32>(0x01000000U);
    };

    const glm::vec3 burstCenter = sk.pos + glm::vec3{0.0f, 0.95f, 0.0f};
    const glm::vec3 hitDir = (glm::length(sk.lastHitDir) > 1e-4f)
        ? glm::normalize(sk.lastHitDir)
        : glm::vec3{0.0f, 0.3f, 1.0f};
    const f32 pwr = std::clamp(sk.lastHitPower, 0.75f, 1.85f);

    // Warm ivory bone-shatter burst right at the ribcage!
    combatFlashes_.push_back(CombatFlashBurst{
        burstCenter, glm::vec3{0.96f, 0.91f, 0.78f}, 0.0f, 0.28f, 1.15f});

    // Cap total active bone debris cleanly (FIFO eviction of oldest pieces)
    constexpr std::size_t kMaxDebrisPieces = 280U;
    if (skeletonDebris_.size() + pieces.size() > kMaxDebrisPieces) {
        const std::size_t toDrop = (skeletonDebris_.size() + pieces.size()) - kMaxDebrisPieces;
        if (toDrop >= skeletonDebris_.size()) {
            skeletonDebris_.clear();
        } else {
            skeletonDebris_.erase(
                skeletonDebris_.begin(),
                skeletonDebris_.begin() + static_cast<std::ptrdiff_t>(toDrop));
        }
    }

    for (const SkeletonBoneSpawnTransform& p : pieces) {
        glm::vec3 radial = p.worldCenter - burstCenter;
        const f32 radLen = glm::length(radial);
        if (radLen > 1e-3f) {
            radial /= radLen;
        } else {
            const f32 a = nextRand01() * 6.2831853f;
            radial = glm::vec3{std::cos(a), 0.25f, std::sin(a)};
        }

        // Lively horizontal scatter + upward pop + killing-blow knockback!
        const f32 randAngle = nextRand01() * 6.2831853f;
        const glm::vec3 jitterXZ{std::cos(randAngle), 0.0f, std::sin(randAngle)};
        const f32 radialSpeed = (1.6f + 2.6f * nextRand01()) * pwr;
        const f32 hitCarry = (1.4f + 1.5f * nextRand01()) * pwr;
        f32 popY = (1.8f + 2.3f * nextRand01()) * pwr;
        if (p.isSkull) {
            popY += 1.35f; // Classic skull pop & roll!
        } else if (p.boneIndex < 0) {
            popY += 0.90f; // Sword spins out of the hand and clatters onto the ground!
        }

        glm::vec3 vel =
            sk.vel * 0.40f +
            glm::vec3{radial.x, 0.0f, radial.z} * radialSpeed +
            jitterXZ * (0.65f + 0.85f * nextRand01()) +
            glm::vec3{hitDir.x, 0.0f, hitDir.z} * hitCarry;
        vel.y = popY;

        const f32 spinScale = p.isSkull ? 11.5f : ((p.boneIndex < 0) ? 10.5f : 9.0f);
        const glm::vec3 angVel{
            (nextRand01() * 2.0f - 1.0f) * spinScale,
            (nextRand01() * 2.0f - 1.0f) * spinScale,
            (nextRand01() * 2.0f - 1.0f) * spinScale,
        };

        skeletonDebris_.push_back(SkeletonBoneDebris{
            p.boneIndex,
            p.worldCenter,
            vel,
            p.worldRot,
            angVel,
            p.localCenter,
            p.localHalfExtents,
            0.0f,
            42.0f + 8.0f * nextRand01(),
            (p.boneIndex < 0) ? 0.28f : (p.isSkull ? 0.44f : 0.36f),
            p.isSkull,
            false,
        });
    }
}

void App::updateSkeletonDebris(f32 dt) {
    if (skeletonDebris_.empty() || !world_) {
        return;
    }
    const f32 stepDt = std::min(dt, 0.05f);

    for (std::size_t i = 0U; i < skeletonDebris_.size(); ) {
        SkeletonBoneDebris& d = skeletonDebris_[i];
        d.ageSec += stepDt;
        if (d.ageSec >= d.maxAgeSec || d.pos.y < -64.0f) {
            skeletonDebris_[i] = skeletonDebris_.back();
            skeletonDebris_.pop_back();
            continue;
        }

        const glm::mat3 R = glm::mat3_cast(d.rot);
        const f32 supportHalfY =
            std::abs(R[0].y) * d.localHalfExtents.x +
            std::abs(R[1].y) * d.localHalfExtents.y +
            std::abs(R[2].y) * d.localHalfExtents.z;

        // If resting, wake up cleanly if the player mines the block underneath the bones!
        if (d.resting) {
            const auto gY = sampleDebrisGroundY(d.pos.x, d.pos.y, d.pos.z);
            if (!gY.has_value() || (d.pos.y - supportHalfY) > (*gY + 0.04f)) {
                d.resting = false;
            } else {
                ++i;
                continue;
            }
        }

        // Gravity
        d.vel.y = std::max(-26.0f, d.vel.y - 22.0f * stepDt);

        // Horizontal movement with voxel wall ricochet so bones bounce off cliffs, stairs & walls!
        const f32 horizRadius = std::clamp(
            0.5f * std::max(d.localHalfExtents.x, d.localHalfExtents.z),
            0.04f,
            0.18f);
        auto hitSideWall = [&](f32 x, f32 y, f32 z) noexcept -> bool {
            const i32 bx = static_cast<i32>(std::floor(x));
            const i32 by = static_cast<i32>(std::floor(y));
            const i32 bz = static_cast<i32>(std::floor(z));
            auto hitAt = [&](i32 cy) noexcept -> bool {
                const BlockId b = world_->getBlock(bx, cy, bz);
                if (!isSolidBlock(b)) return false;
                const BlockLocalBounds bb = blockLocalBounds(b);
                const f32 bMinY = static_cast<f32>(cy) + bb.minY;
                const f32 bMaxY = static_cast<f32>(cy) + bb.maxY;
                return y > bMinY + 0.02f && y < bMaxY - 0.02f;
            };
            return hitAt(by) || (isHalfYShifted(world_->getBlock(bx, by + 1, bz)) && hitAt(by + 1));
        };

        const f32 nextX = d.pos.x + d.vel.x * stepDt;
        const f32 probeX = nextX + ((d.vel.x >= 0.0f) ? horizRadius : -horizRadius);
        if (hitSideWall(probeX, d.pos.y, d.pos.z)) {
            d.vel.x = -d.vel.x * 0.45f;
            d.angVel.z += d.vel.x * 4.0f;
        } else {
            d.pos.x = nextX;
        }

        const f32 nextZ = d.pos.z + d.vel.z * stepDt;
        const f32 probeZ = nextZ + ((d.vel.z >= 0.0f) ? horizRadius : -horizRadius);
        if (hitSideWall(d.pos.x, d.pos.y, probeZ)) {
            d.vel.z = -d.vel.z * 0.45f;
            d.angVel.x -= d.vel.z * 4.0f;
        } else {
            d.pos.z = nextZ;
        }

        // Integrate vertical motion & orientation quaternion
        d.pos.y += d.vel.y * stepDt;
        const f32 angSpeed = glm::length(d.angVel);
        if (angSpeed > 1e-4f) {
            const glm::quat dq = glm::angleAxis(angSpeed * stepDt, d.angVel / angSpeed);
            d.rot = glm::normalize(dq * d.rot);
        }

        // Recompute OBB bottom reach after rotation & resolve ground bounce / flat settling
        const glm::mat3 R2 = glm::mat3_cast(d.rot);
        const f32 bottomReach =
            std::abs(R2[0].y) * d.localHalfExtents.x +
            std::abs(R2[1].y) * d.localHalfExtents.y +
            std::abs(R2[2].y) * d.localHalfExtents.z;

        const auto groundOpt = sampleDebrisGroundY(d.pos.x, d.pos.y, d.pos.z);
        if (groundOpt.has_value() && (d.pos.y - bottomReach) <= *groundOpt) {
            d.pos.y = *groundOpt + bottomReach;

            if (d.vel.y < -1.15f) {
                // Crisp bone clatter bounce!
                d.vel.y = -d.vel.y * d.restitution;
                d.vel.x *= 0.72f;
                d.vel.z *= 0.72f;
                d.angVel *= 0.76f;
                d.angVel.x += d.vel.z * 2.2f;
                d.angVel.z -= d.vel.x * 2.2f;
            } else {
                d.vel.y = 0.0f;
                const f32 groundFric = std::exp(-9.5f * stepDt);
                d.vel.x *= groundFric;
                d.vel.z *= groundFric;

                // Flat-settling torque: tip elongated bones & sword onto their broadest face
                // so they lie flat across the ground/slab instead of balancing on their tips!
                const glm::vec3 he = d.localHalfExtents;
                const f32 minHe = std::min({he.x, he.y, he.z});
                const f32 maxHe = std::max({he.x, he.y, he.z});
                glm::vec3 flatAxisWorld{0.0f, 1.0f, 0.0f};
                if (maxHe > minHe * 1.25f) {
                    if (he.x <= he.y && he.x <= he.z) {
                        flatAxisWorld = R2[0];
                    } else if (he.y <= he.x && he.y <= he.z) {
                        flatAxisWorld = R2[1];
                    } else {
                        flatAxisWorld = R2[2];
                    }
                } else {
                    const f32 ax = std::abs(R2[0].y);
                    const f32 ay = std::abs(R2[1].y);
                    const f32 az = std::abs(R2[2].y);
                    flatAxisWorld = (ay >= ax && ay >= az) ? R2[1] : ((ax >= az) ? R2[0] : R2[2]);
                }
                const f32 signY = (flatAxisWorld.y >= 0.0f) ? 1.0f : -1.0f;
                const glm::vec3 alignTorque = glm::cross(flatAxisWorld, glm::vec3{0.0f, signY, 0.0f});
                d.angVel += alignTorque * (28.0f * stepDt);
                d.angVel *= std::exp(-8.5f * stepDt);

                const f32 linSpd = std::sqrt(d.vel.x * d.vel.x + d.vel.z * d.vel.z);
                if (linSpd < 0.06f && glm::length(d.angVel) < 0.22f && glm::length(alignTorque) < 0.09f) {
                    d.vel = glm::vec3{0.0f};
                    d.angVel = glm::vec3{0.0f};
                    d.resting = true;
                }
            }
        }
        ++i;
    }
}

void App::updateFloatingBodies(f32 dt) {
    if (dt <= 0.0f) {
        return;
    }
    std::vector<entt::entity> expired;
    auto view = registry_.view<FloatingBody>();
    for (const auto [e, fb] : view.each()) {
        fb.ageSec += dt;
        if (fb.ageSec > 90.0f) {
            expired.push_back(e);
            continue;
        }
        const WaterForceSample ws = world_->sampleWaterForce(fb.position.x, fb.position.z);
        const f32 bedY = (ws.bankBlend > 0.01f)
            ? ws.carvedBedY
            : static_cast<f32>(world_->sampleSurfaceHeight(
                  static_cast<i32>(std::floor(fb.position.x)),
                  static_cast<i32>(std::floor(fb.position.z))) + 1);

        // Gravity
        fb.velocity.y -= 18.0f * dt;

        // Buoyancy + quadratic hydrodynamic current force when submerged in a river/waterfall/ocean!
        if (ws.hasWater && fb.position.y - fb.radius < ws.waterSurfaceY) {
            const f32 subDepth = std::clamp((ws.waterSurfaceY - (fb.position.y - fb.radius)) / (fb.radius * 2.0f), 0.0f, 1.5f);
            fb.velocity.y += (32.0f * subDepth - fb.velocity.y * 4.5f) * dt;

            const glm::vec3 relVel = ws.flowVelocity - fb.velocity;
            const f32 relSpeed = glm::length(relVel);
            // Hydrodynamic drag pulls the log smoothly up to current speed & pushes it over waterfalls!
            const f32 dragAccel = std::min(14.0f, 2.2f + relSpeed * 0.85f) * subDepth;
            fb.velocity.x += relVel.x * dragAccel * dt;
            fb.velocity.z += relVel.z * dragAccel * dt;
            if (ws.isWaterfall) {
                fb.velocity.y += (ws.flowVelocity.y - fb.velocity.y) * 2.0f * dt;
            }
            // Gently align log yaw with flow swirl
            fb.yawVel += (std::sin(fb.ageSec * 2.3f) * 0.6f - fb.yawVel * 1.5f) * dt;
        } else {
            fb.velocity.x *= std::exp(-1.2f * dt);
            fb.velocity.z *= std::exp(-1.2f * dt);
        }

        fb.position += fb.velocity * dt;
        fb.yawRad += fb.yawVel * dt;

        // Keep above solid riverbed/ground
        const f32 minPosY = bedY + fb.radius;
        if (fb.position.y < minPosY) {
            fb.position.y = minPosY;
            if (fb.velocity.y < 0.0f) {
                fb.velocity.y = 0.0f;
            }
            if (!ws.hasWater) {
                fb.velocity.x *= std::exp(-6.0f * dt);
                fb.velocity.z *= std::exp(-6.0f * dt);
                fb.yawVel *= std::exp(-6.0f * dt);
            }
        }
    }
    for (const entt::entity e : expired) {
        registry_.destroy(e);
    }
}

void App::syncChunkMeshes(bool loadingBurst) {
    const auto& cam = registry_.get<Transform>(cameraEntity_);
    const glm::vec3 camFwd = cam.forward();
    std::vector<ChunkCoord> unloaded;
    world_->updateStreaming(cam.position, camFwd, unloaded);

    for (const ChunkCoord& coord : unloaded) {
        if (const auto it = chunkEntities_.find(coord); it != chunkEntities_.end()) {
            registry_.destroy(it->second);
            chunkEntities_.erase(it);
        }
    }

    auto completed = world_->drainCompletedMeshes(loadingBurst ? 192U : 96U);
    for (auto& item : completed) {
        if (item.mesh.empty()) {
            if (const auto it = chunkEntities_.find(item.coord); it != chunkEntities_.end()) {
                registry_.destroy(it->second);
                chunkEntities_.erase(it);
            }
            continue;
        }
        ChunkGpuMesh gpu = renderer_->uploadChunkMesh(item.mesh);
        if (const auto it = chunkEntities_.find(item.coord); it != chunkEntities_.end()) {
            registry_.replace<ChunkGpuMesh>(it->second, std::move(gpu));
        } else {
            const entt::entity e = registry_.create();
            registry_.emplace<ChunkTag>(e, ChunkTag{item.coord});
            registry_.emplace<ChunkGpuMesh>(e, std::move(gpu));
            chunkEntities_.emplace(item.coord, e);
        }
    }

    // High-Craft Distant LOD System (1.5 km .. 10.0 km live-configurable from ESC -> Options -> Graphics!)
    if (graphicsSettings_.lodEnabled && lodWorld_ && !isFlatLandWorld_ && !schematicMode_) {
        const f32 nearRadiusM = static_cast<f32>(world_->config().horizontalRadius) * static_cast<f32>(kChunkSize);
        const f32 lodHorizonM = graphicsSettings_.lodDistanceKm * 1000.0f;
        const LodBuildOptions lodOpts{graphicsSettings_.lodStyle, graphicsSettings_.lodTreeQuality};
        std::vector<LodTileKey> unloadedLod;
        lodWorld_->updateStreaming(cam.position, camFwd, nearRadiusM, lodHorizonM, lodOpts, unloadedLod);
        for (const LodTileKey& key : unloadedLod) {
            if (const auto it = lodEntities_.find(key); it != lodEntities_.end()) {
                if (registry_.valid(it->second)) {
                    registry_.destroy(it->second);
                }
                lodEntities_.erase(it);
            }
        }
        auto completedLod = lodWorld_->drainCompletedTiles(loadingBurst ? 64U : 16U);
        for (auto& item : completedLod) {
            if (item.mesh.empty()) {
                continue;
            }
            LodGpuMesh gpu = renderer_->uploadLodMesh(item.mesh);
            LodTileTag tag{item.key, item.mesh.boundsMin, item.mesh.boundsMax, std::move(item.mesh.trees)};
            if (const auto it = lodEntities_.find(item.key); it != lodEntities_.end()) {
                registry_.replace<LodTileTag>(it->second, std::move(tag));
                registry_.replace<LodGpuMesh>(it->second, std::move(gpu));
            } else {
                const entt::entity e = registry_.create();
                registry_.emplace<LodTileTag>(e, std::move(tag));
                registry_.emplace<LodGpuMesh>(e, std::move(gpu));
                lodEntities_.emplace(item.key, e);
            }
        }
    } else if (!lodEntities_.empty()) {
        for (const auto& [key, ent] : lodEntities_) {
            (void)key;
            if (registry_.valid(ent)) {
                registry_.destroy(ent);
            }
        }
        lodEntities_.clear();
    }

    // Unload trees, water, and grass for columns that moved out of streaming range
    const auto& activeCols = world_->cachedColumns();
    for (auto it = columnTrees_.begin(); it != columnTrees_.end();) {
        if (!activeCols.contains(it->first)) {
            for (const entt::entity te : it->second) {
                registry_.destroy(te);
            }
            it = columnTrees_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = columnWater_.begin(); it != columnWater_.end();) {
        if (!activeCols.contains(it->first)) {
            registry_.destroy(it->second);
            it = columnWater_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = columnGrass_.begin(); it != columnGrass_.end();) {
        if (!activeCols.contains(it->first)) {
            registry_.destroy(it->second);
            it = columnGrass_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = columnGroundProps_.begin(); it != columnGroundProps_.end();) {
        if (!activeCols.contains(it->first)) {
            registry_.destroy(it->second);
            it = columnGroundProps_.erase(it);
        } else {
            ++it;
        }
    }

    // Drain fast water meshes from async SurfaceColumns (high priority)
    auto completedWater = world_->drainCompletedWater(loadingBurst ? 96U : 48U);
    for (auto& cw : completedWater) {
        const ColumnCoord colCoord = cw.coord;
        if (!activeCols.contains(colCoord) || columnWater_.contains(colCoord)) {
            continue;
        }
        const entt::entity we = registry_.create();
        registry_.emplace<WaterColumnTag>(
            we,
            WaterColumnTag{colCoord, cw.waterMesh.boundsMin, cw.waterMesh.boundsMax});
        registry_.emplace<WaterGpuMesh>(we, renderer_->uploadWaterMesh(cw.waterMesh));
        columnWater_.emplace(colCoord, we);
    }

    // Drain background decoration bundles (Grass + 3D Space-Colonization Tree skeletons)
    auto completedDeco = world_->drainCompletedDecorations(loadingBurst ? 96U : 32U);
    for (auto& deco : completedDeco) {
        const ColumnCoord colCoord = deco.coord;
        if (!activeCols.contains(colCoord)) {
            continue;
        }
        if (!columnTrees_.contains(colCoord)) {
            std::vector<entt::entity> ents;
            ents.reserve(deco.trees.size());
            for (auto& td : deco.trees) {
                if (felledTreeKeys_.contains(td.key)) {
                    continue;
                }
                const entt::entity te = registry_.create();
                TreeEntity tree{};
                tree.key = td.key;
                tree.species = td.species;
                tree.column = td.column;
                tree.basePos = td.basePos;
                tree.boundsMin = td.boundsMin;
                tree.boundsMax = td.boundsMax;
                tree.barkColor = td.barkColor;
                tree.leafColor = td.leafColor;
                tree.foliageLayer = td.foliageLayer;
                tree.treeHeight = td.treeHeight;
                tree.treeRadius = td.treeRadius;
                tree.baseTrunkRadius = td.baseTrunkRadius;
                tree.trunkHeight = td.trunkHeight;
                tree.yawRad = td.yawRad;
                tree.branches = std::move(td.branches);
                tree.shadowBranches = std::move(td.shadowBranches);
                tree.foliage = std::move(td.foliage);
                registry_.emplace<TreeEntity>(te, std::move(tree));
                ents.push_back(te);

                // Safety unstick: if a newly streamed tree trunk overlaps the player at spawn, nudge clear!
                if (!playerFlyMode_) {
                    const f32 tdx = playerPos_.x - td.basePos.x;
                    const f32 tdz = playerPos_.z - td.basePos.z;
                    const f32 minClear = std::max(0.20f, td.baseTrunkRadius * 0.92f) + 0.34f;
                    const f32 dSq = tdx * tdx + tdz * tdz;
                    if (dSq < minClear * minClear &&
                        playerPos_.y + 1.78f > td.basePos.y - 0.1f &&
                        playerPos_.y < td.basePos.y + td.trunkHeight + 1.0f) {
                        const f32 dLen = std::sqrt(dSq);
                        const glm::vec2 pushDir = (dLen > 1e-3f) ? glm::vec2{tdx / dLen, tdz / dLen} : glm::vec2{1.0f, 0.0f};
                        playerPos_.x = td.basePos.x + pushDir.x * (minClear + 0.08f);
                        playerPos_.z = td.basePos.z + pushDir.y * (minClear + 0.08f);
                    }
                }
            }
            columnTrees_.emplace(colCoord, std::move(ents));
        }
        if (!columnGrass_.contains(colCoord)) {
            const entt::entity ge = registry_.create();
            registry_.emplace<ColumnGrassData>(
                ge,
                ColumnGrassData{
                    colCoord,
                    deco.grass.boundsMin,
                    deco.grass.boundsMax,
                    std::move(deco.grass.instances),
                    std::move(deco.grass.lilyPads),
                });
            columnGrass_.emplace(colCoord, ge);
        }
        if (!columnGroundProps_.contains(colCoord) && !deco.groundProps.props.empty()) {
            std::vector<GroundPropData> filtered;
            filtered.reserve(deco.groundProps.props.size());
            for (const GroundPropData& p : deco.groundProps.props) {
                if (!pickedGroundPropKeys_.contains(p.key) && !floraGrowth_.isUprooted(p.key)) {
                    filtered.push_back(p);
                }
            }
            if (!filtered.empty()) {
                floraGrowth_.applyToProps(filtered, seasonSystem_.evaluate(), weatherSystem_.state().wetness01);
                const entt::entity pe = registry_.create();
                registry_.emplace<ColumnGroundProps>(
                    pe,
                    ColumnGroundProps{
                        colCoord,
                        deco.groundProps.boundsMin,
                        deco.groundProps.boundsMax,
                        std::move(filtered),
                    });
                columnGroundProps_.emplace(colCoord, pe);
            }
        }
    }
}

void App::refreshLoadedFloraGrowth() {
    const SeasonFrameState sf = seasonSystem_.evaluate();
    const f32 wet = weatherSystem_.state().wetness01;
    for (const auto& [col, pe] : columnGroundProps_) {
        (void)col;
        if (!registry_.valid(pe) || !registry_.all_of<ColumnGroundProps>(pe)) {
            continue;
        }
        auto& gp = registry_.get<ColumnGroundProps>(pe);
        floraGrowth_.applyToProps(gp.props, sf, wet);
    }
}

std::string App::handleMcpCommand(const std::string& requestJson) {
    const auto cmdOpt = mcpjson::getString(requestJson, "cmd");
    if (!cmdOpt.has_value()) {
        return R"({"ok":false,"error":"Missing 'cmd' field"})";
    }
    const std::string& cmd = *cmdOpt;

    auto errJson = [](std::string_view msg) -> std::string {
        return std::string(R"({"ok":false,"error":)") + mcpjson::quote(msg) + "}";
    };

    auto gameStateName = [](GameState s) noexcept -> const char* {
        switch (s) {
            case GameState::MainMenu:           return "MainMenu";
            case GameState::CharacterSelect:    return "CharacterSelect";
            case GameState::CharacterCreator:   return "CharacterCreator";
            case GameState::SinglePlayerWorlds: return "SinglePlayerWorlds";
            case GameState::CreateWorld:        return "CreateWorld";
            case GameState::MultiPlayer:        return "MultiPlayer";
            case GameState::LoadingWorld:       return "LoadingWorld";
            case GameState::Playing:            return "Playing";
            case GameState::Paused:             return "Paused";
            case GameState::Options:            return "Options";
            case GameState::DeadRespawn:        return "DeadRespawn";
            case GameState::SurvivalInventory:  return "SurvivalInventory";
            case GameState::CreativeInventory:  return "CreativeInventory";
            case GameState::BuildMenu:          return "BuildMenu";
            case GameState::SaveSchematic:      return "SaveSchematic";
            case GameState::LoadSchematic:      return "LoadSchematic";
        }
        return "Unknown";
    };

    auto normalizeKey = [](std::string_view s) -> std::string {
        std::string out;
        out.reserve(s.size());
        for (const char ch : s) {
            if (std::isalnum(static_cast<unsigned char>(ch))) {
                out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
            }
        }
        return out;
    };

    auto parseBlockSpec = [&](std::string_view json) -> std::optional<BlockId> {
        BlockId base = BlockId::Air;
        bool found = false;
        if (const auto blockStr = mcpjson::getString(json, "block"); blockStr.has_value()) {
            const std::string want = normalizeKey(*blockStr);
            if (want == "AIR" || want == "0") {
                base = BlockId::Air;
                found = true;
            } else {
                for (u8 id = 1U; id <= kMaxBlockId; ++id) {
                    const BlockId b = static_cast<BlockId>(id);
                    if (normalizeKey(blockName(b)) == want) {
                        base = b;
                        found = true;
                        break;
                    }
                }
            }
        } else if (const auto blockNum = mcpjson::getInt(json, "block"); blockNum.has_value()) {
            if (*blockNum >= 0 && *blockNum <= static_cast<i32>(kMaxBlockId)) {
                base = static_cast<BlockId>(static_cast<u8>(*blockNum));
                found = true;
            }
        }
        if (!found) {
            return std::nullopt;
        }
        if (base == BlockId::Air) {
            return BlockId::Air;
        }
        if (const auto shapeStr = mcpjson::getString(json, "shape"); shapeStr.has_value()) {
            const std::string sh = normalizeKey(*shapeStr);
            if (sh == "BOTTOMSLAB" || sh == "SLAB" || sh == "BOTTOM") {
                return makeSlab(base);
            }
            if (sh == "TOPSLAB" || sh == "TOP") {
                return makeTopSlab(base);
            }
            if (sh == "WALL" || sh == "WALLX") {
                return makeWall(base, false);
            }
            if (sh == "WALLZ") {
                return makeWall(base, true);
            }
            if (sh == "VERTSLAB" || sh == "VERTSLABNORTH" || sh == "VERTSLABN") {
                return makeVertSlab(base, BlockShape::VertSlabNorth);
            }
            if (sh == "VERTSLABSOUTH" || sh == "VERTSLABS") {
                return makeVertSlab(base, BlockShape::VertSlabSouth);
            }
            if (sh == "VERTSLABWEST" || sh == "VERTSLABW") {
                return makeVertSlab(base, BlockShape::VertSlabWest);
            }
            if (sh == "VERTSLABEAST" || sh == "VERTSLABE") {
                return makeVertSlab(base, BlockShape::VertSlabEast);
            }
            if (sh == "STAIR" || sh == "STAIRNORTH" || sh == "STAIRN") {
                return makeStair(base, BlockShape::StairNorth);
            }
            if (sh == "STAIRSOUTH" || sh == "STAIRS") {
                return makeStair(base, BlockShape::StairSouth);
            }
            if (sh == "STAIRWEST" || sh == "STAIRW") {
                return makeStair(base, BlockShape::StairWest);
            }
            if (sh == "STAIREAST" || sh == "STAIRE") {
                return makeStair(base, BlockShape::StairEast);
            }
            if (sh == "STAIRTOPNORTH" || sh == "STAIRTOPN") {
                return makeStair(base, BlockShape::StairTopNorth);
            }
            if (sh == "STAIRTOPSOUTH" || sh == "STAIRTOPS") {
                return makeStair(base, BlockShape::StairTopSouth);
            }
            if (sh == "STAIRTOPWEST" || sh == "STAIRTOPW") {
                return makeStair(base, BlockShape::StairTopWest);
            }
            if (sh == "STAIRTOPEAST" || sh == "STAIRTOPE") {
                return makeStair(base, BlockShape::StairTopEast);
            }
            if (sh == "ROOF" || sh == "ROOFNORTH" || sh == "ROOFN") {
                return makeRoof(base, BlockShape::RoofNorth);
            }
            if (sh == "ROOFSOUTH" || sh == "ROOFS") {
                return makeRoof(base, BlockShape::RoofSouth);
            }
            if (sh == "ROOFWEST" || sh == "ROOFW") {
                return makeRoof(base, BlockShape::RoofWest);
            }
            if (sh == "ROOFEAST" || sh == "ROOFE") {
                return makeRoof(base, BlockShape::RoofEast);
            }
            if (sh == "PILLAR" || sh == "COLUMN") {
                return makePillar(base);
            }
        }
        return base;
    };

    if (cmd == "ping") {
        return R"({"ok":true,"result":{"pong":true,"engine":"voxel"}})";
    }

    if (cmd == "get_game_state") {
        const PerfStats& ps = perfMonitor_.stats();
        const SkyFrameState sky = skyCycle_.evaluate();
        std::ostringstream oss;
        oss << R"({"ok":true,"result":{)"
            << R"("state":)" << mcpjson::quote(gameStateName(gameState_))
            << R"(,"worldLoaded":)" << (world_ ? "true" : "false")
            << R"(,"schematicMode":)" << (schematicMode_ ? "true" : "false")
            << R"(,"loadedChunks":)" << chunkEntities_.size()
            << R"(,"timeOfDay01":)" << sky.timeOfDay01
            << R"(,"skyPaused":)" << (skyCycle_.isPaused() ? "true" : "false")
            << R"(,"perf":{"fps":)" << ps.fps
            << R"(,"frameMs":)" << ps.frameMs
            << R"(,"cpuPercent":)" << ps.cpuUsagePercent
            << R"(,"gpuPercent":)" << ps.gpuUsagePercent
            << R"(,"memoryMb":)" << ps.memoryMb
            << R"(,"vramUsedMb":)" << ps.vramUsedMb
            << R"(,"vramBudgetMb":)" << ps.vramBudgetMb << "}";
        if (world_) {
            const BiomeId b = world_->sampleBiomeAt(playerPos_.x, playerPos_.z);
            const WaterForceSample w = world_->sampleWaterForce(playerPos_.x, playerPos_.z);
            oss << R"(,"player":{"x":)" << playerPos_.x
                << R"(,"y":)" << playerPos_.y
                << R"(,"z":)" << playerPos_.z
                << R"(,"yawDeg":)" << playerLookYawDeg_
                << R"(,"pitchDeg":)" << playerLookPitchDeg_
                << R"(,"flyMode":)" << (playerFlyMode_ ? "true" : "false")
                << R"(,"onGround":)" << (playerOnGround_ ? "true" : "false")
                << R"(,"biome":)" << mcpjson::quote(biomeName(b))
                << R"(,"airTempC":)" << smoothedAirTempC_
                << R"(,"feelsLikeC":)" << smoothedFeelsLikeC_
                << R"(,"windSpeedMs":)" << smoothedWindSpeedMs_
                << R"(,"windShelter":)" << smoothedWindShelter_
                << R"(,"waterDepth":)" << (w.hasWater ? w.depth : 0.0f) << "}";
        }
        oss << "}}";
        return oss.str();
    }

    if (cmd == "start_world") {
        const std::string mode = normalizeKey(mcpjson::getString(requestJson, "mode").value_or("play"));
        if (mode == "FLATLAND" || mode == "FLAT") {
            beginWorldLoad(true, false);
        } else if (mode == "SCHEMATIC" || mode == "SCHEM") {
            beginWorldLoad(true, true);
        } else {
            beginWorldLoad(false, false);
        }
        return std::string(R"({"ok":true,"result":{"loading":true,"mode":)") + mcpjson::quote(mode) + "}}";
    }

    if (cmd == "show_toast") {
        const auto msg = mcpjson::getString(requestJson, "message");
        if (!msg.has_value() || msg->empty()) {
            return errJson("Missing 'message'");
        }
        const f32 dur = static_cast<f32>(mcpjson::getDouble(requestJson, "duration").value_or(3.2));
        showToast(*msg, std::clamp(dur, 0.5f, 15.0f));
        return R"({"ok":true,"result":{"shown":true}})";
    }

    if (cmd == "set_time") {
        if (const auto t01 = mcpjson::getDouble(requestJson, "time_of_day"); t01.has_value()) {
            skyCycle_.setTimeOfDay01(static_cast<f32>(*t01));
        }
        if (mcpjson::getBool(requestJson, "toggle_day_night").value_or(false)) {
            skyCycle_.toggleDayNight();
        }
        if (const auto paused = mcpjson::getBool(requestJson, "paused"); paused.has_value()) {
            skyCycle_.setPaused(*paused);
        }
        const SkyFrameState sky = skyCycle_.evaluate();
        std::ostringstream oss;
        oss << R"({"ok":true,"result":{"timeOfDay01":)" << sky.timeOfDay01
            << R"(,"paused":)" << (skyCycle_.isPaused() ? "true" : "false") << "}}";
        return oss.str();
    }

    if (!world_) {
        return errJson("No world is loaded yet. Start a world first (or call start_world).");
    }

    if (cmd == "teleport_player") {
        const auto x = mcpjson::getDouble(requestJson, "x");
        const auto y = mcpjson::getDouble(requestJson, "y");
        const auto z = mcpjson::getDouble(requestJson, "z");
        if (!x.has_value() || !y.has_value() || !z.has_value()) {
            return errJson("teleport_player requires x, y, z");
        }
        playerPos_ = glm::vec3{static_cast<f32>(*x), static_cast<f32>(*y), static_cast<f32>(*z)};
        playerVel_ = glm::vec3{0.0f};
        if (const auto yaw = mcpjson::getDouble(requestJson, "yaw"); yaw.has_value()) {
            playerLookYawDeg_ = static_cast<f32>(*yaw);
            playerBodyYawDeg_ = playerLookYawDeg_;
        }
        if (const auto pitch = mcpjson::getDouble(requestJson, "pitch"); pitch.has_value()) {
            playerLookPitchDeg_ = std::clamp(static_cast<f32>(*pitch), -89.0f, 89.0f);
        }
        if (const auto fly = mcpjson::getBool(requestJson, "fly_mode"); fly.has_value()) {
            playerFlyMode_ = *fly;
        }
        syncCameraToPlayer();
        std::ostringstream oss;
        oss << R"({"ok":true,"result":{"x":)" << playerPos_.x
            << R"(,"y":)" << playerPos_.y
            << R"(,"z":)" << playerPos_.z
            << R"(,"flyMode":)" << (playerFlyMode_ ? "true" : "false") << "}}";
        return oss.str();
    }

    if (cmd == "get_block") {
        const auto x = mcpjson::getInt(requestJson, "x");
        const auto y = mcpjson::getInt(requestJson, "y");
        const auto z = mcpjson::getInt(requestJson, "z");
        if (!x.has_value() || !y.has_value() || !z.has_value()) {
            return errJson("get_block requires integer x, y, z");
        }
        const BlockId raw = world_->getBlock(*x, *y, *z);
        const char* shape = "full";
        switch (blockShape(raw)) {
            case BlockShape::Full:          shape = "full"; break;
            case BlockShape::SlabBottom:    shape = "bottom_slab"; break;
            case BlockShape::SlabTop:       shape = "top_slab"; break;
            case BlockShape::WallX:         shape = "wall_x"; break;
            case BlockShape::WallZ:         shape = "wall_z"; break;
            case BlockShape::VertSlabNorth: shape = "vert_slab_north"; break;
            case BlockShape::VertSlabSouth: shape = "vert_slab_south"; break;
            case BlockShape::VertSlabWest:  shape = "vert_slab_west"; break;
            case BlockShape::VertSlabEast:  shape = "vert_slab_east"; break;
            case BlockShape::StairNorth:    shape = "stair_north"; break;
            case BlockShape::StairSouth:    shape = "stair_south"; break;
            case BlockShape::StairWest:     shape = "stair_west"; break;
            case BlockShape::StairEast:     shape = "stair_east"; break;
            case BlockShape::StairTopNorth: shape = "stair_top_north"; break;
            case BlockShape::StairTopSouth: shape = "stair_top_south"; break;
            case BlockShape::StairTopWest:  shape = "stair_top_west"; break;
            case BlockShape::StairTopEast:  shape = "stair_top_east"; break;
            case BlockShape::RoofNorth:     shape = "roof_north"; break;
            case BlockShape::RoofSouth:     shape = "roof_south"; break;
            case BlockShape::RoofWest:      shape = "roof_west"; break;
            case BlockShape::RoofEast:      shape = "roof_east"; break;
            case BlockShape::Pillar:        shape = "pillar"; break;
        }
        std::ostringstream oss;
        oss << R"({"ok":true,"result":{"x":)" << *x << R"(,"y":)" << *y << R"(,"z":)" << *z
            << R"(,"id":)" << static_cast<unsigned>(static_cast<u16>(baseBlock(raw)))
            << R"(,"name":)" << mcpjson::quote(blockName(raw))
            << R"(,"shape":)" << mcpjson::quote(shape) << "}}";
        return oss.str();
    }

    if (cmd == "set_block") {
        const auto x = mcpjson::getInt(requestJson, "x");
        const auto y = mcpjson::getInt(requestJson, "y");
        const auto z = mcpjson::getInt(requestJson, "z");
        const auto blk = parseBlockSpec(requestJson);
        if (!x.has_value() || !y.has_value() || !z.has_value() || !blk.has_value()) {
            return errJson("set_block requires x, y, z and valid block name or id");
        }
        std::vector<CompletedChunkMesh> immediate;
        const bool ok = world_->setBlock(*x, *y, *z, *blk, immediate);
        if (!ok) {
            return errJson("Target chunk is not loaded at that coordinate");
        }
        const glm::ivec3 wp{*x, *y, *z};
        soilSystem_.clearSoilAt(wp);
        if (isSolidBlock(*blk)) {
            clearPlantsInCell(wp, static_cast<f32>(*y) - 0.1f, static_cast<f32>(*y) + 1.1f);
        }
        if (isSolidBlock(*blk)) {
            dynamicWater_.onBlockPlaced(wp);
        } else {
            auto blockFn = [this](i32 bx, i32 by, i32 bz) noexcept { return world_->getBlock(bx, by, bz); };
            dynamicWater_.onBlockBroken(
                wp,
                blockFn,
                [this](f32 wx, f32 wz) { return world_->sampleWaterForce(wx, wz); });
        }
        applyImmediateChunkMeshes(immediate);
        std::ostringstream oss;
        oss << R"({"ok":true,"result":{"x":)" << *x << R"(,"y":)" << *y << R"(,"z":)" << *z
            << R"(,"block":)" << mcpjson::quote(blockName(*blk)) << "}}";
        return oss.str();
    }

    if (cmd == "fill_blocks") {
        const auto x1 = mcpjson::getInt(requestJson, "x1");
        const auto y1 = mcpjson::getInt(requestJson, "y1");
        const auto z1 = mcpjson::getInt(requestJson, "z1");
        const auto x2 = mcpjson::getInt(requestJson, "x2");
        const auto y2 = mcpjson::getInt(requestJson, "y2");
        const auto z2 = mcpjson::getInt(requestJson, "z2");
        const auto blk = parseBlockSpec(requestJson);
        if (!x1 || !y1 || !z1 || !x2 || !y2 || !z2 || !blk) {
            return errJson("fill_blocks requires x1,y1,z1,x2,y2,z2 and valid block");
        }
        const i32 minX = std::min(*x1, *x2);
        const i32 maxX = std::max(*x1, *x2);
        const i32 minY = std::min(*y1, *y2);
        const i32 maxY = std::max(*y1, *y2);
        const i32 minZ = std::min(*z1, *z2);
        const i32 maxZ = std::max(*z1, *z2);
        const i64 volume = static_cast<i64>(maxX - minX + 1) *
                           static_cast<i64>(maxY - minY + 1) *
                           static_cast<i64>(maxZ - minZ + 1);
        if (volume <= 0 || volume > 32768) {
            return errJson("fill_blocks volume must be between 1 and 32768 blocks");
        }
        const bool hollow = mcpjson::getBool(requestJson, "hollow").value_or(false);

        std::unordered_map<ChunkCoord, CompletedChunkMesh, ChunkCoordHash> latestMeshes;
        std::size_t modified = 0U;
        for (i32 y = minY; y <= maxY; ++y) {
            for (i32 z = minZ; z <= maxZ; ++z) {
                for (i32 x = minX; x <= maxX; ++x) {
                    if (hollow && x > minX && x < maxX && y > minY && y < maxY && z > minZ && z < maxZ) {
                        continue;
                    }
                    std::vector<CompletedChunkMesh> stepMeshes;
                    if (world_->setBlock(x, y, z, *blk, stepMeshes)) {
                        ++modified;
                        const glm::ivec3 wp{x, y, z};
                        soilSystem_.clearSoilAt(wp);
                        if (isSolidBlock(*blk)) {
                            clearPlantsInCell(wp, static_cast<f32>(y) - 0.1f, static_cast<f32>(y) + 1.1f);
                        }
                        for (auto& m : stepMeshes) {
                            latestMeshes[m.coord] = std::move(m);
                        }
                    }
                }
            }
        }
        std::vector<CompletedChunkMesh> batch;
        batch.reserve(latestMeshes.size());
        for (auto& [coord, mesh] : latestMeshes) {
            batch.push_back(std::move(mesh));
        }
        applyImmediateChunkMeshes(batch);

        std::ostringstream oss;
        oss << R"({"ok":true,"result":{"modified":)" << modified
            << R"(,"chunksRemeshed":)" << batch.size() << "}}";
        return oss.str();
    }

    if (cmd == "get_environment_at") {
        const auto x = mcpjson::getInt(requestJson, "x");
        const auto y = mcpjson::getInt(requestJson, "y");
        const auto z = mcpjson::getInt(requestJson, "z");
        if (!x || !y || !z) {
            return errJson("get_environment_at requires integer x, y, z");
        }
        const f32 fx = static_cast<f32>(*x) + 0.5f;
        const f32 fy = static_cast<f32>(*y) + 0.5f;
        const f32 fz = static_cast<f32>(*z) + 0.5f;
        const BiomeId biome = world_->sampleBiomeAt(fx, fz);
        const i32 surfY = world_->sampleSurfaceHeight(*x, *z);
        const WaterForceSample water = world_->sampleWaterForce(fx, fz);
        const BlockId blk = world_->getBlock(*x, *y, *z);
        auto heightFn = [this](f32 wx, f32 wz) noexcept -> f32 {
            return static_cast<f32>(world_->sampleSurfaceHeight(
                static_cast<i32>(std::floor(wx)), static_cast<i32>(std::floor(wz))));
        };
        auto solidFn = [this](i32 bx, i32 by, i32 bz) noexcept -> bool {
            return isSolidBlock(world_->getBlock(bx, by, bz));
        };
        const WindSample wind = windSystem_.sampleAt(glm::vec3{fx, fy, fz}, elapsedSec_, heightFn, solidFn);
        const SkyFrameState sky = skyCycle_.evaluate();
        const ThermoSample thermo = thermoSystem_.sampleAt(
            glm::vec3{fx, fy, fz}, biome, sky.timeOfDay01, sky.sunDir.y, static_cast<f32>(surfY), water.hasWater, wind.localSpeedMs);

        std::ostringstream oss;
        oss << R"({"ok":true,"result":{"x":)" << *x << R"(,"y":)" << *y << R"(,"z":)" << *z
            << R"(,"biome":)" << mcpjson::quote(biomeName(biome))
            << R"(,"surfaceY":)" << surfY
            << R"(,"block":)" << mcpjson::quote(blockName(blk))
            << R"(,"hasWater":)" << (water.hasWater ? "true" : "false")
            << R"(,"waterDepth":)" << water.depth
            << R"(,"waterSurfaceY":)" << water.waterSurfaceY
            << R"(,"airTempC":)" << thermo.airTempC
            << R"(,"feelsLikeC":)" << thermo.feelsLikeC
            << R"(,"windSpeedMs":)" << wind.localSpeedMs
            << R"(,"windShelter":)" << wind.shelterFactor;
        if (isSoilBlock(blk)) {
            const bool nearWater = water.hasWater || (*y <= config_.world.terrain.seaLevelY + 2);
            const SoilData soil = soilSystem_.getSoil(*x, *y, *z, blk, biome, nearWater);
            oss << R"(,"soil":{"nitrogen":)" << soil.nitrogen
                << R"(,"phosphorus":)" << soil.phosphorus
                << R"(,"potassium":)" << soil.potassium
                << R"(,"ph":)" << soil.ph
                << R"(,"fertility":)" << mcpjson::quote(soil.fertilityLabel)
                << R"(,"phLabel":)" << mcpjson::quote(soil.phLabel) << "}";
        }
        oss << "}}";
        return oss.str();
    }

    if (cmd == "spawn_campfire") {
        const auto x = mcpjson::getInt(requestJson, "x");
        const auto y = mcpjson::getInt(requestJson, "y");
        const auto z = mcpjson::getInt(requestJson, "z");
        if (!x || !y || !z) {
            return errJson("spawn_campfire requires integer x, y, z");
        }
        const bool lit = mcpjson::getBool(requestJson, "lit").value_or(true);
        const glm::ivec3 bp{*x, *y, *z};
        const glm::vec3 wp{static_cast<f32>(*x) + 0.5f, static_cast<f32>(*y), static_cast<f32>(*z) + 0.5f};
        campfires_.push_back(CampfireEntity{bp, wp, 0.0f, lit, 1.0f, 0.0f, 0.0f, 0.0f});
        if (lit) {
            thermoSystem_.addEmitter(HeatEmitter{bp, 185.0f, 3.0f});
        }
        clearPlantsInCell(bp, static_cast<f32>(*y) - 0.15f, static_cast<f32>(*y) + 1.0f);
        std::ostringstream oss;
        oss << R"({"ok":true,"result":{"x":)" << *x << R"(,"y":)" << *y << R"(,"z":)" << *z
            << R"(,"lit":)" << (lit ? "true" : "false") << "}}";
        return oss.str();
    }

    if (cmd == "save_schematic") {
        std::string safeName = mcpjson::getString(requestJson, "name").value_or("ai_build");
        for (char& c : safeName) {
            if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-') {
                c = '_';
            }
        }
        if (safeName.empty()) {
            safeName = "ai_build";
        }
        const i32 x1 = mcpjson::getInt(requestJson, "x1").value_or(0);
        const i32 y1 = mcpjson::getInt(requestJson, "y1").value_or(1);
        const i32 z1 = mcpjson::getInt(requestJson, "z1").value_or(0);
        const i32 x2 = mcpjson::getInt(requestJson, "x2").value_or(23);
        const i32 y2 = mcpjson::getInt(requestJson, "y2").value_or(24);
        const i32 z2 = mcpjson::getInt(requestJson, "z2").value_or(23);
        const glm::ivec3 minP{std::min(x1, x2), std::min(y1, y2), std::min(z1, z2)};
        const glm::ivec3 maxP{std::max(x1, x2), std::max(y1, y2), std::max(z1, z2)};
        const SchematicData data = captureSchematicRegion(
            minP,
            maxP,
            [this](i32 bx, i32 by, i32 bz) noexcept { return world_->getBlock(bx, by, bz); },
            safeName);
        if (data.empty()) {
            return errJson("Selected region contains no solid blocks");
        }
        const std::filesystem::path dstPath = std::filesystem::path("schematics") / (safeName + ".vschem");
        if (!saveSchematicFile(dstPath, data)) {
            return errJson("Failed to write .vschem file");
        }
        showToast("MCP SAVED SCHEMATIC: " + safeName);
        std::ostringstream oss;
        oss << R"({"ok":true,"result":{"name":)" << mcpjson::quote(safeName)
            << R"(,"path":)" << mcpjson::quote(dstPath.generic_string())
            << R"(,"sizeX":)" << data.sizeX << R"(,"sizeY":)" << data.sizeY << R"(,"sizeZ":)" << data.sizeZ
            << R"(,"voxels":)" << data.voxels.size() << "}}";
        return oss.str();
    }

    if (cmd == "paste_schematic") {
        auto nameOpt = mcpjson::getString(requestJson, "name");
        const auto ox = mcpjson::getInt(requestJson, "x");
        const auto oy = mcpjson::getInt(requestJson, "y");
        const auto oz = mcpjson::getInt(requestJson, "z");
        if (!nameOpt.has_value() || !ox || !oy || !oz) {
            return errJson("paste_schematic requires name, x, y, z");
        }
        std::string fname = *nameOpt;
        if (fname.size() < 7U || fname.substr(fname.size() - 7U) != ".vschem") {
            fname += ".vschem";
        }
        const std::filesystem::path srcPath = std::filesystem::path("schematics") / fname;
        const auto loaded = loadSchematicFile(srcPath);
        if (!loaded.has_value() || loaded->empty()) {
            return errJson("Schematic file not found or invalid");
        }
        std::unordered_map<ChunkCoord, CompletedChunkMesh, ChunkCoordHash> latestMeshes;
        std::size_t placed = 0U;
        for (const SchematicVoxel& v : loaded->voxels) {
            std::vector<CompletedChunkMesh> stepMeshes;
            const glm::ivec3 wp{*ox + v.x, *oy + v.y, *oz + v.z};
            if (world_->setBlock(wp.x, wp.y, wp.z, v.block, stepMeshes)) {
                ++placed;
                soilSystem_.clearSoilAt(wp);
                clearPlantsInCell(wp, static_cast<f32>(wp.y) - 0.1f, static_cast<f32>(wp.y) + 1.1f);
                for (auto& m : stepMeshes) {
                    latestMeshes[m.coord] = std::move(m);
                }
            }
        }
        std::vector<CompletedChunkMesh> batch;
        batch.reserve(latestMeshes.size());
        for (auto& [coord, mesh] : latestMeshes) {
            batch.push_back(std::move(mesh));
        }
        applyImmediateChunkMeshes(batch);
        showToast("MCP PASTED: " + loaded->name);
        std::ostringstream oss;
        oss << R"({"ok":true,"result":{"name":)" << mcpjson::quote(loaded->name)
            << R"(,"placed":)" << placed
            << R"(,"chunksRemeshed":)" << batch.size() << "}}";
        return oss.str();
    }

    if (cmd == "generate_structure") {
        const auto x1 = mcpjson::getInt(requestJson, "x1");
        const auto y1 = mcpjson::getInt(requestJson, "y1");
        const auto z1 = mcpjson::getInt(requestJson, "z1");
        const auto x2 = mcpjson::getInt(requestJson, "x2");
        const auto z2 = mcpjson::getInt(requestJson, "z2");
        if (!x1 || !y1 || !z1 || !x2 || !z2) {
            return errJson("generate_structure requires x1, y1, z1, x2, z2");
        }
        const std::string kindStr = normalizeKey(mcpjson::getString(requestJson, "kind").value_or("castle"));
        ZoneStroke st{};
        st.strokeId = nextStrokeId_++;
        st.seedOffset = static_cast<u64>(std::max(0, mcpjson::getInt(requestJson, "seed_offset").value_or(0)));
        if (kindStr == "FARMLAND" || kindStr == "FARM") {
            st.kind = StructureKind::Farmland;
        } else if (kindStr == "VILLAGE" || kindStr == "MEDIEVALVILLAGE") {
            st.kind = StructureKind::MedievalVillage;
        } else {
            st.kind = StructureKind::MedievalCastle;
        }
        st.startCorner = glm::ivec3{*x1, *y1, *z1};
        st.endCorner = glm::ivec3{*x2, *y1, *z2};
        const std::size_t changed = bakeStructureStroke(std::move(st));
        std::ostringstream oss;
        oss << R"({"ok":true,"result":{"kind":)" << mcpjson::quote(structureKindName(st.kind))
            << R"(,"modified":)" << changed
            << R"(,"undoStack":)" << structureHistory_.undoCount() << "}}";
        return oss.str();
    }

    if (cmd == "generate_castle_zone") {
        const auto x1 = mcpjson::getInt(requestJson, "x1");
        const auto y1 = mcpjson::getInt(requestJson, "y1");
        const auto z1 = mcpjson::getInt(requestJson, "z1");
        const auto x2 = mcpjson::getInt(requestJson, "x2");
        const auto z2 = mcpjson::getInt(requestJson, "z2");
        if (!x1 || !y1 || !z1 || !x2 || !z2) {
            return errJson("generate_castle_zone requires x1, y1, z1, x2, z2");
        }
        const bool roofs = mcpjson::getBool(requestJson, "add_roofs").value_or(false);
        const std::size_t changed = bakeCastleZone(glm::ivec3{*x1, *y1, *z1}, glm::ivec3{*x2, *y1, *z2}, roofs);
        std::ostringstream oss;
        oss << R"({"ok":true,"result":{"modified":)" << changed
            << R"(,"undoStack":)" << structureHistory_.undoCount() << "}}";
        return oss.str();
    }

    if (cmd == "undo_structure") {
        const std::size_t reverted = undoLastStructure();
        std::ostringstream oss;
        oss << R"({"ok":true,"result":{"reverted":)" << reverted
            << R"(,"undoStack":)" << structureHistory_.undoCount()
            << R"(,"redoStack":)" << structureHistory_.redoCount() << "}}";
        return oss.str();
    }

    if (cmd == "redo_structure") {
        const std::size_t applied = redoLastStructure();
        std::ostringstream oss;
        oss << R"({"ok":true,"result":{"applied":)" << applied
            << R"(,"undoStack":)" << structureHistory_.undoCount()
            << R"(,"redoStack":)" << structureHistory_.redoCount() << "}}";
        return oss.str();
    }

    return errJson("Unknown MCP command");
}

int App::run() {
    // Automated Wiki Screenshot Photographer (--capture-wiki-shots <dir>):
    // Locates scenic spots across ALL 18 biomes + Hero Vista + Skeleton Warrior and saves clean 1280x720 BMPs!
    if (!config_.captureWikiDir.empty() && world_ && renderer_) {
        namespace fs = std::filesystem;
        const fs::path outDir(config_.captureWikiDir);
        std::error_code ec;
        fs::create_directories(outDir, ec);

        struct WikiShotSpec {
            const char* slug;
            glm::vec3 camPos;
            f32 yawDeg;
            f32 pitchDeg;
            f32 timeOfDay01;
            SeasonId season;
            f32 seasonFrac;
            bool spawnSkeletons;
            bool found;
        };

        auto biomeSlug = [](BiomeId b) noexcept -> const char* {
            switch (b) {
                case BiomeId::Ocean:                  return "ocean";
                case BiomeId::DeepOcean:              return "deep-ocean";
                case BiomeId::Beach:                  return "beach";
                case BiomeId::RockyCoast:             return "rocky-coast";
                case BiomeId::Lake:                   return "lake";
                case BiomeId::Swamp:                  return "swamp";
                case BiomeId::Meadow:                 return "meadow";
                case BiomeId::FlowerValley:           return "flower-valley";
                case BiomeId::TemperateForest:        return "temperate-forest";
                case BiomeId::AutumnForest:           return "autumn-forest";
                case BiomeId::RedwoodForest:          return "redwood-forest";
                case BiomeId::Taiga:                  return "taiga";
                case BiomeId::HighlandMoor:           return "highland-moor";
                case BiomeId::AlpineTundra:           return "alpine-tundra";
                case BiomeId::SnowPeaks:              return "snow-peaks";
                case BiomeId::Savanna:                return "savanna";
                case BiomeId::Desert:                 return "desert";
                case BiomeId::Badlands:               return "badlands";
                case BiomeId::TropicalRainforest:     return "tropical-rainforest";
                case BiomeId::BambooForest:           return "bamboo-forest";
                case BiomeId::MangroveSwamp:          return "mangrove-swamp";
                case BiomeId::CoralReef:              return "coral-reef";
                case BiomeId::CherryBlossomGrove:     return "cherry-blossom-grove";
                case BiomeId::BirchForest:            return "birch-forest";
                case BiomeId::MediterraneanChaparral: return "mediterranean-hills";
                case BiomeId::SteppePrairie:          return "steppe-prairie";
                case BiomeId::PolarTundra:            return "polar-tundra";
                case BiomeId::GlacierIceSheet:        return "glacier-ice-sheet";
                case BiomeId::FrozenOcean:            return "frozen-ocean";
                case BiomeId::RedDesert:              return "red-desert";
                case BiomeId::SaltFlats:              return "salt-flats";
                case BiomeId::DesertOasis:            return "desert-oasis";
                case BiomeId::VolcanicWasteland:      return "volcanic-wasteland";
                case BiomeId::GeothermalSprings:      return "geothermal-springs";
                case BiomeId::KarstPeaks:             return "karst-peaks";
                case BiomeId::ChalkCliffs:            return "chalk-cliffs";
            }
            return "meadow";
        };

        std::array<WikiShotSpec, kBiomeCount> biomeShots{};
        for (std::size_t i = 0U; i < kBiomeCount; ++i) {
            const BiomeId b = static_cast<BiomeId>(i);
            biomeShots[i] = WikiShotSpec{biomeSlug(b), glm::vec3{0.0f}, -90.0f, -14.0f, 0.20f, SeasonId::Summer, 0.42f, false, false};
        }

        // Fast cache-friendly TILE-BY-TILE search across 3x3 continent tiles (49km x 49km, 9 tiles <= 16 LRU cache
        // -> ZERO cache thrashing!) locating scenic pure patches of ALL 36 biomes in seconds!
        std::size_t foundCount = 0U;
        auto tryRegisterBiomeSpot = [&](f32 wx, f32 wz, bool relaxed) -> void {
            const BiomeId b = world_->sampleBiomeAt(wx, wz);
            const std::size_t bi = static_cast<std::size_t>(b);
            if (bi >= kBiomeCount || biomeShots[bi].found) {
                return;
            }
            const bool isRibbonOrPocket =
                (b == BiomeId::Beach || b == BiomeId::RockyCoast || b == BiomeId::Lake ||
                 b == BiomeId::DesertOasis || b == BiomeId::ChalkCliffs || b == BiomeId::CoralReef ||
                 b == BiomeId::MangroveSwamp || b == BiomeId::SaltFlats || b == BiomeId::GeothermalSprings);
            int matches = 0;
            const f32 radCheck = isRibbonOrPocket ? 8.0f : 20.0f;
            for (int dz = -1; dz <= 1; ++dz) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if (world_->sampleBiomeAt(wx + static_cast<f32>(dx) * radCheck, wz + static_cast<f32>(dz) * radCheck) == b) {
                        ++matches;
                    }
                }
            }
            const int minMatch = relaxed
                ? (isRibbonOrPocket ? 2 : 3)
                : (isRibbonOrPocket ? 4 : 6);
            if (matches < minMatch) {
                return;
            }

            const i32 surfY = world_->sampleSurfaceHeight(static_cast<i32>(wx), static_cast<i32>(wz));
            const WaterForceSample ws = world_->sampleWaterForce(wx, wz);
            const f32 baseH = ws.hasWater ? std::max(static_cast<f32>(surfY), ws.waterSurfaceY) : static_cast<f32>(surfY);

            f32 bestYaw = -90.0f;
            f32 bestScore = -1e9f;
            for (int d = 0; d < 8; ++d) {
                const f32 yd = static_cast<f32>(d) * 45.0f;
                const f32 yr = glm::radians(yd);
                const f32 lx = wx + std::cos(yr) * 32.0f;
                const f32 lz = wz + std::sin(yr) * 32.0f;
                const f32 lh = static_cast<f32>(world_->sampleSurfaceHeight(static_cast<i32>(lx), static_cast<i32>(lz)));
                const BiomeId lb = world_->sampleBiomeAt(lx, lz);
                f32 sc = (lb == b ? 14.0f : 0.0f) - std::abs(lh - baseH) * 0.35f;
                if (lh < baseH + 10.0f) sc += 8.0f;
                if (b == BiomeId::Beach || b == BiomeId::RockyCoast || b == BiomeId::ChalkCliffs ||
                    b == BiomeId::MangroveSwamp || b == BiomeId::DesertOasis) {
                    const WaterForceSample lws = world_->sampleWaterForce(lx, lz);
                    if (lws.hasWater) sc += 20.0f;
                }
                if (sc > bestScore) {
                    bestScore = sc;
                    bestYaw = yd;
                }
            }

            f32 camLift = 9.0f;
            f32 pitch = -14.0f;
            f32 tod = 0.20f;
            SeasonId shotSeason = SeasonId::Summer;
            f32 shotSeasonFrac = 0.42f;
            if (b == BiomeId::Ocean || b == BiomeId::DeepOcean || b == BiomeId::Lake || b == BiomeId::FrozenOcean) {
                camLift = 7.5f; pitch = -17.0f; tod = 0.22f;
            } else if (b == BiomeId::CoralReef) {
                camLift = 6.0f; pitch = -28.0f; tod = 0.26f;
            } else if (b == BiomeId::Swamp || b == BiomeId::MangroveSwamp) {
                camLift = 6.5f; pitch = -14.0f; tod = 0.18f;
            } else if (b == BiomeId::FlowerValley || b == BiomeId::CherryBlossomGrove) {
                camLift = 14.0f; pitch = -16.0f; tod = 0.19f;
                shotSeason = SeasonId::Spring; shotSeasonFrac = 0.36f; // Peak pink Sakura bloom!
            } else if (b == BiomeId::AutumnForest) {
                camLift = 17.0f; pitch = -16.0f; tod = 0.17f;
                shotSeason = SeasonId::Autumn; shotSeasonFrac = 0.56f; // Peak crimson & gold!
            } else if (b == BiomeId::Savanna || b == BiomeId::MediterraneanChaparral || b == BiomeId::SteppePrairie) {
                camLift = 11.0f; pitch = -14.0f; tod = 0.17f;
            } else if (b == BiomeId::TemperateForest || b == BiomeId::BirchForest || b == BiomeId::BambooForest) {
                camLift = 15.5f; pitch = -16.0f; tod = 0.20f;
            } else if (b == BiomeId::TropicalRainforest) {
                camLift = 22.0f; pitch = -18.0f; tod = 0.22f;
            } else if (b == BiomeId::Taiga) {
                camLift = 19.0f; pitch = -16.0f; tod = 0.19f;
            } else if (b == BiomeId::RedwoodForest) {
                camLift = 27.0f; pitch = -18.0f; tod = 0.19f;
            } else if (b == BiomeId::SnowPeaks || b == BiomeId::AlpineTundra || b == BiomeId::GlacierIceSheet ||
                       b == BiomeId::PolarTundra || b == BiomeId::Badlands || b == BiomeId::KarstPeaks ||
                       b == BiomeId::VolcanicWasteland || b == BiomeId::GeothermalSprings || b == BiomeId::ChalkCliffs) {
                camLift = 13.0f; pitch = -16.0f; tod = 0.18f;
            } else if (b == BiomeId::Desert || b == BiomeId::RedDesert || b == BiomeId::SaltFlats || b == BiomeId::DesertOasis) {
                camLift = 8.5f; pitch = -14.0f; tod = 0.17f;
            }

            biomeShots[bi].camPos = glm::vec3{wx, baseH + camLift, wz};
            biomeShots[bi].yawDeg = bestYaw;
            biomeShots[bi].pitchDeg = pitch;
            biomeShots[bi].timeOfDay01 = tod;
            biomeShots[bi].season = shotSeason;
            biomeShots[bi].seasonFrac = shotSeasonFrac;
            biomeShots[bi].found = true;
            ++foundCount;
        };

        static constexpr std::array<std::pair<i32, i32>, 9> kWikiScanTiles{{
            {0, 0}, {1, 0}, {-1, 0}, {0, 1}, {0, -1},
            {1, 1}, {-1, 1}, {1, -1}, {-1, -1}
        }};
        constexpr f32 kHalfCore = 0.5f * ContinentWorld::kContinentCoreM;
        constexpr f32 kMargin = 1600.0f; // Stay strictly inside each tile interior (zero neighbor seam fetches!)
        for (const auto [tcx, tcz] : kWikiScanTiles) {
            if (foundCount >= kBiomeCount) break;
            const f32 cxW = static_cast<f32>(tcx) * ContinentWorld::kContinentCoreM;
            const f32 czW = static_cast<f32>(tcz) * ContinentWorld::kContinentCoreM;
            for (f32 oz = -kHalfCore + kMargin; oz <= kHalfCore - kMargin && foundCount < kBiomeCount; oz += 144.0f) {
                for (f32 ox = -kHalfCore + kMargin; ox <= kHalfCore - kMargin && foundCount < kBiomeCount; ox += 144.0f) {
                    tryRegisterBiomeSpot(cxW + ox + 0.5f, czW + oz + 0.5f, false);
                }
            }
            std::printf("[WikiShots] Scanned continent (%d,%d): %zu/%zu biomes located\n", tcx, tcz, foundCount, kBiomeCount);
            std::fflush(stdout);
        }
        // Fine pass (56m stride, relaxed patch size) on the already-cached 9 tiles if any narrow/pocket biome remains!
        if (foundCount < kBiomeCount) {
            for (const auto [tcx, tcz] : kWikiScanTiles) {
                if (foundCount >= kBiomeCount) break;
                const f32 cxW = static_cast<f32>(tcx) * ContinentWorld::kContinentCoreM;
                const f32 czW = static_cast<f32>(tcz) * ContinentWorld::kContinentCoreM;
                for (f32 oz = -kHalfCore + kMargin; oz <= kHalfCore - kMargin && foundCount < kBiomeCount; oz += 56.0f) {
                    for (f32 ox = -kHalfCore + kMargin; ox <= kHalfCore - kMargin && foundCount < kBiomeCount; ox += 56.0f) {
                        tryRegisterBiomeSpot(cxW + ox + 0.5f, czW + oz + 0.5f, true);
                    }
                }
                std::printf("[WikiShots] Fine pass (%d,%d): %zu/%zu biomes located\n", tcx, tcz, foundCount, kBiomeCount);
                std::fflush(stdout);
            }
        }

        std::vector<WikiShotSpec> allShots;
        allShots.reserve(kBiomeCount + 2U);
        const auto& heroRef = biomeShots[static_cast<std::size_t>(BiomeId::HighlandMoor)].found
            ? biomeShots[static_cast<std::size_t>(BiomeId::HighlandMoor)]
            : biomeShots[static_cast<std::size_t>(BiomeId::Meadow)];
        allShots.push_back(WikiShotSpec{
            "hero-world",
            heroRef.camPos + glm::vec3{0.0f, 10.0f, 0.0f},
            heroRef.yawDeg,
            -14.0f,
            0.15f,
            SeasonId::Summer,
            0.42f,
            false,
            true,
        });
        for (const WikiShotSpec& bs : biomeShots) {
            if (bs.found) {
                allShots.push_back(bs);
            } else {
                std::printf("Wiki shot warning: biome '%s' not found in search radius\n", bs.slug);
            }
        }
        const glm::vec3 skelSpot = biomeShots[static_cast<std::size_t>(BiomeId::Meadow)].found
            ? biomeShots[static_cast<std::size_t>(BiomeId::Meadow)].camPos
            : playerPos_;
        allShots.push_back(WikiShotSpec{
            "skeleton-warrior",
            skelSpot,
            biomeShots[static_cast<std::size_t>(BiomeId::Meadow)].found
                ? biomeShots[static_cast<std::size_t>(BiomeId::Meadow)].yawDeg
                : -90.0f,
            -8.0f,
            0.22f,
            SeasonId::Summer,
            0.42f,
            true,
            true,
        });

        hideHud_ = true;
        playerFlyMode_ = true;
        cameraMode_ = CameraMode::FirstPerson;
        skyCycle_.setPaused(true);

        int fbW = 1280;
        int fbH = 720;
        SDL_GetWindowSizeInPixels(window_.get(), &fbW, &fbH);
        std::vector<u8> flippedRgb(static_cast<std::size_t>(fbW) * static_cast<std::size_t>(fbH) * 3U);

        for (std::size_t si = 0U; si < allShots.size(); ++si) {
            const WikiShotSpec& spec = allShots[si];
            skeletons_.clear();
            skeletonDebris_.clear();
            damagePopups_.clear();

            playerLookYawDeg_ = spec.yawDeg;
            playerLookPitchDeg_ = spec.pitchDeg;
            playerPos_ = spec.camPos - glm::vec3{0.0f, 1.62f, 0.0f};
            skyCycle_.setTimeOfDay01(spec.timeOfDay01);
            seasonSystem_.setSeason(spec.season, spec.seasonFrac);
            weatherSystem_.setManualWeather(WeatherKind::Clear, true);
            syncCameraToPlayer();

            const f32 waitLimitSec = spec.spawnSkeletons ? 2.6f : 2.8f;
            f32 waited = 0.0f;
            bool skelSpawned = false;
            bool clearedCanopy = false;

            while (waited < waitLimitSec) {
                SDL_Event ev{};
                while (SDL_PollEvent(&ev)) {}
                constexpr f32 kStep = 1.0f / 30.0f;
                elapsedSec_ += kStep;
                waited += kStep;

                syncChunkMeshes();

                // Guarantee camera NEVER sits inside a tree canopy or branch cluster!
                if (!spec.spawnSkeletons && !clearedCanopy && waited >= 1.4f) {
                    const glm::vec3 eyeNow = playerEyePos();
                    const i32 cColX = floorDiv(static_cast<i32>(std::floor(eyeNow.x)), kChunkSize);
                    const i32 cColZ = floorDiv(static_cast<i32>(std::floor(eyeNow.z)), kChunkSize);
                    f32 neededY = eyeNow.y;
                    for (i32 dz = -1; dz <= 1; ++dz) {
                        for (i32 dx = -1; dx <= 1; ++dx) {
                            const auto it = columnTrees_.find(ColumnCoord{cColX + dx, cColZ + dz});
                            if (it == columnTrees_.end()) continue;
                            for (const entt::entity te : it->second) {
                                if (!registry_.valid(te) || !registry_.all_of<TreeEntity>(te)) continue;
                                const auto& td = registry_.get<const TreeEntity>(te);
                                const f32 ddx = eyeNow.x - td.basePos.x;
                                const f32 ddz = eyeNow.z - td.basePos.z;
                                const f32 horizDist = std::sqrt(ddx * ddx + ddz * ddz);
                                if (horizDist < 7.5f && eyeNow.y >= td.boundsMin.y - 1.5f && eyeNow.y <= td.boundsMax.y + 2.0f) {
                                    neededY = std::max(neededY, td.boundsMax.y + 3.2f);
                                }
                            }
                        }
                    }
                    if (neededY > eyeNow.y + 0.1f) {
                        playerPos_.y += (neededY - eyeNow.y);
                        syncCameraToPlayer();
                    }
                    clearedCanopy = true;
                }

                if (spec.spawnSkeletons && !skelSpawned && waited >= 1.3f) {
                    const i32 gx = static_cast<i32>(std::floor(spec.camPos.x));
                    const i32 gz = static_cast<i32>(std::floor(spec.camPos.z));
                    f32 groundY = static_cast<f32>(world_->sampleSurfaceHeight(gx, gz)) + 1.0f;
                    for (i32 y = static_cast<i32>(groundY) + 5; y >= static_cast<i32>(groundY) - 10; --y) {
                        const BlockId b = world_->getBlock(gx, y, gz);
                        if (isSolidBlock(b)) {
                            groundY = static_cast<f32>(y) + blockLocalBounds(b).maxY;
                            break;
                        }
                    }
                    playerPos_ = glm::vec3{spec.camPos.x, groundY + 0.05f, spec.camPos.z};
                    playerLookYawDeg_ = spec.yawDeg;
                    playerLookPitchDeg_ = -7.0f;
                    syncCameraToPlayer();
                    spawnSkeletonInFrontOfPlayer(3.15f, -0.60f);
                    spawnSkeletonInFrontOfPlayer(3.70f,  0.75f);
                    if (!skeletons_.empty()) {
                        skeletons_[0].animTimeSec = 0.45f;
                        skeletons_[0].yawDeg = playerLookYawDeg_ + 168.0f;
                    }
                    if (skeletons_.size() > 1U) {
                        skeletons_[1].animTimeSec = 1.25f;
                        skeletons_[1].yawDeg = playerLookYawDeg_ + 195.0f;
                    }
                    // Clear tall grass right between camera & Skeleton Warriors so their full models shine clearly!
                    for (i32 cz = -4; cz <= 4; ++cz) {
                        for (i32 cx = -4; cx <= 4; ++cx) {
                            clearPlantsInCell(glm::ivec3{gx + cx, static_cast<i32>(groundY), gz + cz}, groundY - 2.0f, groundY + 4.0f);
                        }
                    }
                    skelSpawned = true;
                }

                const auto& renderCam = registry_.get<const Transform>(cameraEntity_);
                const SeasonFrameState seasonState = seasonSystem_.evaluate();
        SkyFrameState skyState = skyCycle_.evaluate(seasonState, weatherSystem_.state().shaderParams());
                skyState.cloudDriftXZ = cloudDriftXZ_;
                const WindSample hudWind = windSystem_.sampleAt(renderCam.position, elapsedSec_, nullptr, nullptr);
                const WaterForceSample hudWater = world_->sampleWaterForce(renderCam.position.x, renderCam.position.z);
                const BiomeId hudBiome = world_->sampleBiomeAt(renderCam.position.x, renderCam.position.z);
                ThermoSample hudThermo{};
                PlayerRenderState playerRender{};
                playerRender.visible = false;
                MenuUiState overlayUi{};
                overlayUi.hideHud = true;
                std::optional<BlockHit> noTarget;
                std::optional<SoilData> noSoil;
                skeletonRenderList_.clear();
                for (const SkeletonNpc& sk : skeletons_) {
                    SkeletonRenderInstance sri{};
                    sri.worldPos = sk.pos;
                    sri.yawRad = -glm::radians(sk.yawDeg) - 1.5707963f;
                    sri.hp = sk.hp;
                    sri.maxHp = sk.maxHp;
                    sri.hpFrac = 1.0f;
                    sri.animTimeSec = sk.animTimeSec;
                    skeletonRenderList_.push_back(sri);
                }

                const ChunkCoord camChunk = worldToChunkCoord(renderCam.position.x, renderCam.position.y, renderCam.position.z);
                const ColumnCoord maskOrigin{camChunk.x - 32, camChunk.z - 32};
                constexpr f32 kHorizonFogEnd = 680.0f;
                (void)renderer_->renderFrame(
                    registry_, cameraEntity_, fbW, fbH, maskOrigin, kHorizonFogEnd, elapsedSec_, skyState,
                    perfMonitor_.stats(), hudWater, hudWind, hudThermo, hotbar_, hudBiome, noTarget, noSoil,
                    debugLines_, thermalCubes_, campfireRenderList_, logRenderList_, playerRender,
                    fractureRenderVerts_, ghostRenderList_, overlayUi, carvedBlockVerts_,
                    skeletonRenderList_, skeletonDebrisRenderList_, damagePopupRenderList_, placedTorchRenderList_);
                if (waited >= waitLimitSec) {
                    (void)renderer_->captureFramebufferRgb(fbW, fbH, flippedRgb);
                }
                renderer_->presentFrame();
                SDL_Delay(6);
            }

            const fs::path bmpPath = outDir / (std::string(spec.slug) + ".bmp");
            std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> surf(
                SDL_CreateSurfaceFrom(fbW, fbH, SDL_PIXELFORMAT_RGB24, flippedRgb.data(), fbW * 3),
                &SDL_DestroySurface);
            if (surf && SDL_SaveBMP(surf.get(), bmpPath.string().c_str())) {
                std::printf("[%zu/%zu] Captured %s -> %s (x=%.0f, y=%.0f, z=%.0f)\n",
                            si + 1U, allShots.size(), spec.slug, bmpPath.string().c_str(),
                            spec.camPos.x, spec.camPos.y, spec.camPos.z);
                std::fflush(stdout);
            } else {
                std::fprintf(stderr, "Failed to save %s: %s\n", bmpPath.string().c_str(), SDL_GetError());
            }
        }
        std::string gpuErr;
        if (!renderer_->checkGpuErrors(gpuErr)) {
            std::fprintf(stderr, "Wiki capture GPU error: %s\n", gpuErr.c_str());
            return 1;
        }
        std::printf("Wiki capture completed (%zu shots, GL_NO_ERROR)\n", allShots.size());
        return 0;
    }

    // Automated 4-Season Identical-Camera Comparison Capture (--capture-seasons <dir>):
    // Finds a scenic Flower Valley grove with Sakura + Birch + Oak trees and captures Spring/Summer/Autumn/Winter!
    if (!config_.captureSeasonsDir.empty() && world_ && renderer_) {
        namespace fs = std::filesystem;
        const fs::path outDir(config_.captureSeasonsDir);
        std::error_code ec;
        fs::create_directories(outDir, ec);

        // Scan for a sunlit FlowerValley spot so Sakura + Birch + Oak + Meadow are all in frame
        glm::vec3 groveCenter = worldSpawnPos_;
        for (i32 r = 0; r <= 4800; r += 96) {
            bool found = false;
            for (i32 a = 0; a < 24 && !found; ++a) {
                const f32 ang = static_cast<f32>(a) * (6.2831853f / 24.0f);
                const f32 wx = std::cos(ang) * static_cast<f32>(r);
                const f32 wz = std::sin(ang) * static_cast<f32>(r);
                if (world_->sampleBiomeAt(wx, wz) == BiomeId::FlowerValley) {
                    const WaterForceSample wf = world_->sampleWaterForce(wx, wz);
                    if (!wf.hasWater) {
                        const i32 sy = world_->sampleSurfaceHeight(static_cast<i32>(wx), static_cast<i32>(wz));
                        groveCenter = glm::vec3{wx, static_cast<f32>(sy), wz};
                        found = true;
                    }
                }
            }
            if (found) break;
        }

        // Stream chunks & trees around groveCenter first, then aim camera directly at a real Sakura cluster!
        playerPos_ = groveCenter + glm::vec3{0.0f, 18.0f, 0.0f};
        playerLookYawDeg_ = -45.0f;
        playerLookPitchDeg_ = -15.0f;
        syncCameraToPlayer();
        skyCycle_.setTimeOfDay01(0.27f);
        skyCycle_.setPaused(true);
        for (int warm = 0; warm < 95; ++warm) {
            SDL_Event ev{};
            while (SDL_PollEvent(&ev)) {}
            syncChunkMeshes();
            SDL_Delay(14);
        }

        // Find the nearest loaded Sakura tree so it sits heroically in frame!
        glm::vec3 sakuraTarget = groveCenter + glm::vec3{18.0f, 5.0f, 18.0f};
        f32 bestSakDistSq = 1e12f;
        for (const auto [ent, tc] : registry_.view<const TreeEntity>().each()) {
            (void)ent;
            if (tc.species == TreeSpecies::Sakura && !tc.foliage.empty()) {
                const glm::vec3 d = tc.basePos - groveCenter;
                const f32 d2 = d.x * d.x + d.z * d.z;
                if (d2 < bestSakDistSq) {
                    bestSakDistSq = d2;
                    sakuraTarget = tc.basePos + glm::vec3{0.0f, tc.treeHeight * 0.55f, 0.0f};
                }
            }
        }
        playerPos_ = sakuraTarget + glm::vec3{-22.0f, 7.5f, -18.0f};
        const glm::vec3 lookDir = glm::normalize(sakuraTarget - (playerPos_ + glm::vec3{0.0f, 1.62f, 0.0f}));
        playerLookYawDeg_ = glm::degrees(std::atan2(lookDir.z, lookDir.x));
        playerLookPitchDeg_ = glm::degrees(std::asin(std::clamp(lookDir.y, -0.95f, 0.95f)));
        syncCameraToPlayer();
        const auto& cam = registry_.get<const Transform>(cameraEntity_);

        int fbW = 1280, fbH = 720;
        SDL_GetWindowSizeInPixels(window_.get(), &fbW, &fbH);
        std::vector<u8> flippedRgb(static_cast<std::size_t>(fbW) * static_cast<std::size_t>(fbH) * 3U);

        struct SeasonShotSpec { const char* name; SeasonId id; f32 prog; };
        const std::array<SeasonShotSpec, 4> seasonShots{{
            {"spring", SeasonId::Spring, 0.38f},
            {"summer", SeasonId::Summer, 0.48f},
            {"autumn", SeasonId::Autumn, 0.58f},
            {"winter", SeasonId::Winter, 0.52f},
        }};

        for (const SeasonShotSpec& shot : seasonShots) {
            seasonSystem_.setSeason(shot.id, shot.prog);
            seasonalParticles_.clear();
            seasonalParticleAccum_ = 0.0f;
            const SeasonFrameState seasonState = seasonSystem_.evaluate();
            SkyFrameState skyState = skyCycle_.evaluate(seasonState);
            skyState.cloudDriftXZ = cloudDriftXZ_;
            const WindSample hudWind = windSystem_.sampleAt(cam.position, elapsedSec_, nullptr, nullptr);
            const WaterForceSample hudWater = world_->sampleWaterForce(cam.position.x, cam.position.z);
            const BiomeId hudBiome = world_->sampleBiomeAt(cam.position.x, cam.position.z);
            const ThermoSample hudThermo = thermoSystem_.sampleAt(
                cam.position, hudBiome, skyState.timeOfDay01, skyState.sunDir.y,
                static_cast<f32>(world_->sampleSurfaceHeight(static_cast<i32>(cam.position.x), static_cast<i32>(cam.position.z))),
                hudWater.hasWater, hudWind.localSpeedMs, seasonState.tempOffsetC);

            // Simulate ~3.0 seconds of fluttering Sakura petals / autumn leaves / winter snowflakes!
            for (int f = 0; f < 45; ++f) {
                elapsedSec_ += 0.066f;
                updateSeasonalParticles(0.066f, seasonState, hudWind, hudBiome);
            }
            thermalCubes_.clear();
            for (const SeasonalParticle& sp : seasonalParticles_) {
                const f32 life = std::clamp(sp.age / std::max(sp.maxAge, 1e-4f), 0.0f, 1.0f);
                const f32 a = ((sp.kind == SeasonalParticle::Kind::Snowflake) ? 0.86f : 0.95f) *
                              std::clamp(life * 8.0f, 0.0f, 1.0f) * std::clamp((1.0f - life) * 4.5f, 0.0f, 1.0f);
                thermalCubes_.push_back(ThermalCubeInstance{glm::vec4{sp.pos, sp.size}, glm::vec4{sp.color, a}});
            }

            PlayerRenderState playerRender{};
            playerRender.visible = false;
            MenuUiState overlayUi{};
            overlayUi.hideHud = false; // Keep monochrome top-right HUD visible to prove Season + Temp!
            std::optional<BlockHit> noTarget;
            std::optional<SoilData> noSoil;
            const ChunkCoord camChunk = worldToChunkCoord(cam.position.x, cam.position.y, cam.position.z);
            const ColumnCoord maskOrigin{camChunk.x - 32, camChunk.z - 32};

            for (int r = 0; r < 3; ++r) {
                (void)renderer_->renderFrame(
                    registry_, cameraEntity_, fbW, fbH, maskOrigin, 680.0f, elapsedSec_, skyState,
                    perfMonitor_.stats(), hudWater, hudWind, hudThermo, hotbar_, hudBiome, noTarget, noSoil,
                    debugLines_, thermalCubes_, campfireRenderList_, logRenderList_, playerRender,
                    fractureRenderVerts_, ghostRenderList_, overlayUi, carvedBlockVerts_,
                    skeletonRenderList_, skeletonDebrisRenderList_, damagePopupRenderList_, placedTorchRenderList_);
                if (r == 2) {
                    (void)renderer_->captureFramebufferRgb(fbW, fbH, flippedRgb);
                }
                renderer_->presentFrame();
            }
            const fs::path bmpPath = outDir / (std::string(shot.name) + ".bmp");
            std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> surf(
                SDL_CreateSurfaceFrom(fbW, fbH, SDL_PIXELFORMAT_RGB24, flippedRgb.data(), fbW * 3),
                &SDL_DestroySurface);
            if (surf && SDL_SaveBMP(surf.get(), bmpPath.string().c_str())) {
                std::printf("Captured season %s -> %s (particles=%zu temp=%.1fC)\n",
                            shot.name, bmpPath.string().c_str(), seasonalParticles_.size(),
                            static_cast<double>(hudThermo.airTempC));
            }
        }
        std::string gpuErr;
        if (!renderer_->checkGpuErrors(gpuErr)) {
            std::fprintf(stderr, "Season capture GPU error: %s\n", gpuErr.c_str());
            return 1;
        }
        std::printf("4-Season capture completed (GL_NO_ERROR)\n");
        return 0;
    }

    // Automated World Map + Highland Moor Visual Verification (--capture-world-map <dir>):
    if (!config_.captureWorldMapDir.empty() && world_ && renderer_) {
        namespace fs = std::filesystem;
        const fs::path outDir(config_.captureWorldMapDir);
        std::error_code ec;
        fs::create_directories(outDir, ec);

        const TerrainGenerator gen = world_->terrainGenerator();
        auto saveMap = [&](const char* filename, i32 cells, i32 step) {
            const i32 originX = -(cells / 2) * step;
            const i32 originZ = -(cells / 2) * step;
            std::vector<LodSample> samples;
            gen.sampleLodGrid(originX, originZ, step, cells, samples);
            std::vector<u8> rgb(static_cast<std::size_t>(cells) * static_cast<std::size_t>(cells) * 3U, 0U);
            const glm::vec3 kLight = glm::normalize(glm::vec3{-1.0f, 1.6f, -1.0f});
            const f32 bpc = static_cast<f32>(step);
            for (i32 gz = 0; gz < cells; ++gz) {
                for (i32 gx = 0; gx < cells; ++gx) {
                    const std::size_t i = static_cast<std::size_t>(gz) * static_cast<std::size_t>(cells) + static_cast<std::size_t>(gx);
                    const LodSample& s = samples[i];
                    glm::vec3 c{};
                    if (s.isWater != 0U) {
                        if (s.waterPoolType == WaterPoolType::SulfideAcid) {
                            c = glm::vec3{0.66f, 0.78f, 0.16f};
                        } else {
                            const f32 d = std::clamp(s.waterDepth / 18.0f, 0.0f, 1.0f);
                            c = glm::mix(glm::vec3{0.30f, 0.52f, 0.66f}, glm::vec3{0.08f, 0.20f, 0.40f}, d);
                            if (s.waterSurfaceY > 1.5f) {
                                c = glm::mix(c, glm::vec3{0.24f, 0.50f, 0.58f}, 0.35f);
                            }
                        }
                    } else {
                        const i32 gxl = std::max(0, gx - 1);
                        const i32 gxr = std::min(cells - 1, gx + 1);
                        const i32 gzu = std::max(0, gz - 1);
                        const i32 gzd = std::min(cells - 1, gz + 1);
                        auto h = [&](i32 x, i32 z) {
                            return static_cast<f32>(samples[static_cast<std::size_t>(z) * static_cast<std::size_t>(cells) + static_cast<std::size_t>(x)].surfaceY);
                        };
                        const f32 dx = (h(gxr, gz) - h(gxl, gz)) / (2.0f * bpc);
                        const f32 dz = (h(gx, gzd) - h(gx, gzu)) / (2.0f * bpc);
                        const glm::vec3 n = glm::normalize(glm::vec3{-dx, 1.0f, -dz});
                        const f32 shade = std::clamp(0.55f + 0.60f * glm::dot(n, kLight), 0.45f, 1.20f);
                        c = s.topColor * (1.0f - 0.22f * std::clamp(s.forestDensity, 0.0f, 1.0f)) * shade;
                        const i32 band = static_cast<i32>(std::floor(static_cast<f32>(s.surfaceY) / 16.0f));
                        const i32 bandR = static_cast<i32>(std::floor(h(gxr, gz) / 16.0f));
                        const i32 bandD = static_cast<i32>(std::floor(h(gx, gzd) / 16.0f));
                        if (band != bandR || band != bandD) {
                            c *= 0.86f;
                        }
                    }
                    c = glm::clamp(c, glm::vec3{0.0f}, glm::vec3{1.0f});
                    rgb[i * 3U + 0U] = static_cast<u8>(std::lround(c.r * 255.0f));
                    rgb[i * 3U + 1U] = static_cast<u8>(std::lround(c.g * 255.0f));
                    rgb[i * 3U + 2U] = static_cast<u8>(std::lround(c.b * 255.0f));
                }
            }
            const fs::path bmpPath = outDir / filename;
            std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> surf(
                SDL_CreateSurfaceFrom(cells, cells, SDL_PIXELFORMAT_RGB24, rgb.data(), cells * 3),
                &SDL_DestroySurface);
            if (surf && SDL_SaveBMP(surf.get(), bmpPath.string().c_str())) {
                std::printf("Captured world map %s (%dx%d, %.1f km span)\n",
                            bmpPath.string().c_str(), cells, cells,
                            static_cast<double>(cells * step) / 1000.0);
            }
        };

        saveMap("world_map_49km.bmp", 384, 128);
        saveMap("world_map_16km.bmp", 384, 42);

        // Also locate a HighlandMoor highland ridge & capture a clean 3D aerial view (proving ZERO wormy walls!)
        glm::vec3 moorPos = worldSpawnPos_;
        bool foundMoor = false;
        for (i32 r = 200; r <= 9600 && !foundMoor; r += 160) {
            for (i32 a = 0; a < 24 && !foundMoor; ++a) {
                const f32 ang = static_cast<f32>(a) * (6.2831853f / 24.0f);
                const f32 wx = std::cos(ang) * static_cast<f32>(r);
                const f32 wz = std::sin(ang) * static_cast<f32>(r);
                if (world_->sampleBiomeAt(wx, wz) == BiomeId::HighlandMoor) {
                    const WaterForceSample wf = world_->sampleWaterForce(wx, wz);
                    if (!wf.hasWater) {
                        const f32 sy = static_cast<f32>(world_->sampleSurfaceHeight(static_cast<i32>(wx), static_cast<i32>(wz)));
                        moorPos = glm::vec3{wx, sy + 24.0f, wz};
                        foundMoor = true;
                    }
                }
            }
        }
        hideHud_ = true;
        playerFlyMode_ = true;
        cameraMode_ = CameraMode::FirstPerson;
        skyCycle_.setPaused(true);
        skyCycle_.setTimeOfDay01(0.22f);
        playerPos_ = moorPos;
        playerLookYawDeg_ = -45.0f;
        playerLookPitchDeg_ = -20.0f;
        syncCameraToPlayer();

        int fbW = 1280;
        int fbH = 720;
        SDL_GetWindowSizeInPixels(window_.get(), &fbW, &fbH);
        std::vector<u8> flippedRgb(static_cast<std::size_t>(fbW) * static_cast<std::size_t>(fbH) * 3U);
        for (int f = 0; f < 90; ++f) {
            SDL_Event ev{};
            while (SDL_PollEvent(&ev)) {}
            elapsedSec_ += 1.0f / 30.0f;
            syncChunkMeshes();
            const auto& cam = registry_.get<const Transform>(cameraEntity_);
            const SeasonFrameState seasonState = seasonSystem_.evaluate();
            SkyFrameState skyState = skyCycle_.evaluate(seasonState);
            skyState.cloudDriftXZ = cloudDriftXZ_;
            const BiomeId hudBiome = world_->sampleBiomeAt(cam.position.x, cam.position.z);
            const WaterForceSample hudWater = world_->sampleWaterForce(cam.position.x, cam.position.z);
            const WindSample hudWind = windSystem_.sampleAt(cam.position, elapsedSec_, nullptr, nullptr);
            const ThermoSample hudThermo = thermoSystem_.sampleAt(
                cam.position, hudBiome, skyState.timeOfDay01, skyState.sunDir.y,
                static_cast<f32>(world_->sampleSurfaceHeight(static_cast<i32>(cam.position.x), static_cast<i32>(cam.position.z))),
                hudWater.hasWater, hudWind.localSpeedMs, seasonState.tempOffsetC);
            PlayerRenderState playerRender{};
            playerRender.visible = false;
            MenuUiState overlayUi{};
            overlayUi.hideHud = false;
            std::optional<BlockHit> noTarget;
            std::optional<SoilData> noSoil;
            const ChunkCoord camChunk = worldToChunkCoord(cam.position.x, cam.position.y, cam.position.z);
            const ColumnCoord maskOrigin{camChunk.x - 32, camChunk.z - 32};
            (void)renderer_->renderFrame(
                registry_, cameraEntity_, fbW, fbH, maskOrigin, 680.0f, elapsedSec_, skyState,
                perfMonitor_.stats(), hudWater, hudWind, hudThermo, hotbar_, hudBiome, noTarget, noSoil,
                debugLines_, thermalCubes_, campfireRenderList_, logRenderList_, playerRender,
                fractureRenderVerts_, ghostRenderList_, overlayUi, carvedBlockVerts_,
                skeletonRenderList_, skeletonDebrisRenderList_, damagePopupRenderList_, placedTorchRenderList_);
            if (f == 89) {
                (void)renderer_->captureFramebufferRgb(fbW, fbH, flippedRgb);
            }
            renderer_->presentFrame();
        }
        const fs::path moorBmp = outDir / "highland_moor_3d.bmp";
        std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> surf(
            SDL_CreateSurfaceFrom(fbW, fbH, SDL_PIXELFORMAT_RGB24, flippedRgb.data(), fbW * 3),
            &SDL_DestroySurface);
        if (surf && SDL_SaveBMP(surf.get(), moorBmp.string().c_str())) {
            std::printf("Captured HighlandMoor 3D -> %s (found=%d x=%.0f y=%.0f z=%.0f)\n",
                        moorBmp.string().c_str(), static_cast<int>(foundMoor),
                        moorPos.x, moorPos.y, moorPos.z);
        }

        // Also capture a 6.0 km Smooth Sculpted Distant LOD panoramic vista + live ESC Options UI overlay!
        graphicsSettings_ = makeGraphicsPreset(GraphicsPreset::High);
        applyGraphicsSettings(false);
        const ScenicSpawn vista = world_->findScenicSpawn();
        playerPos_ = vista.cameraPos + glm::vec3{0.0f, 44.0f, 0.0f};
        playerLookYawDeg_ = vista.yawDeg;
        playerLookPitchDeg_ = -11.0f;
        syncCameraToPlayer();

        auto renderAndSnap = [&](const char* fname, MenuScreenMode mode, int frames) {
            for (int f = 0; f < frames; ++f) {
                SDL_Event ev{};
                while (SDL_PollEvent(&ev)) {}
                elapsedSec_ += 1.0f / 30.0f;
                syncChunkMeshes();
                const auto& cam = registry_.get<const Transform>(cameraEntity_);
                const SeasonFrameState seasonState = seasonSystem_.evaluate();
                SkyFrameState skyState = skyCycle_.evaluate(seasonState);
                skyState.cloudDriftXZ = cloudDriftXZ_;
                const BiomeId hudBiome = world_->sampleBiomeAt(cam.position.x, cam.position.z);
                const WaterForceSample hudWater = world_->sampleWaterForce(cam.position.x, cam.position.z);
                const WindSample hudWind = windSystem_.sampleAt(cam.position, elapsedSec_, nullptr, nullptr);
                const ThermoSample hudThermo = thermoSystem_.sampleAt(
                    cam.position, hudBiome, skyState.timeOfDay01, skyState.sunDir.y,
                    static_cast<f32>(world_->sampleSurfaceHeight(static_cast<i32>(cam.position.x), static_cast<i32>(cam.position.z))),
                    hudWater.hasWater, hudWind.localSpeedMs, seasonState.tempOffsetC);
                PlayerRenderState playerRender{};
                playerRender.visible = false;
                MenuUiState overlayUi{};
                overlayUi.hideHud = false;
                overlayUi.mode = mode;
                overlayUi.graphicsSettings = graphicsSettings_;
                overlayUi.mouseX = -1.0f;
                overlayUi.mouseY = -1.0f;
                std::optional<BlockHit> noTarget;
                std::optional<SoilData> noSoil;
                const ChunkCoord camChunk = worldToChunkCoord(cam.position.x, cam.position.y, cam.position.z);
                const ColumnCoord maskOrigin{camChunk.x - 32, camChunk.z - 32};
                const f32 vistaFogEnd = graphicsSettings_.lodDistanceKm * 1000.0f * 0.96f;
                (void)renderer_->renderFrame(
                    registry_, cameraEntity_, fbW, fbH, maskOrigin, vistaFogEnd, elapsedSec_, skyState,
                    perfMonitor_.stats(), hudWater, hudWind, hudThermo, hotbar_, hudBiome, noTarget, noSoil,
                    debugLines_, thermalCubes_, campfireRenderList_, logRenderList_, playerRender,
                    fractureRenderVerts_, ghostRenderList_, overlayUi, carvedBlockVerts_,
                    skeletonRenderList_, skeletonDebrisRenderList_, damagePopupRenderList_, placedTorchRenderList_);
                if (f + 1 == frames) {
                    (void)renderer_->captureFramebufferRgb(fbW, fbH, flippedRgb);
                }
                renderer_->presentFrame();
            }
            const fs::path outPath = outDir / fname;
            std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> sBmp(
                SDL_CreateSurfaceFrom(fbW, fbH, SDL_PIXELFORMAT_RGB24, flippedRgb.data(), fbW * 3),
                &SDL_DestroySurface);
            if (sBmp && SDL_SaveBMP(sBmp.get(), outPath.string().c_str())) {
                std::printf("Captured %s (lodTiles=%zu)\n", outPath.string().c_str(), lodEntities_.size());
            }
        };

        renderAndSnap("lod_vista_6km.bmp", MenuScreenMode::None, 160);
        renderAndSnap("options_menu_ui.bmp", MenuScreenMode::Options, 4);
        return 0;
    }

    // Automated 12-Species Fish 3D Portrait Photographer (--capture-fish-shots <dir>):
    // Renders every species' real Blockbench archetype + pixel-art texture in sunlit underwater studio lighting!
    if (!config_.captureFishDir.empty() && world_ && renderer_) {
        namespace fs = std::filesystem;
        const fs::path outDir(config_.captureFishDir);
        std::error_code ec;
        fs::create_directories(outDir, ec);

        constexpr std::array<const char*, kFishSpeciesCount> kFishSlugs{{
            "river-minnow", "swamp-bitterling", "yellow-perch", "rainbow-trout", "river-salmon", "mire-catfish",
            "silver-sardine", "coastal-damselfish", "sand-flounder", "coastal-seabass", "atlantic-cod", "bluefin-tuna",
            "clownfish", "royal-blue-tang", "yellow-butterflyfish", "red-snapper", "emerald-parrotfish",
            "pacific-mackerel", "great-barracuda", "mahi-mahi", "spotted-eagle-ray", "abyssal-lanternfish",
            "northern-pike", "golden-carp",
        }};

        hideHud_ = true;
        playerFlyMode_ = true;
        cameraMode_ = CameraMode::FirstPerson;
        skyCycle_.setPaused(true);
        skyCycle_.setTimeOfDay01(0.22f);

        // Place studio camera high over clean open sky/water horizon (zero terrain blocking the fish!)
        playerLookYawDeg_ = -90.0f;
        playerLookPitchDeg_ = -14.0f;
        playerPos_ = glm::vec3{0.0f, 36.0f, 0.0f};
        syncCameraToPlayer();

        int fbW = 1280;
        int fbH = 720;
        SDL_GetWindowSizeInPixels(window_.get(), &fbW, &fbH);
        std::vector<u8> flippedRgb(static_cast<std::size_t>(fbW) * static_cast<std::size_t>(fbH) * 3U);

        // Brief stream so distant ocean horizon loads cleanly
        for (int w = 0; w < 24; ++w) {
            SDL_Event ev{};
            while (SDL_PollEvent(&ev)) {}
            syncChunkMeshes();
            SDL_Delay(12);
        }

        const auto& renderCam = registry_.get<const Transform>(cameraEntity_);
        const glm::vec3 camFwd = renderCam.forward();
        const ChunkCoord camChunk = worldToChunkCoord(renderCam.position.x, renderCam.position.y, renderCam.position.z);
        const ColumnCoord maskOrigin{camChunk.x - 32, camChunk.z - 32};

        for (std::size_t si = 0U; si < kFishSpeciesCount; ++si) {
            const FishSpecies sp = static_cast<FishSpecies>(si);
            const FishSpeciesDef& def = fishSpeciesDef(sp);
            for (auto& b : fishRenderBuckets_) b.clear();

            // Frame each fish snugly based on its actual half-length (tiny minnows fill frame just as cleanly as Eagle Ray!)
            const bool isFlat = def.isFlatUndulate;
            const bool isRay = (def.archetype == FishArchetype::Ray);
            const f32 camDist = isRay
                ? 2.05f
                : std::clamp(def.halfLengthMeters * 3.1f, 0.44f, 1.80f);
            const glm::vec3 fishPos = renderCam.position + camFwd * camDist;
            // Heroic 3/4 side profile facing camera-right (Flounder & Eagle Ray tilted so dorsal pattern faces camera!)
            const f32 fishYaw = isRay ? 0.62f : (isFlat ? 0.55f : 1.05f);
            const f32 fishPitch = isRay ? 0.64f : (isFlat ? 0.72f : 0.06f);

            fishRenderBuckets_[static_cast<std::size_t>(def.archetype)].push_back(FishRenderInstance{
                glm::vec4{fishPos, 1.0f},
                glm::vec4{fishYaw, fishPitch, 0.72f, 1.0f},
                glm::vec4{
                    static_cast<f32>(si),
                    def.wagAmp * 0.75f,
                    static_cast<f32>(def.animMode),
                    def.halfLengthMeters,
                },
            });

            const SeasonFrameState seasonState = seasonSystem_.evaluate();
        SkyFrameState skyState = skyCycle_.evaluate(seasonState, weatherSystem_.state().shaderParams());
            skyState.cloudDriftXZ = cloudDriftXZ_;
            // Crisp sunlit underwater backdrop matching Freshwater (teal-emerald), Saltwater (ocean blue) & Abyssal twilight!
            if (def.animMode == 3U) {
                skyState.underwaterParams = glm::vec4{1.25f, 0.014f, 0.042f, 0.105f};
            } else {
                skyState.underwaterParams = def.isSaltwater
                    ? glm::vec4{0.45f, 0.045f, 0.145f, 0.255f}
                    : glm::vec4{0.45f, 0.075f, 0.195f, 0.185f};
            }
            const WindSample hudWind = windSystem_.sampleAt(renderCam.position, elapsedSec_, nullptr, nullptr);
            const WaterForceSample hudWater{};
            const BiomeId hudBiome = def.isSaltwater ? BiomeId::Ocean : BiomeId::Lake;
            ThermoSample hudThermo{};
            PlayerRenderState playerRender{};
            playerRender.visible = false;
            MenuUiState overlayUi{};
            overlayUi.hideHud = true;
            std::optional<BlockHit> noTarget;
            std::optional<SoilData> noSoil;

            // Draw 2 frames to ensure clean swap & depth buffer
            for (int f = 0; f < 2; ++f) {
                (void)renderer_->renderFrame(
                    registry_, cameraEntity_, fbW, fbH, maskOrigin, 680.0f, 3.2f, skyState,
                    perfMonitor_.stats(), hudWater, hudWind, hudThermo, hotbar_, hudBiome, noTarget, noSoil,
                    debugLines_, thermalCubes_, campfireRenderList_, logRenderList_, playerRender,
                    fractureRenderVerts_, ghostRenderList_, overlayUi, carvedBlockVerts_,
                    skeletonRenderList_, skeletonDebrisRenderList_, damagePopupRenderList_, placedTorchRenderList_,
                    &fishRenderBuckets_);
                if (f == 1) {
                    (void)renderer_->captureFramebufferRgb(fbW, fbH, flippedRgb);
                }
                renderer_->presentFrame();
            }

            const fs::path bmpPath = outDir / (std::string(kFishSlugs[si]) + ".bmp");
            std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> surf(
                SDL_CreateSurfaceFrom(fbW, fbH, SDL_PIXELFORMAT_RGB24, flippedRgb.data(), fbW * 3),
                &SDL_DestroySurface);
            if (surf && SDL_SaveBMP(surf.get(), bmpPath.string().c_str())) {
                std::printf("[%zu/%zu] Captured fish %s -> %s\n", si + 1U, kFishSpeciesCount, kFishSlugs[si], bmpPath.string().c_str());
            }
        }
        std::string gpuErr;
        if (!renderer_->checkGpuErrors(gpuErr)) {
            std::fprintf(stderr, "Fish capture GPU error: %s\n", gpuErr.c_str());
            return 1;
        }
        std::printf("Fish studio capture completed (%zu species, GL_NO_ERROR)\n", kFishSpeciesCount);
        return 0;
    }

    // Automated 3D Bird Studio Capture mode (--capture-bird-shots <dir>) for the React Wiki!
    if (!config_.captureBirdDir.empty() && world_ && renderer_) {
        namespace fs = std::filesystem;
        const fs::path outDir(config_.captureBirdDir);
        std::error_code ec;
        fs::create_directories(outDir, ec);

        hideHud_ = true;
        playerFlyMode_ = true;
        cameraMode_ = CameraMode::FirstPerson;
        skyCycle_.setPaused(true);

        playerLookYawDeg_ = -90.0f;
        playerLookPitchDeg_ = 8.0f;
        playerPos_ = glm::vec3{0.0f, 52.0f, 0.0f};
        syncCameraToPlayer();

        int fbW = 1280;
        int fbH = 720;
        SDL_GetWindowSizeInPixels(window_.get(), &fbW, &fbH);
        std::vector<u8> flippedRgb(static_cast<std::size_t>(fbW) * static_cast<std::size_t>(fbH) * 3U);

        for (int w = 0; w < 20; ++w) {
            SDL_Event ev{};
            while (SDL_PollEvent(&ev)) {}
            syncChunkMeshes();
            SDL_Delay(12);
        }

        const auto& renderCam = registry_.get<const Transform>(cameraEntity_);
        const glm::vec3 camFwd = renderCam.forward();
        const ChunkCoord camChunk = worldToChunkCoord(renderCam.position.x, renderCam.position.y, renderCam.position.z);
        const ColumnCoord maskOrigin{camChunk.x - 32, camChunk.z - 32};

        for (std::size_t si = 0U; si < kBirdSpeciesCount; ++si) {
            const BirdSpecies sp = static_cast<BirdSpecies>(si);
            const BirdSpeciesDef& def = birdSpeciesDef(sp);
            for (auto& b : birdRenderBuckets_) b.clear();

            // Nocturnal Great Horned Owl gets a moody moonlit dusk backdrop so its amber eyes shine!
            skyCycle_.setTimeOfDay01(def.isNocturnal ? 0.62f : 0.24f);

            const bool isSoarer = (def.guild == BirdGuild::ThermalRaptor || def.guild == BirdGuild::Seabird);
            const bool isDuck = (def.guild == BirdGuild::Waterfowl);
            const f32 camDist = std::clamp(def.halfSpanMeters * (isSoarer ? 1.95f : 1.75f), 0.58f, 2.25f);
            const glm::vec3 birdPos = renderCam.position + camFwd * camDist;
            const f32 birdYaw = def.isNocturnal ? 0.35f : (isSoarer ? 0.85f : 0.95f);
            const f32 birdPitch = isSoarer ? 0.22f : -0.06f;
            const f32 birdBank = isSoarer ? -0.32f : 0.0f;
            const f32 postureMode = isSoarer ? 1.0f : (isDuck ? 4.0f : 0.0f);
            const f32 flapPhase = isSoarer ? 0.4f : 0.52f;

            birdRenderBuckets_[static_cast<std::size_t>(def.archetype)].push_back(BirdRenderInstance{
                glm::vec4{birdPos, 1.0f},
                glm::vec4{birdYaw, birdPitch, birdBank, flapPhase},
                glm::vec4{static_cast<f32>(si), def.flapAmp * 0.72f, postureMode, def.shoulderX},
            });

            const SeasonFrameState seasonState = seasonSystem_.evaluate();
        SkyFrameState skyState = skyCycle_.evaluate(seasonState, weatherSystem_.state().shaderParams());
            skyState.cloudDriftXZ = cloudDriftXZ_;
            const WindSample hudWind = windSystem_.sampleAt(renderCam.position, elapsedSec_, nullptr, nullptr);
            const WaterForceSample hudWater{};
            const BiomeId hudBiome = BiomeId::Meadow;
            ThermoSample hudThermo{};
            PlayerRenderState playerRender{};
            playerRender.visible = false;
            MenuUiState overlayUi{};
            overlayUi.hideHud = true;
            std::optional<BlockHit> noTarget;
            std::optional<SoilData> noSoil;

            for (int f = 0; f < 2; ++f) {
                (void)renderer_->renderFrame(
                    registry_, cameraEntity_, fbW, fbH, maskOrigin, 680.0f, 3.2f, skyState,
                    perfMonitor_.stats(), hudWater, hudWind, hudThermo, hotbar_, hudBiome, noTarget, noSoil,
                    debugLines_, thermalCubes_, campfireRenderList_, logRenderList_, playerRender,
                    fractureRenderVerts_, ghostRenderList_, overlayUi, carvedBlockVerts_,
                    skeletonRenderList_, skeletonDebrisRenderList_, damagePopupRenderList_, placedTorchRenderList_,
                    nullptr, &birdRenderBuckets_);
                if (f == 1) {
                    (void)renderer_->captureFramebufferRgb(fbW, fbH, flippedRgb);
                }
                renderer_->presentFrame();
            }

            const fs::path bmpPath = outDir / (std::string(def.slug) + ".bmp");
            std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> surf(
                SDL_CreateSurfaceFrom(fbW, fbH, SDL_PIXELFORMAT_RGB24, flippedRgb.data(), fbW * 3),
                &SDL_DestroySurface);
            if (surf && SDL_SaveBMP(surf.get(), bmpPath.string().c_str())) {
                std::printf("[%zu/%zu] Captured bird %s -> %s\n", si + 1U, kBirdSpeciesCount, def.slug, bmpPath.string().c_str());
            }
        }
        std::string gpuErr;
        if (!renderer_->checkGpuErrors(gpuErr)) {
            std::fprintf(stderr, "Bird capture GPU error: %s\n", gpuErr.c_str());
            return 1;
        }
        std::printf("Bird studio capture completed (%zu species, GL_NO_ERROR)\n", kBirdSpeciesCount);
        return 0;
    }

    u64 prevTicks = SDL_GetPerformanceCounter();
    const f64 freq = static_cast<f64>(SDL_GetPerformanceFrequency());
    f64 smokeElapsed = 0.0;
    u32 smokeFrames = 0U;

    while (running_) {
        const u64 nowTicks = SDL_GetPerformanceCounter();
        const f32 dt = std::clamp(static_cast<f32>(static_cast<f64>(nowTicks - prevTicks) / freq), 0.0f, 0.1f);
        prevTicks = nowTicks;
        elapsedSec_ += dt;

        handleEvents();

        if (mcpBridge_) {
            mcpBridge_->drainPending([this](const std::string& req) { return handleMcpCommand(req); });
        }

        int fbW = 0;
        int fbH = 0;
        SDL_GetWindowSizeInPixels(window_.get(), &fbW, &fbH);

        if (gameState_ == GameState::MainMenu ||
            (gameState_ == GameState::Options && optionsReturnState_ == GameState::MainMenu) ||
            gameState_ == GameState::CharacterSelect ||
            gameState_ == GameState::CharacterCreator ||
            gameState_ == GameState::SinglePlayerWorlds ||
            gameState_ == GameState::CreateWorld ||
            gameState_ == GameState::MultiPlayer) {
            MenuUiState menu{};
            menu.mouseX = mouseFbX_;
            menu.mouseY = mouseFbY_;
            menu.timeSec = elapsedSec_;
            menu.graphicsSettings = graphicsSettings_;
            menu.optionsFromMainMenu = true;
            if (!characterRoster_.profiles.empty()) {
                const CharacterProfile& ap = characterRoster_.activeProfile();
                menu.activeCharacterLabel = ap.name + " (" + bodyTypeName(ap.bodyType) + ")";
            }
            if (gameState_ == GameState::MainMenu) {
                menu.mode = MenuScreenMode::MainMenu;
            } else if (gameState_ == GameState::Options) {
                menu.mode = MenuScreenMode::Options;
            } else if (gameState_ == GameState::CharacterSelect) {
                menu.mode = MenuScreenMode::CharacterSelect;
                menu.characterList = characterRoster_.profiles;
                menu.selectedCharacterIndex = selectedCharacterIndex_;
                menu.characterListScroll = characterListScroll_;
                menu.confirmDeleteCharacter = confirmDeleteCharacter_;
                menu.characterSelectForPlay = characterSelectForPlay_;
                menu.previewYawDeg = previewYawDeg_;
            } else if (gameState_ == GameState::CharacterCreator) {
                menu.mode = MenuScreenMode::CharacterCreator;
                menu.editingCharacter = editingCharacter_;
                menu.previewYawDeg = previewYawDeg_;
                menu.creatorNameFocused = creatorNameFocused_;
            } else if (gameState_ == GameState::SinglePlayerWorlds) {
                menu.mode = MenuScreenMode::SinglePlayerWorlds;
                menu.selectedWorldIndex = selectedWorldIndex_;
                menu.worldListScroll = worldListScroll_;
                menu.confirmDeleteWorld = confirmDeleteWorld_;
                menu.worldList.reserve(savedWorlds_.size());
                for (const WorldMetadata& wm : savedWorlds_) {
                    WorldListItemUi item{};
                    item.name = wm.name;
                    item.mode = wm.mode;
                    item.subtitle = std::string(gameModeName(wm.mode)) +
                        "  |  " + (wm.flatLand ? "FLATLAND" : "NORMAL") +
                        "  |  SEED " + std::to_string(wm.seed) +
                        "  |  " + formatWorldTimestamp(wm.lastPlayedEpochSec);
                    menu.worldList.push_back(std::move(item));
                }
            } else if (gameState_ == GameState::CreateWorld) {
                menu.mode = MenuScreenMode::CreateWorld;
                menu.createWorldName = createWorldName_;
                menu.createWorldSeed = createWorldSeed_;
                menu.createWorldMode = createWorldMode_;
                menu.createWorldFlat = createWorldFlat_;
                menu.createWorldFocusedField = createWorldFocusedField_;
            } else {
                menu.mode = MenuScreenMode::MultiPlayer;
            }
            renderer_->renderMenuScreen(fbW, fbH, menu);
            renderer_->presentFrame();
            continue;
        }

        if (gameState_ == GameState::LoadingWorld) {
            const u32 renderR = static_cast<u32>(std::max(6, graphicsSettings_.renderDistanceChunks));
            const u32 targetInitialChunks = (isFlatLandWorld_ || schematicMode_)
                ? 64U
                : std::clamp(renderR * renderR, 96U, 224U);
            const bool wantInitialLod =
                graphicsSettings_.lodEnabled && !isFlatLandWorld_ && !schematicMode_;
            const u32 targetInitialLod = wantInitialLod ? 48U : 0U;
            constexpr i32 kGpuWarmupFrameCount = 3;

            loadingElapsedSec_ += dt;

            u32 loadedCols = 0U;
            u32 loadedWater = 0U;
            u32 loadedTrees = 0U;
            u32 loadedProps = 0U;
            bool doGpuWarmupRenderFrame = false;

            if (!world_) {
                PendingWorldInit readyInit{};
                bool isReady = false;
                f32 asyncMinProg = 0.0f;
                {
                    std::scoped_lock lock(worldInitMutex_);
                    if (!asyncLoadingStage_.empty()) {
                        loadingStage_ = asyncLoadingStage_;
                    }
                    if (!asyncLoadingDetail_.empty()) {
                        loadingDetail_ = asyncLoadingDetail_;
                    }
                    loadingStepIndex_ = asyncLoadingStepIndex_;
                    asyncMinProg = asyncLoadingMinProgress_;
                    if (pendingWorld_.ready) {
                        readyInit = std::move(pendingWorld_);
                        pendingWorld_ = PendingWorldInit{};
                        isReady = true;
                    }
                }
                if (isReady) {
                    if (worldInitThread_.joinable()) {
                        worldInitThread_.join();
                    }
                    finalizeLoadedWorld(std::move(readyInit));
                    loadingStreamElapsedSec_ = 0.0f;
                    loadingWarmupFrames_ = 0;
                    loadingProgress_ = std::max(loadingProgress_, 0.34f);
                    loadingStepIndex_ = 2;
                    loadingStage_ = "GENERATING SURFACE COLUMNS & WATER...";
                    const BiomeId spawnBiome = world_->sampleBiomeAt(playerPos_.x, playerPos_.z);
                    char spawnBuf[128]{};
                    std::snprintf(
                        spawnBuf,
                        sizeof(spawnBuf),
                        "STREAMING AROUND %s (X %.0f, Y %.0f, Z %.0f)",
                        biomeName(spawnBiome),
                        playerPos_.x,
                        playerPos_.y,
                        playerPos_.z);
                    loadingDetail_ = spawnBuf;
                } else {
                    const f32 targetCeiling = std::min(0.33f, asyncMinProg + 0.09f);
                    loadingProgress_ = std::max(loadingProgress_, asyncMinProg);
                    loadingProgress_ = std::min(targetCeiling, loadingProgress_ + dt * 0.08f);
                }
            } else {
                loadingStreamElapsedSec_ += dt;
                syncChunkMeshes(/*loadingBurst=*/true);

                const u32 loaded = static_cast<u32>(chunkEntities_.size());
                const u32 loadedLod = static_cast<u32>(lodEntities_.size());
                loadedCols = static_cast<u32>(world_->cachedColumns().size());
                loadedWater = static_cast<u32>(columnWater_.size());
                for (const auto& [col, ents] : columnTrees_) {
                    (void)col;
                    loadedTrees += static_cast<u32>(ents.size());
                }
                for (const auto& [col, ge] : columnGroundProps_) {
                    (void)col;
                    if (registry_.valid(ge) && registry_.all_of<ColumnGroundProps>(ge)) {
                        loadedProps += static_cast<u32>(registry_.get<const ColumnGroundProps>(ge).props.size());
                    }
                }

                const bool streamReady =
                    (loaded >= targetInitialChunks && loadedLod >= targetInitialLod && loadingStreamElapsedSec_ >= 0.35f) ||
                    (loaded >= 64U && loadingStreamElapsedSec_ >= 5.5f) ||
                    (loadingStreamElapsedSec_ >= 8.5f);

                if (loadingWarmupFrames_ == 0 && !streamReady) {
                    const f32 chunkFrac = std::clamp(
                        static_cast<f32>(loaded) / static_cast<f32>(std::max(1U, targetInitialChunks)),
                        0.0f,
                        1.0f);
                    const f32 lodFrac = (targetInitialLod > 0U)
                        ? std::clamp(static_cast<f32>(loadedLod) / static_cast<f32>(targetInitialLod), 0.0f, 1.0f)
                        : 1.0f;
                    const f32 streamFrac = (targetInitialLod > 0U)
                        ? (0.72f * chunkFrac + 0.28f * lodFrac)
                        : chunkFrac;
                    loadingProgress_ = std::max(loadingProgress_, 0.34f + streamFrac * 0.52f);

                    if (loaded < 24U) {
                        loadingStepIndex_ = 2;
                        loadingStage_ = "GENERATING SURFACE COLUMNS & WATER...";
                    } else if (loaded < targetInitialChunks) {
                        loadingStepIndex_ = 2;
                        loadingStage_ = "MESHING 3D TERRAIN CHUNKS & WATER...";
                    } else {
                        loadingStepIndex_ = 3;
                        loadingStage_ = "STREAMING DISTANT LOD HORIZON & FLORA...";
                    }
                } else {
                    // Stage 4: Pre-compile/warm ALL shaders, textures, shadow maps & GPU pipelines BEFORE entering gameplay!
                    if (loadingWarmupFrames_ == 0) {
                        renderer_->warmupShadersAndCaches();
                        gpuShadersWarmed_ = true;
                    }
                    loadingStepIndex_ = 4;
                    loadingStage_ = "WARMING UP SHADERS, TEXTURES & GPU CACHES...";
                    loadingDetail_ = "PRE-RENDERING TERRAIN, SHADOWS, WATER & LOD PIPELINES";
                    const f32 warmFrac = static_cast<f32>(loadingWarmupFrames_ + 1) / static_cast<f32>(kGpuWarmupFrameCount);
                    loadingProgress_ = std::max(loadingProgress_, 0.86f + warmFrac * 0.14f);
                    doGpuWarmupRenderFrame = true;
                }
            }

            MenuUiState menu{};
            menu.mode = MenuScreenMode::LoadingWorld;
            menu.loadingProgress = loadingProgress_;
            menu.loadingTitle = loadingTitle_;
            menu.loadingSubtitle = loadingSubtitle_;
            menu.loadingStage = loadingStage_;
            menu.loadingDetail = loadingDetail_;
            menu.loadingStepIndex = loadingStepIndex_;
            menu.loadedChunks = static_cast<u32>(chunkEntities_.size());
            menu.targetChunks = targetInitialChunks;
            menu.loadedColumns = loadedCols;
            menu.loadedWaterColumns = loadedWater;
            menu.loadedTrees = loadedTrees;
            menu.loadedGroundProps = loadedProps;
            menu.loadingElapsedSec = loadingElapsedSec_;

            if (doGpuWarmupRenderFrame && world_ && registry_.valid(cameraEntity_)) {
                const auto& cam = registry_.get<Transform>(cameraEntity_);
                const ChunkCoord camChunk = worldToChunkCoord(cam.position.x, cam.position.y, cam.position.z);
                const ColumnCoord maskOrigin{camChunk.x - 32, camChunk.z - 32};
                if (!lodEntities_.empty()) {
                    std::array<u8, 64U * 64U> loadedMask{};
                    for (i32 mz = 0; mz < 64; ++mz) {
                        for (i32 mx = 0; mx < 64; ++mx) {
                            const ColumnCoord col{maskOrigin.x + mx, maskOrigin.z + mz};
                            const auto cyRange = world_->cachedColumnSurfaceCyRange(col);
                            if (!cyRange.has_value()) {
                                continue;
                            }
                            bool allSurfaceLoaded = true;
                            for (i32 cy = cyRange->first; cy <= cyRange->second; ++cy) {
                                if (!chunkEntities_.contains(ChunkCoord{col.x, cy, col.z})) {
                                    allSurfaceLoaded = false;
                                    break;
                                }
                            }
                            if (allSurfaceLoaded) {
                                loadedMask[static_cast<std::size_t>(mx + mz * 64)] = 255U;
                            }
                        }
                    }
                    renderer_->updateLoadedColumnMask(loadedMask, maskOrigin);
                }

                const SeasonFrameState seasonState = seasonSystem_.evaluate();
                SkyFrameState skyState = skyCycle_.evaluate(seasonState);
                skyState.cloudDriftXZ = cloudDriftXZ_;
                const WindSample hudWind = windSystem_.sampleAt(cam.position, elapsedSec_, nullptr, nullptr);
                const WaterForceSample hudWater = world_->sampleWaterForce(cam.position.x, cam.position.z);
                const BiomeId hudBiome = world_->sampleBiomeAt(cam.position.x, cam.position.z);
                const ThermoSample hudThermo = thermoSystem_.sampleAt(
                    cam.position,
                    hudBiome,
                    skyState.timeOfDay01,
                    skyState.sunDir.y,
                    static_cast<f32>(world_->sampleSurfaceHeight(
                        static_cast<i32>(std::floor(cam.position.x)),
                        static_cast<i32>(std::floor(cam.position.z)))),
                    hudWater.hasWater,
                    hudWind.localSpeedMs,
                    seasonState.tempOffsetC);
                PlayerRenderState warmupPlayer{};
                warmupPlayer.visible = true;
                warmupPlayer.hideHead = true;
                warmupPlayer.worldPos = playerPos_;
                warmupPlayer.bodyYawRad = -glm::radians(playerBodyYawDeg_) - 1.5707963f;
                const f32 warmupFogEnd = (graphicsSettings_.fogDensity == FogDensity::Off)
                    ? 100000.0f
                    : ((graphicsSettings_.lodEnabled && !isFlatLandWorld_ && !schematicMode_)
                        ? std::clamp(graphicsSettings_.lodDistanceKm * 1000.0f * 0.96f, 1400.0f, 10200.0f)
                        : std::max(260.0f, static_cast<f32>(graphicsSettings_.renderDistanceChunks + 4) * static_cast<f32>(kChunkSize)));

                (void)renderer_->renderFrame(
                    registry_,
                    cameraEntity_,
                    fbW,
                    fbH,
                    maskOrigin,
                    warmupFogEnd,
                    elapsedSec_,
                    skyState,
                    perfMonitor_.stats(),
                    hudWater,
                    hudWind,
                    hudThermo,
                    hotbar_,
                    hudBiome,
                    std::nullopt,
                    std::nullopt,
                    {},
                    {},
                    campfireRenderList_,
                    logRenderList_,
                    warmupPlayer,
                    {},
                    {},
                    menu,
                    {},
                    {},
                    {},
                    {},
                    placedTorchRenderList_,
                    &fishRenderBuckets_,
                    &birdRenderBuckets_);
                renderer_->presentFrame();

                ++loadingWarmupFrames_;
                if (loadingWarmupFrames_ >= kGpuWarmupFrameCount) {
                    loadingProgress_ = 1.0f;
                    loadingStepIndex_ = 4;
                    loadingStage_ = "ENTERING WORLD...";
                    gameState_ = GameState::Playing;
                    mouseCaptured_ = true;
                    SDL_SetWindowRelativeMouseMode(window_.get(), true);
                    prevTicks = SDL_GetPerformanceCounter();
                }
            } else {
                renderer_->renderMenuScreen(fbW, fbH, menu);
                renderer_->presentFrame();
            }
            continue;
        }

        const bool isPaused = (gameState_ == GameState::Paused ||
                               gameState_ == GameState::Options ||
                               gameState_ == GameState::DeadRespawn ||
                               gameState_ == GameState::SurvivalInventory ||
                               gameState_ == GameState::CreativeInventory ||
                               gameState_ == GameState::BuildMenu ||
                               gameState_ == GameState::SaveSchematic ||
                               gameState_ == GameState::LoadSchematic);
        if (toastTimerSec_ > 0.0f) {
            toastTimerSec_ = std::max(0.0f, toastTimerSec_ - dt);
            if (toastTimerSec_ <= 0.0f) {
                toastMessage_.clear();
            }
        }
        // Advance Hold-to-Craft loading bar (2.0s for tools!) while Survival Inventory is open
        if (gameState_ == GameState::SurvivalInventory &&
            craftLmbHeld_ && !craftDoneWaitRelease_ &&
            craftingRecipeIndex_ >= 0 &&
            static_cast<std::size_t>(craftingRecipeIndex_) < kSurvivalRecipes.size()) {
            const CraftRecipe& rec = kSurvivalRecipes[static_cast<std::size_t>(craftingRecipeIndex_)];
            if (!canCraftRecipe(hotbar_.slots, survivalBackpack_, rec)) {
                craftLmbHeld_ = false;
                craftingRecipeIndex_ = -1;
                craftingHeldSec_ = 0.0f;
            } else {
                craftingHeldSec_ += dt;
                if (craftingHeldSec_ >= rec.craftDurationSec) {
                    if (executeCraftRecipe(hotbar_.slots, survivalBackpack_, rec, hotbar_.selectedSlot)) {
                        showToast(std::string("CRAFTED ") + rec.name + "!", 2.2f);
                    } else {
                        showToast("INVENTORY FULL", 1.6f);
                    }
                    craftingHeldSec_ = 0.0f;
                    craftingRecipeIndex_ = -1;
                    craftDoneWaitRelease_ = true;
                }
            }
        }
        if (!isPaused) {
            // Advance Hold-[R] Radial Wheel timer (opens after 0.14s hold while holding a block)
            if (rKeyHeld_) {
                const HotbarItem& activeSlot = hotbar_.slots[hotbar_.selectedSlot];
                if (topDownMode_ || !activeSlot.isBlock()) {
                    rKeyHeld_ = false;
                    rHoldSec_ = 0.0f;
                    radialWheelOpen_ = false;
                    radialCursorOffset_ = {0.0f, 0.0f};
                } else {
                    rHoldSec_ += dt;
                    if (rHoldSec_ >= 0.14f && !radialWheelOpen_) {
                        radialWheelOpen_ = true;
                        radialCursorOffset_ = {0.0f, 0.0f};
                    }
                }
            }
            const f32 deltaDays = skyCycle_.advance(dt);
            seasonSystem_.advanceDays(deltaDays);
            floraGrowth_.advanceRainBoost(deltaDays, weatherSystem_.state().wetness01);
            floraGrowthTickAccum_ += dt;
            if (floraGrowthTickAccum_ >= 0.50f) {
                floraGrowthTickAccum_ = 0.0f;
                refreshLoadedFloraGrowth();
            }
            if (consoleLogTimerSec_ > 0.0f) {
                consoleLogTimerSec_ = std::max(0.0f, consoleLogTimerSec_ - dt);
            }
            if (!consoleOpen_) {
                updateCamera(dt);
            }
            updateFloatingBodies(dt);
            updateWeaponEquipAnim(dt);
            updateMeleeCombatAndSkeletons(dt);
            updateFallingTrees(dt);
        } else {
            lmbHeld_ = false;
            rmbHeld_ = false;
            combatLmbPressed_ = false;
            combatLmbReleased_ = false;
            combatStabPulse_ = false;
            lmbHoldSec_ = 0.0f;
            axePendingImpact_ = false;
            if (rKeyHeld_ || radialWheelOpen_) {
                rKeyHeld_ = false;
                rHoldSec_ = 0.0f;
                radialWheelOpen_ = false;
                radialCursorOffset_ = {0.0f, 0.0f};
            }
        }
        syncChunkMeshes();

        const auto& cam = registry_.get<Transform>(cameraEntity_);
        const ChunkCoord camChunk = worldToChunkCoord(cam.position.x, cam.position.y, cam.position.z);
        const ColumnCoord maskOrigin{camChunk.x - 32, camChunk.z - 32};
        // Skip 4,096-entry LOD column mask rebuild when distant LOD is disabled!
        if (!lodEntities_.empty()) {
            std::array<u8, 64U * 64U> loadedMask{};
            for (i32 mz = 0; mz < 64; ++mz) {
                for (i32 mx = 0; mx < 64; ++mx) {
                    const ColumnCoord col{maskOrigin.x + mx, maskOrigin.z + mz};
                    const auto cyRange = world_->cachedColumnSurfaceCyRange(col);
                    if (!cyRange.has_value()) {
                        continue;
                    }
                    bool allSurfaceLoaded = true;
                    for (i32 cy = cyRange->first; cy <= cyRange->second; ++cy) {
                        if (!chunkEntities_.contains(ChunkCoord{col.x, cy, col.z})) {
                            allSurfaceLoaded = false;
                            break;
                        }
                    }
                    if (allSurfaceLoaded) {
                        loadedMask[static_cast<std::size_t>(mx + mz * 64)] = 255U;
                    }
                }
            }
            renderer_->updateLoadedColumnMask(loadedMask, maskOrigin);
        }

        // Sample live water force, biome, terrain-sheltered wind & targeted block or plant (grass/cattail/reed/lily)
        const glm::vec3 aimOrigin = playerEyePos();
        const glm::vec3 aimDir = playerLookDir();
        const WaterForceSample hudWater = world_->sampleWaterForce(playerPos_.x, playerPos_.z);
        const BiomeId hudBiome = world_->sampleBiomeAt(playerPos_.x, playerPos_.z);
        std::optional<BlockHit> targetedBlock = world_->raycastBlock(aimOrigin, aimDir, 16.0f);
        const f32 gbMaxDist = targetedBlock.has_value() ? targetedBlock->distance : 16.0f;
        if (const auto gbHit = raycastGhostBlueprint(aimOrigin, aimDir, gbMaxDist); gbHit.has_value()) {
            const GhostBlueprintEntity& gb = ghostBlueprints_[gbHit->index];
            const BlueprintDef& def = blueprintDef(gb.kind);
            if (gb.stonesRequired > 0U && gb.logsRequired > 0U) {
                std::snprintf(
                    campfireHudLabel_,
                    sizeof(campfireHudLabel_),
                    "%s  STONE %u/%u  LOG %u/%u - RMB ADD / LMB CANCEL",
                    def.name,
                    static_cast<unsigned>(gb.stonesAdded),
                    static_cast<unsigned>(gb.stonesRequired),
                    static_cast<unsigned>(gb.logsAdded),
                    static_cast<unsigned>(gb.logsRequired));
            } else {
                std::snprintf(
                    campfireHudLabel_,
                    sizeof(campfireHudLabel_),
                    "%s  LOG %u/%u - RMB ADD / LMB CANCEL",
                    def.name,
                    static_cast<unsigned>(gb.logsAdded),
                    static_cast<unsigned>(gb.logsRequired));
            }
            targetedBlock = BlockHit{
                gbHit->blockPos,
                glm::ivec3{0, 1, 0},
                BlockId::Air,
                gbHit->boxMin,
                gbHit->boxMax,
                gbHit->distance,
                campfireHudLabel_,
            };
        }
        const f32 cfMaxDist = targetedBlock.has_value() ? targetedBlock->distance : 16.0f;
        if (const auto cfHit = raycastCampfire(aimOrigin, aimDir, cfMaxDist); cfHit.has_value()) {
            const int fuelPct = static_cast<int>(std::lround(cfHit->fuel * 100.0f));
            if (fuelPct <= 4) {
                std::snprintf(campfireHudLabel_, sizeof(campfireHudLabel_), "CAMPFIRE (NO FUEL) - HOLD LOG + RMB REFUEL");
            } else if (cfHit->lit) {
                std::snprintf(campfireHudLabel_, sizeof(campfireHudLabel_), "CAMPFIRE (LIT %d%%) - HOLD UNLIT TORCH + RMB TO LIGHT", fuelPct);
            } else {
                std::snprintf(campfireHudLabel_, sizeof(campfireHudLabel_), "CAMPFIRE (UNLIT %d%%) - HOLD FIRESTARTER / FLINT / TORCH + RMB", fuelPct);
            }
            targetedBlock = BlockHit{
                cfHit->blockPos,
                glm::ivec3{0, 1, 0},
                BlockId::Air,
                cfHit->boxMin,
                cfHit->boxMax,
                cfHit->distance,
                campfireHudLabel_,
            };
        }
        const f32 ptMaxDist = targetedBlock.has_value() ? targetedBlock->distance : 16.0f;
        if (const auto ptHit = raycastPlacedTorch(aimOrigin, aimDir, ptMaxDist); ptHit.has_value()) {
            if (ptHit->lit) {
                std::snprintf(campfireHudLabel_, sizeof(campfireHudLabel_), "LIT TORCH - HOLD UNLIT TORCH + RMB TO LIGHT / LMB TAKE");
            } else {
                std::snprintf(campfireHudLabel_, sizeof(campfireHudLabel_), "UNLIT TORCH - HOLD RMB WITH FIRE TO LIGHT / LMB TAKE");
            }
            targetedBlock = BlockHit{
                ptHit->blockPos,
                glm::ivec3{0, 1, 0},
                BlockId::Air,
                ptHit->boxMin,
                ptHit->boxMax,
                ptHit->distance,
                campfireHudLabel_,
            };
        }
        const f32 lpMaxDist = targetedBlock.has_value() ? targetedBlock->distance : 16.0f;
        if (const auto lpHit = raycastLogPile(aimOrigin, aimDir, lpMaxDist); lpHit.has_value()) {
            const char* spName = logSpeciesUpperName(lpHit->species);
            std::snprintf(
                campfireHudLabel_,
                sizeof(campfireHudLabel_),
                "%s LOG PILE (%u/16) - RMB STACK / LMB TAKE",
                spName,
                static_cast<unsigned>(lpHit->count));
            targetedBlock = BlockHit{
                lpHit->blockPos,
                lpHit->faceNormal,
                BlockId::Air,
                lpHit->boxMin,
                lpHit->boxMax,
                lpHit->distance,
                campfireHudLabel_,
            };
        }
        const f32 giAimMaxDist = targetedBlock.has_value() ? (targetedBlock->distance + 0.08f) : 16.0f;
        if (const auto giHit = groundStorage_.raycast(aimOrigin, aimDir, giAimMaxDist); giHit.has_value()) {
            if (const PlacedGroundItem* p = groundStorage_.findById(giHit->id); p != nullptr) {
                const std::string itemNm = p->item.displayName();
                if (p->mode == GroundPlacementMode::FloorPile) {
                    std::snprintf(
                        campfireHudLabel_,
                        sizeof(campfireHudLabel_),
                        "%s PILE (%u/16)  |  [F]/RMB TAKE  |  [SHIFT+F] ALL",
                        itemNm.c_str(),
                        static_cast<unsigned>(p->item.count));
                } else if (p->mode == GroundPlacementMode::WallLean) {
                    std::snprintf(
                        campfireHudLabel_,
                        sizeof(campfireHudLabel_),
                        "%s (LEANED)  |  [F] / RMB PICK UP",
                        itemNm.c_str());
                } else {
                    std::snprintf(
                        campfireHudLabel_,
                        sizeof(campfireHudLabel_),
                        "%s  |  [F] / RMB PICK UP",
                        itemNm.c_str());
                }
                targetedBlock = BlockHit{
                    p->cellPos,
                    p->wallNormal,
                    BlockId::Air,
                    giHit->boxMin,
                    giHit->boxMax,
                    giHit->distance,
                    campfireHudLabel_,
                };
            }
        }
        const f32 dlAimMaxDist = targetedBlock.has_value() ? targetedBlock->distance : 16.0f;
        if (const auto dlHit = raycastDroppedLog(aimOrigin, aimDir, dlAimMaxDist); dlHit.has_value()) {
            const char* spName = logSpeciesUpperName(dlHit->species);
            std::snprintf(campfireHudLabel_, sizeof(campfireHudLabel_), "%s LOG  ([F] PICK UP)", spName);
            targetedBlock = BlockHit{
                dlHit->blockPos,
                glm::ivec3{0, 1, 0},
                BlockId::Air,
                dlHit->boxMin,
                dlHit->boxMax,
                dlHit->distance,
                campfireHudLabel_,
            };
        }
        const f32 gpAimMaxDist = targetedBlock.has_value() ? targetedBlock->distance : 16.0f;
        if (const auto gpHit = raycastGroundProp(aimOrigin, aimDir, gpAimMaxDist); gpHit.has_value()) {
            const char* gpLabel = "STICK";
            bool isReef = false;
            if (isFloraPropKind(gpHit->kind)) {
                const FloraSpeciesDef* fdef = findTerrestrialFlora(gpHit->floraSpeciesId);
                gpLabel = (fdef != nullptr) ? fdef->nameEn : "WILD FLORA";
                const FloraGrowthStage st = static_cast<FloraGrowthStage>(gpHit->growthStage);
                const int pct = std::clamp(static_cast<int>(std::lround(gpHit->growthProgress01 * 100.0f)), 0, 100);
                const bool rainBoost = (fdef != nullptr && fdef->category == FloraCategory::Mushroom &&
                                        weatherSystem_.state().wetness01 > 0.25f);
                if (st == FloraGrowthStage::Ripe) {
                    const char* verb = (fdef != nullptr && fdef->category == FloraCategory::BerryBush) ? "PICK BERRIES"
                                     : ((fdef != nullptr && fdef->category == FloraCategory::Mushroom) ? "PICK MUSHROOM"
                                     : ((fdef != nullptr && fdef->forageable && fdef->foodRestore > 0.0f) ? "HARVEST" : "CUT"));
                    std::snprintf(campfireHudLabel_, sizeof(campfireHudLabel_), "%s  [RIPE | [F] %s]", gpLabel, verb);
                } else if (st == FloraGrowthStage::Dormant) {
                    std::snprintf(campfireHudLabel_, sizeof(campfireHudLabel_), "%s  [DORMANT | WINTER]", gpLabel);
                } else if (gpHit->regrowingAfterHarvest && gpHit->daysUntilRipe > 0.05f) {
                    std::snprintf(
                        campfireHudLabel_,
                        sizeof(campfireHudLabel_),
                        "%s  [%s | REGROWS %.1fD%s]",
                        gpLabel,
                        (st == FloraGrowthStage::Leafy) ? "HARVESTED" : floraGrowthStageName(st),
                        static_cast<double>(gpHit->daysUntilRipe),
                        rainBoost ? " | RAIN 2.5X" : "");
                } else {
                    std::snprintf(
                        campfireHudLabel_,
                        sizeof(campfireHudLabel_),
                        "%s  [%s %d%%%s]",
                        gpLabel,
                        floraGrowthStageName(st),
                        pct,
                        rainBoost ? " | RAIN 2.5X" : "");
                }
            } else {
                switch (gpHit->kind) {
                    case GroundPropKind::Cobblestone: gpLabel = "COBBLESTONE"; break;
                    case GroundPropKind::Flint:       gpLabel = "FLINT"; break;
                    case GroundPropKind::CopperBit:   gpLabel = "SURFACE COPPER"; break;
                    case GroundPropKind::BrainCoral:  gpLabel = "BRAIN CORAL"; isReef = true; break;
                    case GroundPropKind::TableCoral:  gpLabel = "TABLE CORAL"; isReef = true; break;
                    case GroundPropKind::TubeSponge:  gpLabel = "TUBE SPONGE"; isReef = true; break;
                    case GroundPropKind::GiantClam:   gpLabel = "GIANT REEF CLAM"; isReef = true; break;
                    case GroundPropKind::SeaUrchin:   gpLabel = "SEA URCHIN"; isReef = true; break;
                    case GroundPropKind::Starfish:    gpLabel = "REEF STARFISH"; isReef = true; break;
                    default: break;
                }
                if (isReef) {
                    std::snprintf(
                        campfireHudLabel_,
                        sizeof(campfireHudLabel_),
                        "%s%s",
                        gpLabel,
                        isHardReefPropKind(gpHit->kind) ? "  (PICKAXE TO HARVEST)" : "");
                } else {
                    std::snprintf(
                        campfireHudLabel_,
                        sizeof(campfireHudLabel_),
                        "%s  ([F] PICK UP)",
                        gpLabel);
                }
            }
            targetedBlock = BlockHit{
                gpHit->blockPos,
                glm::ivec3{0, 1, 0},
                BlockId::Air,
                gpHit->boxMin,
                gpHit->boxMax,
                gpHit->distance,
                campfireHudLabel_,
            };
        }
        const f32 plantMaxDist = targetedBlock.has_value() ? targetedBlock->distance : 16.0f;
        if (const auto plantHit = raycastPlant(aimOrigin, aimDir, plantMaxDist); plantHit.has_value()) {
            const char* plantLabel = plantHit->name;
            if (!plantHit->isLilyPad && plantHit->floraSpeciesId != 0xFFFFU) {
                if (const FloraSpeciesDef* fdef = findTerrestrialFlora(plantHit->floraSpeciesId)) {
                    const char* stLbl = FloraGrowthSystem::evaluateTier1StageLabel(
                        *fdef, plantHit->phase01, seasonSystem_.evaluate());
                    std::snprintf(campfireHudLabel_, sizeof(campfireHudLabel_), "%s  [%s]", fdef->nameEn, stLbl);
                    plantLabel = campfireHudLabel_;
                }
            }
            targetedBlock = BlockHit{
                plantHit->blockPos,
                glm::ivec3{0, 1, 0},
                BlockId::Air,
                plantHit->boxMin,
                plantHit->boxMax,
                plantHit->distance,
                plantLabel,
            };
        }

        const f32 cropMaxDist = targetedBlock.has_value() ? targetedBlock->distance : 16.0f;
        std::optional<glm::ivec3> cropSoilForHud;
        if (const auto cropHit = cropSystem_.raycast(aimOrigin, aimDir, cropMaxDist); cropHit.has_value()) {
            const int pct = static_cast<int>(std::lround(cropHit->stageProgress * 100.0f));
            if (cropHit->stage >= kRiceStageCount - 1U) {
                std::snprintf(cropHudLabel_, sizeof(cropHudLabel_), "RICE [10/10 MATURE - READY TO HARVEST]");
            } else {
                std::snprintf(
                    cropHudLabel_,
                    sizeof(cropHudLabel_),
                    "RICE [%u/10 %s %d%%]",
                    static_cast<unsigned>(cropHit->stage + 1U),
                    riceStageName(cropHit->stage),
                    pct);
            }
            targetedBlock = BlockHit{
                cropHit->cropPos,
                glm::ivec3{0, 1, 0},
                BlockId::Air,
                cropHit->boxMin,
                cropHit->boxMax,
                cropHit->distance,
                cropHudLabel_,
            };
            cropSoilForHud = cropHit->soilPos;
        }

        // Real 3D Tree Trunk target highlight box & HUD chop progress readout!
        const f32 treeAimMaxDist = std::min(7.5f, targetedBlock.has_value() ? targetedBlock->distance : 7.5f);
        if (const auto treeHit = raycastTree(aimOrigin, aimDir, treeAimMaxDist); treeHit.has_value()) {
            const char* spLabel = treeSpeciesName(treeHit->species);
            const HotbarItem& heldSlotItem = hotbar_.slots[hotbar_.selectedSlot];
            const bool holdingAxe = heldSlotItem.isTool() && isAxeTool(heldSlotItem.tool);
            if (treeHit->stumpOnly) {
                std::snprintf(treeHudLabel_, sizeof(treeHudLabel_), "%s STUMP", spLabel);
            } else if (holdingAxe) {
                const MetalType m = isFlintOnlyTool(heldSlotItem.tool) ? MetalType::Flint : heldSlotItem.metal;
                const u8 req = axeChopsToFell(m, treeHit->baseTrunkRadius);
                const u8 done = static_cast<u8>(std::min<i32>(
                    static_cast<i32>(req),
                    static_cast<i32>(std::floor(treeHit->chopProgress * static_cast<f32>(req) + 0.02f))));
                std::snprintf(
                    treeHudLabel_,
                    sizeof(treeHudLabel_),
                    "%s TREE  (%u/%u CHOPS)",
                    spLabel,
                    static_cast<unsigned>(done),
                    static_cast<unsigned>(req));
            } else if (treeHit->chopCount > 0U) {
                const int pct = static_cast<int>(std::lround(treeHit->chopProgress * 100.0f));
                std::snprintf(treeHudLabel_, sizeof(treeHudLabel_), "%s TREE  (%d%% CHOPPED - EQUIP AXE)", spLabel, pct);
            } else {
                std::snprintf(treeHudLabel_, sizeof(treeHudLabel_), "%s TREE  (EQUIP AXE TO CHOP)", spLabel);
            }
            for (char* c = treeHudLabel_; *c != '\0'; ++c) {
                *c = static_cast<char>(std::toupper(static_cast<unsigned char>(*c)));
            }
            const glm::ivec3 treeCell{
                static_cast<i32>(std::floor(treeHit->hitPoint.x)),
                static_cast<i32>(std::floor(treeHit->hitPoint.y)),
                static_cast<i32>(std::floor(treeHit->hitPoint.z)),
            };
            targetedBlock = BlockHit{
                treeCell,
                glm::ivec3{0, 1, 0},
                BlockId::Air,
                treeHit->boxMin,
                treeHit->boxMax,
                treeHit->distance,
                treeHudLabel_,
            };
            cropSoilForHud.reset();
        }

        // Progressive Pickaxe / Shovel hit readout on HUD when aiming at a cracked block!
        if (targetedBlock.has_value() &&
            targetedBlock->customName == nullptr &&
            activeBlockDamage_.has_value() &&
            activeBlockDamage_->blockPos == targetedBlock->blockPos &&
            activeBlockDamage_->hits > 0U) {
            const HotbarItem& activeSlot = hotbar_.slots[hotbar_.selectedSlot];
            u8 dispReq = activeBlockDamage_->requiredHits;
            if (activeSlot.isTool() && isPickaxeTool(activeSlot.tool)) {
                dispReq = pickaxeRequiredHitsForBlock(targetedBlock->block, activeSlot.metal);
            } else if (activeSlot.isTool() && isShovelTool(activeSlot.tool)) {
                dispReq = shovelRequiredHitsForBlock(targetedBlock->block, activeSlot.metal);
            }
            const std::string blkLabel = HotbarItem::fromBlock(targetedBlock->block).displayName();
            std::snprintf(
                mineHudLabel_,
                sizeof(mineHudLabel_),
                "%s  (%u/%u HITS)",
                blkLabel.c_str(),
                static_cast<unsigned>(std::min<u8>(activeBlockDamage_->hits, dispReq)),
                static_cast<unsigned>(dispReq));
            targetedBlock->customName = mineHudLabel_;
        }

        std::optional<SoilData> targetedSoil;
        if (cropSoilForHud.has_value()) {
            const glm::ivec3 bp = *cropSoilForHud;
            const f32 bx = static_cast<f32>(bp.x) + 0.5f;
            const f32 bz = static_cast<f32>(bp.z) + 0.5f;
            const BiomeId tBiome = world_->sampleBiomeAt(bx, bz);
            const bool nearWater = isSoilNearWater(bp.x, bp.y, bp.z);
            const bool skyExp = world_->isSkyExposed(bp.x, bp.y, bp.z);
            targetedSoil = soilSystem_.getSoil(bp.x, bp.y, bp.z, BlockId::Farmland, tBiome, nearWater, skyExp);
        } else if (targetedBlock.has_value() &&
                   targetedBlock->customName == nullptr &&
                   isSoilBlock(targetedBlock->block)) {
            const glm::ivec3 bp = targetedBlock->blockPos;
            const f32 bx = static_cast<f32>(bp.x) + 0.5f;
            const f32 bz = static_cast<f32>(bp.z) + 0.5f;
            const BiomeId tBiome = world_->sampleBiomeAt(bx, bz);
            const bool nearWater = isSoilNearWater(bp.x, bp.y, bp.z);
            const bool skyExp = world_->isSkyExposed(bp.x, bp.y, bp.z);
            targetedSoil = soilSystem_.getSoil(bp.x, bp.y, bp.z, targetedBlock->block, tBiome, nearWater, skyExp);
        }

        const auto heightFn = [this](f32 wx, f32 wz) noexcept {
            return static_cast<f32>(world_->sampleSurfaceHeight(
                static_cast<i32>(std::floor(wx)),
                static_cast<i32>(std::floor(wz))));
        };
        const auto solidFn = [this](i32 wx, i32 wy, i32 wz) noexcept {
            return world_->getBlock(wx, wy, wz) != BlockId::Air;
        };
        const auto blockFn = [this](i32 wx, i32 wy, i32 wz) noexcept {
            return world_->getBlock(wx, wy, wz);
        };
        const auto biomeFn = [this](f32 wx, f32 wz) {
            return world_->sampleBiomeAt(wx, wz);
        };

        const SeasonFrameState seasonState = seasonSystem_.evaluate();
        SkyFrameState skyState = skyCycle_.evaluate(seasonState, weatherSystem_.state().shaderParams());

        WindSample hudWind = windSystem_.sampleAt(cam.position, elapsedSec_, heightFn, solidFn);
        const f32 windBlend = 1.0f - std::exp(-dt * 4.0f);
        smoothedWindSpeedMs_ += (hudWind.localSpeedMs - smoothedWindSpeedMs_) * windBlend;
        smoothedWindShelter_ += (hudWind.shelterFactor - smoothedWindShelter_) * windBlend;
        hudWind.localSpeedMs = smoothedWindSpeedMs_;
        hudWind.shelterFactor = smoothedWindShelter_;
        hudWind.velocity = glm::vec3{
            hudWind.globalFlowDirXZ.x * smoothedWindSpeedMs_,
            0.0f,
            hudWind.globalFlowDirXZ.y * smoothedWindSpeedMs_,
        };
        if (!isPaused) {
            const f32 cloudSpeed = 4.5f + std::clamp(hudWind.globalSpeedMs, 1.0f, 30.0f) * 0.72f;
            cloudDriftXZ_ += hudWind.globalFlowDirXZ * (cloudSpeed * dt);
        }
        skyState.cloudDriftXZ = cloudDriftXZ_;

        // Step 3D Cellular Air-Block Thermodynamics (10 Hz fixed timestep) & sample at camera
        thermoSystem_.step(
            dt,
            cam.position,
            skyState.timeOfDay01,
            skyState.sunDir.y,
            hudWind,
            biomeFn,
            heightFn,
            blockFn,
            seasonState.tempOffsetC);

        const f32 camGroundY = heightFn(cam.position.x, cam.position.z);
        ThermoSample hudThermo = thermoSystem_.sampleAt(
            cam.position,
            hudBiome,
            skyState.timeOfDay01,
            skyState.sunDir.y,
            camGroundY,
            hudWater.hasWater,
            hudWind.localSpeedMs,
            seasonState.tempOffsetC);
        // Add localized geothermal warmth when standing near or inside a Sulfide Acid Pool!
        if (world_) {
            const RavineSample camRv = world_->sampleRavineAt(cam.position.x, cam.position.z);
            if (camRv.acidIntensity01 > 0.04f) {
                const f32 geoBoost = camRv.acidIntensity01 * 24.0f;
                hudThermo.airTempC += geoBoost;
                hudThermo.feelsLikeC += geoBoost;
                // Spawn ambient rising sulfur steam / boiling bubbles across nearby acid pool surface
                if (camRv.inSulfidePool && waterBubbles_.size() < 96U) {
                    const f32 tPhase = elapsedSec_ * 9.0f;
                    if (std::floor(tPhase) != std::floor(tPhase - dt * 9.0f)) {
                        const f32 a = std::fmod(elapsedSec_ * 5.7f, 6.2831853f);
                        const f32 r = 0.8f + std::fmod(elapsedSec_ * 2.3f, 3.8f);
                        const f32 sx = playerPos_.x + std::cos(a) * r;
                        const f32 sz = playerPos_.z + std::sin(a) * r;
                        const RavineSample pRv = world_->sampleRavineAt(sx, sz);
                        if (pRv.inSulfidePool && pRv.hasPoolWater) {
                            waterBubbles_.push_back(WaterBubble{
                                glm::vec3{sx, pRv.poolWaterY + 0.05f, sz},
                                glm::vec3{0.0f, 1.35f, 0.0f},
                                0.0f,
                                1.35f,
                                0.14f,
                                pRv.poolWaterY + 2.8f,
                            });
                        }
                    }
                }
            }
        }
        if (!thermoSmoothedInit_) {
            smoothedAirTempC_ = hudThermo.airTempC;
            smoothedFeelsLikeC_ = hudThermo.feelsLikeC;
            thermoSmoothedInit_ = true;
        } else {
            const f32 tBlend = 1.0f - std::exp(-dt * 4.5f);
            smoothedAirTempC_ += (hudThermo.airTempC - smoothedAirTempC_) * tBlend;
            smoothedFeelsLikeC_ += (hudThermo.feelsLikeC - smoothedFeelsLikeC_) * tBlend;
        }
        hudThermo.airTempC = smoothedAirTempC_;
        hudThermo.feelsLikeC = smoothedFeelsLikeC_;
        hudThermo.comfortLabel = ThermoSystem::comfortLabelForTemp(hudThermo.feelsLikeC);

        // Optional 3D Debug Overlays: [V] Wind Vector Field, [K] Thermal Heatmap, Schematic Pad & Top-Down Architect
        debugLines_.clear();
        auto pushEdge = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec4& col) {
            debugLines_.push_back(DebugLineVertex{a, col});
            debugLines_.push_back(DebugLineVertex{b, col});
        };

        // Subtle 3D wireframe placement preview when holding shaped blocks OR Paintbrush pixel footprint!
        if (!isPaused && !topDownMode_ && !hideHud_ && !radialWheelOpen_ && !paintMenuOpen_ &&
            targetedBlock.has_value() && targetedBlock->customName == nullptr) {
            const HotbarItem& activeItem = hotbar_.slots[hotbar_.selectedSlot];
            if (activeItem.isTool() && activeItem.tool == ToolKind::Paintbrush && isSolidBlock(targetedBlock->block)) {
                const std::size_t colIdx = static_cast<std::size_t>(
                    std::clamp(paintColorIndex_, 0, static_cast<i32>(kPaintPaletteCount) - 1));
                const PaintSwatch& sw = kPaintPalette[colIdx];
                const glm::vec4 prevCol = sw.isEraser()
                    ? glm::vec4{1.0f, 0.36f, 0.36f, 0.92f}
                    : glm::vec4{std::min(1.0f, sw.toVec4().r * 1.15f + 0.15f),
                                std::min(1.0f, sw.toVec4().g * 1.15f + 0.15f),
                                std::min(1.0f, sw.toVec4().b * 1.15f + 0.15f),
                                0.95f};
                const BlockLocalBounds b = blockLocalBounds(targetedBlock->block);
                const glm::vec3 bp{
                    static_cast<f32>(targetedBlock->blockPos.x),
                    static_cast<f32>(targetedBlock->blockPos.y),
                    static_cast<f32>(targetedBlock->blockPos.z),
                };
                if (paintBrushMode_ == PaintBrushMode::Block) {
                    const f32 x0 = bp.x + b.minX - 0.008f, y0 = bp.y + b.minY - 0.008f, z0 = bp.z + b.minZ - 0.008f;
                    const f32 x1 = bp.x + b.maxX + 0.008f, y1 = bp.y + b.maxY + 0.008f, z1 = bp.z + b.maxZ + 0.008f;
                    pushEdge({x0, y0, z0}, {x1, y0, z0}, prevCol);
                    pushEdge({x1, y0, z0}, {x1, y0, z1}, prevCol);
                    pushEdge({x1, y0, z1}, {x0, y0, z1}, prevCol);
                    pushEdge({x0, y0, z1}, {x0, y0, z0}, prevCol);
                    pushEdge({x0, y1, z0}, {x1, y1, z0}, prevCol);
                    pushEdge({x1, y1, z0}, {x1, y1, z1}, prevCol);
                    pushEdge({x1, y1, z1}, {x0, y1, z1}, prevCol);
                    pushEdge({x0, y1, z1}, {x0, y1, z0}, prevCol);
                    pushEdge({x0, y0, z0}, {x0, y1, z0}, prevCol);
                    pushEdge({x1, y0, z0}, {x1, y1, z0}, prevCol);
                    pushEdge({x1, y0, z1}, {x1, y1, z1}, prevCol);
                    pushEdge({x0, y0, z1}, {x0, y1, z1}, prevCol);
                } else {
                    const u8 faceDir = faceDirFromNormal(targetedBlock->faceNormal);
                    if (faceDir < 6U) {
                        const glm::vec3 hitWorld = aimOrigin + aimDir * targetedBlock->distance;
                        i32 px = 0, py = 0;
                        hitPointToPaintPixel(hitWorld - bp, b, faceDir, px, py);
                        const PaintPixelRect r = computeBrushPixelRect(paintBrushMode_, px, py);
                        constexpr f32 kInvRes = 1.0f / static_cast<f32>(kPaintFaceRes);
                        const f32 u0 = static_cast<f32>(r.x0) * kInvRes;
                        const f32 u1 = static_cast<f32>(r.x1) * kInvRes;
                        const f32 v0 = static_cast<f32>(r.y0) * kInvRes;
                        const f32 v1 = static_cast<f32>(r.y1) * kInvRes;
                        const glm::vec3 q0 = bp + paintFaceLocalPos(b, faceDir, u0, v1, 0.0085f);
                        const glm::vec3 q1 = bp + paintFaceLocalPos(b, faceDir, u1, v1, 0.0085f);
                        const glm::vec3 q2 = bp + paintFaceLocalPos(b, faceDir, u1, v0, 0.0085f);
                        const glm::vec3 q3 = bp + paintFaceLocalPos(b, faceDir, u0, v0, 0.0085f);
                        pushEdge(q0, q1, prevCol);
                        pushEdge(q1, q2, prevCol);
                        pushEdge(q2, q3, prevCol);
                        pushEdge(q3, q0, prevCol);
                        if (sw.isEraser()) {
                            pushEdge(q0, q2, prevCol);
                            pushEdge(q1, q3, prevCol);
                        }
                    }
                }
            } else if (activeItem.isBlock()) {
                ResolvedBlockPlacement prev = resolveBlockPlacement(*targetedBlock, aimOrigin, aimDir, activeItem.block);
                if (!prev.isMerge && isHalfYShifted(prev.block)) {
                    const BlockId belowB = world_->getBlock(prev.targetPos.x, prev.targetPos.y - 1, prev.targetPos.z);
                    if (isSolidBlock(belowB) && blockLocalBounds(belowB).maxY > 0.501f) {
                        prev.block = clearHalfYShift(prev.block);
                    }
                }
                if (!isFullBlock(activeItem.block) || isHalfYShifted(prev.block)) {
                    const glm::ivec3 tp = prev.targetPos;
                    const glm::vec3 baseP{static_cast<f32>(tp.x), static_cast<f32>(tp.y), static_cast<f32>(tp.z)};
                    const glm::vec4 pCol{1.0f, 1.0f, 1.0f, 0.48f};

                    auto pushWireBox = [&](const BlockLocalBounds& pb) {
                        const f32 x0 = baseP.x + pb.minX - 0.002f;
                        const f32 y0 = baseP.y + pb.minY - 0.002f;
                        const f32 z0 = baseP.z + pb.minZ - 0.002f;
                        const f32 x1 = baseP.x + pb.maxX + 0.002f;
                        const f32 y1 = baseP.y + pb.maxY + 0.002f;
                        const f32 z1 = baseP.z + pb.maxZ + 0.002f;
                        pushEdge({x0, y0, z0}, {x1, y0, z0}, pCol);
                        pushEdge({x1, y0, z0}, {x1, y0, z1}, pCol);
                        pushEdge({x1, y0, z1}, {x0, y0, z1}, pCol);
                        pushEdge({x0, y0, z1}, {x0, y0, z0}, pCol);
                        pushEdge({x0, y1, z0}, {x1, y1, z0}, pCol);
                        pushEdge({x1, y1, z0}, {x1, y1, z1}, pCol);
                        pushEdge({x1, y1, z1}, {x0, y1, z1}, pCol);
                        pushEdge({x0, y1, z1}, {x0, y1, z0}, pCol);
                        pushEdge({x0, y0, z0}, {x0, y1, z0}, pCol);
                        pushEdge({x1, y0, z0}, {x1, y1, z0}, pCol);
                        pushEdge({x1, y0, z1}, {x1, y1, z1}, pCol);
                        pushEdge({x0, y0, z1}, {x0, y1, z1}, pCol);
                    };

                    if (isRoof(prev.block) || isWall(prev.block) || isPillar(prev.block) || isStair(prev.block)) {
                        const BlockId bN = world_->getBlock(tp.x, tp.y, tp.z - 1);
                        const BlockId bS = world_->getBlock(tp.x, tp.y, tp.z + 1);
                        const BlockId bW = world_->getBlock(tp.x - 1, tp.y, tp.z);
                        const BlockId bE = world_->getBlock(tp.x + 1, tp.y, tp.z);
                        const BlockBoxList boxes = isRoof(prev.block)
                            ? resolveRoofCollisionBoxes(prev.block, resolveDirectionalCorner(prev.block, bN, bS, bW, bE))
                            : (isWall(prev.block)
                                ? resolveWallBoxes(prev.block, bN, bS, bW, bE)
                                : (isPillar(prev.block)
                                    ? resolvePillarBoxes(prev.block, bN, bS, bW, bE)
                                    : resolveStairCollisionBoxes(prev.block, resolveDirectionalCorner(prev.block, bN, bS, bW, bE))));
                        for (u8 bi = 0U; bi < boxes.count; ++bi) {
                            pushWireBox(boxes.boxes[bi]);
                        }
                    } else {
                        pushWireBox(blockLocalBounds(prev.block));
                    }
                }
            }
        }
        if (schematicMode_) {
            const glm::vec3 bMin{0.0f, 1.0f, 0.0f};
            const glm::vec3 bMax{24.0f, 25.0f, 24.0f};
            const glm::vec4 padCol{1.0f, 1.0f, 1.0f, 0.72f};
            const glm::vec4 topCol{1.0f, 1.0f, 1.0f, 0.28f};
            pushEdge({bMin.x, bMin.y, bMin.z}, {bMax.x, bMin.y, bMin.z}, padCol);
            pushEdge({bMax.x, bMin.y, bMin.z}, {bMax.x, bMin.y, bMax.z}, padCol);
            pushEdge({bMax.x, bMin.y, bMax.z}, {bMin.x, bMin.y, bMax.z}, padCol);
            pushEdge({bMin.x, bMin.y, bMax.z}, {bMin.x, bMin.y, bMin.z}, padCol);
            pushEdge({bMin.x, bMax.y, bMin.z}, {bMax.x, bMax.y, bMin.z}, topCol);
            pushEdge({bMax.x, bMax.y, bMin.z}, {bMax.x, bMax.y, bMax.z}, topCol);
            pushEdge({bMax.x, bMax.y, bMax.z}, {bMin.x, bMax.y, bMax.z}, topCol);
            pushEdge({bMin.x, bMax.y, bMax.z}, {bMin.x, bMax.y, bMin.z}, topCol);
            pushEdge({bMin.x, bMin.y, bMin.z}, {bMin.x, bMax.y, bMin.z}, topCol);
            pushEdge({bMax.x, bMin.y, bMin.z}, {bMax.x, bMax.y, bMin.z}, topCol);
            pushEdge({bMax.x, bMin.y, bMax.z}, {bMax.x, bMax.y, bMax.z}, topCol);
            pushEdge({bMin.x, bMin.y, bMax.z}, {bMin.x, bMax.y, bMax.z}, topCol);
        }

        // Live 3D wireframe preview for Top-Down Architect Mode ([M]: SCHEMATIC & FLATLAND only)
        if (topDownMode_) {
                auto pushFlatBox = [&](f32 x0, f32 z0, f32 x1, f32 z1, f32 y0, f32 y1, const glm::vec4& col) {
                    pushEdge({x0, y0, z0}, {x1, y0, z0}, col);
                    pushEdge({x1, y0, z0}, {x1, y0, z1}, col);
                    pushEdge({x1, y0, z1}, {x0, y0, z1}, col);
                    pushEdge({x0, y0, z1}, {x0, y0, z0}, col);
                    if (y1 > y0 + 0.05f) {
                        pushEdge({x0, y1, z0}, {x1, y1, z0}, col);
                        pushEdge({x1, y1, z0}, {x1, y1, z1}, col);
                        pushEdge({x1, y1, z1}, {x0, y1, z1}, col);
                        pushEdge({x0, y1, z1}, {x0, y1, z0}, col);
                        pushEdge({x0, y0, z0}, {x0, y1, z0}, col);
                        pushEdge({x1, y0, z0}, {x1, y1, z0}, col);
                        pushEdge({x1, y0, z1}, {x1, y1, z1}, col);
                        pushEdge({x0, y0, z1}, {x0, y1, z1}, col);
                    }
                };
                auto pushWallRibbon = [&](const glm::ivec3& a, const glm::ivec3& b, const glm::vec4& col, StructureKind kind) {
                    const glm::vec2 pa{static_cast<f32>(a.x) + 0.5f, static_cast<f32>(a.z) + 0.5f};
                    const glm::vec2 pb{static_cast<f32>(b.x) + 0.5f, static_cast<f32>(b.z) + 0.5f};
                    const glm::vec2 d = pb - pa;
                    const f32 len = std::sqrt(d.x * d.x + d.y * d.y);
                    const f32 yLine = static_cast<f32>(a.y) + 0.15f;
                    const f32 yTop = static_cast<f32>(a.y) + ((kind == StructureKind::MedievalCastle) ? 6.0f : 2.2f);
                    if (len < 1e-3f) return;
                    if (kind == StructureKind::MedievalCastle) {
                        const glm::vec2 perp{-d.y / len * 1.65f, d.x / len * 1.65f};
                        pushEdge({pa.x + perp.x, yLine, pa.y + perp.y}, {pb.x + perp.x, yLine, pb.y + perp.y}, col);
                        pushEdge({pa.x - perp.x, yLine, pa.y - perp.y}, {pb.x - perp.x, yLine, pb.y - perp.y}, col);
                        pushEdge({pa.x + perp.x, yTop, pa.y + perp.y}, {pb.x + perp.x, yTop, pb.y + perp.y}, glm::vec4{col.r, col.g, col.b, col.a * 0.45f});
                        pushEdge({pa.x - perp.x, yTop, pa.y - perp.y}, {pb.x - perp.x, yTop, pb.y - perp.y}, glm::vec4{col.r, col.g, col.b, col.a * 0.45f});
                    } else {
                        pushEdge({pa.x, yLine, pa.y}, {pb.x, yLine, pb.y}, col);
                        pushEdge({pa.x, yTop, pa.y}, {pb.x, yTop, pb.y}, glm::vec4{col.r, col.g, col.b, col.a * 0.45f});
                    }
                };
                auto colorForKind = [](StructureKind k, f32 alpha) noexcept -> glm::vec4 {
                    switch (k) {
                        case StructureKind::Farmland:        return glm::vec4{0.48f, 0.94f, 0.36f, alpha};
                        case StructureKind::MedievalVillage: return glm::vec4{1.00f, 0.72f, 0.28f, alpha};
                        case StructureKind::MedievalCastle:  return glm::vec4{0.35f, 0.92f, 1.00f, alpha};
                    }
                    return glm::vec4{0.35f, 0.92f, 1.00f, alpha};
                };

                const glm::vec4 nodeCol = colorForKind(architectTool_, 0.95f);
                const glm::vec4 wallCol = colorForKind(architectTool_, 0.88f);
                const glm::vec4 snapCol{0.25f, 1.0f, 0.45f, 0.98f};
                const glm::vec4 dragCol{1.0f, 0.86f, 0.22f, 0.98f};
                const f32 y0 = static_cast<f32>(topDownBaseY_) + 0.08f;
                const f32 yTower = static_cast<f32>(topDownBaseY_) + ((architectTool_ == StructureKind::MedievalCastle) ? 9.0f : 3.2f);
                const f32 nodeHalf = (architectTool_ == StructureKind::MedievalCastle) ? 2.0f : 0.8f;

                const auto hov = pickTopDownGridCell();

                // 1) Persistent editable wireframe + draggable node handles for EVERY placed stroke!
                const auto& committed = structureHistory_.activeStrokes();
                for (std::size_t si = 0; si < committed.size(); ++si) {
                    const ZoneStroke& st = committed[si].stroke;
                    const bool isDraggingThis = activeNodeDrag_.has_value() && activeNodeDrag_->strokeIndex == si;
                    const bool isSelected = selectedStrokeIndex_.has_value() && *selectedStrokeIndex_ == si;
                    const glm::vec4 segCol = isDraggingThis ? dragCol : colorForKind(st.kind, isSelected ? 0.85f : 0.52f);
                    const glm::vec4 baseHCol = colorForKind(st.kind, isSelected ? 0.95f : 0.72f);
                    const f32 stH = (st.kind == StructureKind::MedievalCastle) ? 9.0f : 3.0f;
                    const f32 stHalf = (st.kind == StructureKind::MedievalCastle) ? 2.0f : 1.0f;

                    if (st.waypoints.size() >= 2U) {
                        auto nodePos = [&](std::size_t ni) noexcept -> glm::ivec3 {
                            if (isDraggingThis && !activeNodeDrag_->isRectStroke && activeNodeDrag_->nodeIndex == ni) {
                                return activeNodeDrag_->currentPos;
                            }
                            return st.waypoints[ni];
                        };
                        for (std::size_t ni = 0; ni < st.waypoints.size(); ++ni) {
                            const glm::ivec3 np = nodePos(ni);
                            bool isHovered = false;
                            if (hov.has_value() && architectWaypoints_.empty() && !activeNodeDrag_.has_value()) {
                                const i32 dx = hov->x - np.x;
                                const i32 dz = hov->z - np.z;
                                isHovered = (dx * dx + dz * dz <= 9);
                            }
                            const bool isDraggedNode = isDraggingThis && !activeNodeDrag_->isRectStroke && activeNodeDrag_->nodeIndex == ni;
                            const glm::vec4 hCol = (isDraggedNode || isHovered) ? dragCol : baseHCol;
                            const f32 ny0 = static_cast<f32>(np.y) + 0.08f;
                            pushFlatBox(
                                static_cast<f32>(np.x) - stHalf, static_cast<f32>(np.z) - stHalf,
                                static_cast<f32>(np.x) + stHalf + 1.0f, static_cast<f32>(np.z) + stHalf + 1.0f,
                                ny0, ny0 + stH, hCol);
                            if (ni + 1 < st.waypoints.size()) {
                                pushWallRibbon(np, nodePos(ni + 1), segCol, st.kind);
                            } else if ((st.closedLoop || st.kind != StructureKind::MedievalCastle) && st.waypoints.size() >= 3U) {
                                pushWallRibbon(np, nodePos(0U), segCol, st.kind);
                            }
                        }
                    } else {
                        glm::ivec3 c0 = st.startCorner;
                        glm::ivec3 c1 = st.endCorner;
                        if (isDraggingThis && activeNodeDrag_->isRectStroke) {
                            if (activeNodeDrag_->nodeIndex == 0U) c0 = activeNodeDrag_->currentPos;
                            else c1 = activeNodeDrag_->currentPos;
                        }
                        const i32 rx0 = std::min(c0.x, c1.x);
                        const i32 rx1 = std::max(c0.x, c1.x);
                        const i32 rz0 = std::min(c0.z, c1.z);
                        const i32 rz1 = std::max(c0.z, c1.z);
                        const f32 ry0 = static_cast<f32>(std::min(c0.y, c1.y)) + 0.08f;
                        pushFlatBox(
                            static_cast<f32>(rx0), static_cast<f32>(rz0),
                            static_cast<f32>(rx1 + 1), static_cast<f32>(rz1 + 1),
                            ry0, ry0 + stH, segCol);
                        pushFlatBox(
                            static_cast<f32>(c0.x - 1), static_cast<f32>(c0.z - 1),
                            static_cast<f32>(c0.x + 2), static_cast<f32>(c0.z + 2),
                            ry0, ry0 + stH + 0.4f, isSelected ? dragCol : baseHCol);
                        pushFlatBox(
                            static_cast<f32>(c1.x - 1), static_cast<f32>(c1.z - 1),
                            static_cast<f32>(c1.x + 2), static_cast<f32>(c1.z + 2),
                            ry0, ry0 + stH + 0.4f, isSelected ? dragCol : baseHCol);
                    }
                }

                // 2) Active new polyline stroke being drawn
                for (std::size_t i = 0; i < architectWaypoints_.size(); ++i) {
                    const glm::ivec3& n = architectWaypoints_[i];
                    pushFlatBox(
                        static_cast<f32>(n.x) - nodeHalf, static_cast<f32>(n.z) - nodeHalf,
                        static_cast<f32>(n.x) + nodeHalf + 1.0f, static_cast<f32>(n.z) + nodeHalf + 1.0f,
                        y0, yTower, (i == 0U && architectWaypoints_.size() >= 3U) ? snapCol : nodeCol);
                    if (i + 1 < architectWaypoints_.size()) {
                        pushWallRibbon(architectWaypoints_[i], architectWaypoints_[i + 1], wallCol, architectTool_);
                    }
                }

                if (hov.has_value() && !activeNodeDrag_.has_value()) {
                    bool snappingFirst = false;
                    if (architectWaypoints_.size() >= 3U) {
                        const glm::ivec3 f0 = architectWaypoints_.front();
                        const i32 dx = hov->x - f0.x;
                        const i32 dz = hov->z - f0.z;
                        snappingFirst = (dx * dx + dz * dz <= 4);
                    }
                    const glm::ivec3 target = snappingFirst ? architectWaypoints_.front() : *hov;
                    const glm::vec4 curCol = snappingFirst ? snapCol : glm::vec4{1.0f, 0.92f, 0.35f, 0.95f};
                    pushFlatBox(
                        static_cast<f32>(target.x) - nodeHalf, static_cast<f32>(target.z) - nodeHalf,
                        static_cast<f32>(target.x) + nodeHalf + 1.0f, static_cast<f32>(target.z) + nodeHalf + 1.0f,
                        y0, y0 + 0.02f, curCol);
                    if (!architectWaypoints_.empty()) {
                        pushWallRibbon(architectWaypoints_.back(), target, curCol, architectTool_);
                    }
                }
        }

        // Live 3D wireframe preview box while dragging a Zone ([G] corner 1 -> corner 2)
        if (zoneDragStart_.has_value() && world_) {
                glm::ivec3 curPick{
                    static_cast<i32>(std::floor(playerPos_.x)),
                    zoneDragStart_->y,
                    static_cast<i32>(std::floor(playerPos_.z)),
                };
                if (const auto hit = world_->raycastBlock(playerEyePos(), playerLookDir(), 32.0f); hit.has_value()) {
                    curPick = hit->blockPos + hit->faceNormal;
                }
                const i32 zx0 = std::min(zoneDragStart_->x, curPick.x);
                const i32 zx1 = std::max(zoneDragStart_->x, curPick.x);
                const i32 zz0 = std::min(zoneDragStart_->z, curPick.z);
                const i32 zz1 = std::max(zoneDragStart_->z, curPick.z);
                const bool validSz = (zx1 - zx0 + 1) >= 6 && (zz1 - zz0 + 1) >= 6;
                const glm::vec4 zCol = validSz
                    ? glm::vec4{0.35f, 0.95f, 1.0f, 0.92f}
                    : glm::vec4{1.0f, 0.45f, 0.25f, 0.92f};
                const glm::vec3 zMin{static_cast<f32>(zx0), static_cast<f32>(zoneDragStart_->y), static_cast<f32>(zz0)};
                const glm::vec3 zMax{static_cast<f32>(zx1 + 1), static_cast<f32>(zoneDragStart_->y + 9), static_cast<f32>(zz1 + 1)};
                pushEdge({zMin.x, zMin.y, zMin.z}, {zMax.x, zMin.y, zMin.z}, zCol);
                pushEdge({zMax.x, zMin.y, zMin.z}, {zMax.x, zMin.y, zMax.z}, zCol);
                pushEdge({zMax.x, zMin.y, zMax.z}, {zMin.x, zMin.y, zMax.z}, zCol);
                pushEdge({zMin.x, zMin.y, zMax.z}, {zMin.x, zMin.y, zMin.z}, zCol);
                pushEdge({zMin.x, zMax.y, zMin.z}, {zMax.x, zMax.y, zMin.z}, zCol);
                pushEdge({zMax.x, zMax.y, zMin.z}, {zMax.x, zMax.y, zMax.z}, zCol);
                pushEdge({zMax.x, zMax.y, zMax.z}, {zMin.x, zMax.y, zMax.z}, zCol);
                pushEdge({zMin.x, zMax.y, zMax.z}, {zMin.x, zMax.y, zMin.z}, zCol);
                pushEdge({zMin.x, zMin.y, zMin.z}, {zMin.x, zMax.y, zMin.z}, zCol);
                pushEdge({zMax.x, zMin.y, zMin.z}, {zMax.x, zMax.y, zMin.z}, zCol);
                pushEdge({zMax.x, zMin.y, zMax.z}, {zMax.x, zMax.y, zMax.z}, zCol);
                pushEdge({zMin.x, zMin.y, zMax.z}, {zMin.x, zMax.y, zMax.z}, zCol);
            }
        if (showWindVectors_) {
            constexpr f32 kStepM = 10.0f;
            constexpr i32 kHalfGrid = 4; // 9x9 horizontal x 2 height layers = 162 3D wind vectors
            const f32 snapX = std::floor(cam.position.x / kStepM) * kStepM;
            const f32 snapZ = std::floor(cam.position.z / kStepM) * kStepM;

            auto pushWindArrow3D = [&](const glm::vec3& origin, const WindSample& ws) {
                const f32 spd = ws.localSpeedMs;
                glm::vec3 rgb{};
                if (spd < 4.5f) {
                    const f32 t = std::clamp(spd / 4.5f, 0.0f, 1.0f);
                    rgb = glm::mix(glm::vec3{0.22f, 0.58f, 1.0f}, glm::vec3{0.34f, 0.92f, 0.72f}, t);
                } else if (spd < 11.5f) {
                    const f32 t = std::clamp((spd - 4.5f) / 7.0f, 0.0f, 1.0f);
                    rgb = glm::mix(glm::vec3{0.34f, 0.92f, 0.72f}, glm::vec3{0.96f, 0.88f, 0.28f}, t);
                } else {
                    const f32 t = std::clamp((spd - 11.5f) / 8.0f, 0.0f, 1.0f);
                    rgb = glm::mix(glm::vec3{0.96f, 0.88f, 0.28f}, glm::vec3{1.0f, 0.34f, 0.18f}, t);
                }
                const glm::vec4 col{rgb, 0.92f};
                const glm::vec4 tailCol{rgb * 0.75f, 0.45f};

                const glm::vec3 dir{ws.globalFlowDirXZ.x, 0.0f, ws.globalFlowDirXZ.y};
                const glm::vec3 perp{-dir.z, 0.0f, dir.x};
                const f32 arrowLen = std::clamp(spd * 0.46f, 0.45f, 8.2f);
                const glm::vec3 tip = origin + dir * arrowLen;
                const f32 headLen = std::clamp(arrowLen * 0.28f, 0.22f, 1.15f);
                const f32 headW = headLen * 0.52f;

                debugLines_.push_back(DebugLineVertex{origin, tailCol});
                debugLines_.push_back(DebugLineVertex{tip, col});
                const glm::vec3 headBase = tip - dir * headLen;
                debugLines_.push_back(DebugLineVertex{tip, col});
                debugLines_.push_back(DebugLineVertex{headBase + perp * headW, col});
                debugLines_.push_back(DebugLineVertex{tip, col});
                debugLines_.push_back(DebugLineVertex{headBase - perp * headW, col});
            };

            for (i32 gz = -kHalfGrid; gz <= kHalfGrid; ++gz) {
                for (i32 gx = -kHalfGrid; gx <= kHalfGrid; ++gx) {
                    const f32 wx = snapX + static_cast<f32>(gx) * kStepM;
                    const f32 wz = snapZ + static_cast<f32>(gz) * kStepM;
                    const f32 groundY = heightFn(wx, wz);

                    const glm::vec3 lowPos{wx, groundY + 2.5f, wz};
                    pushWindArrow3D(lowPos, windSystem_.sampleAt(lowPos, elapsedSec_, heightFn, solidFn));

                    const glm::vec3 highPos{wx, groundY + 18.0f, wz};
                    pushWindArrow3D(highPos, windSystem_.sampleAt(highPos, elapsedSec_, heightFn, solidFn));
                }
            }
        }

        // Render 3D wireframe beacon for placed Heat Emitters only when [K] thermal debug view is enabled
        if (showThermalDebug_) {
            auto pushCross3D = [&](const glm::vec3& c, f32 r, const glm::vec4& col) {
                debugLines_.push_back(DebugLineVertex{c - glm::vec3{r, 0.0f, 0.0f}, col});
                debugLines_.push_back(DebugLineVertex{c + glm::vec3{r, 0.0f, 0.0f}, col});
                debugLines_.push_back(DebugLineVertex{c - glm::vec3{0.0f, r, 0.0f}, col});
                debugLines_.push_back(DebugLineVertex{c + glm::vec3{0.0f, r, 0.0f}, col});
                debugLines_.push_back(DebugLineVertex{c - glm::vec3{0.0f, 0.0f, r}, col});
                debugLines_.push_back(DebugLineVertex{c + glm::vec3{0.0f, 0.0f, r}, col});
            };

            for (const HeatEmitter& em : thermoSystem_.emitters()) {
                const glm::vec3 c = glm::vec3(em.blockPos) + glm::vec3{0.5f};
                pushCross3D(c, 0.65f, glm::vec4{1.0f, 0.55f, 0.12f, 0.98f});
                pushCross3D(c + glm::vec3{0.0f, 0.35f, 0.0f}, 0.32f, glm::vec4{1.0f, 0.92f, 0.55f, 0.98f});
            }
        }

        thermalCubes_.clear();
        if (showThermalDebug_ && thermoSystem_.isInitialized()) {
            // FLIR Thermal-Camera Palette: Deep Blue (Freezing) -> Cyan -> Green -> Yellow -> Red -> White (Hot Core)
            auto tempToThermalColor = [](f32 tempC) noexcept -> glm::vec3 {
                if (tempC < 0.0f) {
                    const f32 t = std::clamp((tempC + 18.0f) / 18.0f, 0.0f, 1.0f);
                    return glm::mix(glm::vec3{0.08f, 0.18f, 0.96f}, glm::vec3{0.14f, 0.76f, 1.0f}, t);
                }
                if (tempC < 18.0f) {
                    const f32 t = std::clamp(tempC / 18.0f, 0.0f, 1.0f);
                    return glm::mix(glm::vec3{0.14f, 0.76f, 1.0f}, glm::vec3{0.22f, 0.90f, 0.42f}, t);
                }
                if (tempC < 32.0f) {
                    const f32 t = std::clamp((tempC - 18.0f) / 14.0f, 0.0f, 1.0f);
                    return glm::mix(glm::vec3{0.22f, 0.90f, 0.42f}, glm::vec3{1.0f, 0.86f, 0.14f}, t);
                }
                if (tempC < 65.0f) {
                    const f32 t = std::clamp((tempC - 32.0f) / 33.0f, 0.0f, 1.0f);
                    return glm::mix(glm::vec3{1.0f, 0.86f, 0.14f}, glm::vec3{1.0f, 0.20f, 0.08f}, t);
                }
                const f32 t = std::clamp((tempC - 65.0f) / 90.0f, 0.0f, 1.0f);
                return glm::mix(glm::vec3{1.0f, 0.20f, 0.08f}, glm::vec3{1.0f, 0.97f, 0.86f}, t);
            };

            const glm::ivec3 orig = thermoSystem_.gridOrigin();
            const glm::vec3 gridCenter{
                static_cast<f32>(orig.x) + static_cast<f32>(ThermoSystem::kGridX) * 0.5f,
                static_cast<f32>(orig.y) + static_cast<f32>(ThermoSystem::kGridY) * 0.5f,
                static_cast<f32>(orig.z) + static_cast<f32>(ThermoSystem::kGridZ) * 0.5f,
            };
            const glm::vec3 gridHalf{
                static_cast<f32>(ThermoSystem::kGridX) * 0.5f,
                static_cast<f32>(ThermoSystem::kGridY) * 0.5f,
                static_cast<f32>(ThermoSystem::kGridZ) * 0.5f,
            };

            for (i32 ly = 1; ly < ThermoSystem::kGridY - 1; ++ly) {
                for (i32 lz = 1; lz < ThermoSystem::kGridZ - 1; ++lz) {
                    for (i32 lx = 1; lx < ThermoSystem::kGridX - 1; ++lx) {
                        if (isSolidBlock(thermoSystem_.cellBlockAt(lx, ly, lz))) {
                            continue;
                        }
                        const glm::vec3 cellPos{
                            static_cast<f32>(orig.x + lx) + 0.5f,
                            static_cast<f32>(orig.y + ly) + 0.5f,
                            static_cast<f32>(orig.z + lz) + 0.5f,
                        };
                        const glm::vec3 diff = cellPos - cam.position;
                        const f32 distSq = glm::dot(diff, diff);
                        if (distSq < 1.5f * 1.5f) {
                            continue;
                        }

                        const f32 tC = thermoSystem_.cellTempAt(lx, ly, lz);
                        const f32 heatExcess = std::abs(tC - hudThermo.ambientTempC);

                        // Smooth fade near the outer boundary of the 48x32x48 thermo grid
                        const glm::vec3 rel = glm::abs(cellPos - gridCenter) / gridHalf;
                        const f32 edgeT = std::max({rel.x, rel.y, rel.z});
                        const f32 edgeFade = 1.0f - std::clamp((edgeT - 0.78f) / 0.22f, 0.0f, 1.0f);

                        if (heatExcess >= 1.5f) {
                            // Full 1x1x1 voxel resolution for thermal plumes, cold sinks & heated rooms (translucent!)
                            const f32 intensity = std::clamp((heatExcess - 1.5f) / 30.0f, 0.0f, 1.0f);
                            const f32 alpha = (0.075f + intensity * 0.26f) * std::max(edgeFade, 0.25f);
                            thermalCubes_.push_back(ThermalCubeInstance{
                                glm::vec4{cellPos, 0.96f},
                                glm::vec4{tempToThermalColor(tC), alpha},
                            });
                        } else if ((lx & 3) == 0 && (ly & 3) == 0 && (lz & 3) == 0) {
                            // Ultra-sheer 4x4x4 ambient air volume so stacked layers stay crystal clear!
                            const f32 alpha = 0.022f * edgeFade;
                            if (alpha > 0.003f) {
                                thermalCubes_.push_back(ThermalCubeInstance{
                                    glm::vec4{cellPos, 3.88f},
                                    glm::vec4{tempToThermalColor(tC), alpha},
                                });
                            }
                        }
                    }
                }
            }

            // Sort back-to-front so overlapping translucent 3D heatmap voxels & particles blend cleanly!
        }

        // Update 3D Voronoi block fracture shards, Local Dynamic Voxel Water & 10-Stage Rice Crops
        if (!isPaused) {
            settlementScanTimerSec_ += dt;
            if (settlementScanTimerSec_ >= 0.85f) {
                settlementScanTimerSec_ = 0.0f;
                updateAutoWorldSettlements();
            }
            updateVoronoiShards(fractureShards_, dt, blockFn, fractureRenderVerts_);
            const WeatherFrameState& curWeather = weatherSystem_.state();
            const f32 cropRainInt = (lastLocalPrecipKind_ == LocalPrecipKind::Rain ||
                                     lastLocalPrecipKind_ == LocalPrecipKind::Sleet)
                ? curWeather.precipIntensity01
                : 0.0f;
            cropSystem_.step(
                dt,
                skyState.sunDir.y,
                soilSystem_,
                blockFn,
                biomeFn,
                [this](i32 bx, i32 by, i32 bz) noexcept { return isSoilNearWater(bx, by, bz); },
                [this](const glm::vec3& p) noexcept { return thermoSystem_.sampleGridTempC(p, smoothedAirTempC_); },
                seasonState.cropGrowthMul,
                cropRainInt,
                [this](i32 bx, i32 by, i32 bz) noexcept { return world_->isSkyExposed(bx, by, bz); });
            const auto macroWaterFn = [this](f32 wx, f32 wz) { return world_->sampleWaterForce(wx, wz); };
            dynamicWater_.step(
                dt,
                blockFn,
                macroWaterFn,
                config_.world.terrain.seaLevelY);
            if (dynamicWater_.isDirty()) {
                renderer_->updateDynamicWaterMesh(dynamicWater_.buildMesh(blockFn, macroWaterFn));
                dynamicWater_.clearDirty();
            }
        }
        if (isPaused) {
            fractureRenderVerts_.clear();
        }
        cropSystem_.appendRenderVertices(fractureRenderVerts_, elapsedSec_, hudWind.globalFlowDirXZ, hudWind.localSpeedMs);

        // Update Dynamic Weather, Rain/Snow Precipitation, SnowPads & Fire/Seasonal Particles
        if (!isPaused) {
            weatherSystem_.update(dt, seasonState, hudBiome, hudThermo.airTempC);
            skyState.weatherParams = weatherSystem_.state().shaderParams();
            updateWeatherPrecipitationAndSnowPads(dt, hudWind, hudBiome, hudThermo.airTempC);
            updateFireStartSession(dt, hudWind);
            updateCampfireParticles(dt, hudWind);
            const f32 wSnowRate = (lastLocalPrecipKind_ == LocalPrecipKind::Snow)
                ? weatherSystem_.state().precipIntensity01
                : ((lastLocalPrecipKind_ == LocalPrecipKind::Sleet) ? (weatherSystem_.state().precipIntensity01 * 0.45f) : 0.0f);
            updateSeasonalParticles(dt, seasonState, hudWind, hudBiome, wSnowRate);
        }
        // Vintage Story Ground Storage / Wall-Lean live wireframe slot preview (while holding Shift with a placeable item)
        groundPlacementPrompt_.clear();
        if (gameState_ == GameState::Playing && !topDownMode_ && !paintMenuOpen_ && !radialWheelOpen_ && !worldMapOpen_) {
            const bool shiftNow = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0U;
            const HotbarItem curHeld = activeHeldHotbarItem();
            if (shiftNow && canPlaceItemOnGround(curHeld)) {
                const GroundPlacementPreview prev = evalHeldGroundPlacementPreview();
                if (prev.valid) {
                    groundPlacementPrompt_ = std::string("[SHIFT+RMB / V] ") + prev.promptLabel;
                    const glm::vec3 mn = prev.previewBoxMin;
                    const glm::vec3 mxB = prev.previewBoxMax;
                    const glm::vec4 wc{1.0f, 1.0f, 1.0f, 0.62f};
                    auto addEdge = [&](const glm::vec3& a, const glm::vec3& b) {
                        debugLines_.push_back(DebugLineVertex{a, wc});
                        debugLines_.push_back(DebugLineVertex{b, wc});
                    };
                    const glm::vec3 c000{mn.x, mn.y, mn.z}, c100{mxB.x, mn.y, mn.z};
                    const glm::vec3 c010{mn.x, mxB.y, mn.z}, c110{mxB.x, mxB.y, mn.z};
                    const glm::vec3 c001{mn.x, mn.y, mxB.z}, c101{mxB.x, mn.y, mxB.z};
                    const glm::vec3 c011{mn.x, mxB.y, mxB.z}, c111{mxB.x, mxB.y, mxB.z};
                    addEdge(c000, c100); addEdge(c100, c101); addEdge(c101, c001); addEdge(c001, c000);
                    addEdge(c010, c110); addEdge(c110, c111); addEdge(c111, c011); addEdge(c011, c010);
                    addEdge(c000, c010); addEdge(c100, c110); addEdge(c101, c111); addEdge(c001, c011);
                } else if (prev.failReason != nullptr && prev.failReason[0] != '\0') {
                    groundPlacementPrompt_ = prev.failReason;
                }
            }
        }
        // Append slanted wind-driven rain streaks into debugLines_ (works identically on Vulkan 1.3 & OpenGL 4.6!)
        if (!rainDrops_.empty() && !playerEyesUnderwater_) {
            const f32 streakLen = 0.042f;
            const glm::vec4 headCol{0.78f, 0.86f, 0.96f, 0.52f};
            const glm::vec4 tailCol{0.72f, 0.82f, 0.94f, 0.14f};
            debugLines_.reserve(debugLines_.size() + rainDrops_.size() * 2U);
            for (const RainDropParticle& rd : rainDrops_) {
                const glm::vec3 tail = rd.pos - rd.vel * streakLen;
                debugLines_.push_back(DebugLineVertex{rd.pos, headCol});
                debugLines_.push_back(DebugLineVertex{tail, tailCol});
            }
        }
        for (const FireParticle& p : fireParticles_) {
            const f32 life = std::clamp(p.age / std::max(p.maxAge, 1e-4f), 0.0f, 1.0f);
            const f32 sz = p.startSize + (p.endSize - p.startSize) * life;
            glm::vec4 col{};
            if (p.kind == FireParticle::Kind::Flame) {
                // Blazing yellow-white core -> vibrant orange -> deep ember crimson tip
                glm::vec3 rgb{};
                if (life < 0.35f) {
                    rgb = glm::mix(glm::vec3{1.0f, 0.98f, 0.72f}, glm::vec3{1.0f, 0.56f, 0.10f}, life / 0.35f);
                } else {
                    rgb = glm::mix(glm::vec3{1.0f, 0.56f, 0.10f}, glm::vec3{0.85f, 0.14f, 0.03f}, (life - 0.35f) / 0.65f);
                }
                const f32 a = (1.0f - life * life) * 0.92f;
                col = glm::vec4{rgb, a};
            } else if (p.kind == FireParticle::Kind::Ember) {
                const glm::vec3 rgb = glm::mix(glm::vec3{1.0f, 0.85f, 0.35f}, glm::vec3{1.0f, 0.32f, 0.05f}, life);
                col = glm::vec4{rgb, (1.0f - life) * 0.96f};
            } else {
                // Soft rising charcoal-grey smoke puff fading out as it expands
                const f32 shade = 0.24f + life * 0.22f;
                const f32 a = std::sin(std::min(life * 3.14159f, 3.14159f)) * 0.42f * (1.0f - life * 0.5f);
                col = glm::vec4{shade, shade, shade + 0.02f, std::max(0.0f, a)};
            }
            thermalCubes_.push_back(ThermalCubeInstance{glm::vec4{p.pos, sz}, col});
        }
        for (const WaterBubble& b : waterBubbles_) {
            const f32 life = std::clamp(b.age / std::max(b.maxAge, 1e-4f), 0.0f, 1.0f);
            const f32 a = b.isSplash ? ((1.0f - life) * 0.65f) : ((1.0f - life * 0.35f) * 0.56f);
            const glm::vec3 rgb = b.isSplash ? glm::vec3{0.88f, 0.96f, 1.0f} : glm::vec3{0.76f, 0.93f, 1.0f};
            thermalCubes_.push_back(ThermalCubeInstance{glm::vec4{b.pos, b.size}, glm::vec4{rgb, a}});
        }
        for (const SeasonalParticle& sp : seasonalParticles_) {
            const f32 life = std::clamp(sp.age / std::max(sp.maxAge, 1e-4f), 0.0f, 1.0f);
            const f32 fadeIn = std::clamp(life * 8.0f, 0.0f, 1.0f);
            const f32 fadeOut = std::clamp((1.0f - life) * 4.5f, 0.0f, 1.0f);
            const f32 baseAlpha = (sp.kind == SeasonalParticle::Kind::Snowflake) ? 0.84f : 0.94f;
            thermalCubes_.push_back(ThermalCubeInstance{
                glm::vec4{sp.pos, sp.size},
                glm::vec4{sp.color, baseAlpha * fadeIn * fadeOut}});
        }

        if (!thermalCubes_.empty()) {
            std::sort(
                thermalCubes_.begin(),
                thermalCubes_.end(),
                [&](const ThermalCubeInstance& a, const ThermalCubeInstance& b) noexcept {
                    const glm::vec3 da = glm::vec3{a.posAndScale.x, a.posAndScale.y, a.posAndScale.z} - cam.position;
                    const glm::vec3 db = glm::vec3{b.posAndScale.x, b.posAndScale.y, b.posAndScale.z} - cam.position;
                    return glm::dot(da, da) > glm::dot(db, db);
                });
        }

        campfireRenderList_.clear();
        campfireRenderList_.reserve(campfires_.size());
        for (const CampfireEntity& cf : campfires_) {
            u8 stage = 0U;
            if (cf.fuel <= 0.04f) {
                stage = 2U; // Empty ash & charcoal only (all logs burned away!)
            } else if (cf.fuel <= 0.50f) {
                stage = 1U; // Low charred bottom logs only
            }
            campfireRenderList_.push_back(CampfireRenderInstance{cf.worldPos, cf.yawRad, cf.lit, stage, cf.charAmount});
        }

        placedTorchRenderList_.clear();
        placedTorchRenderList_.reserve(placedTorches_.size());
        for (const PlacedTorchEntity& pt : placedTorches_) {
            placedTorchRenderList_.push_back(PlacedTorchRenderInstance{pt.worldPos, pt.attachNormal, pt.lit});
        }

        // Update pure-CPU freshwater & saltwater schooling fish (O(1) cached-column queries -> zero main-thread river flight stutter!)
        if (!isPaused && world_) {
            const glm::vec3 fishFocus = topDownMode_ ? cam.position : playerPos_;
            const glm::vec3 playerBodyCenter = playerPos_ + glm::vec3{0.0f, 0.72f, 0.0f};
            const auto& cachedCols = world_->cachedColumns();
            auto sampleWaterFn = [this, &cachedCols](f32 wx, f32 wz) noexcept -> WaterForceSample {
                const i32 ix = static_cast<i32>(std::floor(wx));
                const i32 iz = static_cast<i32>(std::floor(wz));
                const ColumnCoord cc{floorDiv(ix, kChunkSize), floorDiv(iz, kChunkSize)};
                if (const auto it = cachedCols.find(cc); it != cachedCols.end() && it->second) {
                    const SurfaceColumn& col = *it->second;
                    const i32 lx = ix - cc.x * kChunkSize;
                    const i32 lz = iz - cc.z * kChunkSize;
                    const std::size_t idx = SurfaceColumn::indexOf(lx, lz);
                    WaterForceSample ws{};
                    ws.hasWater = (col.hasWater[idx] != 0U);
                    ws.isRiver = (col.isRiverBed[idx] != 0U) && ws.hasWater;
                    ws.isStream = (col.isRiverBrook[idx] != 0U);
                    ws.isPlungePool = (col.isPlungePool[idx] != 0U);
                    ws.waterSurfaceY = col.waterSurfaceY[idx];
                    ws.depth = col.waterDepth[idx];
                    ws.carvedBedY = col.surfaceFloatY[idx];
                    ws.flowVelocity = glm::vec3{col.waterFlowXZ[idx].x, 0.0f, col.waterFlowXZ[idx].y};
                    ws.poolType = col.waterPoolType[idx];
                    ws.foam = col.waterFoam[idx];
                    return ws;
                }
                return world_->sampleWaterForce(wx, wz);
            };
            auto sampleBiomeFn = [this, &cachedCols](f32 wx, f32 wz) noexcept -> BiomeId {
                const i32 ix = static_cast<i32>(std::floor(wx));
                const i32 iz = static_cast<i32>(std::floor(wz));
                const ColumnCoord cc{floorDiv(ix, kChunkSize), floorDiv(iz, kChunkSize)};
                if (const auto it = cachedCols.find(cc); it != cachedCols.end() && it->second) {
                    const i32 lx = ix - cc.x * kChunkSize;
                    const i32 lz = iz - cc.z * kChunkSize;
                    return it->second->biome[SurfaceColumn::indexOf(lx, lz)];
                }
                return world_->sampleBiomeAt(wx, wz);
            };
            auto isSolidFn = [this](i32 wx, i32 wy, i32 wz) noexcept { return isSolidBlock(world_->getBlock(wx, wy, wz)); };

            // Update Pure-CPU Player Acoustic / Stealth Radius System BEFORE FishSystem & BirdSystem!
            {
                auto mapAcousticStance = [](PlayerStance s) noexcept -> AcousticStance {
                    switch (s) {
                        case PlayerStance::Sneaking:  return AcousticStance::Sneaking;
                        case PlayerStance::Crouching: return AcousticStance::Crouching;
                        case PlayerStance::Prone:     return AcousticStance::Prone;
                        case PlayerStance::Swimming:  return AcousticStance::Swimming;
                        case PlayerStance::Diving:    return AcousticStance::Diving;
                        case PlayerStance::Climbing:  return AcousticStance::Climbing;
                        case PlayerStance::Standing:
                        default:                      return AcousticStance::Standing;
                    }
                };
                const i32 ux = static_cast<i32>(std::floor(playerPos_.x));
                const i32 uy = static_cast<i32>(std::floor(playerPos_.y - 0.12f));
                const i32 uz = static_cast<i32>(std::floor(playerPos_.z));
                BlockId underfoot = world_->getBlock(ux, uy, uz);
                if (!isSolidBlock(underfoot)) {
                    underfoot = world_->getBlock(ux, uy - 1, uz);
                }
                PlayerNoiseInput nIn{};
                nIn.pos = playerPos_;
                nIn.horizontalSpeed = std::hypot(playerVel_.x, playerVel_.z);
                nIn.stance = mapAcousticStance(playerStance_);
                nIn.sprinting = playerIsRunning_;
                nIn.onGround = playerOnGround_;
                nIn.inWater = playerInWater_;
                nIn.submerged = playerEyesUnderwater_ || playerDiving_;
                nIn.flying = playerFlyMode_;
                nIn.underfootBlock = underfoot;
                nIn.ambientWindSpeedMs = hudWind.globalSpeedMs + weatherSystem_.state().precipIntensity01 * 5.0f;
                soundSystem_.updatePlayerNoise(dt, nIn);

                // Emit sleek terrain-hugging monochrome 3D Ground Sound Ring & Expanding Action Pulses
                const bool isStealthStance =
                    (playerStance_ == PlayerStance::Sneaking ||
                     playerStance_ == PlayerStance::Crouching ||
                     playerStance_ == PlayerStance::Prone);
                const bool drawRing =
                    !hideHud_ && !topDownMode_ && gameState_ == GameState::Playing &&
                    (showSoundDebug_ ||
                     soundRingMode_ == SoundRingMode::Always ||
                     (soundRingMode_ == SoundRingMode::SneakOnly && isStealthStance));
                if (drawRing) {
                    auto sampleRingY = [&](f32 rx, f32 rz, f32 refY) noexcept -> f32 {
                        const i32 ix = static_cast<i32>(std::floor(rx));
                        const i32 iz = static_cast<i32>(std::floor(rz));
                        const i32 baseIy = static_cast<i32>(std::floor(refY));
                        // Check local voxel geometry first so ring hugs slabs, stairs, bridges & roofs
                        for (i32 y = baseIy + 2; y >= baseIy - 2; --y) {
                            const BlockId b = world_->getBlock(ix, y, iz);
                            if (isSolidBlock(b) && !isSolidBlock(world_->getBlock(ix, y + 1, iz))) {
                                return static_cast<f32>(y) + blockLocalBounds(b).maxY + 0.09f;
                            }
                        }
                        const ColumnCoord cc{floorDiv(ix, kChunkSize), floorDiv(iz, kChunkSize)};
                        if (const auto it = cachedCols.find(cc); it != cachedCols.end() && it->second) {
                            const SurfaceColumn& col = *it->second;
                            const std::size_t idx = SurfaceColumn::indexOf(ix - cc.x * kChunkSize, iz - cc.z * kChunkSize);
                            const f32 sy = (col.hasWater[idx] != 0U)
                                ? std::max(col.waterSurfaceY[idx], col.surfaceFloatY[idx])
                                : col.surfaceFloatY[idx];
                            if (std::abs(sy - refY) <= 4.5f) {
                                return sy + 0.09f;
                            }
                        }
                        return refY + 0.09f;
                    };

                    auto emitGroundRing = [&](const glm::vec3& center, f32 radiusM, const glm::vec4& color, bool dashed) {
                        constexpr int kSegs = 48;
                        constexpr f32 kStepAng = 6.28318530718f / static_cast<f32>(kSegs);
                        glm::vec3 prevPt{};
                        for (int s = 0; s <= kSegs; ++s) {
                            const f32 ang = static_cast<f32>(s) * kStepAng;
                            const f32 rx = center.x + std::cos(ang) * radiusM;
                            const f32 rz = center.z + std::sin(ang) * radiusM;
                            const glm::vec3 pt{rx, sampleRingY(rx, rz, center.y), rz};
                            if (s > 0 && (!dashed || ((s & 1) == 1))) {
                                debugLines_.push_back(DebugLineVertex{prevPt, color});
                                debugLines_.push_back(DebugLineVertex{pt, color});
                            }
                            prevPt = pt;
                        }
                    };

                    const f32 effR = soundSystem_.effectiveNoiseRadiusM();
                    if (effR > 0.35f) {
                        const f32 fadeIn = std::clamp((effR - 0.35f) / 0.85f, 0.0f, 1.0f);
                        const f32 lvl = soundSystem_.noiseLevel01();
                        const f32 ringAlpha = fadeIn * std::clamp(0.18f + 0.36f * lvl, 0.16f, 0.54f);
                        emitGroundRing(playerPos_, effR, glm::vec4{1.0f, 1.0f, 1.0f, ringAlpha}, false);
                        if (showSoundDebug_) {
                            const f32 rawR = soundSystem_.currentNoiseRadiusM();
                            if (rawR > effR + 0.25f) {
                                // Outer dashed ring showing unmasked radius before wind attenuation
                                emitGroundRing(playerPos_, rawR, glm::vec4{0.76f, 0.76f, 0.78f, 0.26f}, true);
                            }
                        }
                    }
                    // Expanding transient action pulse rings (landing thuds, axe chops, tree falls, splashes, combat)
                    for (const SoundPulse& p : soundSystem_.pulses()) {
                        if (p.intensity01 <= 0.04f || p.currentRadiusM <= 0.40f) {
                            continue;
                        }
                        const f32 pAlpha = std::clamp(0.56f * p.intensity01, 0.0f, 0.62f);
                        emitGroundRing(p.origin, p.currentRadiusM, glm::vec4{1.0f, 1.0f, 1.0f, pAlpha}, false);
                    }
                }
            }

            fishSystem_.update(
                dt,
                fishFocus,
                playerBodyCenter,
                playerInWater_,
                sampleWaterFn,
                sampleBiomeFn,
                isSolidFn,
                cam.forward(),
                &soundSystem_);

            // Update Counter-Direction Tug-of-War Fishing System (before buildRenderBuckets so hooked fish renders zero-lag!)
            const HotbarItem heldNow = activeHeldHotbarItem();
            const bool holdingRodNow =
                (equipAnimPhase_ == EquipAnimPhase::None) &&
                mouseCaptured_ && !radialWheelOpen_ && !topDownMode_ &&
                heldNow.isTool() && (heldNow.tool == ToolKind::FishingRod);

            FishingInput fIn{};
            fIn.holdingRod = holdingRodNow;
            fIn.castHold = rmbHeld_;
            fIn.castPressed = fishingRmbPressed_;
            fIn.castReleased = fishingRmbReleased_;
            fIn.reelHold = lmbHeld_;
            fIn.playerEyePos = playerEyePos();
            fIn.playerFeetPos = playerPos_;
            fIn.playerLookDir = playerLookDir();
            fIn.rodTipWorldPos = (renderer_ && renderer_->hasLastRodTipWorldPos())
                ? renderer_->lastRodTipWorldPos()
                : (fIn.playerEyePos + fIn.playerLookDir * 1.15f + glm::vec3{0.0f, 0.15f, 0.0f});
            fIn.windVelXZ = glm::vec2{hudWind.velocity.x, hudWind.velocity.z};
            fishingRmbPressed_ = false;
            fishingRmbReleased_ = false;

            fishingEvents_.clear();
            fishingSystem_.update(dt, fIn, fishSystem_, sampleWaterFn, sampleBiomeFn, isSolidFn, fishingEvents_);

            auto emitFishingSplash = [&](const glm::vec3& pos, f32 strength, int droplets) {
                waterRipples_[waterRippleCursor_] = glm::vec4{pos.x, pos.z, elapsedSec_, std::clamp(strength, 0.25f, 1.40f)};
                waterRippleCursor_ = (waterRippleCursor_ + 1U) % static_cast<u32>(PlayerRenderState::kMaxWaterRipples);
                waterRippleCount_ = std::min(waterRippleCount_ + 1U, static_cast<u32>(PlayerRenderState::kMaxWaterRipples));
                for (int k = 0; k < droplets; ++k) {
                    particleRng_ ^= (particleRng_ << 13U);
                    particleRng_ ^= (particleRng_ >> 17U);
                    particleRng_ ^= (particleRng_ << 5U);
                    const f32 r0 = static_cast<f32>(particleRng_ & 0xFFFFU) / 65536.0f;
                    const f32 r1 = static_cast<f32>((particleRng_ >> 16U) & 0xFFFFU) / 65536.0f;
                    const f32 ang = r0 * 6.2831853f;
                    const f32 spd = (0.55f + 1.45f * r1) * strength;
                    waterBubbles_.push_back(WaterBubble{
                        glm::vec3{pos.x + std::cos(ang) * 0.12f, pos.y + 0.04f, pos.z + std::sin(ang) * 0.12f},
                        glm::vec3{std::cos(ang) * spd, (1.1f + 1.9f * r1) * strength, std::sin(ang) * spd},
                        0.0f, 0.38f + 0.22f * r0, 0.055f + 0.035f * r1, pos.y, true,
                    });
                }
            };

            for (const FishingEvent& fev : fishingEvents_) {
                switch (fev.kind) {
                    case FishingEvent::Kind::BobberSplash:
                        emitFishingSplash(fev.worldPos, 0.72f, 6);
                        soundSystem_.emitPulse(fev.worldPos, 5.5f, SoundCategory::WaterSplash, false, 0.65f);
                        break;
                    case FishingEvent::Kind::FishNibble:
                        emitFishingSplash(fev.worldPos, 0.48f, 4);
                        break;
                    case FishingEvent::Kind::FishBite:
                        emitFishingSplash(fev.worldPos, 1.15f, 12);
                        cameraPunchPitch_ -= 1.35f;
                        break;
                    case FishingEvent::Kind::FishHooked:
                        emitFishingSplash(fev.worldPos, 1.25f, 14);
                        soundSystem_.emitPulse(fev.worldPos, 10.5f, SoundCategory::WaterSplash, false, 0.85f);
                        cameraPunchPitch_ += 1.65f;
                        showToast("HOOKED! TURN OPPOSITE THE FISH + HOLD [LMB] TO REEL!", 2.5f);
                        break;
                    case FishingEvent::Kind::FishThrashSplash:
                        emitFishingSplash(fev.worldPos, fev.intensity, 8);
                        break;
                    case FishingEvent::Kind::CaughtFish: {
                        const HotbarItem fishLoot = HotbarItem::fromResource(ToolKind::RawFish, 1U);
                        if (!addItemToHotbar(fishLoot)) {
                            for (HotbarItem& bs : survivalBackpack_) {
                                if (bs.sameItemKind(fishLoot) && bs.count < bs.maxStackSize()) {
                                    ++bs.count;
                                    break;
                                }
                                if (bs.isEmpty()) {
                                    bs = fishLoot;
                                    break;
                                }
                            }
                        }
                        showToast(fev.caught.formatBannerText(), 4.4f);
                        const glm::vec3 popCol = (fev.caught.rarity >= FishRarity::Rare)
                            ? glm::vec3{1.0f, 0.86f, 0.36f}
                            : glm::vec3{0.72f, 0.96f, 0.84f};
                        spawnFloatingDamagePopup(fev.worldPos + glm::vec3{0.0f, 0.35f, 0.0f}, "+1 RAW FISH", popCol, 2.2f);
                        break;
                    }
                    case FishingEvent::Kind::LineSnapped:
                        emitFishingSplash(fev.worldPos, 1.10f, 10);
                        showToast("LINE SNAPPED! RELEASE [LMB] WHEN TENSION PEAKS!", 3.0f);
                        break;
                    case FishingEvent::Kind::FishEscaped:
                        showToast("THE FISH ESCAPED TOO FAR!", 2.6f);
                        break;
                    case FishingEvent::Kind::MissedBite:
                        showToast("MISSED THE BITE! PRESS [RMB] FASTER!", 2.0f);
                        break;
                    case FishingEvent::Kind::CastLaunched:
                    case FishingEvent::Kind::Cancelled:
                    case FishingEvent::Kind::None:
                        break;
                }
            }
        }
        fishSystem_.buildRenderBuckets(fishRenderBuckets_);

        // Update pure-CPU Multi-Biome Bird Ecosystem (real TreeEntity canopy perches + chop-startle flush + wind thermals!)
        if (!isPaused && world_) {
            const glm::vec3 birdFocus = topDownMode_ ? cam.position : playerPos_;
            const glm::vec3 playerBodyCenter = playerPos_ + glm::vec3{0.0f, 0.90f, 0.0f};
            birdTreePerches_.clear();
            const auto treeView = registry_.view<const TreeEntity>();
            for (const auto [te, tree] : treeView.each()) {
                (void)te;
                if (tree.stumpOnly) continue;
                const glm::vec2 dXZ{tree.basePos.x - birdFocus.x, tree.basePos.z - birdFocus.z};
                if (glm::dot(dXZ, dXZ) > 85.0f * 85.0f) continue;
                glm::vec3 perchPos = tree.basePos + glm::vec3{0.0f, std::max(3.5f, tree.treeHeight * 0.84f), 0.0f};
                if (!tree.foliage.empty()) {
                    const FoliageInstanceData& crown = tree.foliage[tree.foliage.size() / 2U];
                    perchPos = glm::vec3{crown.centerAndRadius.x, crown.centerAndRadius.y + crown.centerAndRadius.w * 0.65f, crown.centerAndRadius.z};
                }
                birdTreePerches_.push_back(BirdTreePerch{
                    tree.key,
                    perchPos,
                    std::max(1.5f, tree.treeRadius * 0.55f),
                    tree.shakeTimer > 0.0f || tree.falling,
                });
                if (birdTreePerches_.size() >= 192U) break;
            }
            const auto& cachedCols = world_->cachedColumns();
            auto birdSurfaceFn = [this, &cachedCols](f32 wx, f32 wz) noexcept -> BirdSurfaceSample {
                BirdSurfaceSample s{};
                const i32 ix = static_cast<i32>(std::floor(wx));
                const i32 iz = static_cast<i32>(std::floor(wz));
                const ColumnCoord cc{floorDiv(ix, kChunkSize), floorDiv(iz, kChunkSize)};
                if (const auto it = cachedCols.find(cc); it != cachedCols.end() && it->second) {
                    const SurfaceColumn& col = *it->second;
                    const i32 lx = ix - cc.x * kChunkSize;
                    const i32 lz = iz - cc.z * kChunkSize;
                    const std::size_t idx = SurfaceColumn::indexOf(lx, lz);
                    s.groundY = col.surfaceFloatY[idx];
                    s.biome = col.biome[idx];
                    s.hasWater = (col.hasWater[idx] != 0U);
                    s.waterSurfaceY = col.waterSurfaceY[idx];
                    s.waterDepth = col.waterDepth[idx];
                    s.flowSpeedMs = std::hypot(col.waterFlowXZ[idx].x, col.waterFlowXZ[idx].y);
                    s.isRiver = (col.isRiverBed[idx] != 0U) && s.hasWater;
                    s.poolType = col.waterPoolType[idx];
                    return s;
                }
                s.groundY = static_cast<f32>(world_->sampleSurfaceHeight(ix, iz) + 1);
                s.biome = world_->sampleBiomeAt(wx, wz);
                const WaterForceSample ws = world_->sampleWaterForce(wx, wz);
                s.hasWater = ws.hasWater;
                s.waterSurfaceY = ws.waterSurfaceY;
                s.waterDepth = ws.depth;
                s.flowSpeedMs = std::hypot(ws.flowVelocity.x, ws.flowVelocity.z);
                s.isRiver = ws.isRiver;
                s.poolType = ws.poolType;
                return s;
            };
            birdSystem_.update(
                dt,
                birdFocus,
                cam.forward(),
                playerBodyCenter,
                hudWind.velocity,
                skyState.nightVisibility,
                birdSurfaceFn,
                birdTreePerches_,
                &soundSystem_);
        }
        birdSystem_.buildRenderBuckets(birdRenderBuckets_);

        // Expand each LogPileEntity (1..16 logs) into 4x4 stacked horizontal Firewood Log instances
        logRenderList_.clear();
        for (const LogPileEntity& lp : logPiles_) {
            const f32 baseYaw = lp.alongX ? 1.5707963f : 0.0f;
            for (u8 idx = 0U; idx < lp.count; ++idx) {
                const i32 row = static_cast<i32>(idx / 4U);
                const i32 col = static_cast<i32>(idx % 4U);
                const f32 stagger = ((row & 1) != 0) ? 0.012f : -0.012f;
                const f32 lat = -0.36f + static_cast<f32>(col) * 0.24f + stagger;
                const f32 yOff = static_cast<f32>(row) * 0.238f;
                const u32 h = (static_cast<u32>(lp.blockPos.x) * 73856093U) ^
                              (static_cast<u32>(lp.blockPos.y) * 19349663U) ^
                              (static_cast<u32>(lp.blockPos.z) * 83492791U) ^
                              (static_cast<u32>(idx) * 2654435761U);
                const f32 lenJit = (static_cast<f32>(h & 0xFFU) / 255.0f - 0.5f) * 0.032f;
                const f32 yawJit = (static_cast<f32>((h >> 8U) & 0xFFU) / 255.0f - 0.5f) * 0.045f;

                const glm::vec3 localOff = lp.alongX
                    ? glm::vec3{lenJit, yOff, lat}
                    : glm::vec3{lat, yOff, lenJit};
                logRenderList_.push_back(LogRenderInstance{
                    lp.basePos + localOff,
                    baseYaw + yawJit,
                    lp.species,
                    1.0f,
                });
            }
        }
        for (const DroppedLogEntity& dl : droppedLogs_) {
            logRenderList_.push_back(LogRenderInstance{
                dl.pos,
                dl.yawRad,
                dl.species,
                dl.scale,
            });
        }
        // Dynamic valley & moisture mist: thickest in humid valleys/swamps/redwoods & at dawn/dusk, crisp in deserts!
        f32 biomeMist = 0.0048f;
        f32 targetBaseY = 18.0f;
        switch (hudBiome) {
            case BiomeId::Swamp:           biomeMist = 0.0125f; targetBaseY = 14.0f; break;
            case BiomeId::RedwoodForest:   biomeMist = 0.0095f; targetBaseY = 34.0f; break;
            case BiomeId::Lake:            biomeMist = 0.0090f; targetBaseY = std::max(14.0f, hudWater.waterSurfaceY + 12.0f); break;
            case BiomeId::Taiga:           biomeMist = 0.0072f; targetBaseY = 44.0f; break;
            case BiomeId::HighlandMoor:    biomeMist = 0.0075f; targetBaseY = 64.0f; break;
            case BiomeId::TemperateForest:
            case BiomeId::AutumnForest:
            case BiomeId::FlowerValley:    biomeMist = 0.0062f; targetBaseY = 26.0f; break;
            case BiomeId::AlpineTundra:
            case BiomeId::SnowPeaks:       biomeMist = 0.0050f; targetBaseY = 95.0f; break;
            case BiomeId::Ocean:
            case BiomeId::DeepOcean:
            case BiomeId::Beach:
            case BiomeId::RockyCoast:      biomeMist = 0.0058f; targetBaseY = 16.0f; break;
            case BiomeId::Savanna:         biomeMist = 0.0020f; targetBaseY = 14.0f; break;
            case BiomeId::Desert:
            case BiomeId::Badlands:        biomeMist = 0.0010f; targetBaseY = 10.0f; break;
            case BiomeId::Meadow:
            default:                       biomeMist = 0.0046f; targetBaseY = 18.0f; break;
        }
        if (hudWater.hasWater && hudBiome != BiomeId::Ocean && hudBiome != BiomeId::DeepOcean) {
            biomeMist = std::max(biomeMist, 0.0092f);
            targetBaseY = std::max(targetBaseY, hudWater.waterSurfaceY + 14.0f);
        }
        // Time-of-day humidity cycle: thick morning/evening valley mist, lighter at high noon
        const f32 sunElev = skyState.sunDir.y;
        const f32 dawnDuskBoost = (1.0f - std::clamp(std::abs(sunElev) / 0.35f, 0.0f, 1.0f)) * 0.85f;
        const f32 timeMult = 0.62f + dawnDuskBoost + skyState.nightVisibility * 0.25f;
        const f32 targetDensity = biomeMist * timeMult;
        const f32 blendRate = 1.0f - std::exp(-dt * 1.4f);
        smoothedFogDensity_ += (targetDensity - smoothedFogDensity_) * blendRate;
        smoothedFogBaseY_ += (targetBaseY - smoothedFogBaseY_) * blendRate;
        skyState.valleyFogParams = glm::vec4{
            smoothedFogDensity_,
            smoothedFogBaseY_,
            0.042f, // Exponential vertical scale height (~24m valley blanket)
            (1.0f - skyState.nightVisibility) * 0.38f,
        };

        // Underwater camera vision: synced 1:1 with live Gerstner ocean waves AND local dynamic voxel water!
        const WaterForceSample camWater = world_->sampleWaterForce(cam.position.x, cam.position.z);
        const DynamicWaterSystem::DynamicWaterSample dynCamWater = dynamicWater_.sampleWaterAt(cam.position);
        const BiomeId camBiome = world_->sampleBiomeAt(cam.position.x, cam.position.z);
        f32 liveWaterSurfY = camWater.waterSurfaceY;
        if (camWater.hasWater &&
            (camBiome == BiomeId::DeepOcean || camBiome == BiomeId::Ocean ||
             camBiome == BiomeId::Beach || camBiome == BiomeId::RockyCoast)) {
            const f32 oceanExp = (camBiome == BiomeId::DeepOcean) ? 1.0f : 0.92f;
            liveWaterSurfY += evalOceanWaveHeight(
                glm::vec2{cam.position.x, cam.position.z},
                camWater.depth,
                oceanExp,
                elapsedSec_,
                hudWind.globalFlowDirXZ,
                hudWind.globalSpeedMs);
        }
        const bool inMacroWater = camWater.hasWater && cam.position.y < liveWaterSurfY;
        if (inMacroWater || dynCamWater.hasWater) {
            const f32 subDepth = inMacroWater
                ? std::max(liveWaterSurfY - cam.position.y, dynCamWater.hasWater ? dynCamWater.depth : 0.0f)
                : dynCamWater.depth;

            // Sample the EXACT same continuous water tint used by the surface water mesh (waterTintAt),
            // so diving underwater always matches the water body seen from above (including Sulfide Acid pools)!
            glm::vec3 targetUwTint{0.08f, 0.20f, 0.24f};
            bool sampledFromColumn = false;
            if (world_) {
                const i32 cix = static_cast<i32>(std::floor(cam.position.x));
                const i32 ciz = static_cast<i32>(std::floor(cam.position.z));
                const ColumnCoord cCol{floorDiv(cix, kChunkSize), floorDiv(ciz, kChunkSize)};
                const auto& cols = world_->cachedColumns();
                if (const auto cit = cols.find(cCol); cit != cols.end() && cit->second) {
                    const i32 lx = cix - cCol.x * kChunkSize;
                    const i32 lz = ciz - cCol.z * kChunkSize;
                    targetUwTint = cit->second->waterTintAt(lx, lz);
                    sampledFromColumn = true;
                }
            }
            if (!sampledFromColumn) {
                if (camWater.poolType == WaterPoolType::SulfideAcid) {
                    targetUwTint = glm::vec3{0.44f, 0.56f, 0.11f};
                } else if (camBiome == BiomeId::DeepOcean) {
                    targetUwTint = glm::vec3{0.025f, 0.075f, 0.165f};
                } else if (camBiome == BiomeId::Ocean || camBiome == BiomeId::Beach || camBiome == BiomeId::RockyCoast) {
                    targetUwTint = glm::vec3{0.08f, 0.20f, 0.24f};
                } else if (camBiome == BiomeId::Swamp) {
                    targetUwTint = glm::vec3{0.11f, 0.20f, 0.16f};
                } else if (camBiome == BiomeId::Badlands || camBiome == BiomeId::Desert) {
                    targetUwTint = glm::vec3{0.21f, 0.19f, 0.14f};
                } else {
                    targetUwTint = glm::vec3{0.11f, 0.21f, 0.19f};
                }
            }

            // Subtle refracted sky-light lift near the surface (< 6m) so shallow water feels crisp & connected to the sky above
            if (camWater.poolType != WaterPoolType::SulfideAcid) {
                const f32 shallowSky = 1.0f - std::clamp(subDepth / 6.0f, 0.0f, 1.0f);
                const glm::vec3 skyLift = glm::vec3{0.04f, 0.09f, 0.13f} * (shallowSky * 0.42f);
                targetUwTint = targetUwTint * glm::vec3{0.92f, 1.00f, 1.06f} + skyLift;
            }

            if (!underwaterTintInit_) {
                smoothedUnderwaterTint_ = targetUwTint;
                underwaterTintInit_ = true;
            } else {
                const f32 uwBlend = 1.0f - std::exp(-dt * 4.5f);
                smoothedUnderwaterTint_ += (targetUwTint - smoothedUnderwaterTint_) * uwBlend;
            }
            skyState.underwaterParams = glm::vec4{
                subDepth,
                smoothedUnderwaterTint_.r,
                smoothedUnderwaterTint_.g,
                smoothedUnderwaterTint_.b,
            };
        } else {
            underwaterTintInit_ = false;
            skyState.underwaterParams = glm::vec4{0.0f, 0.08f, 0.20f, 0.24f};
        }

        MenuUiState overlayUi{};
        overlayUi.hideHud = hideHud_;
        overlayUi.schematicMode = schematicMode_;
        overlayUi.gameMode = activeGameMode_;
        overlayUi.hasSavedWorld = activeWorldMeta_.has_value();
        overlayUi.playerHealth = playerHealth_;
        overlayUi.playerHunger = playerHunger_;
        overlayUi.playerOxygen = playerOxygen_;
        overlayUi.eyesUnderwater = playerEyesUnderwater_;
        overlayUi.damageFlashAlpha = damageFlashAlpha_;
        overlayUi.deathReason = deathReason_;
        overlayUi.toastMessage = toastMessage_;
        overlayUi.timeSec = elapsedSec_;
        overlayUi.consoleOpen = consoleOpen_;
        overlayUi.consoleInput = consoleInput_;
        overlayUi.consoleTabHint = consoleTabHint_;
        overlayUi.consoleLog = consoleLog_;
        overlayUi.consoleLogVisibleSec = consoleLogTimerSec_;
        updateWorldMap();
        overlayUi.worldMapOpen = worldMapOpen_ && world_ != nullptr;
        overlayUi.worldMapBuilding = worldMapBuilding_;
        overlayUi.worldMapCells = worldMapImage_.cells;
        overlayUi.worldMapBlocksPerCell = worldMapImage_.blocksPerCell;
        overlayUi.worldMapOriginXZ = worldMapImage_.originXZ;
        overlayUi.worldMapColors = worldMapImage_.colors;
        overlayUi.worldMapPlayerXZ = glm::vec2{playerPos_.x, playerPos_.z};
        overlayUi.worldMapPlayerYawDeg = playerLookYawDeg_;
        overlayUi.worldMapViewBlocksPerCell = worldMapBlocksPerCell_;
        overlayUi.topDownArchitectActive = topDownMode_;
        overlayUi.activeArchitectTool = architectTool_;
        overlayUi.hasSelectedStroke = !structureHistory_.activeStrokes().empty();
        overlayUi.activeStrokeCount = structureHistory_.activeStrokes().size();
        syncPaintOverlayGpu();
        if (paintMenuOpen_) {
            const HotbarItem& curSlot = hotbar_.slots[hotbar_.selectedSlot];
            if (!curSlot.isTool() || curSlot.tool != ToolKind::Paintbrush || gameState_ != GameState::Playing) {
                closePaintMenu();
            }
        }
        overlayUi.radialWheelOpen = radialWheelOpen_;
        overlayUi.radialWheelHovered = radialWheelHovered_;
        overlayUi.radialWheelBlock = hotbar_.slots[hotbar_.selectedSlot].isBlock()
            ? hotbar_.slots[hotbar_.selectedSlot].block
            : BlockId::Air;
        overlayUi.radialCursorOffset = radialCursorOffset_;
        overlayUi.paintMenuOpen = paintMenuOpen_;
        overlayUi.paintBrushMode = paintBrushMode_;
        overlayUi.paintColorIndex = paintColorIndex_;
        overlayUi.paintOpacity = paintOpacity_;
        overlayUi.weatherHudLabel = localPrecipHudLabel(lastLocalPrecipKind_, weatherSystem_.state());
        overlayUi.targetedSnowPct = (targetedBlock.has_value() && world_)
            ? static_cast<u8>(world_->getSnowLevel(
                targetedBlock->blockPos.x,
                targetedBlock->blockPos.y,
                targetedBlock->blockPos.z) * 10U)
            : 0U;
        overlayUi.groundPlacementPrompt = groundPlacementPrompt_;
        if (topDownMode_ || paintMenuOpen_) {
            overlayUi.mouseX = mouseFbX_;
            overlayUi.mouseY = mouseFbY_;
        }
        if (gameState_ == GameState::Paused) {
            overlayUi.mode = MenuScreenMode::Paused;
            overlayUi.mouseX = mouseFbX_;
            overlayUi.mouseY = mouseFbY_;
        } else if (gameState_ == GameState::Options) {
            overlayUi.mode = MenuScreenMode::Options;
            overlayUi.graphicsSettings = graphicsSettings_;
            overlayUi.optionsFromMainMenu = false;
            overlayUi.mouseX = mouseFbX_;
            overlayUi.mouseY = mouseFbY_;
        } else if (gameState_ == GameState::DeadRespawn) {
            overlayUi.mode = MenuScreenMode::DeadRespawn;
            overlayUi.mouseX = mouseFbX_;
            overlayUi.mouseY = mouseFbY_;
        } else if (gameState_ == GameState::SurvivalInventory) {
            overlayUi.mode = MenuScreenMode::SurvivalInventory;
            overlayUi.mouseX = mouseFbX_;
            overlayUi.mouseY = mouseFbY_;
            overlayUi.cursorItem = survivalCursorItem_;
            overlayUi.survivalBackpack = survivalBackpack_;
            overlayUi.craftCategory = craftCategory_;
            overlayUi.craftScroll = craftScroll_;
            overlayUi.craftingRecipeIndex = craftingRecipeIndex_;
            if (craftingRecipeIndex_ >= 0 &&
                static_cast<std::size_t>(craftingRecipeIndex_) < kSurvivalRecipes.size()) {
                const f32 dur = std::max(0.05f, kSurvivalRecipes[static_cast<std::size_t>(craftingRecipeIndex_)].craftDurationSec);
                overlayUi.craftingProgress01 = std::clamp(craftingHeldSec_ / dur, 0.0f, 1.0f);
            }
        } else if (gameState_ == GameState::CreativeInventory) {
            overlayUi.mode = MenuScreenMode::CreativeInventory;
            overlayUi.mouseX = mouseFbX_;
            overlayUi.mouseY = mouseFbY_;
            overlayUi.searchQuery = creativeSearch_;
            overlayUi.filteredItems = creativeFiltered_;
            overlayUi.cursorItem = creativeCursorItem_;
            overlayUi.catalogScrollRow = creativeScrollRow_;
            overlayUi.catalogCategory = creativeCategory_;
        } else if (gameState_ == GameState::BuildMenu) {
            overlayUi.mode = MenuScreenMode::BuildMenu;
            overlayUi.mouseX = mouseFbX_;
            overlayUi.mouseY = mouseFbY_;
        } else if (gameState_ == GameState::SaveSchematic) {
            overlayUi.mode = MenuScreenMode::SaveSchematic;
            overlayUi.mouseX = mouseFbX_;
            overlayUi.mouseY = mouseFbY_;
            overlayUi.schematicNameInput = schematicNameInput_;
        } else if (gameState_ == GameState::LoadSchematic) {
            overlayUi.mode = MenuScreenMode::LoadSchematic;
            overlayUi.mouseX = mouseFbX_;
            overlayUi.mouseY = mouseFbY_;
            overlayUi.schematicFiles = schematicLabels_;
        }

        // 3D Parry Timing Weapon Glints on Skeletons & Expanding Parry/Block/Clank Starbursts
        {
            auto pushStarburst3D = [&](const glm::vec3& center, f32 radius, const glm::vec4& colCore, const glm::vec4& colOuter) {
                const glm::vec3 dirs[6] = {
                    {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f},
                    {0.707f, 0.707f, 0.0f}, {-0.707f, 0.707f, 0.0f}, {0.0f, 0.707f, 0.707f}
                };
                for (int di = 0; di < 6; ++di) {
                    const f32 len = (di < 3) ? radius : (radius * 0.72f);
                    const glm::vec4& c = (di < 3) ? colCore : colOuter;
                    debugLines_.push_back(DebugLineVertex{center - dirs[di] * len, c});
                    debugLines_.push_back(DebugLineVertex{center + dirs[di] * len, c});
                }
            };
            for (const CombatFlashBurst& fl : combatFlashes_) {
                const f32 u = std::clamp(fl.ageSec / std::max(0.02f, fl.durationSec), 0.0f, 1.0f);
                const f32 r = fl.maxRadius * (0.25f + 0.75f * std::sin(u * 1.5707963f));
                const f32 alpha = (1.0f - u) * (1.0f - u * 0.4f);
                pushStarburst3D(
                    fl.pos,
                    r,
                    glm::vec4{glm::min(glm::vec3(1.0f), fl.color * 1.25f), alpha},
                    glm::vec4{fl.color, alpha * 0.85f});
            }
            for (const SkeletonNpc& sk : skeletons_) {
                if (sk.combat.state != CombatState::Windup) {
                    continue;
                }
                const bool isHeavy = (sk.combat.activeAttack == MeleeAttackKind::HeavyCharged) || (sk.aiPhase == 2U);
                const f32 prog = isHeavy
                    ? std::clamp(sk.combat.chargeRatio / 0.72f, 0.0f, 1.0f)
                    : ((sk.combat.stateDurationSec > 1e-4f)
                           ? std::clamp(sk.combat.stateTimerSec / sk.combat.stateDurationSec, 0.0f, 1.0f)
                           : 0.0f);
                if (prog < 0.35f) {
                    continue;
                }
                const f32 intensity = std::clamp((prog - 0.35f) / 0.65f, 0.0f, 1.0f);
                const f32 skYawRad = glm::radians(sk.yawDeg);
                const glm::vec3 skFwd{std::cos(skYawRad), 0.0f, std::sin(skYawRad)};
                const glm::vec3 skRight{-skFwd.z, 0.0f, skFwd.x};
                const glm::vec3 glintPos = sk.pos + skFwd * 0.42f + skRight * 0.38f + glm::vec3{0.0f, 1.58f, 0.0f};
                const f32 glintR = 0.22f + 0.56f * intensity * intensity;
                const glm::vec4 coreCol = isHeavy
                    ? glm::vec4{1.0f, 0.34f, 0.18f, 0.98f}
                    : glm::vec4{1.0f, 0.97f, 0.78f, 0.98f};
                const glm::vec4 outerCol = isHeavy
                    ? glm::vec4{1.0f, 0.62f, 0.16f, 0.85f}
                    : glm::vec4{1.0f, 0.86f, 0.26f, 0.90f};
                pushStarburst3D(glintPos, glintR, coreCol, outerCol);
            }
        }

        ghostRenderList_.clear();
        ghostRenderList_.reserve(ghostBlueprints_.size());
        for (const GhostBlueprintEntity& gb : ghostBlueprints_) {
            ghostRenderList_.push_back(GhostBlueprintRenderInstance{
                gb.worldPos,
                gb.yawRad,
                gb.kind,
                gb.stonesRequired > 0U && gb.stonesAdded >= gb.stonesRequired,
                gb.alongX,
            });
        }

        PlayerRenderState playerRender{};
        playerRender.visible = true;
        {
            const CharacterProfile& activeChar = characterRoster_.activeProfile();
            playerRender.bodyType = activeChar.bodyType;
            playerRender.hairStyleIdx = activeChar.hairStyleIdx;
            playerRender.hairColor = hairColorRgb(activeChar.hairColorIdx);
        }
        playerRender.worldPos = playerPos_ + glm::vec3{0.0f, playerStepVisualOffsetY_, 0.0f};
        playerRender.bodyYawRad = -glm::radians(playerBodyYawDeg_) - 1.5707963f;
        {
            f32 headYawDiff = playerLookYawDeg_ - playerBodyYawDeg_;
            while (headYawDiff > 180.0f) headYawDiff -= 360.0f;
            while (headYawDiff < -180.0f) headYawDiff += 360.0f;
            playerRender.headYawOffsetDeg = std::clamp(-headYawDiff, -55.0f, 55.0f);
        }
        playerRender.headPitchDeg = std::clamp(playerLookPitchDeg_, -70.0f, 70.0f);
        playerRender.locomotionSpeed01 = playerLocomotion01_;
        playerRender.isRunning = playerIsRunning_;
        playerRender.isFlying = playerFlyMode_;
        playerRender.stance = playerStance_;
        playerRender.sneakBlend = playerSneakBlend_;
        playerRender.crouchBlend = playerCrouchBlend_;
        playerRender.proneBlend = playerProneBlend_;
        playerRender.swimBlend = playerSwimBlend_;
        playerRender.diveBlend = playerDiveBlend_;
        playerRender.swimPitchDeg = playerSwimPitchDeg_;
        playerRender.climbBlend = playerClimbBlend_;
        playerRender.climbProgress01 = playerClimbProgress01_;
        playerRender.animTimeSec = playerAnimTimeSec_;
        playerRender.noiseRadiusM = soundSystem_.displayNoiseRadiusM();
        playerRender.noiseLevel01 = soundSystem_.noiseLevel01();
        playerRender.noiseLabel = soundSystem_.noiseStatusLabel();
        playerRender.waterPlayerRing = glm::vec4{playerPos_, playerWaterCollar01_};
        playerRender.waterRippleCount = waterRippleCount_;
        playerRender.waterRipples = waterRipples_;
        playerRender.actionAnim = (playerSwingTimer_ > 0.0f) ? playerActionAnim_ : PlayerActionAnim::None;
        playerRender.swingProgress01 = (playerSwingTimer_ > 0.0f)
            ? std::clamp(1.0f - playerSwingTimer_ / std::max(0.05f, playerActionDuration_), 0.0f, 1.0f)
            : 0.0f;
        playerRender.hideHead = (cameraMode_ == CameraMode::FirstPerson);
        backHolster_ = resolveSmartBackHolsterSlots(hotbar_.slots, backHolster_);
        if (equipAnimPhase_ != EquipAnimPhase::None) {
            playerRender.heldItem = equipVisualInHand_ ? equipVisualHeldItem_ : HotbarItem{};
            playerRender.equipPhase = equipAnimPhase_;
            playerRender.equipProgress01 = std::clamp(
                equipAnimTimerSec_ / std::max(0.05f, equipAnimDurationSec_), 0.0f, 1.0f);
            playerRender.equipHolsterSlot = equipAnimHolsterSlot_;
        } else {
            playerRender.heldItem = toolHolstered_
                ? HotbarItem{}
                : hotbar_.slots[std::min(hotbar_.selectedSlot, hotbar_.slots.size() - 1U)];
            playerRender.equipPhase = EquipAnimPhase::None;
            playerRender.equipProgress01 = 0.0f;
        }
        playerRender.toolHolstered = toolHolstered_;
        playerRender.backHolsterHotbarSlot = backHolster_.hotbarSlot;
        playerRender.fireAction = fireSession_.animKind;
        playerRender.fireActionProgress01 = (fireSession_.goal != FireSessionGoal::None && fireSession_.durationSec > 1e-4f)
            ? std::clamp(fireSession_.elapsedSec / fireSession_.durationSec, 0.0f, 1.0f)
            : 0.0f;
        playerRender.fireActionWorldPos = fireSession_.targetWorldPos;
        playerRender.fireActionLabel = fireSession_.label;

        // Populate Counter-Direction Fishing visual & HUD state!
        {
            const CaughtFishRecord& spRec = fishingSystem_.activeSpecimen();
            playerRender.fishing.state = fishingSystem_.state();
            playerRender.fishing.castCharge01 = fishingSystem_.castCharge01();
            playerRender.fishing.bobberPos = fishingSystem_.bobberPos();
            playerRender.fishing.lineEndPos = fishingSystem_.lineEndPos();
            playerRender.fishing.lineTension01 = fishingSystem_.lineTension01();
            playerRender.fishing.fishStamina01 = fishingSystem_.fishStamina01();
            playerRender.fishing.pullDir = fishingSystem_.pullDir();
            playerRender.fishing.counterQuality01 = fishingSystem_.counterQuality01();
            playerRender.fishing.aimYawOffsetDeg = fishingSystem_.aimYawOffsetDeg();
            playerRender.fishing.wrongDirection = fishingSystem_.wrongDirection();
            playerRender.fishing.isReeling = fishingSystem_.isReeling();
            playerRender.fishing.fishDistMeters = fishingSystem_.fishDistanceMeters();
            playerRender.fishing.biteTimeLeft01 = fishingSystem_.biteTimeLeft01();
            playerRender.fishing.rodBendLocalXZ = fishingSystem_.rodBendLocalXZ();
            playerRender.fishing.fishName = fishSpeciesDef(spRec.species).name;
            playerRender.fishing.fishRarity = spRec.rarity;
            playerRender.fishing.fishLengthCm = spRec.lengthCm;
        }
        for (std::size_t b = 0U; b < 2U; ++b) {
            const std::size_t s = backHolster_.hotbarSlot[b];
            if (s < hotbar_.slots.size() && hotbar_.slots[s].isTool()) {
                const bool inHandNow = (equipAnimPhase_ != EquipAnimPhase::None)
                    ? (equipVisualInHand_ && equipVisualHeldSlot_ == s)
                    : (!toolHolstered_ && hotbar_.selectedSlot == s);
                playerRender.backHolster[b] = BackHolsterSlotRender{
                    !inHandNow,
                    hotbar_.slots[s].tool,
                    hotbar_.slots[s].metal,
                };
            }
        }

        const WeaponMeleeConfig* hudWeapon = activePlayerMeleeWeapon();
        const ShieldConfig* hudShield = activePlayerCombatShield();
        playerRender.combatHudVisible = (hudWeapon != nullptr) || !skeletons_.empty() ||
                                        (playerCombat_.state != CombatState::Idle);
        playerRender.combatState = playerCombat_.state;
        playerRender.combatAttackKind = playerCombat_.activeAttack;
        playerRender.combatChargeRatio = playerCombat_.chargeRatio;
        playerRender.combatStamina = playerCombat_.stamina;
        playerRender.combatMaxStamina = playerCombat_.maxStamina;
        playerRender.combatShieldName = hudShield ? hudShield->displayName.c_str() : nullptr;
        playerRender.combatShieldDurability = playerCombat_.shieldDurability;
        playerRender.combatShieldMaxDurability = hudShield ? hudShield->maxDurability : 0.0f;
        playerRender.combatShieldBroken = (playerCombat_.shieldBrokenCooldownSec > 0.0f);
        {
            const std::size_t colIdx = static_cast<std::size_t>(
                std::clamp(paintColorIndex_, 0, static_cast<i32>(kPaintPaletteCount) - 1));
            const PaintSwatch& sw = kPaintPalette[colIdx];
            playerRender.paintBrushTipColor = sw.isEraser()
                ? glm::vec3{0.94f, 0.91f, 0.84f}
                : glm::vec3{sw.toVec4().r, sw.toVec4().g, sw.toVec4().b};
        }

        // Compute active Player Parry Window & nearest incoming Skeleton Parry Timing Telegraph!
        const f32 effectiveParryWin = (hudWeapon ? hudWeapon->parryWindowSec : 0.18f) +
            ((hudShield && !playerRender.combatShieldBroken && playerCombat_.shieldDurability > 0.0f)
                 ? hudShield->parryWindowBonusSec
                 : 0.0f);
        if (playerCombat_.state == CombatState::Block &&
            effectiveParryWin > 1e-4f &&
            playerCombat_.blockHeldSec <= effectiveParryWin) {
            playerRender.playerInParryWindow = true;
            playerRender.playerParryWindowFrac = std::clamp(1.0f - playerCombat_.blockHeldSec / effectiveParryWin, 0.0f, 1.0f);
        }
        playerRender.combatFeedbackFlash = playerCombatFeedbackFlash_;
        playerRender.combatFeedbackColor = playerCombatFeedbackColor_;
        playerRender.combatPose = playerCombatPose_;

        f32 bestTelegraph01 = 0.0f;
        bool bestTelegraphHeavy = false;

        skeletonRenderList_.clear();
        skeletonRenderList_.reserve(skeletons_.size());
        for (const SkeletonNpc& sk : skeletons_) {
            const f32 horizSpd = std::sqrt(sk.vel.x * sk.vel.x + sk.vel.z * sk.vel.z);
            const f32 stateProg = (sk.combat.stateDurationSec > 1e-4f)
                ? std::clamp(sk.combat.stateTimerSec / sk.combat.stateDurationSec, 0.0f, 1.0f)
                : 0.0f;
            const bool isHeavy = (sk.combat.activeAttack == MeleeAttackKind::HeavyCharged) || (sk.aiPhase == 2U);
            f32 tele01 = 0.0f;
            if (sk.combat.state == CombatState::Windup) {
                tele01 = isHeavy
                    ? std::clamp(sk.combat.chargeRatio / 0.72f, 0.0f, 1.0f)
                    : stateProg;
            } else if (sk.combat.state == CombatState::Active && !sk.combat.hitConfirmedThisSwing) {
                tele01 = 1.0f;
            }

            const f32 distToPlayer = glm::length(sk.pos - playerPos_);
            if (distToPlayer < 4.8f && tele01 > bestTelegraph01) {
                bestTelegraph01 = tele01;
                bestTelegraphHeavy = isHeavy;
            }

            skeletonRenderList_.push_back(SkeletonRenderInstance{
                sk.pos,
                -glm::radians(sk.yawDeg) - 1.5707963f,
                sk.hp,
                sk.maxHp,
                std::clamp(sk.hp / std::max(1.0f, sk.maxHp), 0.0f, 1.0f),
                sk.animTimeSec,
                std::clamp(horizSpd / 2.6f, 0.0f, 1.0f),
                std::clamp(sk.hitFlashSec / 0.16f, 0.0f, 1.0f),
                sk.combat.state,
                sk.combat.activeAttack,
                stateProg,
                sk.combat.chargeRatio,
                (tele01 > 0.35f) ? std::clamp((tele01 - 0.35f) / 0.65f, 0.0f, 1.0f) : 0.0f,
                isHeavy,
                sk.animPose,
            });
        }
        playerRender.incomingTelegraph01 = bestTelegraph01;
        playerRender.incomingIsHeavy = bestTelegraphHeavy;

        skeletonDebrisRenderList_.clear();
        skeletonDebrisRenderList_.reserve(skeletonDebris_.size());
        for (const SkeletonBoneDebris& d : skeletonDebris_) {
            // Gently sink into the ground during the final 2.0 seconds before despawn (no abrupt pop!)
            const f32 remainSec = d.maxAgeSec - d.ageSec;
            const f32 sinkY = (remainSec < 2.0f) ? (-(1.0f - std::clamp(remainSec * 0.5f, 0.0f, 1.0f)) * 0.28f) : 0.0f;
            const glm::mat4 model =
                glm::translate(glm::mat4{1.0f}, d.pos + glm::vec3{0.0f, sinkY, 0.0f}) *
                glm::mat4_cast(d.rot) *
                glm::translate(glm::mat4{1.0f}, -d.localCenter);
            const f32 dusty = (remainSec < 2.0f) ? std::clamp(0.55f + 0.45f * (remainSec * 0.5f), 0.55f, 1.0f) : 1.0f;
            skeletonDebrisRenderList_.push_back(SkeletonBoneDebrisRenderInstance{
                d.boneIndex,
                model,
                glm::vec3{dusty},
            });
        }

        damagePopupRenderList_.clear();
        damagePopupRenderList_.reserve(damagePopups_.size());
        for (const FloatingDamagePopup& dp : damagePopups_) {
            const f32 t = std::clamp(dp.ageSec / std::max(1e-4f, dp.maxAgeSec), 0.0f, 1.0f);
            const f32 popScale = (t < 0.12f) ? (1.32f - 0.32f * (t / 0.12f)) : 1.0f;
            const f32 alpha = (t > 0.65f) ? std::clamp(1.0f - (t - 0.65f) / 0.35f, 0.0f, 1.0f) : 1.0f;
            damagePopupRenderList_.push_back(FloatingCombatTextRender{
                dp.worldPos,
                dp.text,
                glm::vec4{dp.rgb, alpha},
                dp.baseScale * popScale,
            });
        }

        const f32 dynamicFogEnd = (graphicsSettings_.fogDensity == FogDensity::Off)
            ? 100000.0f
            : ((graphicsSettings_.lodEnabled && !isFlatLandWorld_ && !schematicMode_)
                ? std::clamp(graphicsSettings_.lodDistanceKm * 1000.0f * 0.96f, 1400.0f, 10200.0f)
                : std::max(260.0f, static_cast<f32>(graphicsSettings_.renderDistanceChunks + 4) * static_cast<f32>(kChunkSize)));

        placedGroundItemRenderList_.clear();
        placedGroundItemRenderList_.reserve(groundStorage_.size());
        for (const PlacedGroundItem& gi : groundStorage_.items()) {
            placedGroundItemRenderList_.push_back(GroundPlacedItemRenderInstance{
                gi.worldPos,
                gi.wallNormal,
                gi.yawRad,
                gi.mode,
                gi.item.tool,
                gi.item.metal,
                static_cast<u8>(std::clamp<u16>(gi.item.count, 1U, kMaxGroundFloorPileCount)),
                gi.slotIndex,
                gi.paintTipColor,
            });
        }

        const RenderStats stats = renderer_->renderFrame(
            registry_, cameraEntity_, fbW, fbH, maskOrigin, dynamicFogEnd, elapsedSec_, skyState, perfMonitor_.stats(), hudWater, hudWind, hudThermo, hotbar_, hudBiome, targetedBlock, targetedSoil, debugLines_, thermalCubes_, campfireRenderList_, logRenderList_, playerRender, fractureRenderVerts_, ghostRenderList_, overlayUi, carvedBlockVerts_, skeletonRenderList_, skeletonDebrisRenderList_, damagePopupRenderList_, placedTorchRenderList_, &fishRenderBuckets_, &birdRenderBuckets_, placedGroundItemRenderList_);
        perfMonitor_.update(dt, stats.gpuTimeMs);
        renderer_->presentFrame();

        titleTimerSec_ += dt;
        if (!config_.smokeTest && titleTimerSec_ >= 0.25f) {
            titleTimerSec_ = 0.0f;
            char title[224]{};
            std::snprintf(
                title,
                sizeof(title),
                "Voxel Engine | Chunks %u | LOD %u | Trees %u | Tris %u",
                stats.chunksDrawn,
                stats.lodTilesDrawn,
                stats.treesDrawn,
                stats.trianglesDrawn);
            SDL_SetWindowTitle(window_.get(), title);
        }

        if (config_.smokeTest) {
            smokeElapsed += static_cast<f64>(dt);
            ++smokeFrames;
            if ((stats.chunksDrawn >= 8U && smokeFrames >= 12U) || smokeElapsed >= 4.0) {
                std::string gpuErr;
                if (!renderer_->checkGpuErrors(gpuErr)) {
                    std::fprintf(stderr, "Smoke test failed: %s\n", gpuErr.c_str());
                    return 1;
                }
                std::printf(
                    "Smoke test passed (%.2fs, backend=%s, loaded=%zu, chunks=%u, lodTiles=%u, trees=%u, tris=%u, GL_NO_ERROR)\n",
                    smokeElapsed,
                    renderer_->backendDisplayName(),
                    world_->loadedChunkCount(),
                    stats.chunksDrawn,
                    stats.lodTilesDrawn,
                    stats.treesDrawn,
                    stats.trianglesDrawn);
                return 0;
            }
        }
    }
    return 0;
}

} // namespace voxel
