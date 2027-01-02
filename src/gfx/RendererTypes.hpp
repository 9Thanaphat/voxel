#pragma once

#include "core/GraphicsSettings.hpp"
#include "core/PerfMonitor.hpp"
#include "core/Crafting.hpp"
#include "core/ToolItem.hpp"
#include "core/Types.hpp"
#include "ecs/Components.hpp"
#include "gfx/BbModel.hpp"
#include "gfx/SkySystem.hpp"
#include "world/Blueprint.hpp"
#include "world/BirdSystem.hpp"
#include "world/CharacterProfile.hpp"
#include "world/ChunkMesher.hpp"
#include "world/ChunkWorld.hpp"
#include "world/FishSystem.hpp"
#include "world/FishingSystem.hpp"
#include "world/GrassSystem.hpp"
#include "world/GroundStorageSystem.hpp"
#include "world/PaintOverlaySystem.hpp"
#include "world/ProceduralStructure.hpp"
#include "world/RiverHydrology.hpp"
#include "world/SoilSystem.hpp"
#include "world/MeleeCombat.hpp"
#include "world/ThermoSystem.hpp"
#include "world/VoronoiFracture.hpp"
#include "world/WaterMesher.hpp"
#include "world/WindSystem.hpp"

#include <entt/entt.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <filesystem>
#include <optional>
#include <string_view>
#include <vector>

namespace voxel {

struct RenderStats {
    u32 chunksDrawn = 0;
    u32 chunksCulled = 0;
    u32 lodTilesDrawn = 0;
    u32 treesDrawn = 0;
    u32 trianglesDrawn = 0;
    f32 gpuTimeMs = 0.0f;
};

struct UiVertex {
    glm::vec2 pos{0.0f};
    glm::vec4 color{1.0f};
    glm::vec2 uv{-1.0f, -1.0f};
};

struct HotbarState {
    std::array<HotbarItem, 9> slots{};
    std::size_t selectedSlot = 0U;
};

enum class MenuScreenMode : u8 {
    None = 0,
    MainMenu = 1,
    LoadingWorld = 2,
    Paused = 3,
    CreativeInventory = 4,
    BuildMenu = 5,
    SaveSchematic = 6,
    LoadSchematic = 7,
    SinglePlayerWorlds = 8,
    CreateWorld = 9,
    MultiPlayer = 10,
    DeadRespawn = 11,
    SurvivalInventory = 12,
    CharacterSelect = 13,
    CharacterCreator = 14,
    Options = 15,
};

struct UiRect {
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 w = 0.0f;
    f32 h = 0.0f;

    [[nodiscard]] constexpr bool contains(f32 px, f32 py) const noexcept {
        return px >= x && px <= (x + w) && py >= y && py <= (y + h);
    }
};

struct MainMenuLayout {
    UiRect panel{};
    UiRect singlePlayerBtn{};
    UiRect charactersBtn{};
    UiRect multiPlayerBtn{};
    UiRect schematicBtn{};
    UiRect optionsBtn{};
    UiRect exitBtn{};
};

struct SinglePlayerLayout {
    static constexpr std::size_t kMaxVisible = 5U;
    UiRect panel{};
    UiRect changeCharBtn{};
    std::array<UiRect, kMaxVisible> rows{};
    UiRect playBtn{};
    UiRect createBtn{};
    UiRect deleteBtn{};
    UiRect backBtn{};
};

struct CharacterSelectLayout {
    static constexpr std::size_t kMaxVisible = 5U;
    UiRect panel{};
    UiRect previewBox{};
    UiRect rotateLeftBtn{};
    UiRect rotateRightBtn{};
    std::array<UiRect, kMaxVisible> rows{};
    UiRect continueBtn{};
    UiRect createBtn{};
    UiRect editBtn{};
    UiRect deleteBtn{};
    UiRect backBtn{};
};

struct CharacterCreatorLayout {
    UiRect panel{};
    UiRect previewBox{};
    UiRect rotateLeftBtn{};
    UiRect rotateRightBtn{};
    UiRect nameBox{};
    UiRect maleBtn{};
    UiRect femaleBtn{};
    UiRect randomizeBtn{};

    // Right-hand customizer controls (7 rows)
    std::array<UiRect, kSkinToneCount> skinSwatches{};
    UiRect eyePrevBtn{};
    UiRect eyeNextBtn{};
    std::array<UiRect, kEyeColorCount> eyeSwatches{};
    UiRect hairPrevBtn{};
    UiRect hairNextBtn{};
    std::array<UiRect, kHairColorCount> hairSwatches{};
    UiRect topPrevBtn{};
    UiRect topNextBtn{};
    std::array<UiRect, kClothColorCount> topSwatches{};
    UiRect bottomPrevBtn{};
    UiRect bottomNextBtn{};
    std::array<UiRect, kClothColorCount> bottomSwatches{};
    UiRect bootsPrevBtn{};
    UiRect bootsNextBtn{};
    std::array<UiRect, kClothColorCount> bootsSwatches{};
    UiRect accPrevBtn{};
    UiRect accNextBtn{};

    UiRect saveBtn{};
    UiRect cancelBtn{};
};

struct CreateWorldLayout {
    UiRect panel{};
    UiRect nameBox{};
    UiRect survivalBtn{};
    UiRect creativeBtn{};
    UiRect normalTypeBtn{};
    UiRect flatTypeBtn{};
    UiRect seedBox{};
    UiRect createBtn{};
    UiRect cancelBtn{};
};

struct MultiPlayerLayout {
    UiRect panel{};
    UiRect backBtn{};
};

struct RespawnOverlayLayout {
    UiRect panel{};
    UiRect respawnBtn{};
    UiRect mainMenuBtn{};
};

struct WorldListItemUi {
    std::string name;
    std::string subtitle;
    GameMode mode = GameMode::Survival;
};

struct PauseMenuLayout {
    UiRect panel{};
    UiRect resumeBtn{};
    UiRect optionsBtn{};
    UiRect mainMenuBtn{};
    UiRect exitBtn{};
};

struct OptionsMenuLayout {
    static constexpr std::size_t kPresetCount = 4U; // LOW, MEDIUM, HIGH, ULTRA
    UiRect panel{};
    UiRect graphicsTab{};
    UiRect controlsTab{};
    UiRect audioTab{};
    std::array<UiRect, kPresetCount> presetBtns{};

    // Left Column (World & LOD)
    UiRect renderDistTrack{};
    UiRect lodToggleBtn{};
    UiRect lodHorizonTrack{};
    UiRect lodStyleBtn{};
    UiRect lodTreesBtn{};

    // Right Column (Quality & Display)
    UiRect shadowQualityBtn{};
    UiRect grassDistTrack{};
    UiRect fovTrack{};
    UiRect fogDensityBtn{};
    UiRect vsyncBtn{};
    UiRect displayModeBtn{};

