#include "world/CharacterProfile.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <sstream>

namespace voxel {

namespace {

constexpr std::array<glm::vec3, kSkinToneCount> kSkinTones{{
    {0.98f, 0.87f, 0.78f}, // 0: Porcelain Fair
    {0.95f, 0.80f, 0.67f}, // 1: Warm Ivory
    {0.90f, 0.73f, 0.58f}, // 2: Peach Tan (Default)
    {0.82f, 0.64f, 0.48f}, // 3: Golden Olive
    {0.72f, 0.52f, 0.38f}, // 4: Honey Bronze
    {0.58f, 0.40f, 0.28f}, // 5: Warm Chestnut
    {0.44f, 0.30f, 0.22f}, // 6: Deep Umber
    {0.32f, 0.22f, 0.17f}, // 7: Rich Ebony
}};

constexpr std::array<glm::vec3, kEyeColorCount> kEyeColors{{
    {0.18f, 0.15f, 0.14f}, // 0: Obsidian
    {0.38f, 0.24f, 0.14f}, // 1: Warm Brown
    {0.22f, 0.48f, 0.76f}, // 2: Ocean Blue
    {0.22f, 0.56f, 0.34f}, // 3: Forest Green
    {0.62f, 0.48f, 0.20f}, // 4: Amber Hazel
    {0.42f, 0.50f, 0.58f}, // 5: Storm Gray
    {0.52f, 0.30f, 0.68f}, // 6: Amethyst
    {0.72f, 0.24f, 0.24f}, // 7: Crimson
}};

constexpr std::array<glm::vec3, kHairColorCount> kHairColors{{
    {0.13f, 0.13f, 0.15f}, // 0: Raven Black
    {0.32f, 0.21f, 0.14f}, // 1: Chestnut Brown
    {0.52f, 0.36f, 0.22f}, // 2: Warm Caramel
    {0.82f, 0.69f, 0.40f}, // 3: Honey Blonde
    {0.70f, 0.31f, 0.17f}, // 4: Copper Auburn
    {0.58f, 0.16f, 0.18f}, // 5: Crimson Red
    {0.84f, 0.85f, 0.88f}, // 6: Silver White
    {0.48f, 0.50f, 0.54f}, // 7: Ash Gray
    {0.20f, 0.30f, 0.50f}, // 8: Midnight Blue
    {0.22f, 0.44f, 0.40f}, // 9: Deep Teal
    {0.42f, 0.26f, 0.48f}, // 10: Dusk Violet
    {0.78f, 0.50f, 0.56f}, // 11: Dusty Rose
}};

constexpr std::array<glm::vec3, kClothColorCount> kClothColors{{
    {0.86f, 0.84f, 0.78f}, // 0: Natural Linen
    {0.24f, 0.26f, 0.30f}, // 1: Charcoal Slate
    {0.44f, 0.46f, 0.48f}, // 2: Stone Gray
    {0.42f, 0.28f, 0.19f}, // 3: Saddle Brown
    {0.29f, 0.42f, 0.28f}, // 4: Forest Sage
    {0.46f, 0.48f, 0.26f}, // 5: Olive Moss
    {0.24f, 0.36f, 0.52f}, // 6: Indigo Denim
    {0.22f, 0.46f, 0.48f}, // 7: Coastal Teal
    {0.62f, 0.24f, 0.22f}, // 8: Rustic Crimson
    {0.72f, 0.46f, 0.22f}, // 9: Ochre Rust
    {0.76f, 0.64f, 0.28f}, // 10: Harvest Gold
    {0.42f, 0.28f, 0.44f}, // 11: Plum Berry
}};

[[nodiscard]] inline u64 splitMix64Char(u64 x) noexcept {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27U)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31U);
}

[[nodiscard]] inline u8 clampByte(f32 v) noexcept {
    return static_cast<u8>(std::clamp(std::lround(v), 0L, 255L));
}

