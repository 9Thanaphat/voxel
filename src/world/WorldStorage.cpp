#include "world/WorldStorage.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace voxel {

namespace {

[[nodiscard]] i64 nowEpochSeconds() noexcept {
    const auto now = std::chrono::system_clock::now();
    return static_cast<i64>(std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count());
}

[[nodiscard]] std::string sanitizeWorldSlug(std::string_view name) {
    std::string slug;
    slug.reserve(32U);
    for (const char ch : name) {
        const unsigned char uc = static_cast<unsigned char>(ch);
        if (std::isalnum(uc)) {
            slug.push_back(static_cast<char>(std::tolower(uc)));
        } else if ((ch == ' ' || ch == '-' || ch == '_') && !slug.empty() && slug.back() != '_') {
            slug.push_back('_');
        }
        if (slug.size() >= 28U) {
            break;
        }
    }
    while (!slug.empty() && slug.back() == '_') {
        slug.pop_back();
    }
    if (slug.empty()) {
        slug = "world";
    }
    return slug;
}

[[nodiscard]] bool isSafeWorldId(std::string_view id) noexcept {
    if (id.empty() || id.size() > 64U) {
        return false;
    }
    for (const char ch : id) {
        const unsigned char uc = static_cast<unsigned char>(ch);
        if (!(std::isalnum(uc) || ch == '_' || ch == '-')) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] std::string cleanDisplayName(std::string_view raw) {
    std::string out;
    out.reserve(std::min<std::size_t>(raw.size(), 36U));
    for (const char ch : raw) {
        if (ch == '\r' || ch == '\n' || ch == '=') {
            continue;
        }
        const unsigned char uc = static_cast<unsigned char>(ch);
        if (uc >= 32U && uc < 127U) {
            out.push_back(ch);
            if (out.size() >= 36U) {
                break;
            }
        }
    }
    while (!out.empty() && out.front() == ' ') out.erase(out.begin());
    while (!out.empty() && out.back() == ' ') out.pop_back();
    if (out.empty()) {
        out = "NEW WORLD";
    }
    return out;
}

[[nodiscard]] bool writeFileAtomic(const std::filesystem::path& dst, const std::string& content) {
    std::error_code ec;
    std::filesystem::create_directories(dst.parent_path(), ec);
    const std::filesystem::path tmp = dst.string() + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            return false;
        }
        out.write(content.data(), static_cast<std::streamsize>(content.size()));
        if (!out.good()) {
            return false;
        }
    }
    std::filesystem::rename(tmp, dst, ec);
    if (ec) {
        // Windows rename onto existing target can fail; remove and retry cleanly.
        std::error_code rmEc;
        std::filesystem::remove(dst, rmEc);
        ec.clear();
        std::filesystem::rename(tmp, dst, ec);
        if (ec) {
            std::filesystem::remove(tmp, rmEc);
            return false;
        }
    }
    return true;
}

[[nodiscard]] std::string serializeMetadata(const WorldMetadata& m) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(4);
    oss << "version=1\n";
    oss << "name=" << cleanDisplayName(m.name) << "\n";
    oss << "mode=" << static_cast<unsigned>(m.mode) << "\n";
    oss << "flatLand=" << (m.flatLand ? 1 : 0) << "\n";
    oss << "seed=" << m.seed << "\n";
    oss << "lastPlayed=" << m.lastPlayedEpochSec << "\n";
    oss << "hasPlayer=" << (m.hasSavedPlayer ? 1 : 0) << "\n";
    oss << "playerPos=" << m.playerPos.x << ' ' << m.playerPos.y << ' ' << m.playerPos.z << "\n";
    oss << "playerAngles=" << m.yawDeg << ' ' << m.pitchDeg << "\n";
    oss << "timeOfDay=" << m.timeOfDay01 << "\n";
    oss << "seasonDay=" << m.seasonDay << "\n";
    oss << "seasonYear=" << m.seasonYear << "\n";
    oss << "vitals=" << m.health << ' ' << m.hunger << "\n";
    oss << "selectedSlot=" << m.selectedSlot << "\n";
    for (std::size_t i = 0; i < m.hotbar.size(); ++i) {
        const HotbarItem& it = m.hotbar[i];
        oss << "slot" << i << "="
            << static_cast<unsigned>(static_cast<u16>(it.block)) << ' '
            << static_cast<unsigned>(it.tool) << ' '
            << static_cast<unsigned>(it.metal) << ' '
            << static_cast<unsigned>(it.count) << "\n";
    }
    for (std::size_t i = 0; i < m.backpack.size(); ++i) {
        const HotbarItem& it = m.backpack[i];
        if (it.isEmpty()) {
            continue;
        }
        oss << "inv" << i << "="
            << static_cast<unsigned>(static_cast<u16>(it.block)) << ' '
            << static_cast<unsigned>(it.tool) << ' '
            << static_cast<unsigned>(it.metal) << ' '
            << static_cast<unsigned>(it.count) << "\n";
    }
    return oss.str();
}

} // namespace