    UiRect resetBtn{};
    UiRect backBtn{};
};

struct HotbarLayout {
    UiRect bar{};
    std::array<UiRect, 9> slots{};
};

struct PaintMenuLayout {
    UiRect panel{};
    UiRect closeBtn{};
    std::array<UiRect, kPaintBrushModeCount> sizeBtns{};
    UiRect opacityTrack{};
    std::array<UiRect, kPaintPaletteCount> colorSwatches{};
};

[[nodiscard]] inline PaintMenuLayout computePaintMenuLayout(int fbW, int fbH) noexcept {
    PaintMenuLayout out{};
    constexpr f32 kPanelW = 444.0f;
    constexpr f32 kPanelH = 382.0f;
    constexpr f32 kPad = 18.0f;
    const f32 px = std::round((static_cast<f32>(fbW) - kPanelW) * 0.5f);
    const f32 py = std::round((static_cast<f32>(fbH) - kPanelH) * 0.5f);
    out.panel = UiRect{px, py, kPanelW, kPanelH};
    out.closeBtn = UiRect{px + kPanelW - 34.0f, py + 12.0f, 22.0f, 22.0f};

    // Row of 5 Brush Size buttons (1 PX / 2 PX / 4 PX / FACE / BLOCK)
    constexpr f32 kGap = 6.0f;
    const f32 innerW = kPanelW - kPad * 2.0f;
    const f32 sizeBtnW = (innerW - kGap * static_cast<f32>(kPaintBrushModeCount - 1)) / static_cast<f32>(kPaintBrushModeCount);
    const f32 sizeY = py + 62.0f;
    for (i32 i = 0; i < kPaintBrushModeCount; ++i) {
        out.sizeBtns[static_cast<std::size_t>(i)] = UiRect{
            px + kPad + static_cast<f32>(i) * (sizeBtnW + kGap),
            sizeY,
            sizeBtnW,
            30.0f,
        };
    }

    // Opacity Slider Track (10% - 100%)
    out.opacityTrack = UiRect{px + kPad, py + 122.0f, innerW, 18.0f};

    // 4x8 Color Palette Grid (Index 0 = Transparent Eraser)
    constexpr f32 kSwGap = 6.0f;
    const f32 swW = (innerW - kSwGap * static_cast<f32>(kPaintPaletteCols - 1U)) / static_cast<f32>(kPaintPaletteCols);
    constexpr f32 kSwH = 34.0f;
    const f32 gridY = py + 168.0f;
    for (std::size_t r = 0U; r < kPaintPaletteRows; ++r) {
        for (std::size_t c = 0U; c < kPaintPaletteCols; ++c) {
            const std::size_t idx = r * kPaintPaletteCols + c;
            out.colorSwatches[idx] = UiRect{
                px + kPad + static_cast<f32>(c) * (swW + kSwGap),
                gridY + static_cast<f32>(r) * (kSwH + kSwGap),
                swW,
                kSwH,
            };
        }
    }
    return out;
}

struct CreativeCatalogLayout {
    static constexpr i32 kCols = 9;
    static constexpr i32 kRows = 5;
    UiRect panel{};
    UiRect closeBtn{};
    std::array<UiRect, kCreativeCategoryCount> categoryTabs{};
    UiRect searchBox{};
    UiRect clearSearchBtn{};
    UiRect scrollTrack{};
    f32 gridX = 0.0f;
    f32 gridY = 0.0f;
    f32 cellSize = 54.0f;
    f32 cellGap = 6.0f;

    [[nodiscard]] UiRect cellRect(i32 col, i32 row) const noexcept {
        return UiRect{
            gridX + static_cast<f32>(col) * (cellSize + cellGap),
            gridY + static_cast<f32>(row) * (cellSize + cellGap),
            cellSize,
            cellSize,
        };
    }
};

struct MenuUiState {
    MenuScreenMode mode = MenuScreenMode::None;
    f32 mouseX = -1.0f;
    f32 mouseY = -1.0f;
    f32 loadingProgress = 0.0f; // [0..1]
    std::string_view loadingTitle{"GENERATING WORLD"};
    std::string_view loadingSubtitle{};
    std::string_view loadingStage{"INITIALIZING WORLD..."};
    std::string_view loadingDetail{};
    i32 loadingStepIndex = 0; // 0..4 live phase checklist
    u32 loadedChunks = 0U;
    u32 targetChunks = 64U;
    u32 loadedColumns = 0U;
    u32 loadedWaterColumns = 0U;
    u32 loadedTrees = 0U;
    u32 loadedGroundProps = 0U;
    f32 loadingElapsedSec = 0.0f;
    std::string_view searchQuery{};
    std::vector<HotbarItem> filteredItems{};
    HotbarItem cursorItem{};
    i32 catalogScrollRow = 0;
    CreativeCategory catalogCategory = CreativeCategory::All;
    bool schematicMode = false;
    std::string_view schematicNameInput{};
    std::vector<std::string> schematicFiles{};
    std::string_view toastMessage{};
    f32 timeSec = 0.0f;
    bool hideHud = false;
    bool topDownArchitectActive = false;
    StructureKind activeArchitectTool = StructureKind::MedievalCastle;
    bool hasSelectedStroke = false;
    std::size_t activeStrokeCount = 0U;
    bool radialWheelOpen = false;
    i32 radialWheelHovered = -1; // 0=Full, 1=Slab, 2=Wall, 3=Pillar, 4=VertSlab, 5=Stair, 6=Roof
    BlockId radialWheelBlock = BlockId::Air;
    glm::vec2 radialCursorOffset{0.0f, 0.0f};

    // Paintbrush [R] Size & Color Palette Menu state
    bool paintMenuOpen = false;
    PaintBrushMode paintBrushMode = PaintBrushMode::Px1;
    i32 paintColorIndex = 8; // Default: Crimson (index 0 = Transparent Eraser)
    f32 paintOpacity = 1.0f; // [0.10..1.00] paint alpha translucency

    // Single Player World List & Create World state
    std::vector<WorldListItemUi> worldList{};
    i32 selectedWorldIndex = -1;
    i32 worldListScroll = 0;
    bool confirmDeleteWorld = false;
    std::string_view createWorldName{};
    std::string_view createWorldSeed{};
    GameMode createWorldMode = GameMode::Survival;
    bool createWorldFlat = false;
    i32 createWorldFocusedField = 0; // 0 = Name, 1 = Seed

    // Active gameplay mode & Survival HUD state
    GameMode gameMode = GameMode::Creative;
    bool hasSavedWorld = false;
    f32 playerHealth = 100.0f;
    f32 playerHunger = 100.0f;
    f32 playerOxygen = 100.0f;
    bool eyesUnderwater = false;
    f32 damageFlashAlpha = 0.0f;
    const char* deathReason = "YOU DIED";

    // Survival Inventory ([E]) + Craftable Side Tab state
    std::array<HotbarItem, kBackpackSlotCount> survivalBackpack{};
    CraftCategory craftCategory = CraftCategory::All;
    i32 craftScroll = 0;
    i32 craftingRecipeIndex = -1; // Index into kSurvivalRecipes while holding LMB to craft

    // Live Graphics Options state (rendered in both MainMenu -> Options and ESC -> Options)
    GraphicsSettings graphicsSettings{};
    bool optionsFromMainMenu = false;
    f32 craftingProgress01 = 0.0f;

    // In-game Monochrome Command / Chat Console ([/] or [Enter])
    bool consoleOpen = false;
    std::string_view consoleInput{};
    std::string_view consoleTabHint{};
    std::vector<std::string> consoleLog{};
    f32 consoleLogVisibleSec = 0.0f;

    // Fullscreen World Map ([M])
    bool worldMapOpen = false;
    bool worldMapBuilding = false;
    i32 worldMapCells = 0;
    f32 worldMapBlocksPerCell = 8.0f;     // Scale of the cached image
    f32 worldMapViewBlocksPerCell = 8.0f; // Requested zoom (may differ while rebuilding)
    glm::vec2 worldMapOriginXZ{0.0f};     // World XZ of cell (0, 0)
    std::span<const glm::vec4> worldMapColors{};
    glm::vec2 worldMapPlayerXZ{0.0f};
    f32 worldMapPlayerYawDeg = 0.0f;

    // Global Character Select & Character Creator state
    std::string activeCharacterLabel{};
    std::vector<CharacterProfile> characterList{};
    i32 selectedCharacterIndex = 0;
    i32 characterListScroll = 0;
    bool confirmDeleteCharacter = false;
    bool characterSelectForPlay = true; // true = SinglePlayer flow ("CONTINUE TO WORLDS"), false = MainMenu ("DONE")
    CharacterProfile editingCharacter{};
    f32 previewYawDeg = 180.0f;
    bool creatorNameFocused = false;

    // Live Weather & SnowPad HUD indicators
    const char* weatherHudLabel = nullptr; // e.g. "RAIN", "STORM", "SNOW", "BLIZZARD", "OVERCAST"
    u8 targetedSnowPct = 0U;               // [0..100] in steps of 10 when aiming at a snow-covered block

    // Vintage Story Ground Storage / Wall-Lean live placement prompt (shown while holding Shift with placeable item)
    std::string_view groundPlacementPrompt{};
};

struct SurvivalInventoryLayout {
    static constexpr i32 kCols = 9;
    static constexpr i32 kBackpackRows = 3;
    static constexpr std::size_t kMaxVisibleRecipes = 5U;