void blendLayerOver(
    CharacterSkinImage& dst,
    const CharacterSkinImage& src,
    const glm::vec3& tint,
    bool applyTintToGrayscaleOnly,
    bool applyTintAll) noexcept {
    if (!src.valid || src.rgba.size() != kCharacterSkinByteCount || dst.rgba.size() != kCharacterSkinByteCount) {
        return;
    }
    for (std::size_t i = 0U; i < kCharacterSkinByteCount; i += 4U) {
        const u8 sa = src.rgba[i + 3U];
        if (sa == 0U) {
            continue;
        }
        f32 sr = static_cast<f32>(src.rgba[i + 0U]);
        f32 sg = static_cast<f32>(src.rgba[i + 1U]);
        f32 sb = static_cast<f32>(src.rgba[i + 2U]);

        bool doTint = applyTintAll;
        if (applyTintToGrayscaleOnly) {
            const f32 mx = std::max({sr, sg, sb});
            const f32 mn = std::min({sr, sg, sb});
            doTint = ((mx - mn) < 14.0f);
        }
        if (doTint) {
            sr *= tint.r;
            sg *= tint.g;
            sb *= tint.b;
        }

        if (sa == 255U) {
            dst.rgba[i + 0U] = clampByte(sr);
            dst.rgba[i + 1U] = clampByte(sg);
            dst.rgba[i + 2U] = clampByte(sb);
            dst.rgba[i + 3U] = 255U;
        } else {
            const f32 a = static_cast<f32>(sa) / 255.0f;
            const f32 invA = 1.0f - a;
            dst.rgba[i + 0U] = clampByte(sr * a + static_cast<f32>(dst.rgba[i + 0U]) * invA);
            dst.rgba[i + 1U] = clampByte(sg * a + static_cast<f32>(dst.rgba[i + 1U]) * invA);
            dst.rgba[i + 2U] = clampByte(sb * a + static_cast<f32>(dst.rgba[i + 2U]) * invA);
            dst.rgba[i + 3U] = 255U;
        }
    }
}

void blendEyesLayerOver(
    CharacterSkinImage& dst,
    const CharacterSkinImage& eyes,
    const glm::vec3& eyeCol,
    const glm::vec3& browCol) noexcept {
    if (!eyes.valid || eyes.rgba.size() != kCharacterSkinByteCount || dst.rgba.size() != kCharacterSkinByteCount) {
        return;
    }
    for (std::size_t i = 0U; i < kCharacterSkinByteCount; i += 4U) {
        const u8 sa = eyes.rgba[i + 3U];
        if (sa == 0U) {
            continue;
        }
        const u8 r = eyes.rgba[i + 0U];
        const u8 g = eyes.rgba[i + 1U];
        const u8 b = eyes.rgba[i + 2U];

        f32 sr = static_cast<f32>(r);
        f32 sg = static_cast<f32>(g);
        f32 sb = static_cast<f32>(b);

        // Color-key markers from generate_character_assets.py:
        //   Pure Green   (0, 255, 0)   -> Eye Iris color
        //   Pure Magenta (255, 0, 255) -> Eyebrow color (matched to hair!)
        if (r < 20U && g > 235U && b < 20U) {
            sr = eyeCol.r * 255.0f;
            sg = eyeCol.g * 255.0f;
            sb = eyeCol.b * 255.0f;
        } else if (r > 235U && g < 20U && b > 235U) {
            sr = browCol.r * 215.0f;
            sg = browCol.g * 215.0f;
            sb = browCol.b * 215.0f;
        }

        const f32 a = static_cast<f32>(sa) / 255.0f;
        const f32 invA = 1.0f - a;
        dst.rgba[i + 0U] = clampByte(sr * a + static_cast<f32>(dst.rgba[i + 0U]) * invA);
        dst.rgba[i + 1U] = clampByte(sg * a + static_cast<f32>(dst.rgba[i + 1U]) * invA);
        dst.rgba[i + 2U] = clampByte(sb * a + static_cast<f32>(dst.rgba[i + 2U]) * invA);
        dst.rgba[i + 3U] = 255U;
    }
}