i32 parseOrHashSeed(std::string_view text, i32 fallbackRandomSeed) noexcept {
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1U);
    while (!text.empty() && text.back() == ' ') text.remove_suffix(1U);
    if (text.empty()) {
        return fallbackRandomSeed;
    }
    i32 parsed = 0;
    const char* begin = text.data();
    const char* end = text.data() + text.size();
    const auto res = std::from_chars(begin, end, parsed);
    if (res.ec == std::errc{} && res.ptr == end) {
        return parsed;
    }
    // FNV-1a 32-bit deterministic string hash
    u32 h = 2166136261U;
    for (const char ch : text) {
        h ^= static_cast<u32>(static_cast<unsigned char>(ch));
        h *= 16777619U;
    }
    return static_cast<i32>(h & 0x7FFFFFFFU);
}

std::string formatWorldTimestamp(i64 epochSec) {
    if (epochSec <= 0) {
        return "NEW";
    }
    const std::time_t tt = static_cast<std::time_t>(epochSec);
    std::tm tmBuf{};
#if defined(_WIN32)
    if (localtime_s(&tmBuf, &tt) != 0) {
        return "SAVED";
    }
#else
    if (localtime_r(&tt, &tmBuf) == nullptr) {
        return "SAVED";
    }
#endif
    char buf[32]{};
    std::snprintf(
        buf,
        sizeof(buf),
        "%04d-%02d-%02d %02d:%02d",
        tmBuf.tm_year + 1900,
        tmBuf.tm_mon + 1,
        tmBuf.tm_mday,
        tmBuf.tm_hour,
        tmBuf.tm_min);
    return std::string(buf);
}

