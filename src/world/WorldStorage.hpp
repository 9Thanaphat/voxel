#pragma once

#include "core/ToolItem.hpp"
#include "core/Types.hpp"
#include "world/PaintOverlaySystem.hpp"

#include <glm/vec3.hpp>

#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace voxel {

struct SavedBlockEdit {
    i32 x = 0;
    i32 y = 0;
    i32 z = 0;
    BlockId block = BlockId::Air;
};

struct SavedCampfire {
    glm::ivec3 blockPos{0};
    glm::vec3 worldPos{0.0f};
    f32 yawRad = 0.0f;
    bool lit = false;
    f32 fuel = 1.0f;
    f32 charAmount = 0.0f;
};

struct SavedLogPile {
    glm::ivec3 blockPos{0};
    glm::vec3 basePos{0.0f};
    u8 species = 0U;
    u8 count = 1U;
    bool alongX = false;
};

struct SavedCrop {
    glm::ivec3 soilPos{0};
    u8 stage = 0U;
    f32 stageProgress = 0.0f;
};

struct SavedTorch {
    glm::ivec3 blockPos{0};
    glm::vec3 worldPos{0.0f};
    glm::ivec3 attachNormal{0, 1, 0};
    bool lit = true;
};

struct SavedSnowPad {
    i32 x = 0;
    i32 y = 0;
    i32 z = 0;
    u8 level = 0U; // [1..10] = 10%..100% of 1 block
};

struct SavedGroundItem {
    glm::ivec3 cellPos{0};
    glm::ivec3 supportPos{0};
    glm::ivec3 floorSupportPos{0};
    glm::ivec3 wallNormal{0, 1, 0};
    glm::vec3 worldPos{0.0f};
    f32 yawRad = 0.0f;
    u8 slotIndex = 0U;
    u8 mode = 0U; // GroundPlacementMode
    ToolKind tool = ToolKind::None;
    MetalType metal = MetalType::Flint;
    u16 count = 1U;
    glm::vec3 paintTipColor{0.82f, 0.14f, 0.14f};
};

struct SavedFloraRecord {
    u64 propKey = 0ULL;
    f32 lastHarvestTotalDays = -1000.0f;
    f32 rainBonusAtHarvest = 0.0f;
    bool hasHarvested = false;
    bool uprooted = false;
};

struct WorldMetadata {
    std::string id;   // Directory name inside worlds/
    std::string name; // User-facing display name
    GameMode mode = GameMode::Survival;
    bool flatLand = false;
    i32 seed = 1337;
    i64 lastPlayedEpochSec = 0;

    bool hasSavedPlayer = false;
    glm::vec3 playerPos{0.0f};
    f32 yawDeg = -45.0f;
    f32 pitchDeg = -8.0f;
    f32 timeOfDay01 = 0.25f;
    f32 seasonDay = 3.84f; // Starts in Mid-Early Spring (Day 4/12, full Sakura bloom!)
    i32 seasonYear = 1;
    f32 health = 100.0f;
    f32 hunger = 100.0f;

    std::array<HotbarItem, 9> hotbar{};
    std::array<HotbarItem, 27> backpack{};
    std::size_t selectedSlot = 0U;
};

struct WorldEditDelta {
    std::vector<SavedBlockEdit> blocks;
    std::vector<SavedCampfire> campfires;
    std::vector<SavedLogPile> logPiles;
    std::vector<SavedCrop> crops;
    std::vector<u64> felledTreeKeys;
    std::vector<SavedTorch> torches;
    std::vector<SavedPaintFace> paintFaces;
    std::vector<SavedSnowPad> snowPads;
    std::vector<SavedGroundItem> groundItems;
    std::vector<SavedFloraRecord> floraRecords;
};

/// Parses a numeric seed or hashes an arbitrary non-empty string deterministically into an i32 seed.
[[nodiscard]] i32 parseOrHashSeed(std::string_view text, i32 fallbackRandomSeed) noexcept;

/// Formats a compact human-readable UTC/local date string (e.g. "2026-12-30 09:30") for world list rows.
[[nodiscard]] std::string formatWorldTimestamp(i64 epochSec);

/// Lists all valid saved worlds inside `worldsDir`, sorted by `lastPlayedEpochSec` descending.
[[nodiscard]] std::vector<WorldMetadata> listSavedWorlds(const std::filesystem::path& worldsDir);

/// Creates a new saved world folder with unique slug ID and writes its initial `world.meta`.
[[nodiscard]] std::optional<WorldMetadata> createWorldRecord(
    const std::filesystem::path& worldsDir,
    std::string_view displayName,
    GameMode mode,
    bool flatLand,
    i32 seed);

/// Loads metadata for a single world directory (`worldsDir / id / world.meta`).
[[nodiscard]] std::optional<WorldMetadata> loadWorldMetadata(
    const std::filesystem::path& worldsDir,
    std::string_view worldId);

/// Saves `world.meta` and `edits.dat` atomically into `worldsDir / meta.id/`.
[[nodiscard]] bool saveWorldState(
    const std::filesystem::path& worldsDir,
    const WorldMetadata& meta,
    const WorldEditDelta& delta);

/// Loads `edits.dat` from `worldsDir / worldId/` (returns empty delta if file does not exist yet).
[[nodiscard]] WorldEditDelta loadWorldEdits(
    const std::filesystem::path& worldsDir,
    std::string_view worldId);

/// Safely removes `worldsDir / worldId` (rejects empty or traversal IDs).
[[nodiscard]] bool deleteSavedWorld(
    const std::filesystem::path& worldsDir,
    std::string_view worldId);

} // namespace voxel