[[nodiscard]] std::string escapeJsonStr(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 4U);
    for (char ch : s) {
        if (ch == '"' || ch == '\\') {
            out.push_back('\\');
        }
        if (ch >= 32 && ch < 127) {
            out.push_back(ch);
        }
    }
    return out;
}

[[nodiscard]] bool extractJsonString(std::string_view obj, std::string_view key, std::string& out) {
    const std::string needle = "\"" + std::string(key) + "\"";
    std::size_t p = obj.find(needle);
    if (p == std::string_view::npos) return false;
    p = obj.find(':', p + needle.size());
    if (p == std::string_view::npos) return false;
    p = obj.find('"', p + 1U);
    if (p == std::string_view::npos) return false;
    ++p;
    std::string val;
    while (p < obj.size()) {
        const char ch = obj[p++];
        if (ch == '\\' && p < obj.size()) {
            val.push_back(obj[p++]);
        } else if (ch == '"') {
            out = std::move(val);
            return true;
        } else {
            val.push_back(ch);
        }
    }
    return false;
}

[[nodiscard]] bool extractJsonU8(std::string_view obj, std::string_view key, u8& out) {
    const std::string needle = "\"" + std::string(key) + "\"";
    std::size_t p = obj.find(needle);
    if (p == std::string_view::npos) return false;
    p = obj.find(':', p + needle.size());
    if (p == std::string_view::npos) return false;
    ++p;
    while (p < obj.size() && (obj[p] == ' ' || obj[p] == '\t' || obj[p] == '\n' || obj[p] == '\r')) {
        ++p;
    }
    if (p >= obj.size() || !std::isdigit(static_cast<unsigned char>(obj[p]))) {
        return false;
    }
    int v = 0;
    while (p < obj.size() && std::isdigit(static_cast<unsigned char>(obj[p]))) {
        v = v * 10 + (obj[p] - '0');
        ++p;
    }
    out = static_cast<u8>(std::clamp(v, 0, 255));
    return true;
}

} // namespace

void CharacterProfile::clampIndices() noexcept {
    skinToneIdx = static_cast<u8>(skinToneIdx % kSkinToneCount);
    eyeStyleIdx = static_cast<u8>(eyeStyleIdx % kEyeStyleCount);
    eyeColorIdx = static_cast<u8>(eyeColorIdx % kEyeColorCount);
    hairStyleIdx = static_cast<u8>(hairStyleIdx % kHairStyleCount);
    hairColorIdx = static_cast<u8>(hairColorIdx % kHairColorCount);
    topStyleIdx = static_cast<u8>(topStyleIdx % kTopStyleCount);
    topColorIdx = static_cast<u8>(topColorIdx % kClothColorCount);
    bottomStyleIdx = static_cast<u8>(bottomStyleIdx % kBottomStyleCount);
    bottomColorIdx = static_cast<u8>(bottomColorIdx % kClothColorCount);
    bootsStyleIdx = static_cast<u8>(bootsStyleIdx % kBootsStyleCount);
    bootsColorIdx = static_cast<u8>(bootsColorIdx % kClothColorCount);
    accessoryIdx = static_cast<u8>(accessoryIdx % kAccessoryCount);
    if (name.empty()) {
        name = "EXPLORER";
    }
    if (id.empty()) {
        id = "char_default";
    }
}

const CharacterProfile& CharacterRoster::activeProfile() const noexcept {
    static const CharacterProfile kFallback{};
    if (profiles.empty()) {
        return kFallback;
    }
    return profiles[activeIndex()];
}

std::size_t CharacterRoster::activeIndex() const noexcept {
    if (profiles.empty()) {
        return 0U;
    }
    for (std::size_t i = 0U; i < profiles.size(); ++i) {
        if (profiles[i].id == activeId) {
            return i;
        }
    }
    return 0U;
}

glm::vec3 skinToneColor(u8 idx) noexcept {
    return kSkinTones[static_cast<std::size_t>(idx % kSkinToneCount)];
}

glm::vec3 eyeColorRgb(u8 idx) noexcept {
    return kEyeColors[static_cast<std::size_t>(idx % kEyeColorCount)];
}