std::optional<WorldMetadata> loadWorldMetadata(
    const std::filesystem::path& worldsDir,
    std::string_view worldId) {
    if (!isSafeWorldId(worldId)) {
        return std::nullopt;
    }
    const std::filesystem::path metaPath = worldsDir / std::string(worldId) / "world.meta";
    std::ifstream in(metaPath, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }

    WorldMetadata m{};
    m.id = std::string(worldId);
    m.name = std::string(worldId);

    std::string line;
    bool sawVersion = false;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const std::size_t eq = line.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        const std::string key = line.substr(0U, eq);
        const std::string val = line.substr(eq + 1U);
        std::istringstream iss(val);

        if (key == "version") {
            int ver = 0;
            if ((iss >> ver) && ver == 1) {
                sawVersion = true;
            }
        } else if (key == "name") {
            m.name = cleanDisplayName(val);
        } else if (key == "mode") {
            unsigned v = 0U;
            if (iss >> v) {
                m.mode = (v == static_cast<unsigned>(GameMode::Creative)) ? GameMode::Creative : GameMode::Survival;
            }
        } else if (key == "flatLand") {
            int v = 0;
            if (iss >> v) m.flatLand = (v != 0);
        } else if (key == "seed") {
            i32 s = 1337;
            if (iss >> s) m.seed = s;
        } else if (key == "lastPlayed") {
            i64 t = 0;
            if (iss >> t) m.lastPlayedEpochSec = t;
        } else if (key == "hasPlayer") {
            int v = 0;
            if (iss >> v) m.hasSavedPlayer = (v != 0);
        } else if (key == "playerPos") {
            f32 px = 0.0f, py = 0.0f, pz = 0.0f;
            if (iss >> px >> py >> pz) m.playerPos = {px, py, pz};
        } else if (key == "playerAngles") {
            f32 yaw = -45.0f, pitch = -8.0f;
            if (iss >> yaw >> pitch) { m.yawDeg = yaw; m.pitchDeg = pitch; }
        } else if (key == "timeOfDay") {
            f32 t = 0.25f;
            if (iss >> t) m.timeOfDay01 = std::clamp(t, 0.0f, 1.0f);
        } else if (key == "seasonDay") {
            f32 sd = 3.84f;
            if (iss >> sd) m.seasonDay = std::max(0.0f, sd);
        } else if (key == "seasonYear") {
            i32 sy = 1;
            if (iss >> sy) m.seasonYear = std::max(1, sy);
        } else if (key == "vitals") {
            f32 hp = 100.0f, hg = 100.0f;
            if (iss >> hp >> hg) {
                m.health = std::clamp(hp, 0.0f, 100.0f);
                m.hunger = std::clamp(hg, 0.0f, 100.0f);
            }
        } else if (key == "selectedSlot") {
            std::size_t s = 0U;
            if (iss >> s) m.selectedSlot = std::min<std::size_t>(s, m.hotbar.size() - 1U);
        } else if (key.size() == 5U && key.rfind("slot", 0) == 0) {
            const int idx = key[4] - '0';
            if (idx >= 0 && idx < static_cast<int>(m.hotbar.size())) {
                unsigned blkRaw = 0U, toolRaw = 0U, metalRaw = 0U, qty = 0U;
                if (iss >> blkRaw >> toolRaw >> metalRaw >> qty) {
                    HotbarItem item{};
                    if (toolRaw > 0U && toolRaw <= static_cast<unsigned>(kMaxToolKind) && qty > 0U) {
                        const auto tk = static_cast<ToolKind>(toolRaw);
                        if (isResourceItem(tk)) {
                            item = HotbarItem::fromResource(tk, static_cast<u16>(std::min<unsigned>(qty, 64U)));
                        } else {
                            const auto mt = (metalRaw <= static_cast<unsigned>(MetalType::Steel))
                                ? static_cast<MetalType>(metalRaw)
                                : MetalType::Flint;
                            item = HotbarItem::fromTool(tk, mt, static_cast<u16>(std::min<unsigned>(qty, 16U)));
                        }
                    } else if (blkRaw > 0U && (blkRaw & kBaseBlockMask) <= kMaxBlockId && qty > 0U) {
                        item = HotbarItem::fromBlock(
                            static_cast<BlockId>(static_cast<u16>(blkRaw)),
                            static_cast<u16>(std::min<unsigned>(qty, 64U)));
                    }
                    m.hotbar[static_cast<std::size_t>(idx)] = item;
                }
            }
        } else if (key.size() >= 4U && key.size() <= 5U && key.rfind("inv", 0) == 0) {
            int idx = -1;
            const auto parsed = std::from_chars(key.data() + 3, key.data() + key.size(), idx);
            if (parsed.ec == std::errc{} && parsed.ptr == key.data() + key.size() &&
                idx >= 0 && idx < static_cast<int>(m.backpack.size())) {
                unsigned blkRaw = 0U, toolRaw = 0U, metalRaw = 0U, qty = 0U;
                if (iss >> blkRaw >> toolRaw >> metalRaw >> qty) {
                    HotbarItem item{};
                    if (toolRaw > 0U && toolRaw <= static_cast<unsigned>(kMaxToolKind) && qty > 0U) {
                        const auto tk = static_cast<ToolKind>(toolRaw);
                        if (isResourceItem(tk)) {
                            item = HotbarItem::fromResource(tk, static_cast<u16>(std::min<unsigned>(qty, 64U)));
                        } else {
                            const auto mt = (metalRaw <= static_cast<unsigned>(MetalType::Steel))
                                ? static_cast<MetalType>(metalRaw)
                                : MetalType::Flint;
                            item = HotbarItem::fromTool(tk, mt, static_cast<u16>(std::min<unsigned>(qty, 16U)));
                        }
                    } else if (blkRaw > 0U && (blkRaw & kBaseBlockMask) <= kMaxBlockId && qty > 0U) {
                        item = HotbarItem::fromBlock(
                            static_cast<BlockId>(static_cast<u16>(blkRaw)),
                            static_cast<u16>(std::min<unsigned>(qty, 64U)));
                    }
                    m.backpack[static_cast<std::size_t>(idx)] = item;
                }
            }
        }
    }

    if (!sawVersion) {
        return std::nullopt;
    }
    return m;
}