    UiRect invPanel{};
    UiRect closeBtn{};
    UiRect charPreviewBox{};
    UiRect statsBox{};
    f32 gridX = 0.0f;
    f32 backpackY = 0.0f;
    f32 hotbarY = 0.0f;
    f32 cellSize = 50.0f;
    f32 cellGap = 6.0f;

    UiRect craftPanel{};
    UiRect tabAllBtn{};
    UiRect tabToolsBtn{};
    UiRect tabMatsBtn{};
    std::array<UiRect, kMaxVisibleRecipes> recipeRows{};

    [[nodiscard]] UiRect backpackRect(i32 col, i32 row) const noexcept {
        return UiRect{
            gridX + static_cast<f32>(col) * (cellSize + cellGap),
            backpackY + static_cast<f32>(row) * (cellSize + cellGap),
            cellSize,
            cellSize,
        };
    }

    [[nodiscard]] UiRect hotbarRect(i32 col) const noexcept {
        return UiRect{
            gridX + static_cast<f32>(col) * (cellSize + cellGap),
            hotbarY,
            cellSize,
            cellSize,
        };
    }
};

[[nodiscard]] inline SurvivalInventoryLayout computeSurvivalInventoryLayout(int fbW, int fbH) noexcept {
    SurvivalInventoryLayout out{};
    out.cellSize = 50.0f;
    out.cellGap = 6.0f;
    constexpr f32 kPad = 18.0f;
    const f32 gridW = static_cast<f32>(SurvivalInventoryLayout::kCols) * out.cellSize +
                      static_cast<f32>(SurvivalInventoryLayout::kCols - 1) * out.cellGap; // 498px
    const f32 invW = gridW + kPad * 2.0f; // 534px
    constexpr f32 kCraftW = 324.0f;
    constexpr f32 kPanelGap = 12.0f;
    constexpr f32 kPanelH = 472.0f;
    const f32 totalW = invW + kPanelGap + kCraftW; // 870px

    const f32 startX = (static_cast<f32>(fbW) - totalW) * 0.5f;
    const f32 startY = std::max(14.0f, (static_cast<f32>(fbH) - kPanelH) * 0.5f);

    out.invPanel = UiRect{startX, startY, invW, kPanelH};
    out.closeBtn = UiRect{startX + invW - 34.0f, startY + 12.0f, 22.0f, 22.0f};
    out.charPreviewBox = UiRect{startX + kPad, startY + 46.0f, 162.0f, 162.0f};
    out.statsBox = UiRect{startX + kPad + 174.0f, startY + 46.0f, gridW - 174.0f, 162.0f};
    out.gridX = startX + kPad;
    out.backpackY = startY + 220.0f;
    out.hotbarY = out.backpackY + static_cast<f32>(SurvivalInventoryLayout::kBackpackRows) * (out.cellSize + out.cellGap) + 8.0f;

    const f32 craftX = startX + invW + kPanelGap;
    out.craftPanel = UiRect{craftX, startY, kCraftW, kPanelH};
    const f32 tabW = (kCraftW - kPad * 2.0f - 12.0f) / 3.0f;
    const f32 tabY = startY + 46.0f;
    out.tabAllBtn   = UiRect{craftX + kPad, tabY, tabW, 26.0f};
    out.tabToolsBtn = UiRect{craftX + kPad + (tabW + 6.0f), tabY, tabW, 26.0f};
    out.tabMatsBtn  = UiRect{craftX + kPad + (tabW + 6.0f) * 2.0f, tabY, tabW, 26.0f};

    constexpr f32 kRowH = 62.0f;
    constexpr f32 kRowGap = 8.0f;
    const f32 rowY0 = startY + 84.0f;
    for (std::size_t i = 0U; i < SurvivalInventoryLayout::kMaxVisibleRecipes; ++i) {
        out.recipeRows[i] = UiRect{
            craftX + kPad,
            rowY0 + static_cast<f32>(i) * (kRowH + kRowGap),
            kCraftW - kPad * 2.0f,
            kRowH,
        };
    }
    return out;
}

struct ArchitectToolbarLayout {
    UiRect bar{};
    UiRect castleBtn{};
    UiRect farmlandBtn{};
    UiRect villageBtn{};
    UiRect rerollBtn{};
    UiRect deleteBtn{};
    UiRect undoBtn{};
    UiRect redoBtn{};
    UiRect exitBtn{};
};

[[nodiscard]] inline ArchitectToolbarLayout computeArchitectToolbarLayout(int fbW, int /*fbH*/) noexcept {
    constexpr f32 kBtnH = 34.0f;
    constexpr f32 kPad = 8.0f;
    constexpr f32 kGap = 6.0f;
    constexpr std::array<f32, 8> kWidths{{106.0f, 122.0f, 112.0f, 98.0f, 88.0f, 70.0f, 70.0f, 76.0f}};
    f32 totalBtnW = 0.0f;
    for (f32 w : kWidths) totalBtnW += w;
    const f32 barW = totalBtnW + kGap * 7.0f + kPad * 2.0f;
    const f32 barH = kBtnH + kPad * 2.0f;
    const f32 barX = (static_cast<f32>(fbW) - barW) * 0.5f;
    const f32 barY = 14.0f;

    ArchitectToolbarLayout out{};
    out.bar = UiRect{barX, barY, barW, barH};
    f32 x = barX + kPad;
    const f32 y = barY + kPad;
    auto nextBtn = [&](std::size_t idx) noexcept -> UiRect {
        const UiRect r{x, y, kWidths[idx], kBtnH};
        x += kWidths[idx] + kGap;
        return r;
    };
    out.castleBtn   = nextBtn(0U);
    out.farmlandBtn = nextBtn(1U);
    out.villageBtn  = nextBtn(2U);
    out.rerollBtn   = nextBtn(3U);
    out.deleteBtn   = nextBtn(4U);
    out.undoBtn     = nextBtn(5U);
    out.redoBtn     = nextBtn(6U);
    out.exitBtn     = nextBtn(7U);
    return out;
}

[[nodiscard]] inline MainMenuLayout computeMainMenuLayout(int fbW, int fbH) noexcept {
    const f32 cx = static_cast<f32>(fbW) * 0.5f;
    const f32 cy = static_cast<f32>(fbH) * 0.5f;
    constexpr f32 kPanelW = 400.0f;
    constexpr f32 kPanelH = 482.0f;
    constexpr f32 kBtnW = 282.0f;
    constexpr f32 kBtnH = 44.0f;
    const f32 px = cx - kPanelW * 0.5f;
    const f32 py = cy - kPanelH * 0.5f;
    const f32 bx = cx - kBtnW * 0.5f;
    return MainMenuLayout{
        UiRect{px, py, kPanelW, kPanelH},
        UiRect{bx, py + 114.0f, kBtnW, kBtnH},
        UiRect{bx, py + 170.0f, kBtnW, kBtnH},
        UiRect{bx, py + 226.0f, kBtnW, kBtnH},
        UiRect{bx, py + 282.0f, kBtnW, kBtnH},
        UiRect{bx, py + 338.0f, kBtnW, kBtnH},
        UiRect{bx, py + 394.0f, kBtnW, kBtnH},
    };
}

[[nodiscard]] inline SinglePlayerLayout computeSinglePlayerLayout(int fbW, int fbH) noexcept {
    constexpr f32 kPanelW = 680.0f;
    constexpr f32 kPanelH = 500.0f;
    constexpr f32 kPad = 22.0f;
    constexpr f32 kRowH = 58.0f;
    constexpr f32 kRowGap = 8.0f;
    const f32 px = (static_cast<f32>(fbW) - kPanelW) * 0.5f;
    const f32 py = (static_cast<f32>(fbH) - kPanelH) * 0.5f;

    SinglePlayerLayout out{};
    out.panel = UiRect{px, py, kPanelW, kPanelH};
    out.changeCharBtn = UiRect{px + kPad, py + 16.0f, 224.0f, 34.0f};
    for (std::size_t i = 0; i < SinglePlayerLayout::kMaxVisible; ++i) {
        out.rows[i] = UiRect{
            px + kPad,
            py + 72.0f + static_cast<f32>(i) * (kRowH + kRowGap),
            kPanelW - kPad * 2.0f,
            kRowH,
        };
    }

    const f32 btnY1 = py + kPanelH - 100.0f;
    const f32 btnY2 = py + kPanelH - 50.0f;
    const f32 halfW = (kPanelW - kPad * 2.0f - 10.0f) * 0.5f;
    out.playBtn   = UiRect{px + kPad, btnY1, halfW, 40.0f};
    out.createBtn = UiRect{px + kPad + halfW + 10.0f, btnY1, halfW, 40.0f};
    out.deleteBtn = UiRect{px + kPad, btnY2, halfW, 38.0f};
    out.backBtn   = UiRect{px + kPad + halfW + 10.0f, btnY2, halfW, 38.0f};
    return out;
}

[[nodiscard]] inline CharacterSelectLayout computeCharacterSelectLayout(int fbW, int fbH) noexcept {
    constexpr f32 kPanelW = 860.0f;
    constexpr f32 kPanelH = 548.0f;
    constexpr f32 kPad = 22.0f;
    constexpr f32 kStageW = 300.0f;
    const f32 px = (static_cast<f32>(fbW) - kPanelW) * 0.5f;
    const f32 py = (static_cast<f32>(fbH) - kPanelH) * 0.5f;

    CharacterSelectLayout out{};
    out.panel = UiRect{px, py, kPanelW, kPanelH};
    out.previewBox = UiRect{px + kPad, py + 64.0f, kStageW, 396.0f};
    out.rotateLeftBtn  = UiRect{px + kPad, py + 470.0f, (kStageW - 10.0f) * 0.5f, 36.0f};
    out.rotateRightBtn = UiRect{px + kPad + (kStageW - 10.0f) * 0.5f + 10.0f, py + 470.0f, (kStageW - 10.0f) * 0.5f, 36.0f};

    const f32 rx = px + kPad + kStageW + 18.0f;
    const f32 rw = kPanelW - kPad * 2.0f - kStageW - 18.0f;
    constexpr f32 kRowH = 58.0f;
    constexpr f32 kRowGap = 8.0f;
    for (std::size_t i = 0; i < CharacterSelectLayout::kMaxVisible; ++i) {
        out.rows[i] = UiRect{rx, py + 64.0f + static_cast<f32>(i) * (kRowH + kRowGap), rw, kRowH};
    }

    const f32 btnY1 = py + kPanelH - 106.0f;
    const f32 btnY2 = py + kPanelH - 56.0f;
    const f32 halfW = (rw - 10.0f) * 0.5f;
    const f32 thirdW = (rw - 20.0f) / 3.0f;
    out.continueBtn = UiRect{rx, btnY1, halfW, 42.0f};
    out.createBtn   = UiRect{rx + halfW + 10.0f, btnY1, halfW, 42.0f};
    out.editBtn     = UiRect{rx, btnY2, thirdW, 38.0f};
    out.deleteBtn   = UiRect{rx + thirdW + 10.0f, btnY2, thirdW, 38.0f};
    out.backBtn     = UiRect{rx + (thirdW + 10.0f) * 2.0f, btnY2, thirdW, 38.0f};
    return out;
}

[[nodiscard]] inline CharacterCreatorLayout computeCharacterCreatorLayout(int fbW, int fbH) noexcept {
    constexpr f32 kPanelW = 940.0f;
    constexpr f32 kPanelH = 604.0f;
    constexpr f32 kPad = 20.0f;
    constexpr f32 kStageW = 300.0f;
    const f32 px = (static_cast<f32>(fbW) - kPanelW) * 0.5f;
    const f32 py = (static_cast<f32>(fbH) - kPanelH) * 0.5f;

    CharacterCreatorLayout out{};
    out.panel = UiRect{px, py, kPanelW, kPanelH};
    out.previewBox = UiRect{px + kPad, py + 58.0f, kStageW, 344.0f};
    const f32 halfStage = (kStageW - 10.0f) * 0.5f;
    out.rotateLeftBtn  = UiRect{px + kPad, py + 410.0f, halfStage, 30.0f};
    out.rotateRightBtn = UiRect{px + kPad + halfStage + 10.0f, py + 410.0f, halfStage, 30.0f};
    out.nameBox        = UiRect{px + kPad, py + 462.0f, kStageW, 34.0f};
    out.maleBtn        = UiRect{px + kPad, py + 506.0f, halfStage, 34.0f};
    out.femaleBtn      = UiRect{px + kPad + halfStage + 10.0f, py + 506.0f, halfStage, 34.0f};
    out.randomizeBtn   = UiRect{px + kPad, py + 550.0f, kStageW, 36.0f};

    const f32 rx = px + kPad + kStageW + 20.0f;
    const f32 rw = kPanelW - kPad * 2.0f - kStageW - 20.0f;

    auto layoutSwatches = [](auto& arr, f32 sx, f32 sy, f32 sw, f32 sh, f32 gap) noexcept {
        for (std::size_t i = 0; i < arr.size(); ++i) {
            arr[i] = UiRect{sx + static_cast<f32>(i) * (sw + gap), sy, sw, sh};
        }
    };

    // Row 0: Skin Tone (8 swatches)
    layoutSwatches(out.skinSwatches, rx, py + 80.0f, 36.0f, 24.0f, 6.0f);

    // Helper for Style Selector (< VALUE >) + Color Swatches on right
    auto layoutRow = [&](f32 rowY, UiRect& prevB, UiRect& nextB) noexcept {
        prevB = UiRect{rx, rowY, 32.0f, 30.0f};
        nextB = UiRect{rx + 216.0f, rowY, 32.0f, 30.0f};
    };

    layoutRow(py + 132.0f, out.eyePrevBtn, out.eyeNextBtn);
    layoutSwatches(out.eyeSwatches, rx + 260.0f, py + 135.0f, 28.0f, 24.0f, 5.0f);

    layoutRow(py + 196.0f, out.hairPrevBtn, out.hairNextBtn);
    layoutSwatches(out.hairSwatches, rx + 260.0f, py + 199.0f, 21.0f, 24.0f, 4.0f);

    layoutRow(py + 260.0f, out.topPrevBtn, out.topNextBtn);
    layoutSwatches(out.topSwatches, rx + 260.0f, py + 263.0f, 21.0f, 24.0f, 4.0f);

    layoutRow(py + 324.0f, out.bottomPrevBtn, out.bottomNextBtn);
    layoutSwatches(out.bottomSwatches, rx + 260.0f, py + 327.0f, 21.0f, 24.0f, 4.0f);

    layoutRow(py + 388.0f, out.bootsPrevBtn, out.bootsNextBtn);
    layoutSwatches(out.bootsSwatches, rx + 260.0f, py + 391.0f, 21.0f, 24.0f, 4.0f);

    layoutRow(py + 452.0f, out.accPrevBtn, out.accNextBtn);

    const f32 halfAct = (rw - 12.0f) * 0.5f;
    out.saveBtn   = UiRect{rx, py + 542.0f, halfAct, 44.0f};
    out.cancelBtn = UiRect{rx + halfAct + 12.0f, py + 542.0f, halfAct, 44.0f};
    return out;
}

[[nodiscard]] inline CreateWorldLayout computeCreateWorldLayout(int fbW, int fbH) noexcept {
    constexpr f32 kPanelW = 520.0f;
    constexpr f32 kPanelH = 442.0f;
    constexpr f32 kPad = 24.0f;
    const f32 px = (static_cast<f32>(fbW) - kPanelW) * 0.5f;
    const f32 py = (static_cast<f32>(fbH) - kPanelH) * 0.5f;
    const f32 innerW = kPanelW - kPad * 2.0f;
    const f32 halfW = (innerW - 10.0f) * 0.5f;

    CreateWorldLayout out{};
    out.panel         = UiRect{px, py, kPanelW, kPanelH};
    out.nameBox       = UiRect{px + kPad, py + 86.0f, innerW, 38.0f};
    out.survivalBtn   = UiRect{px + kPad, py + 158.0f, halfW, 40.0f};
    out.creativeBtn   = UiRect{px + kPad + halfW + 10.0f, py + 158.0f, halfW, 40.0f};
    out.normalTypeBtn = UiRect{px + kPad, py + 232.0f, halfW, 40.0f};
    out.flatTypeBtn   = UiRect{px + kPad + halfW + 10.0f, py + 232.0f, halfW, 40.0f};
    out.seedBox       = UiRect{px + kPad, py + 306.0f, innerW, 38.0f};
    out.createBtn     = UiRect{px + kPad, py + kPanelH - 58.0f, halfW, 42.0f};
    out.cancelBtn     = UiRect{px + kPad + halfW + 10.0f, py + kPanelH - 58.0f, halfW, 42.0f};
    return out;
}

[[nodiscard]] inline MultiPlayerLayout computeMultiPlayerLayout(int fbW, int fbH) noexcept {
    constexpr f32 kPanelW = 440.0f;
    constexpr f32 kPanelH = 248.0f;
    const f32 px = (static_cast<f32>(fbW) - kPanelW) * 0.5f;
    const f32 py = (static_cast<f32>(fbH) - kPanelH) * 0.5f;
    return MultiPlayerLayout{
        UiRect{px, py, kPanelW, kPanelH},
        UiRect{px + (kPanelW - 200.0f) * 0.5f, py + kPanelH - 64.0f, 200.0f, 42.0f},
    };
}

[[nodiscard]] inline RespawnOverlayLayout computeRespawnOverlayLayout(int fbW, int fbH) noexcept {
    constexpr f32 kPanelW = 380.0f;
    constexpr f32 kPanelH = 250.0f;
    constexpr f32 kBtnW = 248.0f;
    const f32 px = (static_cast<f32>(fbW) - kPanelW) * 0.5f;
    const f32 py = (static_cast<f32>(fbH) - kPanelH) * 0.5f;
    const f32 bx = px + (kPanelW - kBtnW) * 0.5f;
    return RespawnOverlayLayout{
        UiRect{px, py, kPanelW, kPanelH},
        UiRect{bx, py + 114.0f, kBtnW, 44.0f},
        UiRect{bx, py + 172.0f, kBtnW, 44.0f},
    };
}

[[nodiscard]] inline PauseMenuLayout computePauseMenuLayout(int fbW, int fbH) noexcept {
    const f32 cx = static_cast<f32>(fbW) * 0.5f;
    const f32 cy = static_cast<f32>(fbH) * 0.5f;
    constexpr f32 kPanelW = 360.0f;
    constexpr f32 kPanelH = 354.0f;
    constexpr f32 kBtnW = 248.0f;
    constexpr f32 kBtnH = 44.0f;
    const f32 px = cx - kPanelW * 0.5f;
    const f32 py = cy - kPanelH * 0.5f;
    const f32 bx = cx - kBtnW * 0.5f;
    return PauseMenuLayout{
        UiRect{px, py, kPanelW, kPanelH},
        UiRect{bx, py + 94.0f, kBtnW, kBtnH},
        UiRect{bx, py + 152.0f, kBtnW, kBtnH},
        UiRect{bx, py + 210.0f, kBtnW, kBtnH},
        UiRect{bx, py + 268.0f, kBtnW, kBtnH},
    };
}

[[nodiscard]] inline OptionsMenuLayout computeOptionsMenuLayout(int fbW, int fbH) noexcept {
    constexpr f32 kPanelW = 820.0f;
    constexpr f32 kPanelH = 574.0f;
    constexpr f32 kPad = 24.0f;
    const f32 px = (static_cast<f32>(fbW) - kPanelW) * 0.5f;
    const f32 py = (static_cast<f32>(fbH) - kPanelH) * 0.5f;
    const f32 innerW = kPanelW - kPad * 2.0f;

    OptionsMenuLayout out{};
    out.panel = UiRect{px, py, kPanelW, kPanelH};

    // Category tabs (Graphics active; Controls & Audio reserved for future updates)
    const f32 tabY = py + 58.0f;
    constexpr f32 kTabW = 148.0f;
    constexpr f32 kTabH = 30.0f;
    out.graphicsTab = UiRect{px + kPad, tabY, kTabW, kTabH};
    out.controlsTab = UiRect{px + kPad + (kTabW + 8.0f) * 1.0f, tabY, kTabW, kTabH};
    out.audioTab    = UiRect{px + kPad + (kTabW + 8.0f) * 2.0f, tabY, kTabW, kTabH};

    // Preset bar (4 presets aligned right/full)
    const f32 presetY = py + 104.0f;
    const f32 presetGap = 8.0f;
    const f32 presetBtnW = (innerW - 150.0f - presetGap * 3.0f) / 4.0f;
    for (std::size_t i = 0U; i < OptionsMenuLayout::kPresetCount; ++i) {
        out.presetBtns[i] = UiRect{
            px + kPad + 150.0f + static_cast<f32>(i) * (presetBtnW + presetGap),
            presetY,
            presetBtnW,
            32.0f,
        };
    }

    // Two clean columns of live graphics controls (60px row pitch)
    constexpr f32 kColGap = 28.0f;
    const f32 colW = (innerW - kColGap) * 0.5f;
    const f32 leftX = px + kPad;
    const f32 rightX = leftX + colW + kColGap;
    const f32 row0Y = py + 168.0f;
    constexpr f32 kRowPitch = 56.0f;
    constexpr f32 kCtrlH = 30.0f;
    constexpr f32 kSliderH = 22.0f;

    // Left column (5 World & LOD controls)
    out.renderDistTrack = UiRect{leftX, row0Y + 0.0f * kRowPitch + 20.0f, colW, kSliderH};
    out.lodToggleBtn    = UiRect{leftX, row0Y + 1.0f * kRowPitch + 16.0f, colW, kCtrlH};
    out.lodHorizonTrack = UiRect{leftX, row0Y + 2.0f * kRowPitch + 20.0f, colW, kSliderH};
    out.lodStyleBtn     = UiRect{leftX, row0Y + 3.0f * kRowPitch + 16.0f, colW, kCtrlH};
    out.lodTreesBtn     = UiRect{leftX, row0Y + 4.0f * kRowPitch + 16.0f, colW, kCtrlH};

    // Right column (6 Quality & Display controls)
    out.shadowQualityBtn = UiRect{rightX, row0Y + 0.0f * kRowPitch + 16.0f, colW, kCtrlH};
    out.grassDistTrack   = UiRect{rightX, row0Y + 1.0f * kRowPitch + 20.0f, colW, kSliderH};
    out.fovTrack         = UiRect{rightX, row0Y + 2.0f * kRowPitch + 20.0f, colW, kSliderH};
    out.fogDensityBtn    = UiRect{rightX, row0Y + 3.0f * kRowPitch + 16.0f, colW, kCtrlH};
    out.vsyncBtn         = UiRect{rightX, row0Y + 4.0f * kRowPitch + 16.0f, colW, kCtrlH};
    out.displayModeBtn   = UiRect{rightX, row0Y + 5.0f * kRowPitch + 16.0f, colW, kCtrlH};

    // Footer bar
    const f32 footY = py + kPanelH - 54.0f;
    out.resetBtn = UiRect{leftX, footY, 186.0f, 38.0f};
    out.backBtn  = UiRect{px + kPanelW - kPad - 186.0f, footY, 186.0f, 38.0f};
    return out;
}

[[nodiscard]] inline HotbarLayout computeHotbarLayout(int fbW, int fbH) noexcept {
    const f32 cx = static_cast<f32>(fbW) * 0.5f;
    constexpr f32 kSlotSize = 52.0f;
    constexpr f32 kSlotGap = 4.0f;
    constexpr f32 kBarPad = 6.0f;
    constexpr std::size_t kSlotCount = 9U;
    const f32 innerW = static_cast<f32>(kSlotCount) * kSlotSize + static_cast<f32>(kSlotCount - 1U) * kSlotGap;
    const f32 barW = innerW + kBarPad * 2.0f;
    const f32 barH = kSlotSize + kBarPad * 2.0f;
    const f32 barX = cx - barW * 0.5f;
    const f32 barY = static_cast<f32>(fbH) - barH - 14.0f;
    HotbarLayout out{};
    out.bar = UiRect{barX, barY, barW, barH};
    for (std::size_t i = 0; i < kSlotCount; ++i) {
        out.slots[i] = UiRect{
            barX + kBarPad + static_cast<f32>(i) * (kSlotSize + kSlotGap),
            barY + kBarPad,
            kSlotSize,
            kSlotSize,
        };
    }
    return out;
}

[[nodiscard]] inline CreativeCatalogLayout computeCreativeCatalogLayout(int fbW, int fbH) noexcept {
    CreativeCatalogLayout out{};
    out.cellSize = 54.0f;
    out.cellGap = 6.0f;
    const f32 gridW = static_cast<f32>(CreativeCatalogLayout::kCols) * out.cellSize +
                      static_cast<f32>(CreativeCatalogLayout::kCols - 1) * out.cellGap;
    const f32 gridH = static_cast<f32>(CreativeCatalogLayout::kRows) * out.cellSize +
                      static_cast<f32>(CreativeCatalogLayout::kRows - 1) * out.cellGap;
    constexpr f32 kPad = 18.0f;
    constexpr f32 kTabH = 26.0f;
    constexpr f32 kTabGap = 5.0f;
    constexpr f32 kScrollW = 4.0f;
    const f32 panelW = gridW + kPad * 2.0f + 10.0f;
    const f32 panelH = 126.0f + gridH + 38.0f;
    const f32 cx = static_cast<f32>(fbW) * 0.5f;
    const HotbarLayout hb = computeHotbarLayout(fbW, fbH);
    const f32 maxCenterY = hb.bar.y - 18.0f - panelH * 0.5f;
    const f32 cy = std::min(static_cast<f32>(fbH) * 0.45f, maxCenterY);
    const f32 px = cx - panelW * 0.5f;
    const f32 py = std::max(14.0f, cy - panelH * 0.5f);

    out.panel = UiRect{px, py, panelW, panelH};
    out.closeBtn = UiRect{px + panelW - 36.0f, py + 12.0f, 24.0f, 24.0f};
    const f32 tabAreaW = gridW;
    const f32 tabW = (tabAreaW - kTabGap * static_cast<f32>(kCreativeCategoryCount - 1U)) /
                     static_cast<f32>(kCreativeCategoryCount);
    for (std::size_t ti = 0U; ti < kCreativeCategoryCount; ++ti) {
        out.categoryTabs[ti] = UiRect{
            px + kPad + static_cast<f32>(ti) * (tabW + kTabGap),
            py + 44.0f,
            tabW,
            kTabH,
        };
    }
    out.searchBox = UiRect{px + kPad, py + 78.0f, gridW, 30.0f};
    out.clearSearchBtn = UiRect{px + kPad + gridW - 26.0f, py + 81.0f, 24.0f, 24.0f};
    out.gridX = px + kPad;
    out.gridY = py + 118.0f;
    out.scrollTrack = UiRect{out.gridX + gridW + 6.0f, out.gridY, kScrollW, gridH};
    return out;
}

struct BuildMenuLayout {
    UiRect panel{};
    UiRect closeBtn{};
    std::array<UiRect, kBlueprints.size()> items{};
};

[[nodiscard]] inline BuildMenuLayout computeBuildMenuLayout(int fbW, int fbH) noexcept {
    constexpr f32 kPanelW = 420.0f;
    constexpr f32 kRowH = 62.0f;
    constexpr f32 kRowGap = 10.0f;
    constexpr f32 kPad = 18.0f;
    const f32 listH = static_cast<f32>(kBlueprints.size()) * kRowH +
                      static_cast<f32>(kBlueprints.size() - 1U) * kRowGap;
    const f32 panelH = 64.0f + listH + 42.0f;
    const f32 px = (static_cast<f32>(fbW) - kPanelW) * 0.5f;
    const f32 py = (static_cast<f32>(fbH) - panelH) * 0.5f;

    BuildMenuLayout out{};
    out.panel = UiRect{px, py, kPanelW, panelH};
    out.closeBtn = UiRect{px + kPanelW - 36.0f, py + 12.0f, 24.0f, 24.0f};
    for (std::size_t i = 0; i < kBlueprints.size(); ++i) {
        out.items[i] = UiRect{
            px + kPad,
            py + 58.0f + static_cast<f32>(i) * (kRowH + kRowGap),
            kPanelW - kPad * 2.0f,
            kRowH,
        };
    }
    return out;
}

struct SaveSchematicLayout {
    UiRect panel{};
    UiRect closeBtn{};
    UiRect inputBox{};
    UiRect saveBtn{};
    UiRect cancelBtn{};
};

[[nodiscard]] inline SaveSchematicLayout computeSaveSchematicLayout(int fbW, int fbH) noexcept {
    constexpr f32 kPanelW = 440.0f;
    constexpr f32 kPanelH = 192.0f;
    constexpr f32 kPad = 18.0f;
    const f32 px = (static_cast<f32>(fbW) - kPanelW) * 0.5f;
    const f32 py = (static_cast<f32>(fbH) - kPanelH) * 0.5f;
    const f32 btnW = (kPanelW - kPad * 2.0f - 12.0f) * 0.5f;
    return SaveSchematicLayout{
        UiRect{px, py, kPanelW, kPanelH},
        UiRect{px + kPanelW - 36.0f, py + 12.0f, 24.0f, 24.0f},
        UiRect{px + kPad, py + 62.0f, kPanelW - kPad * 2.0f, 38.0f},
        UiRect{px + kPad, py + 118.0f, btnW, 42.0f},
        UiRect{px + kPad + btnW + 12.0f, py + 118.0f, btnW, 42.0f},
    };
}

struct LoadSchematicLayout {
    static constexpr std::size_t kMaxVisible = 7U;
    UiRect panel{};
    UiRect closeBtn{};
    std::array<UiRect, kMaxVisible> rows{};
};

[[nodiscard]] inline LoadSchematicLayout computeLoadSchematicLayout(int fbW, int fbH) noexcept {
    constexpr f32 kPanelW = 440.0f;
    constexpr f32 kRowH = 40.0f;
    constexpr f32 kRowGap = 8.0f;
    constexpr f32 kPad = 18.0f;
    const f32 listH = static_cast<f32>(LoadSchematicLayout::kMaxVisible) * kRowH +
                      static_cast<f32>(LoadSchematicLayout::kMaxVisible - 1U) * kRowGap;
    const f32 panelH = 60.0f + listH + 40.0f;
    const f32 px = (static_cast<f32>(fbW) - kPanelW) * 0.5f;
    const f32 py = (static_cast<f32>(fbH) - panelH) * 0.5f;
    LoadSchematicLayout out{};
    out.panel = UiRect{px, py, kPanelW, panelH};
    out.closeBtn = UiRect{px + kPanelW - 36.0f, py + 12.0f, 24.0f, 24.0f};
    for (std::size_t i = 0; i < LoadSchematicLayout::kMaxVisible; ++i) {
        out.rows[i] = UiRect{
            px + kPad,
            py + 56.0f + static_cast<f32>(i) * (kRowH + kRowGap),
            kPanelW - kPad * 2.0f,
            kRowH,
        };
    }
    return out;
}

struct DebugLineVertex {
    glm::vec3 pos{0.0f};
    glm::vec4 color{1.0f};
};

struct ThermalCubeInstance {
    glm::vec4 posAndScale{0.0f, 0.0f, 0.0f, 1.0f};
    glm::vec4 colorAndAlpha{1.0f, 0.5f, 0.2f, 0.35f};
};

struct CampfireRenderInstance {
    glm::vec3 worldPos{0.0f};
    f32 yawRad = 0.0f;
    bool lit = false;
    u8 burnStage = 0U;      // 0 = full logs, 1 = low logs, 2 = empty ash/charcoal
    f32 charAmount = 0.0f;  // [0..1] progressive blackening of firewood logs
};

struct PlacedTorchRenderInstance {
    glm::vec3 worldPos{0.0f};
    glm::ivec3 attachNormal{0, 1, 0}; // (0,1,0) = ground, (±1,0,0)/(0,0,±1) = wall-mounted
    bool lit = true;
};

struct GroundPlacedItemRenderInstance {
    glm::vec3 worldPos{0.0f};
    glm::ivec3 wallNormal{0, 1, 0};
    f32 yawRad = 0.0f;
    GroundPlacementMode mode = GroundPlacementMode::FloorQuadrant;
    ToolKind tool = ToolKind::None;
    MetalType metal = MetalType::Flint;
    u8 count = 1U;
    u8 slotIndex = 0U;
    glm::vec3 paintTipColor{0.82f, 0.14f, 0.14f};
};

/// Shared 1:1 world transform generator for Vintage Story–style floor items, 3D resource piles & wall-leaned tools
/// (called identically by both Vulkan 1.3 and OpenGL 4.6 DSA renderers!).
inline void appendPlacedGroundItemMatrices(
    const GroundPlacedItemRenderInstance& inst,
    const glm::vec3& boundsMin,
    const glm::vec3& boundsMax,
    std::vector<glm::mat4>& outMats) {
    const glm::vec3 size = glm::max(boundsMax - boundsMin, glm::vec3{0.02f});
    const glm::vec3 center = (boundsMin + boundsMax) * 0.5f;

    if (inst.mode == GroundPlacementMode::WallLean) {
        const f32 scale = (inst.tool == ToolKind::FishingRod) ? 0.62f
                        : ((inst.tool == ToolKind::FlintKnife || inst.tool == ToolKind::Paintbrush) ? 0.92f : 0.96f);
        const f32 tiltDeg = (inst.tool == ToolKind::FishingRod) ? -11.5f
                          : ((inst.tool == ToolKind::FlintKnife || inst.tool == ToolKind::Paintbrush) ? -16.5f : -14.0f);
        glm::mat4 m{1.0f};
        m = glm::translate(m, inst.worldPos + glm::vec3{0.0f, 0.006f, 0.0f});
        m = glm::rotate(m, inst.yawRad, glm::vec3{0.0f, 1.0f, 0.0f});
        m = glm::rotate(m, glm::radians(tiltDeg), glm::vec3{1.0f, 0.0f, 0.0f});
        // Rotate tools whose blade/head extends along Z so the flat side rests cleanly parallel to the wall!
        if (inst.tool != ToolKind::MetalShovel && inst.tool != ToolKind::FishingRod) {
            m = glm::rotate(m, glm::radians(90.0f), glm::vec3{0.0f, 1.0f, 0.0f});
        }
        m = glm::scale(m, glm::vec3{scale});
        m = glm::translate(m, glm::vec3{-center.x, -boundsMin.y, -center.z});
        outMats.push_back(m);
        return;
    }

    if (inst.mode == GroundPlacementMode::FloorPile) {
        const u8 cnt = std::clamp<u8>(inst.count, 1U, kMaxGroundFloorPileCount);
        const bool isStick = (inst.tool == ToolKind::Stick);
        for (u8 i = 0U; i < cnt; ++i) {
            const u32 layer = static_cast<u32>(i) / 4U;
            const u32 inLayer = static_cast<u32>(i) % 4U;
            glm::mat4 m{1.0f};
            if (isStick) {
                // Neat Vintage Story crossed-bundle stick pile (4 sticks per layer, alternating 90 deg!)
                const f32 spread = (static_cast<f32>(inLayer) - 1.5f) * 0.13f;
                const f32 layerY = static_cast<f32>(layer) * 0.072f;
                const f32 rotY = inst.yawRad + ((layer & 1U) != 0U ? 1.5707963f : 0.0f) +
                                 (static_cast<f32>((i * 7U) % 5U) - 2.0f) * 0.035f;
                const glm::vec3 dirSide{std::cos(rotY), 0.0f, -std::sin(rotY)};
                m = glm::translate(m, inst.worldPos + dirSide * spread + glm::vec3{0.0f, layerY + 0.004f, 0.0f});
                m = glm::rotate(m, rotY, glm::vec3{0.0f, 1.0f, 0.0f});
                m = glm::scale(m, glm::vec3{1.10f});
                m = glm::translate(m, glm::vec3{-center.x, -boundsMin.y, -center.z});
            } else {
                // Tidy tapered 3D cluster for Cobblestone / Flint / Copper Nugget
                const f32 shrink = std::max(0.45f, 1.0f - static_cast<f32>(layer) * 0.16f);
                const f32 ang = inst.yawRad + static_cast<f32>(inLayer) * 1.5707963f + static_cast<f32>(layer) * 0.7854f;
                const f32 rad = (cnt == 1U) ? 0.0f : (0.17f * shrink);
                const f32 layerY = static_cast<f32>(layer) * 0.095f;
                const glm::vec3 off{std::cos(ang) * rad, layerY + 0.004f, std::sin(ang) * rad};
                m = glm::translate(m, inst.worldPos + off);
                m = glm::rotate(m, ang + 0.35f * static_cast<f32>(i), glm::vec3{0.0f, 1.0f, 0.0f});
                m = glm::scale(m, glm::vec3{1.05f});
                m = glm::translate(m, glm::vec3{-center.x, -boundsMin.y, -center.z});
            }
            outMats.push_back(m);
        }
        return;
    }

    // GroundPlacementMode::FloorQuadrant (single item neatly laid flat on ground/slab/table)
    glm::mat4 m{1.0f};
    if (isResourceItem(inst.tool) || inst.tool == ToolKind::Firestarter || inst.tool == ToolKind::FlintAndSteel) {
        const f32 scale = (inst.tool == ToolKind::RawFish) ? 0.72f : 1.05f;
        if (inst.tool == ToolKind::RawFish) {
            // Lay caught fish flat on its side!
            const f32 halfThick = size.x * 0.5f * scale;
            m = glm::translate(m, inst.worldPos + glm::vec3{0.0f, halfThick + 0.006f, 0.0f});
            m = glm::rotate(m, inst.yawRad, glm::vec3{0.0f, 1.0f, 0.0f});
            m = glm::rotate(m, glm::radians(90.0f), glm::vec3{0.0f, 0.0f, 1.0f});
            m = glm::scale(m, glm::vec3{scale});
            m = glm::translate(m, -center);
        } else {
            m = glm::translate(m, inst.worldPos + glm::vec3{0.0f, 0.004f, 0.0f});
            m = glm::rotate(m, inst.yawRad, glm::vec3{0.0f, 1.0f, 0.0f});
            m = glm::scale(m, glm::vec3{scale});
            m = glm::translate(m, glm::vec3{-center.x, -boundsMin.y, -center.z});
        }
    } else if (inst.tool == ToolKind::MetalShovel) {
        const f32 scale = 0.74f;
        const f32 halfThick = size.z * 0.5f * scale;
        m = glm::translate(m, inst.worldPos + glm::vec3{0.0f, halfThick + 0.008f, 0.0f});
        m = glm::rotate(m, inst.yawRad, glm::vec3{0.0f, 1.0f, 0.0f});
        m = glm::rotate(m, glm::radians(90.0f), glm::vec3{1.0f, 0.0f, 0.0f});
        m = glm::scale(m, glm::vec3{scale});
        m = glm::translate(m, -center);
    } else {
        const f32 scale = (inst.tool == ToolKind::FishingRod) ? 0.48f
                        : ((inst.tool == ToolKind::FlintKnife || inst.tool == ToolKind::Paintbrush || isTorchTool(inst.tool)) ? 0.84f : 0.74f);
        const f32 halfThick = size.x * 0.5f * scale;
        m = glm::translate(m, inst.worldPos + glm::vec3{0.0f, halfThick + 0.008f, 0.0f});
        m = glm::rotate(m, inst.yawRad, glm::vec3{0.0f, 1.0f, 0.0f});
        m = glm::rotate(m, glm::radians(90.0f), glm::vec3{0.0f, 0.0f, 1.0f});
        m = glm::scale(m, glm::vec3{scale});
        m = glm::translate(m, -center);
    }
    outMats.push_back(m);
}

struct LogRenderInstance {
    glm::vec3 worldPos{0.0f};
    f32 yawRad = 0.0f;
    u8 species = 0U; // Matches TreeSpecies (0=Oak..9=Deadwood)
    f32 scale = 1.0f;
};

struct GhostBlueprintRenderInstance {
    glm::vec3 worldPos{0.0f};
    f32 yawRad = 0.0f;
    BlueprintKind kind = BlueprintKind::Campfire;
    bool stonesComplete = false;
    bool alongX = false;
};

struct SkeletonRenderInstance {
    glm::vec3 worldPos{0.0f};
    f32 yawRad = 0.0f;
    f32 hp = 260.0f;
    f32 maxHp = 260.0f;
    f32 hpFrac = 1.0f;
    f32 animTimeSec = 0.0f;
    f32 moveSpeed01 = 0.0f;
    f32 hitFlash01 = 0.0f;
    CombatState combatState = CombatState::Idle;
    MeleeAttackKind attackKind = MeleeAttackKind::None;
    f32 stateProgress01 = 0.0f;
    f32 chargeRatio = 0.0f;
    f32 telegraphIntensity01 = 0.0f; // 0..1 weapon glint brightness right before strike impact!
    bool telegraphIsHeavy = false;   // false = Gold Parry Flash, true = Crimson Heavy Warning
    CombatAnimPose combatPose{};
};

/// Exact world-space bone & weapon transforms captured at the instant a Skeleton shatters on death.
struct SkeletonBoneSpawnTransform {
    i32 boneIndex = -1; // >= 0: index into skeletonBoneMeshes_, -1: rusty iron sword
    glm::vec3 worldCenter{0.0f};
    glm::quat worldRot{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 localCenter{0.0f};
    glm::vec3 localHalfExtents{0.08f};
    bool isSkull = false;
};

/// One detached, physically tumbling Skeleton bone (or sword) scattered on the ground.
struct SkeletonBoneDebrisRenderInstance {
    i32 boneIndex = -1; // >= 0: index into skeletonBoneMeshes_, -1: rusty iron sword
    glm::mat4 modelMatrix{1.0f};
    glm::vec3 tint{1.0f};
};

/// World-space floating damage / combat status number projected onto the 2D HUD pass.
struct FloatingCombatTextRender {
    glm::vec3 worldPos{0.0f};
    std::string text;
    glm::vec4 color{1.0f, 1.0f, 1.0f, 1.0f};
    f32 scale = 2.6f;
};

enum class EquipAnimPhase : u8 {
    None = 0,
    Holstering = 1,
    Drawing = 2,
};

enum class FireActionKind : u8 {
    None = 0,
    FirestarterSpin = 1,
    FlintStrike = 2,
    TorchDip = 3,
};

struct BackHolsterSlotRender {
    bool visible = false;
    ToolKind tool = ToolKind::None;
    MetalType metal = MetalType::Flint;
};

struct FishingRenderState {
    FishingState state = FishingState::Idle;
    f32 castCharge01 = 0.0f;
    glm::vec3 bobberPos{0.0f};
    glm::vec3 lineEndPos{0.0f};
    f32 lineTension01 = 0.0f;
    f32 fishStamina01 = 0.0f;
    FishPullDir pullDir = FishPullDir::Resting;
    f32 counterQuality01 = 0.0f;
    f32 aimYawOffsetDeg = 0.0f;
    bool wrongDirection = false;
    bool isReeling = false;
    f32 fishDistMeters = 0.0f;
    f32 biteTimeLeft01 = 0.0f;
    glm::vec2 rodBendLocalXZ{0.0f};
    const char* fishName = nullptr;
    FishRarity fishRarity = FishRarity::Common;
    f32 fishLengthCm = 0.0f;
};

struct PlayerRenderState {
    bool visible = false;
    glm::vec3 worldPos{0.0f};
    f32 bodyYawRad = 0.0f;
    f32 headYawOffsetDeg = 0.0f;
    f32 headPitchDeg = 0.0f;
    f32 locomotionSpeed01 = 0.0f;
    bool isRunning = false;
    bool isFlying = false;
    PlayerStance stance = PlayerStance::Standing;
    f32 sneakBlend = 0.0f;
    f32 crouchBlend = 0.0f;
    f32 proneBlend = 0.0f;
    f32 swimBlend = 0.0f;
    f32 diveBlend = 0.0f;
    f32 swimPitchDeg = 0.0f;
    f32 climbBlend = 0.0f;
    f32 climbProgress01 = 0.0f;
    f32 animTimeSec = 0.0f;