glm::vec3 hairColorRgb(u8 idx) noexcept {
    return kHairColors[static_cast<std::size_t>(idx % kHairColorCount)];
}

glm::vec3 clothColorRgb(u8 idx) noexcept {
    return kClothColors[static_cast<std::size_t>(idx % kClothColorCount)];
}

const char* bodyTypeName(BodyType b) noexcept {
    return (b == BodyType::Female) ? "FEMALE" : "MALE";
}

const char* skinToneName(u8 idx) noexcept {
    constexpr std::array<const char*, kSkinToneCount> kNames{{
        "PORCELAIN", "IVORY", "PEACH TAN", "OLIVE", "BRONZE", "CHESTNUT", "UMBER", "EBONY"
    }};
    return kNames[static_cast<std::size_t>(idx % kSkinToneCount)];
}

const char* eyeStyleName(u8 idx) noexcept {
    constexpr std::array<const char*, kEyeStyleCount> kNames{{
        "CLASSIC", "SHARP", "EXPRESSIVE", "WARM SMILE"
    }};
    return kNames[static_cast<std::size_t>(idx % kEyeStyleCount)];
}

const char* hairStyleName(u8 idx) noexcept {
    constexpr std::array<const char*, kHairStyleCount> kNames{{
        "BALD", "SHORT CROP", "SPIKY", "SIDE FRINGE", "BOB CUT",
        "LONG FLOWING", "HIGH PONYTAIL", "TWIN PIGTAILS", "TOP KNOT"
    }};
    return kNames[static_cast<std::size_t>(idx % kHairStyleCount)];
}

const char* topStyleName(u8 idx) noexcept {
    constexpr std::array<const char*, kTopStyleCount> kNames{{
        "NONE", "TUNIC", "SHORT TEE", "EXPLORER VEST", "FLANNEL SHIRT", "HOODED JACKET", "LEATHER JERKIN"
    }};
    return kNames[static_cast<std::size_t>(idx % kTopStyleCount)];
}

const char* bottomStyleName(u8 idx) noexcept {
    constexpr std::array<const char*, kBottomStyleCount> kNames{{
        "NONE", "TROUSERS", "CARGO SHORTS", "PIONEER SKIRT", "LEGGINGS", "WORKER PANTS"
    }};
    return kNames[static_cast<std::size_t>(idx % kBottomStyleCount)];
}

const char* bootsStyleName(u8 idx) noexcept {
    constexpr std::array<const char*, kBootsStyleCount> kNames{{
        "BAREFOOT", "EXPLORER BOOTS", "RIDING BOOTS", "SANDALS", "SHIN WRAPS"
    }};
    return kNames[static_cast<std::size_t>(idx % kBootsStyleCount)];
}

const char* accessoryStyleName(u8 idx) noexcept {
    constexpr std::array<const char*, kAccessoryCount> kNames{{
        "NONE", "LEATHER BELT", "WRIST BRACERS", "BELT + BRACERS", "CRIMSON SCARF"
    }};
    return kNames[static_cast<std::size_t>(idx % kAccessoryCount)];
}

CharacterProfile randomizeCharacterProfile(const CharacterProfile& base, u64 seed) noexcept {
    CharacterProfile p = base;
    u64 s = splitMix64Char(seed ^ 0xA5C3F19DULL);
    auto nextU8 = [&](u8 mod) noexcept -> u8 {
        s = splitMix64Char(s);
        return static_cast<u8>(s % mod);
    };
    p.bodyType = (nextU8(2U) == 0U) ? BodyType::Male : BodyType::Female;
    p.skinToneIdx = nextU8(kSkinToneCount);
    p.eyeStyleIdx = nextU8(kEyeStyleCount);
    p.eyeColorIdx = nextU8(kEyeColorCount);
    p.hairStyleIdx = static_cast<u8>(1U + nextU8(kHairStyleCount - 1U)); // Prefer visible 3D hair on randomize
    p.hairColorIdx = nextU8(kHairColorCount);
    p.topStyleIdx = static_cast<u8>(1U + nextU8(kTopStyleCount - 1U));
    p.topColorIdx = nextU8(kClothColorCount);
    p.bottomStyleIdx = static_cast<u8>(1U + nextU8(kBottomStyleCount - 1U));
    p.bottomColorIdx = nextU8(kClothColorCount);
    p.bootsStyleIdx = static_cast<u8>(1U + nextU8(kBootsStyleCount - 1U));
    p.bootsColorIdx = nextU8(kClothColorCount);
    p.accessoryIdx = nextU8(kAccessoryCount);
    p.clampIndices();
    return p;
}