std::vector<WorldMetadata> listSavedWorlds(const std::filesystem::path& worldsDir) {
    std::vector<WorldMetadata> out;
    std::error_code ec;
    if (!std::filesystem::exists(worldsDir, ec) || !std::filesystem::is_directory(worldsDir, ec)) {
        return out;
    }
    for (const auto& entry : std::filesystem::directory_iterator(worldsDir, ec)) {
        if (!entry.is_directory(ec)) {
            continue;
        }
        const std::string id = entry.path().filename().string();
        if (auto meta = loadWorldMetadata(worldsDir, id); meta.has_value()) {
            out.push_back(std::move(*meta));
        }
    }
    std::sort(out.begin(), out.end(), [](const WorldMetadata& a, const WorldMetadata& b) {
        if (a.lastPlayedEpochSec != b.lastPlayedEpochSec) {
            return a.lastPlayedEpochSec > b.lastPlayedEpochSec;
        }
        return a.name < b.name;
    });
    return out;
}

std::optional<WorldMetadata> createWorldRecord(
    const std::filesystem::path& worldsDir,
    std::string_view displayName,
    GameMode mode,
    bool flatLand,
    i32 seed) {
    const std::string cleanName = cleanDisplayName(displayName);
    const std::string baseSlug = sanitizeWorldSlug(cleanName);
    std::error_code ec;
    std::filesystem::create_directories(worldsDir, ec);
    if (ec) {
        return std::nullopt;
    }

    std::string id = baseSlug;
    for (int suffix = 2; std::filesystem::exists(worldsDir / id, ec); ++suffix) {
        id = baseSlug + "_" + std::to_string(suffix);
    }

    WorldMetadata meta{};
    meta.id = id;
    meta.name = cleanName;
    meta.mode = mode;
    meta.flatLand = flatLand;
    meta.seed = seed;
    meta.lastPlayedEpochSec = nowEpochSeconds();
    meta.hasSavedPlayer = false;
    meta.timeOfDay01 = 0.25f;
    meta.health = 100.0f;
    meta.hunger = 100.0f;
    // Both Survival (choice 1B: empty hands!) and fresh Creative start clean until initialized/saved.
    meta.hotbar = {};
    meta.selectedSlot = 0U;

    const WorldEditDelta emptyDelta{};
    if (!saveWorldState(worldsDir, meta, emptyDelta)) {
        return std::nullopt;
    }
    return meta;
}

