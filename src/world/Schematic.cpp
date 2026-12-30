#include "world/Schematic.hpp"

#include <algorithm>
#include <fstream>
#include <limits>
#include <sstream>

namespace voxel {

SchematicData captureSchematicRegion(
    const glm::ivec3& minPos,
    const glm::ivec3& maxPos,
    const std::function<BlockId(i32, i32, i32)>& sampleBlock,
    std::string name) {
    SchematicData out{};
    out.name = std::move(name);

    i32 bx0 = std::numeric_limits<i32>::max();
    i32 by0 = std::numeric_limits<i32>::max();
    i32 bz0 = std::numeric_limits<i32>::max();
    i32 bx1 = std::numeric_limits<i32>::lowest();
    i32 by1 = std::numeric_limits<i32>::lowest();
    i32 bz1 = std::numeric_limits<i32>::lowest();

    std::vector<SchematicVoxel> raw;
    for (i32 y = minPos.y; y <= maxPos.y; ++y) {
        for (i32 z = minPos.z; z <= maxPos.z; ++z) {
            for (i32 x = minPos.x; x <= maxPos.x; ++x) {
                const BlockId b = sampleBlock(x, y, z);
                if (!isSolidBlock(b)) {
                    continue;
                }
                raw.push_back(SchematicVoxel{x, y, z, b});
                bx0 = std::min(bx0, x);
                by0 = std::min(by0, y);
                bz0 = std::min(bz0, z);
                bx1 = std::max(bx1, x);
                by1 = std::max(by1, y);
                bz1 = std::max(bz1, z);
            }
        }
    }

    if (raw.empty()) {
        return out;
    }

    out.sizeX = bx1 - bx0 + 1;
    out.sizeY = by1 - by0 + 1;
    out.sizeZ = bz1 - bz0 + 1;
    out.voxels.reserve(raw.size());
    for (const SchematicVoxel& v : raw) {
        out.voxels.push_back(SchematicVoxel{v.x - bx0, v.y - by0, v.z - bz0, v.block});
    }
    return out;
}

bool saveSchematicFile(
    const std::filesystem::path& path,
    const SchematicData& data) {
    if (data.empty()) {
        return false;
    }
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        return false;
    }
    out << "VSCHEM 1 " << data.sizeX << ' ' << data.sizeY << ' ' << data.sizeZ << ' ' << data.voxels.size() << '\n';
    for (const SchematicVoxel& v : data.voxels) {
        out << v.x << ' ' << v.y << ' ' << v.z << ' ' << static_cast<unsigned>(static_cast<u16>(v.block)) << '\n';
    }
    return static_cast<bool>(out);
}

std::optional<SchematicData> loadSchematicFile(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    std::string magic;
    i32 version = 0;
    i32 sx = 0, sy = 0, sz = 0;
    std::size_t count = 0U;
    if (!(in >> magic >> version >> sx >> sy >> sz >> count) || magic != "VSCHEM" || version != 1) {
        return std::nullopt;
    }
    if (sx <= 0 || sy <= 0 || sz <= 0 || count > 262144U) {
        return std::nullopt;
    }

    SchematicData out{};
    out.name = path.stem().string();
    out.sizeX = sx;
    out.sizeY = sy;
    out.sizeZ = sz;
    out.voxels.reserve(count);

    for (std::size_t i = 0; i < count; ++i) {
        i32 x = 0, y = 0, z = 0;
        unsigned rawId = 0U;
        if (!(in >> x >> y >> z >> rawId)) {
            break;
        }
        BlockId b = BlockId::Air;
        if (rawId < 256U && (rawId & 0x80U) != 0U) {
            // Backward-compatibility migration for legacy 8-bit .vschem slab bits (0x80=bottom, 0xC0=top)
            const BlockId legacyBase = static_cast<BlockId>(static_cast<u16>(rawId & 0x3FU));
            b = ((rawId & 0x40U) != 0U) ? makeTopSlab(legacyBase) : makeSlab(legacyBase);
        } else {
            b = static_cast<BlockId>(static_cast<u16>(rawId & 0xFFFFU));
        }
        if (isSolidBlock(b)) {
            out.voxels.push_back(SchematicVoxel{x, y, z, b});
        }
    }
    if (out.voxels.empty()) {
        return std::nullopt;
    }
    return out;
}

std::vector<std::filesystem::path> listSchematicFiles(const std::filesystem::path& dir) {
    std::vector<std::filesystem::path> out;
    std::error_code ec;
    if (!std::filesystem::exists(dir, ec) || !std::filesystem::is_directory(dir, ec)) {
        return out;
    }
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (entry.is_regular_file(ec) && entry.path().extension() == ".vschem") {
            out.push_back(entry.path());
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

} // namespace voxel
