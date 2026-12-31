#pragma once

#include "core/Types.hpp"

#include <glm/vec3.hpp>

#include <array>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace voxel {

enum class BodyType : u8 {
    Male = 0,
    Female = 1,
};

inline constexpr std::size_t kCharacterSkinWidth = 64U;
inline constexpr std::size_t kCharacterSkinHeight = 64U;
inline constexpr std::size_t kCharacterSkinByteCount = kCharacterSkinWidth * kCharacterSkinHeight * 4U;

inline constexpr u8 kSkinToneCount = 8U;
inline constexpr u8 kEyeStyleCount = 4U;
inline constexpr u8 kEyeColorCount = 8U;
inline constexpr u8 kHairStyleCount = 9U;   // 0 = Bald + 1..8 3D Blockbench hairstyles
inline constexpr u8 kHairColorCount = 12U;
inline constexpr u8 kTopStyleCount = 7U;    // 0 = None + 1..6 2D shirts/jackets
inline constexpr u8 kBottomStyleCount = 6U; // 0 = None + 1..5 2D trousers/shorts/skirt
inline constexpr u8 kBootsStyleCount = 5U;  // 0 = Barefoot + 1..4 2D footwear
inline constexpr u8 kClothColorCount = 12U;
inline constexpr u8 kAccessoryCount = 5U;   // 0 = None + 1..4 2D detail overlays

/// Global, world-independent Character Skin Profile (usable across all Survival/Creative/Flatland worlds!).
struct CharacterProfile {
    std::string id{"char_default"};
    std::string name{"EXPLORER"};
    BodyType bodyType = BodyType::Male;

    u8 skinToneIdx = 2U;
    u8 eyeStyleIdx = 0U;
    u8 eyeColorIdx = 1U;
    u8 hairStyleIdx = 1U;   // Short Crop default
    u8 hairColorIdx = 1U;   // Warm Chestnut Brown default

    u8 topStyleIdx = 1U;    // Adventurer Tunic
    u8 topColorIdx = 4U;    // Forest Sage
    u8 bottomStyleIdx = 1U; // Explorer Trousers
    u8 bottomColorIdx = 1U; // Charcoal Slate
    u8 bootsStyleIdx = 1U;  // Explorer Boots
    u8 bootsColorIdx = 3U;  // Dark Leather Brown
    u8 accessoryIdx = 3U;   // Belt + Wrist Bracers

    void clampIndices() noexcept;
};

struct CharacterRoster {
    std::vector<CharacterProfile> profiles;
    std::string activeId;

    [[nodiscard]] const CharacterProfile& activeProfile() const noexcept;
    [[nodiscard]] std::size_t activeIndex() const noexcept;
};

/// 64x64 RGBA8 pixel buffer for a single 2D layer or final composited character skin (heap-backed RAII).
struct CharacterSkinImage {
    std::vector<u8> rgba;
    bool valid = false;
};

/// Cached 64x64 RGBA 2D layer PNG assets (populated via TextureLoader on the host, zero GL/SDL here!).
struct CharacterLayerBank {
    CharacterSkinImage baseSkin{};
    CharacterSkinImage underMale{};
    CharacterSkinImage underFemale{};
    std::array<CharacterSkinImage, kEyeStyleCount> eyes{};
    std::array<CharacterSkinImage, kBottomStyleCount> bottoms{};  // index 0 unused (None)
    std::array<CharacterSkinImage, kTopStyleCount> tops{};        // index 0 unused (None)
    std::array<CharacterSkinImage, kBootsStyleCount> boots{};     // index 0 unused (Barefoot)
    std::array<CharacterSkinImage, kAccessoryCount> accessories{}; // index 0 unused (None)
};

// Palette & human-readable label tables (pure CPU)
[[nodiscard]] glm::vec3 skinToneColor(u8 idx) noexcept;
[[nodiscard]] glm::vec3 eyeColorRgb(u8 idx) noexcept;
[[nodiscard]] glm::vec3 hairColorRgb(u8 idx) noexcept;
[[nodiscard]] glm::vec3 clothColorRgb(u8 idx) noexcept;

[[nodiscard]] const char* bodyTypeName(BodyType b) noexcept;
[[nodiscard]] const char* skinToneName(u8 idx) noexcept;
[[nodiscard]] const char* eyeStyleName(u8 idx) noexcept;
[[nodiscard]] const char* hairStyleName(u8 idx) noexcept;
[[nodiscard]] const char* topStyleName(u8 idx) noexcept;
[[nodiscard]] const char* bottomStyleName(u8 idx) noexcept;
[[nodiscard]] const char* bootsStyleName(u8 idx) noexcept;
[[nodiscard]] const char* accessoryStyleName(u8 idx) noexcept;

/// Deterministic randomizer for the Character Creator [RANDOMIZE] button.
[[nodiscard]] CharacterProfile randomizeCharacterProfile(const CharacterProfile& base, u64 seed) noexcept;

/// Loads all 26 2D character layer PNGs using a caller-supplied PNG reader callback (e.g. loadRgbaImage).
using LayerPngLoadFn = std::function<bool(const std::filesystem::path& path, CharacterSkinImage& outImg)>;
void loadCharacterLayerBank(
    const std::filesystem::path& charTexDir,
    const LayerPngLoadFn& loader,
    CharacterLayerBank& outBank);

/// Pure-CPU 7-layer 2D alpha-over + tint compositor producing a final 64x64 RGBA8 player texture.
/// Falls back cleanly to a procedural base if bank PNGs were not loaded (headless tests!).
[[nodiscard]] CharacterSkinImage compositeCharacterSkin(
    const CharacterProfile& profile,
    const CharacterLayerBank& bank);

/// Pure-CPU JSON storage for global Character Profiles inside `characters/profiles.json`.
[[nodiscard]] CharacterRoster loadCharacterRoster(const std::filesystem::path& charactersDir);
bool saveCharacterRoster(const std::filesystem::path& charactersDir, const CharacterRoster& roster);
[[nodiscard]] std::string makeUniqueCharacterId(const CharacterRoster& roster, std::string_view nameHint);

} // namespace voxel