bool saveWorldState(
    const std::filesystem::path& worldsDir,
    const WorldMetadata& meta,
    const WorldEditDelta& delta) {
    if (!isSafeWorldId(meta.id)) {
        return false;
    }
    WorldMetadata stamped = meta;
    if (stamped.lastPlayedEpochSec <= 0) {
        stamped.lastPlayedEpochSec = nowEpochSeconds();
    } else {
        stamped.lastPlayedEpochSec = std::max(stamped.lastPlayedEpochSec, nowEpochSeconds());
    }

    const std::filesystem::path worldDir = worldsDir / stamped.id;
    if (!writeFileAtomic(worldDir / "world.meta", serializeMetadata(stamped))) {
        return false;
    }

    std::ostringstream oss;
    oss << std::fixed << std::setprecision(4);
    oss << "VWED 1\n";
    oss << "BLOCKS " << delta.blocks.size() << "\n";
    for (const SavedBlockEdit& b : delta.blocks) {
        oss << b.x << ' ' << b.y << ' ' << b.z << ' ' << static_cast<unsigned>(static_cast<u16>(b.block)) << "\n";
    }
    oss << "CAMPFIRES " << delta.campfires.size() << "\n";
    for (const SavedCampfire& c : delta.campfires) {
        oss << c.blockPos.x << ' ' << c.blockPos.y << ' ' << c.blockPos.z << ' '
            << c.worldPos.x << ' ' << c.worldPos.y << ' ' << c.worldPos.z << ' '
            << c.yawRad << ' ' << (c.lit ? 1 : 0) << ' ' << c.fuel << ' ' << c.charAmount << "\n";
    }
    oss << "LOGPILES " << delta.logPiles.size() << "\n";
    for (const SavedLogPile& lp : delta.logPiles) {
        oss << lp.blockPos.x << ' ' << lp.blockPos.y << ' ' << lp.blockPos.z << ' '
            << lp.basePos.x << ' ' << lp.basePos.y << ' ' << lp.basePos.z << ' '
            << static_cast<unsigned>(lp.species) << ' ' << static_cast<unsigned>(lp.count) << ' '
            << (lp.alongX ? 1 : 0) << "\n";
    }
    oss << "CROPS " << delta.crops.size() << "\n";
    for (const SavedCrop& cr : delta.crops) {
        oss << cr.soilPos.x << ' ' << cr.soilPos.y << ' ' << cr.soilPos.z << ' '
            << static_cast<unsigned>(cr.stage) << ' ' << cr.stageProgress << "\n";
    }
    oss << "FELLED " << delta.felledTreeKeys.size() << "\n";
    for (const u64 k : delta.felledTreeKeys) {
        oss << k << "\n";
    }
    oss << "TORCHES " << delta.torches.size() << "\n";
    for (const SavedTorch& t : delta.torches) {
        oss << t.blockPos.x << ' ' << t.blockPos.y << ' ' << t.blockPos.z << ' '
            << t.worldPos.x << ' ' << t.worldPos.y << ' ' << t.worldPos.z << ' '
            << t.attachNormal.x << ' ' << t.attachNormal.y << ' ' << t.attachNormal.z << ' '
            << (t.lit ? 1 : 0) << "\n";
    }
    oss << "SNOWPADS " << delta.snowPads.size() << "\n";
    for (const SavedSnowPad& sp : delta.snowPads) {
        oss << sp.x << ' ' << sp.y << ' ' << sp.z << ' ' << static_cast<unsigned>(sp.level) << "\n";
    }
    oss << "GROUND_ITEMS " << delta.groundItems.size() << "\n";
    for (const SavedGroundItem& gi : delta.groundItems) {
        oss << gi.cellPos.x << ' ' << gi.cellPos.y << ' ' << gi.cellPos.z << ' '
            << gi.supportPos.x << ' ' << gi.supportPos.y << ' ' << gi.supportPos.z << ' '
            << gi.floorSupportPos.x << ' ' << gi.floorSupportPos.y << ' ' << gi.floorSupportPos.z << ' '
            << gi.wallNormal.x << ' ' << gi.wallNormal.y << ' ' << gi.wallNormal.z << ' '
            << gi.worldPos.x << ' ' << gi.worldPos.y << ' ' << gi.worldPos.z << ' '
            << gi.yawRad << ' ' << static_cast<unsigned>(gi.slotIndex) << ' ' << static_cast<unsigned>(gi.mode) << ' '
            << static_cast<unsigned>(gi.tool) << ' ' << static_cast<unsigned>(gi.metal) << ' '
            << static_cast<unsigned>(gi.count) << ' '
            << gi.paintTipColor.r << ' ' << gi.paintTipColor.g << ' ' << gi.paintTipColor.b << "\n";
    }
    oss << "FLORA_RECORDS " << delta.floraRecords.size() << "\n";
    for (const SavedFloraRecord& fr : delta.floraRecords) {
        oss << fr.propKey << ' ' << fr.lastHarvestTotalDays << ' ' << fr.rainBonusAtHarvest << ' '
            << (fr.hasHarvested ? 1 : 0) << ' ' << (fr.uprooted ? 1 : 0) << "\n";
    }

    if (!writeFileAtomic(worldDir / "edits.dat", oss.str())) {
        return false;
    }

    const std::filesystem::path paintPath = worldDir / "paint_overlays.bin";
    if (delta.paintFaces.empty()) {
        std::error_code ec;
        std::filesystem::remove(paintPath, ec);
        return true;
    }
    std::string paintBin;
    const std::size_t recBytes = sizeof(i32) * 3U + sizeof(u8) + sizeof(u32) * static_cast<std::size_t>(kPaintFaceRes * kPaintFaceRes);
    paintBin.reserve(8U + sizeof(u32) + delta.paintFaces.size() * recBytes);
    auto appendRaw = [&](const void* ptr, std::size_t n) {
        paintBin.append(static_cast<const char*>(ptr), n);
    };
    const char kPaintMagic[4] = {'V', 'P', 'N', 'T'};
    const u32 paintVer = 1U;
    const u32 faceCnt = static_cast<u32>(delta.paintFaces.size());
    appendRaw(kPaintMagic, 4U);
    appendRaw(&paintVer, sizeof(u32));
    appendRaw(&faceCnt, sizeof(u32));
    for (const SavedPaintFace& sf : delta.paintFaces) {
        appendRaw(&sf.x, sizeof(i32));
        appendRaw(&sf.y, sizeof(i32));
        appendRaw(&sf.z, sizeof(i32));
        appendRaw(&sf.faceDir, sizeof(u8));
        appendRaw(sf.rgba.data(), sf.rgba.size() * sizeof(u32));
    }
    return writeFileAtomic(paintPath, paintBin);
}