void loadCharacterLayerBank(
    const std::filesystem::path& charTexDir,
    const LayerPngLoadFn& loader,
    CharacterLayerBank& outBank) {
    if (!loader) {
        return;
    }
    auto tryLoad = [&](const char* fname, CharacterSkinImage& dst) {
        const std::filesystem::path p = charTexDir / fname;
        if (std::filesystem::exists(p)) {
            dst.valid = loader(p, dst);
        }
    };
    tryLoad("base_skin.png", outBank.baseSkin);
    tryLoad("under_male.png", outBank.underMale);
    tryLoad("under_female.png", outBank.underFemale);
    for (u8 i = 0U; i < kEyeStyleCount; ++i) {
        const std::string fn = "eyes_" + std::to_string(i) + ".png";
        tryLoad(fn.c_str(), outBank.eyes[i]);
    }
    for (u8 i = 1U; i < kBottomStyleCount; ++i) {
        const std::string fn = "bottom_" + std::to_string(i) + ".png";
        tryLoad(fn.c_str(), outBank.bottoms[i]);
    }
    for (u8 i = 1U; i < kTopStyleCount; ++i) {
        const std::string fn = "top_" + std::to_string(i) + ".png";
        tryLoad(fn.c_str(), outBank.tops[i]);
    }
    for (u8 i = 1U; i < kBootsStyleCount; ++i) {
        const std::string fn = "boots_" + std::to_string(i) + ".png";
        tryLoad(fn.c_str(), outBank.boots[i]);
    }
    for (u8 i = 1U; i < kAccessoryCount; ++i) {
        const std::string fn = "acc_" + std::to_string(i) + ".png";
        tryLoad(fn.c_str(), outBank.accessories[i]);
    }
}

CharacterSkinImage compositeCharacterSkin(
    const CharacterProfile& rawProfile,
    const CharacterLayerBank& bank) {
    CharacterProfile p = rawProfile;
    p.clampIndices();

    CharacterSkinImage out{};
    out.rgba.resize(kCharacterSkinByteCount, 255U);
    out.valid = true;

    // Fill clean background color (skin tone) so any padded border texels never bleed black!
    const glm::vec3 skinCol = skinToneColor(p.skinToneIdx);
    const u8 bgR = clampByte(skinCol.r * 210.0f);
    const u8 bgG = clampByte(skinCol.g * 210.0f);
    const u8 bgB = clampByte(skinCol.b * 210.0f);
    for (std::size_t i = 0U; i < kCharacterSkinByteCount; i += 4U) {
        out.rgba[i + 0U] = bgR;
        out.rgba[i + 1U] = bgG;
        out.rgba[i + 2U] = bgB;
        out.rgba[i + 3U] = 255U;
    }

    // Layer 0: Base Skin shaded across all UV regions
    blendLayerOver(out, bank.baseSkin, skinCol, false, true);

    // Layer 1: Eyes, Eyebrows & Mouth (color-keyed green -> eye color, magenta -> hair color!)
    blendEyesLayerOver(out, bank.eyes[p.eyeStyleIdx], eyeColorRgb(p.eyeColorIdx), hairColorRgb(p.hairColorIdx));

    // Layer 2: Modest base undergarment matching body type
    const CharacterSkinImage& under = (p.bodyType == BodyType::Female) ? bank.underFemale : bank.underMale;
    blendLayerOver(out, under, glm::vec3{1.0f}, false, false);

    // Layer 3: Bottoms / Pants / Skirt (2D layer, tinted cleanly)
    if (p.bottomStyleIdx > 0U && p.bottomStyleIdx < kBottomStyleCount) {
        blendLayerOver(out, bank.bottoms[p.bottomStyleIdx], clothColorRgb(p.bottomColorIdx), true, false);
    }

    // Layer 4: Tops / Shirts / Jackets (2D layer; preserves cream linen contrast on Jerkin!)
    if (p.topStyleIdx > 0U && p.topStyleIdx < kTopStyleCount) {
        blendLayerOver(out, bank.tops[p.topStyleIdx], clothColorRgb(p.topColorIdx), true, false);
    }

    // Layer 5: Footwear / Boots (2D layer)
    if (p.bootsStyleIdx > 0U && p.bootsStyleIdx < kBootsStyleCount) {
        blendLayerOver(out, bank.boots[p.bootsStyleIdx], clothColorRgb(p.bootsColorIdx), true, false);
    }

    // Layer 6: Optional 2D Accessories (Belt, Brass Buckle, Wrist Bracers, Crimson Scarf)
    if (p.accessoryIdx > 0U && p.accessoryIdx < kAccessoryCount) {
        blendLayerOver(out, bank.accessories[p.accessoryIdx], glm::vec3{1.0f}, false, false);
    }

    return out;
}