    // Interactive player-in-water ripple rings & swimming V-wake
    static constexpr std::size_t kMaxWaterRipples = 12U;
    glm::vec4 waterPlayerRing{0.0f}; // xyz = player world pos, w = collar intensity [0..1]
    u32 waterRippleCount = 0U;
    std::array<glm::vec4, kMaxWaterRipples> waterRipples{}; // xy = worldXZ, z = spawnTimeSec, w = strength
    PlayerActionAnim actionAnim = PlayerActionAnim::None;
    f32 swingProgress01 = 0.0f;
    bool hideHead = false;
    HotbarItem heldItem{};
    std::array<BackHolsterSlotRender, 2> backHolster{};
    std::array<std::size_t, 2> backHolsterHotbarSlot{{BackHolsterAssignment::kNone, BackHolsterAssignment::kNone}};
    bool toolHolstered = false;
    EquipAnimPhase equipPhase = EquipAnimPhase::None;
    f32 equipProgress01 = 0.0f;
    u8 equipHolsterSlot = 0U; // 0 = right shoulder, 1 = left shoulder
    FireActionKind fireAction = FireActionKind::None;
    f32 fireActionProgress01 = 0.0f;
    glm::vec3 fireActionWorldPos{0.0f};
    const char* fireActionLabel = nullptr;