WorldEditDelta loadWorldEdits(
    const std::filesystem::path& worldsDir,
    std::string_view worldId) {
    WorldEditDelta out{};
    if (!isSafeWorldId(worldId)) {
        return out;
    }
    const std::filesystem::path editsPath = worldsDir / std::string(worldId) / "edits.dat";
    std::ifstream in(editsPath, std::ios::binary);
    if (!in) {
        return out;
    }
    std::string magic;
    int version = 0;
    if (!(in >> magic >> version) || magic != "VWED" || version != 1) {
        return out;
    }

    std::string section;
    std::size_t count = 0U;
    while (in >> section >> count) {
        if (section == "BLOCKS") {
            out.blocks.reserve(std::min<std::size_t>(count, 2000000U));
            for (std::size_t i = 0; i < count; ++i) {
                i32 x = 0, y = 0, z = 0;
                unsigned raw = 0U;
                if (!(in >> x >> y >> z >> raw)) break;
                out.blocks.push_back(SavedBlockEdit{x, y, z, static_cast<BlockId>(static_cast<u16>(raw))});
            }
        } else if (section == "CAMPFIRES") {
            out.campfires.reserve(std::min<std::size_t>(count, 65536U));
            for (std::size_t i = 0; i < count; ++i) {
                SavedCampfire c{};
                int litInt = 0;
                if (!(in >> c.blockPos.x >> c.blockPos.y >> c.blockPos.z
                         >> c.worldPos.x >> c.worldPos.y >> c.worldPos.z
                         >> c.yawRad >> litInt >> c.fuel >> c.charAmount)) break;
                c.lit = (litInt != 0);
                out.campfires.push_back(c);
            }
        } else if (section == "LOGPILES") {
            out.logPiles.reserve(std::min<std::size_t>(count, 65536U));
            for (std::size_t i = 0; i < count; ++i) {
                SavedLogPile lp{};
                unsigned sp = 0U, cnt = 1U;
                int ax = 0;
                if (!(in >> lp.blockPos.x >> lp.blockPos.y >> lp.blockPos.z
                         >> lp.basePos.x >> lp.basePos.y >> lp.basePos.z
                         >> sp >> cnt >> ax)) break;
                lp.species = static_cast<u8>(std::min<unsigned>(sp, 9U));
                lp.count = static_cast<u8>(std::clamp<unsigned>(cnt, 1U, 16U));
                lp.alongX = (ax != 0);
                out.logPiles.push_back(lp);
            }
        } else if (section == "CROPS") {
            out.crops.reserve(std::min<std::size_t>(count, 262144U));
            for (std::size_t i = 0; i < count; ++i) {
                SavedCrop cr{};
                unsigned st = 0U;
                if (!(in >> cr.soilPos.x >> cr.soilPos.y >> cr.soilPos.z >> st >> cr.stageProgress)) break;
                cr.stage = static_cast<u8>(std::min<unsigned>(st, 9U));
                out.crops.push_back(cr);
            }
        } else if (section == "FELLED") {
            out.felledTreeKeys.reserve(std::min<std::size_t>(count, 262144U));
            for (std::size_t i = 0; i < count; ++i) {
                u64 k = 0ULL;
                if (!(in >> k)) break;
                out.felledTreeKeys.push_back(k);
            }
        } else if (section == "TORCHES") {
            out.torches.reserve(std::min<std::size_t>(count, 65536U));
            for (std::size_t i = 0; i < count; ++i) {
                SavedTorch t{};
                int litInt = 1;
                if (!(in >> t.blockPos.x >> t.blockPos.y >> t.blockPos.z
                         >> t.worldPos.x >> t.worldPos.y >> t.worldPos.z
                         >> t.attachNormal.x >> t.attachNormal.y >> t.attachNormal.z
                         >> litInt)) break;
                t.lit = (litInt != 0);
                out.torches.push_back(t);
            }
        } else if (section == "SNOWPADS") {
            out.snowPads.reserve(std::min<std::size_t>(count, 1000000U));
            for (std::size_t i = 0; i < count; ++i) {
                i32 x = 0, y = 0, z = 0;
                unsigned lvl = 0U;
                if (!(in >> x >> y >> z >> lvl)) break;
                if (lvl >= 1U && lvl <= 10U) {
                    out.snowPads.push_back(SavedSnowPad{x, y, z, static_cast<u8>(lvl)});
                }
            }
        } else if (section == "GROUND_ITEMS") {
            out.groundItems.reserve(std::min<std::size_t>(count, 65536U));
            for (std::size_t i = 0; i < count; ++i) {
                SavedGroundItem gi{};
                unsigned slotU = 0U, modeU = 0U, toolU = 0U, metalU = 0U, countU = 1U;
                if (!(in >> gi.cellPos.x >> gi.cellPos.y >> gi.cellPos.z
                         >> gi.supportPos.x >> gi.supportPos.y >> gi.supportPos.z
                         >> gi.floorSupportPos.x >> gi.floorSupportPos.y >> gi.floorSupportPos.z
                         >> gi.wallNormal.x >> gi.wallNormal.y >> gi.wallNormal.z
                         >> gi.worldPos.x >> gi.worldPos.y >> gi.worldPos.z
                         >> gi.yawRad >> slotU >> modeU >> toolU >> metalU >> countU
                         >> gi.paintTipColor.r >> gi.paintTipColor.g >> gi.paintTipColor.b)) {
                    break;
                }
                if (toolU >= 1U && toolU <= kMaxToolKind) {
                    gi.slotIndex = static_cast<u8>(slotU);
                    gi.mode = static_cast<u8>(std::min(modeU, 2U));
                    gi.tool = static_cast<ToolKind>(toolU);
                    gi.metal = static_cast<MetalType>(std::min(metalU, 7U));
                    gi.count = static_cast<u16>(std::clamp(countU, 1U, 16U));
                    out.groundItems.push_back(gi);
                }
            }
        } else if (section == "FLORA_RECORDS") {
            out.floraRecords.reserve(std::min<std::size_t>(count, 262144U));
            for (std::size_t i = 0; i < count; ++i) {
                SavedFloraRecord fr{};
                int harvInt = 0, uprootInt = 0;
                if (!(in >> fr.propKey >> fr.lastHarvestTotalDays >> fr.rainBonusAtHarvest >> harvInt >> uprootInt)) {
                    break;
                }
                fr.hasHarvested = (harvInt != 0);
                fr.uprooted = (uprootInt != 0);
                out.floraRecords.push_back(fr);
            }
        } else {
            break;
        }
    }

    const std::filesystem::path paintPath = worldsDir / std::string(worldId) / "paint_overlays.bin";
    std::ifstream pin(paintPath, std::ios::binary);
    if (pin) {
        char magicBin[4]{};
        u32 pVer = 0U;
        u32 pCount = 0U;
        if (pin.read(magicBin, 4) &&
            magicBin[0] == 'V' && magicBin[1] == 'P' && magicBin[2] == 'N' && magicBin[3] == 'T' &&
            pin.read(reinterpret_cast<char*>(&pVer), sizeof(u32)) && pVer == 1U &&
            pin.read(reinterpret_cast<char*>(&pCount), sizeof(u32))) {
            const std::size_t safeCnt = std::min<std::size_t>(pCount, 131072U);
            out.paintFaces.reserve(safeCnt);
            for (std::size_t i = 0; i < safeCnt; ++i) {
                SavedPaintFace sf{};
                if (!pin.read(reinterpret_cast<char*>(&sf.x), sizeof(i32)) ||
                    !pin.read(reinterpret_cast<char*>(&sf.y), sizeof(i32)) ||
                    !pin.read(reinterpret_cast<char*>(&sf.z), sizeof(i32)) ||
                    !pin.read(reinterpret_cast<char*>(&sf.faceDir), sizeof(u8)) ||
                    !pin.read(reinterpret_cast<char*>(sf.rgba.data()), static_cast<std::streamsize>(sf.rgba.size() * sizeof(u32)))) {
                    break;
                }
                out.paintFaces.push_back(sf);
            }
        }
    }
    return out;
}

bool deleteSavedWorld(
    const std::filesystem::path& worldsDir,
    std::string_view worldId) {
    if (!isSafeWorldId(worldId)) {
        return false;
    }
    const std::filesystem::path target = worldsDir / std::string(worldId);
    std::error_code ec;
    if (!std::filesystem::exists(target, ec) || !std::filesystem::is_directory(target, ec)) {
        return false;
    }
    std::filesystem::remove_all(target, ec);
    return !ec;
}

} // namespace voxel