CharacterRoster loadCharacterRoster(const std::filesystem::path& charactersDir) {
    CharacterRoster roster{};
    const std::filesystem::path filePath = charactersDir / "profiles.json";
    if (std::filesystem::exists(filePath)) {
        std::ifstream in(filePath, std::ios::binary);
        if (in) {
            std::ostringstream ss;
            ss << in.rdbuf();
            const std::string text = ss.str();
            const std::string_view sv(text);

            (void)extractJsonString(sv, "activeId", roster.activeId);

            // Parse array of character objects inside "profiles": [ { ... }, { ... } ]
            const std::size_t arrPos = sv.find("\"profiles\"");
            if (arrPos != std::string_view::npos) {
                std::size_t cur = sv.find('[', arrPos);
                const std::size_t arrEnd = (cur != std::string_view::npos) ? sv.find(']', cur) : std::string_view::npos;
                if (cur != std::string_view::npos && arrEnd != std::string_view::npos) {
                    while (cur < arrEnd) {
                        const std::size_t objStart = sv.find('{', cur);
                        if (objStart == std::string_view::npos || objStart >= arrEnd) break;
                        const std::size_t objEnd = sv.find('}', objStart);
                        if (objEnd == std::string_view::npos || objEnd > arrEnd) break;
                        const std::string_view obj = sv.substr(objStart, objEnd - objStart + 1U);

                        CharacterProfile cp{};
                        (void)extractJsonString(obj, "id", cp.id);
                        (void)extractJsonString(obj, "name", cp.name);
                        u8 bodyByte = 0U;
                        if (extractJsonU8(obj, "bodyType", bodyByte)) {
                            cp.bodyType = (bodyByte == 1U) ? BodyType::Female : BodyType::Male;
                        }
                        (void)extractJsonU8(obj, "skinToneIdx", cp.skinToneIdx);
                        (void)extractJsonU8(obj, "eyeStyleIdx", cp.eyeStyleIdx);
                        (void)extractJsonU8(obj, "eyeColorIdx", cp.eyeColorIdx);
                        (void)extractJsonU8(obj, "hairStyleIdx", cp.hairStyleIdx);
                        (void)extractJsonU8(obj, "hairColorIdx", cp.hairColorIdx);
                        (void)extractJsonU8(obj, "topStyleIdx", cp.topStyleIdx);
                        (void)extractJsonU8(obj, "topColorIdx", cp.topColorIdx);
                        (void)extractJsonU8(obj, "bottomStyleIdx", cp.bottomStyleIdx);
                        (void)extractJsonU8(obj, "bottomColorIdx", cp.bottomColorIdx);
                        (void)extractJsonU8(obj, "bootsStyleIdx", cp.bootsStyleIdx);
                        (void)extractJsonU8(obj, "bootsColorIdx", cp.bootsColorIdx);
                        (void)extractJsonU8(obj, "accessoryIdx", cp.accessoryIdx);
                        cp.clampIndices();
                        roster.profiles.push_back(std::move(cp));
                        cur = objEnd + 1U;
                    }
                }
            }
        }
    }
    return roster;
}