    // Melee Combat HUD & visual pose state
    bool combatHudVisible = false;
    CombatState combatState = CombatState::Idle;
    MeleeAttackKind combatAttackKind = MeleeAttackKind::None;
    f32 combatChargeRatio = 0.0f;
    f32 combatStamina = 100.0f;
    f32 combatMaxStamina = 100.0f;
    const char* combatShieldName = nullptr;
    f32 combatShieldDurability = 0.0f;
    f32 combatShieldMaxDurability = 0.0f;
    bool combatShieldBroken = false;

    // Parry Timing Telegraph & Active Parry Window Visual Cues
    f32 incomingTelegraph01 = 0.0f;     // 0..1 closing timing cue (>= 0.55 = golden PARRY NOW!)
    bool incomingIsHeavy = false;       // true = crimson HeavyCharged threat warning
    bool playerInParryWindow = false;   // true while player RMB guard is inside active parry_window
    f32 playerParryWindowFrac = 0.0f;   // 1..0 remaining fraction of active parry_window
    f32 combatFeedbackFlash = 0.0f;     // 1..0 brief confirmation burst (Parry / Block / Clank)
    glm::vec3 combatFeedbackColor{1.0f, 0.90f, 0.36f};
    CombatAnimPose combatPose{};
    FishingRenderState fishing{};

    // Active global character appearance (Male/Female rig + 3D head-attached hair!)
    BodyType bodyType = BodyType::Male;
    u8 hairStyleIdx = 1U;
    glm::vec3 hairColor{0.32f, 0.21f, 0.14f};

    // Player Acoustic / Stealth HUD state
    f32 noiseRadiusM = 0.0f;
    f32 noiseLevel01 = 0.0f;
    const char* noiseLabel = "SILENT";

    // Live Paintbrush bristle tint (matches active palette color, or clean ivory for Eraser!)
    glm::vec3 paintBrushTipColor{0.77f, 0.15f, 0.19f};
};

} // namespace voxel