bool saveCharacterRoster(const std::filesystem::path& charactersDir, const CharacterRoster& roster) {
    std::error_code ec;
    std::filesystem::create_directories(charactersDir, ec);
    if (ec) {
        return false;
    }
    const std::filesystem::path filePath = charactersDir / "profiles.json";
    std::ofstream out(filePath, std::ios::binary | std::ios::trunc);
    if (!out) {
        return false;
    }
    out << "{\n";
    out << "  \"activeId\": \"" << escapeJsonStr(roster.activeId) << "\",\n";
    out << "  \"profiles\": [\n";
    for (std::size_t i = 0U; i < roster.profiles.size(); ++i) {
        const CharacterProfile& p = roster.profiles[i];
        out << "    {\n";
        out << "      \"id\": \"" << escapeJsonStr(p.id) << "\",\n";
        out << "      \"name\": \"" << escapeJsonStr(p.name) << "\",\n";
        out << "      \"bodyType\": " << static_cast<unsigned>(p.bodyType) << ",\n";
        out << "      \"skinToneIdx\": " << static_cast<unsigned>(p.skinToneIdx) << ",\n";
        out << "      \"eyeStyleIdx\": " << static_cast<unsigned>(p.eyeStyleIdx) << ",\n";
        out << "      \"eyeColorIdx\": " << static_cast<unsigned>(p.eyeColorIdx) << ",\n";
        out << "      \"hairStyleIdx\": " << static_cast<unsigned>(p.hairStyleIdx) << ",\n";
        out << "      \"hairColorIdx\": " << static_cast<unsigned>(p.hairColorIdx) << ",\n";
        out << "      \"topStyleIdx\": " << static_cast<unsigned>(p.topStyleIdx) << ",\n";
        out << "      \"topColorIdx\": " << static_cast<unsigned>(p.topColorIdx) << ",\n";
        out << "      \"bottomStyleIdx\": " << static_cast<unsigned>(p.bottomStyleIdx) << ",\n";
        out << "      \"bottomColorIdx\": " << static_cast<unsigned>(p.bottomColorIdx) << ",\n";
        out << "      \"bootsStyleIdx\": " << static_cast<unsigned>(p.bootsStyleIdx) << ",\n";
        out << "      \"bootsColorIdx\": " << static_cast<unsigned>(p.bootsColorIdx) << ",\n";
        out << "      \"accessoryIdx\": " << static_cast<unsigned>(p.accessoryIdx) << "\n";
        out << "    }" << ((i + 1U < roster.profiles.size()) ? "," : "") << "\n";
    }
    out << "  ]\n";
    out << "}\n";
    return static_cast<bool>(out);
}

std::string makeUniqueCharacterId(const CharacterRoster& roster, std::string_view nameHint) {
    std::string slug = "char_";
    for (char ch : nameHint) {
        if (std::isalnum(static_cast<unsigned char>(ch))) {
            slug.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
        } else if (ch == ' ' || ch == '_' || ch == '-') {
            if (!slug.empty() && slug.back() != '_') {
                slug.push_back('_');
            }
        }
        if (slug.size() >= 24U) break;
    }
    if (slug == "char_") {
        slug = "char_hero";
    }
    auto exists = [&](const std::string& cand) {
        for (const CharacterProfile& p : roster.profiles) {
            if (p.id == cand) return true;
        }
        return false;
    };
    if (!exists(slug)) {
        return slug;
    }
    for (int n = 2; n < 9999; ++n) {
        const std::string cand = slug + "_" + std::to_string(n);
        if (!exists(cand)) {
            return cand;
        }
    }
    return slug + "_x";
}

} // namespace voxel
