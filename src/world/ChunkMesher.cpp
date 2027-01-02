#include "world/ChunkMesher.hpp"

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>

namespace voxel {

namespace {

constexpr f32 kAtlasMaterials = 60.0f;
constexpr i32 kVariantGrid = 3; // 3x3 = 9 seamless 16x16 tile variants per material
constexpr f32 kVariantU = 1.0f / (kAtlasMaterials * static_cast<f32>(kVariantGrid));
constexpr f32 kVariantV = 1.0f / static_cast<f32>(kVariantGrid);

struct FaceUvInfo {
    i32 tileIndex = 0;
    f32 tintMode = 0.0f;
};

[[nodiscard]] constexpr bool isOpaqueSolid(BlockId id) noexcept {
    return isSolidBlock(id) && !isLeafBlock(id);
}

[[nodiscard]] constexpr bool isOpaqueFull(BlockId id) noexcept {
    return isFullBlock(id) && !isHalfYShifted(id) && !isLeafBlock(id) && !isTilledFarmland(id) && !isScaffold(id);
}

/// Returns true when face `f` of voxel box `a` sits flush against neighbor box `b`
/// in the adjacent voxel AND neighbor box `b` completely covers `a`'s 2D footprint on that shared plane.
/// Supports both integer voxel boundaries (0 / 1) and half-Y-shifted seams (-0.5 / +0.5)!
[[nodiscard]] constexpr bool isFaceOccludedByNeighbor(
    const BlockLocalBounds& a,
    const BlockLocalBounds& b,
    i32 faceDir) noexcept {
    constexpr f32 kEps = 1e-3f;
    switch (faceDir) {
        case 0: // +Y: neighbor b sits at y + 1, so b's bottom in a's frame is (b.minY + 1.0f)
            return std::abs(a.maxY - (b.minY + 1.0f)) <= kEps &&
                   b.minX <= a.minX + kEps && b.maxX >= a.maxX - kEps &&
                   b.minZ <= a.minZ + kEps && b.maxZ >= a.maxZ - kEps;
        case 1: // -Y: neighbor b sits at y - 1, so b's top in a's frame is (b.maxY - 1.0f)
            return std::abs(a.minY - (b.maxY - 1.0f)) <= kEps &&
                   b.minX <= a.minX + kEps && b.maxX >= a.maxX - kEps &&
                   b.minZ <= a.minZ + kEps && b.maxZ >= a.maxZ - kEps;
        case 2: // +Z
            return a.maxZ >= 1.0f - kEps && b.minZ <= kEps &&
                   b.minX <= a.minX + kEps && b.maxX >= a.maxX - kEps &&
                   b.minY <= a.minY + kEps && b.maxY >= a.maxY - kEps;
        case 3: // -Z
            return a.minZ <= kEps && b.maxZ >= 1.0f - kEps &&
                   b.minX <= a.minX + kEps && b.maxX >= a.maxX - kEps &&
                   b.minY <= a.minY + kEps && b.maxY >= a.maxY - kEps;
        case 4: // +X
            return a.maxX >= 1.0f - kEps && b.minX <= kEps &&
                   b.minY <= a.minY + kEps && b.maxY >= a.maxY - kEps &&
                   b.minZ <= a.minZ + kEps && b.maxZ >= a.maxZ - kEps;
        case 5: // -X
            return a.minX <= kEps && b.maxX >= 1.0f - kEps &&
                   b.minY <= a.minY + kEps && b.maxY >= a.maxY - kEps &&
                   b.minZ <= a.minZ + kEps && b.maxZ >= a.maxZ - kEps;
        default:
            return false;
    }
}

/// Returns true when internal face `f` of sub-box `a` is completely covered by sibling sub-box `b` in the SAME voxel.
[[nodiscard]] constexpr bool isFaceOccludedBySibling(
    const BlockLocalBounds& a,
    const BlockLocalBounds& b,
    i32 faceDir) noexcept {
    constexpr f32 kEps = 1e-3f;
    switch (faceDir) {
        case 0: // +Y
            return std::abs(a.maxY - b.minY) <= kEps &&
                   b.minX <= a.minX + kEps && b.maxX >= a.maxX - kEps &&
                   b.minZ <= a.minZ + kEps && b.maxZ >= a.maxZ - kEps;
        case 1: // -Y
            return std::abs(a.minY - b.maxY) <= kEps &&
                   b.minX <= a.minX + kEps && b.maxX >= a.maxX - kEps &&
                   b.minZ <= a.minZ + kEps && b.maxZ >= a.maxZ - kEps;
        case 2: // +Z
            return std::abs(a.maxZ - b.minZ) <= kEps &&
                   b.minX <= a.minX + kEps && b.maxX >= a.maxX - kEps &&
                   b.minY <= a.minY + kEps && b.maxY >= a.maxY - kEps;
        case 3: // -Z
            return std::abs(a.minZ - b.maxZ) <= kEps &&
                   b.minX <= a.minX + kEps && b.maxX >= a.maxX - kEps &&
                   b.minY <= a.minY + kEps && b.maxY >= a.maxY - kEps;
        case 4: // +X
            return std::abs(a.maxX - b.minX) <= kEps &&
                   b.minY <= a.minY + kEps && b.maxY >= a.maxY - kEps &&
                   b.minZ <= a.minZ + kEps && b.maxZ >= a.maxZ - kEps;
        case 5: // -X
            return std::abs(a.minX - b.maxX) <= kEps &&
                   b.minY <= a.minY + kEps && b.maxY >= a.maxY - kEps &&
                   b.minZ <= a.minZ + kEps && b.maxZ >= a.maxZ - kEps;
        default:
            return false;
    }
}

struct MeshBoxList {
    std::array<BlockLocalBounds, 8> boxes{};
    u8 count = 0U;

    constexpr void push(const BlockLocalBounds& b) noexcept {
        if (count < 8U) {
            boxes[count++] = b;
        }
    }
};

/// Builds exact non-overlapping sub-boxes for Stair meshing so every internal interface matches 1:1 and culls cleanly.
[[nodiscard]] constexpr MeshBoxList buildStairMeshBoxes(BlockId id, CornerKind corner) noexcept {
    MeshBoxList out{};
    const BlockShape sh = blockShape(id);
    const bool inv = isTopStair(id);
    const f32 yOff = blockYOffset(id);
    const f32 baseY0 = (inv ? 0.5f : 0.0f) + yOff;
    const f32 baseY1 = (inv ? 1.0f : 0.5f) + yOff;
    const f32 stepY0 = (inv ? 0.0f : 0.5f) + yOff;
    const f32 stepY1 = (inv ? 0.5f : 1.0f) + yOff;

    if (corner == CornerKind::Straight) {
        out.push(directionalBoxToLocal(sh, 0.0f, 1.0f, baseY0, baseY1, 0.5f, 1.0f));
        out.push(directionalBoxToLocal(sh, 0.0f, 1.0f, baseY0, baseY1, 0.0f, 0.5f));
        out.push(directionalBoxToLocal(sh, 0.0f, 1.0f, stepY0, stepY1, 0.0f, 0.5f));
        return out;
    }

    constexpr std::array<std::array<f32, 4>, 4> kQuads{{
        {0.0f, 0.5f, 0.0f, 0.5f}, // 0: Back-Left
        {0.5f, 1.0f, 0.0f, 0.5f}, // 1: Back-Right
        {0.0f, 0.5f, 0.5f, 1.0f}, // 2: Front-Left
        {0.5f, 1.0f, 0.5f, 1.0f}, // 3: Front-Right
    }};
    for (std::size_t q = 0; q < 4U; ++q) {
        const auto& qr = kQuads[q];
        out.push(directionalBoxToLocal(sh, qr[0], qr[1], baseY0, baseY1, qr[2], qr[3]));
        bool hasStep = false;
        if (corner == CornerKind::OuterLeft)  hasStep = (q == 0U);
        if (corner == CornerKind::OuterRight) hasStep = (q == 1U);
        if (corner == CornerKind::InnerLeft)  hasStep = (q == 0U || q == 1U || q == 2U);
        if (corner == CornerKind::InnerRight) hasStep = (q == 0U || q == 1U || q == 3U);
        if (hasStep) {
            out.push(directionalBoxToLocal(sh, qr[0], qr[1], stepY0, stepY1, qr[2], qr[3]));
        }
    }
    return out;
}

[[nodiscard]] constexpr glm::vec3 rotateDirectionalNormal(BlockShape shape, f32 nu, f32 ny, f32 nv) noexcept {
    switch (shape) {
        case BlockShape::RoofNorth: return { nu, ny,  nv};
        case BlockShape::RoofSouth: return {-nu, ny, -nv};
        case BlockShape::RoofEast:  return {-nv, ny,  nu};
        case BlockShape::RoofWest:  return { nv, ny, -nu};
        default:                    return { nu, ny,  nv};
    }
}

[[nodiscard]] constexpr bool isBiomeTintedSoil(BlockId id) noexcept {
    const BlockId b = baseBlock(id);
    return b == BlockId::Dirt ||
           b == BlockId::Subsoil ||
           b == BlockId::Mud ||
           b == BlockId::DryDirt ||
           b == BlockId::Clay ||
           b == BlockId::Podzol ||
           b == BlockId::ForestLitter ||
           b == BlockId::Gravel;
}

[[nodiscard]] constexpr FaceUvInfo faceAppearance(BlockId id, i32 faceDir) noexcept {
    // faceDir: 0=+Y, 1=-Y, 2=+Z, 3=-Z, 4=+X, 5=-X
    switch (baseBlock(id)) {
        case BlockId::Grass:
            if (faceDir == 0) return {0, 1.0f}; // Grayscale grass top (biome-tinted)
            if (faceDir == 1) return {3, 0.0f}; // Dirt bottom
            return {1, 2.0f};                   // Dirt side + Tile 2 grayscale grass overlay
        case BlockId::Dirt:         return {3, 0.0f};
        case BlockId::Subsoil:      return {4, 0.0f};
        case BlockId::Gravel:       return {5, 0.0f};
        case BlockId::Sand:         return {6, 0.0f};
        case BlockId::Stone:        return {7, 0.0f};
        case BlockId::DeepStone:    return {8, 0.0f};
        case BlockId::Snow:         return {9, 0.0f};
        case BlockId::Clay:         return {10, 0.0f};
        case BlockId::Podzol:
            if (faceDir == 0) return {11, 0.0f};
            return {3, 0.0f};
        case BlockId::ForestLitter:
            if (faceDir == 0) return {12, 0.0f};
            return {3, 0.0f};
        case BlockId::Mud:          return {13, 0.0f};
        case BlockId::DryDirt:      return {14, 0.0f};
        case BlockId::RedSand:      return {15, 0.0f};
        case BlockId::Sandstone:    return {16, 0.0f};
        case BlockId::RedSandstone: return {17, 0.0f};
        case BlockId::Terracotta:   return {18, 0.0f};
        case BlockId::Limestone:    return {19, 0.0f};
        case BlockId::MossyStone:   return {20, 0.0f};
        case BlockId::Ice:          return {21, 0.0f};
        case BlockId::OakLog:       return {22, 0.0f};
        case BlockId::PineLog:      return {23, 0.0f};
        case BlockId::BirchLog:     return {24, 0.0f};
        case BlockId::OakLeaves:       return {25, 1.0f}; // Biome-tinted broadleaf voxel canopy
        case BlockId::PineLeaves:      return {26, 0.0f};
        case BlockId::AutumnLeaves:    return {27, 0.0f};
        case BlockId::Granite:         return {28, 0.0f};
        case BlockId::Basalt:          return {29, 0.0f};
        case BlockId::OchreTerracotta: return {30, 0.0f};
        case BlockId::HeatherGrass:
            if (faceDir == 0) return {31, 0.0f}; // Rich olive-moss & heather top
            if (faceDir == 1) return {3, 0.0f};  // Dirt bottom
            return {1, 2.0f};                    // Dirt side + grass overhang tinted by moorland color
        case BlockId::StoneBrick:        return {32, 0.0f};
        case BlockId::CrackedStoneBrick: return {33, 0.0f};
        case BlockId::Farmland:
            if (faceDir == 0) return {34, 0.0f}; // Dark plowed farmland furrows on top
            return {3, 0.0f};                    // Rich dirt sides & bottom
        case BlockId::OakPlanks:         return {35, 0.0f};
        case BlockId::PinePlanks:        return {36, 0.0f};
        case BlockId::MapleLog:          return {37, 0.0f};
        case BlockId::SakuraLog:         return {38, 0.0f};
        case BlockId::AcaciaLog:         return {39, 0.0f};
        case BlockId::WillowLog:         return {40, 0.0f};
        case BlockId::RedwoodLog:        return {41, 0.0f};
        case BlockId::CypressLog:        return {42, 0.0f};
        case BlockId::DeadwoodLog:       return {43, 0.0f};
        case BlockId::Scaffold:          return {35, 0.0f};
        case BlockId::CopperOre:         return {44, 0.0f};
        case BlockId::RiverPebbles:      return {45, 0.0f};
        case BlockId::AlluvialSilt:      return {46, 0.0f};
        case BlockId::Slate:             return {47, 0.0f};
        case BlockId::Shale:             return {48, 0.0f};
        case BlockId::Chalk:             return {49, 0.0f};
        case BlockId::Scree:             return {50, 0.0f};
        case BlockId::PackedGlacierIce:  return {51, 0.0f};
        case BlockId::WetMossyCobble:    return {52, 0.0f};
        case BlockId::SulfurCrust:       return {53, 0.0f};
        case BlockId::Travertine:        return {54, 0.0f};
        case BlockId::BasaltScoria:      return {55, 0.0f};
        case BlockId::SaltCrust:         return {56, 0.0f};
        case BlockId::VolcanicAsh:       return {57, 0.0f};
        case BlockId::JungleLog:         return {58, 0.0f};
        case BlockId::PalmLog:           return {59, 0.0f};
        case BlockId::Air:             break;
    }
    return {3, 0.0f};
}

[[nodiscard]] f32 vertexAo(bool side1, bool side2, bool corner) noexcept {
    const i32 occ = (side1 && side2) ? 3
        : (static_cast<i32>(side1) + static_cast<i32>(side2) + static_cast<i32>(corner));
    constexpr std::array<f32, 4> kAoTable{{1.0f, 0.84f, 0.69f, 0.54f}};
    return kAoTable[static_cast<std::size_t>(occ)];
}

struct FaceDesc {
    glm::ivec3 normal;
    glm::ivec3 tangentU;
    glm::ivec3 tangentV;
    std::array<glm::vec3, 4> corners;
    std::array<glm::vec2, 4> localUvs;
    std::array<glm::ivec2, 4> aoSigns;
};

constexpr std::array<FaceDesc, 6> kFaces{{
    // 0: +Y (Top)
    {
        { 0,  1,  0}, { 1,  0,  0}, { 0,  0,  1},
        {{{0, 1, 1}, {1, 1, 1}, {1, 1, 0}, {0, 1, 0}}},
        {{{0, 1}, {1, 1}, {1, 0}, {0, 0}}},
        {{{-1,  1}, { 1,  1}, { 1, -1}, {-1, -1}}},
    },
    // 1: -Y (Bottom)
    {
        { 0, -1,  0}, { 1,  0,  0}, { 0,  0, -1},
        {{{0, 0, 0}, {1, 0, 0}, {1, 0, 1}, {0, 0, 1}}},
        {{{0, 1}, {1, 1}, {1, 0}, {0, 0}}},
        {{{-1,  1}, { 1,  1}, { 1, -1}, {-1, -1}}},
    },
    // 2: +Z (Front)
    {
        { 0,  0,  1}, { 1,  0,  0}, { 0, -1,  0},
        {{{0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1}}},
        {{{0, 1}, {1, 1}, {1, 0}, {0, 0}}},
        {{{-1,  1}, { 1,  1}, { 1, -1}, {-1, -1}}},
    },
    // 3: -Z (Back)
    {
        { 0,  0, -1}, {-1,  0,  0}, { 0, -1,  0},
        {{{1, 0, 0}, {0, 0, 0}, {0, 1, 0}, {1, 1, 0}}},
        {{{0, 1}, {1, 1}, {1, 0}, {0, 0}}},
        {{{-1,  1}, { 1,  1}, { 1, -1}, {-1, -1}}},
    },
    // 4: +X (Right)
    {
        { 1,  0,  0}, { 0,  0, -1}, { 0, -1,  0},
        {{{1, 0, 1}, {1, 0, 0}, {1, 1, 0}, {1, 1, 1}}},
        {{{0, 1}, {1, 1}, {1, 0}, {0, 0}}},
        {{{-1,  1}, { 1,  1}, { 1, -1}, {-1, -1}}},
    },
    // 5: -X (Left)
    {
        {-1,  0,  0}, { 0,  0,  1}, { 0, -1,  0},
        {{{0, 0, 0}, {0, 0, 1}, {0, 1, 1}, {0, 1, 0}}},
        {{{0, 1}, {1, 1}, {1, 0}, {0, 0}}},
        {{{-1,  1}, { 1,  1}, { 1, -1}, {-1, -1}}},
    },
}};

[[nodiscard]] BlockId sampleWithNeighbors(
    const Chunk& center,
    const ChunkNeighbors& nb,
    const SurfaceColumn* column,
    i32 worldBaseY,
    i32 x,
    i32 y,
    i32 z,
    const glm::ivec3* skipLocal = nullptr) noexcept {
    if (skipLocal != nullptr && x == skipLocal->x && y == skipLocal->y && z == skipLocal->z) {
        return BlockId::Air;
    }
    if (Chunk::inBounds(x, y, z)) {
        return center.get(x, y, z);
    }
    const i32 ox = (x < 0) ? -1 : ((x >= kChunkSize) ? 1 : 0);
    const i32 oy = (y < 0) ? -1 : ((y >= kChunkSize) ? 1 : 0);
    const i32 oz = (z < 0) ? -1 : ((z >= kChunkSize) ? 1 : 0);
    const i32 axes = (ox != 0 ? 1 : 0) + (oy != 0 ? 1 : 0) + (oz != 0 ? 1 : 0);
    if (axes != 1) {
        return BlockId::Air;
    }
    std::size_t idx = 0U;
    if (oy > 0) idx = 0U;
    else if (oy < 0) idx = 1U;
    else if (oz > 0) idx = 2U;
    else if (oz < 0) idx = 3U;
    else if (ox > 0) idx = 4U;
    else idx = 5U;

    const auto& nChunk = nb.faces[idx];
    if (!nChunk) {
        // If the adjacent chunk is not loaded AND this face sits strictly below the terrain surface,
        // treat the unloaded subterranean volume as solid rock -> zero floating underground chunk walls!
        if (column != nullptr) {
            const i32 clx = std::clamp(x, 0, kChunkSize - 1);
            const i32 clz = std::clamp(z, 0, kChunkSize - 1);
            const i32 wy = worldBaseY + y;
            if (wy < column->surfaceY[SurfaceColumn::indexOf(clx, clz)] - 1) {
                return BlockId::Stone;
            }
        }
        return BlockId::Air;
    }
    return nChunk->get(
        x - ox * kChunkSize,
        y - oy * kChunkSize,
        z - oz * kChunkSize);
}

[[nodiscard]] u8 sampleSnowWithNeighbors(
    const Chunk& center,
    const ChunkNeighbors& nb,
    i32 x,
    i32 y,
    i32 z) noexcept {
    if (Chunk::inBounds(x, y, z)) {
        return center.getSnowLevel(x, y, z);
    }
    const i32 ox = (x < 0) ? -1 : ((x >= kChunkSize) ? 1 : 0);
    const i32 oy = (y < 0) ? -1 : ((y >= kChunkSize) ? 1 : 0);
    const i32 oz = (z < 0) ? -1 : ((z >= kChunkSize) ? 1 : 0);
    const i32 axes = (ox != 0 ? 1 : 0) + (oy != 0 ? 1 : 0) + (oz != 0 ? 1 : 0);
    if (axes != 1) {
        return 0U;
    }
    std::size_t idx = 0U;
    if (oy > 0) idx = 0U;
    else if (oy < 0) idx = 1U;
    else if (oz > 0) idx = 2U;
    else if (oz < 0) idx = 3U;
    else if (ox > 0) idx = 4U;
    else idx = 5U;

    const auto& nChunk = nb.faces[idx];
    if (!nChunk) {
        return 0U;
    }
    return nChunk->getSnowLevel(
        x - ox * kChunkSize,
        y - oy * kChunkSize,
        z - oz * kChunkSize);
}

[[nodiscard]] u32 hashBlock3D(i32 wx, i32 wy, i32 wz, i32 face) noexcept {
    u32 h = static_cast<u32>(wx) * 374761393U ^
            static_cast<u32>(wy) * 668265263U ^
            static_cast<u32>(wz) * 2147483647U ^
            static_cast<u32>(face) * 1597334677U;
    h = (h ^ (h >> 13U)) * 1274126177U;
    return h ^ (h >> 16U);
}

} // namespace

ChunkMeshData buildChunkMesh(
    const Chunk& chunk,
    ChunkCoord chunkCoord,
    const ChunkNeighbors& neighbors,
    const SurfaceColumn* column,
    std::optional<glm::ivec3> skipWorldBlock) {
    ChunkMeshData mesh{};
    if (chunk.isAllAir()) {
        return mesh;
    }
    mesh.vertices.reserve(2048);
    mesh.indices.reserve(3072);
    std::vector<u32> leafIndices;
    leafIndices.reserve(1024);

    const glm::vec3 defaultBiome{0.52f, 0.82f, 0.32f};
    const i32 worldBaseX = chunkCoord.x * kChunkSize;
    const i32 worldBaseY = chunkCoord.y * kChunkSize;
    const i32 worldBaseZ = chunkCoord.z * kChunkSize;
    const bool hasSkip = skipWorldBlock.has_value();
    const glm::ivec3 skipLocal = hasSkip
        ? (*skipWorldBlock - glm::ivec3{worldBaseX, worldBaseY, worldBaseZ})
        : glm::ivec3{0};
    const glm::ivec3* skipPtr = hasSkip ? &skipLocal : nullptr;

    for (i32 y = 0; y < kChunkSize; ++y) {
        for (i32 z = 0; z < kChunkSize; ++z) {
            for (i32 x = 0; x < kChunkSize; ++x) {
                if (hasSkip && x == skipLocal.x && y == skipLocal.y && z == skipLocal.z) {
                    continue;
                }
                const BlockId id = chunk.get(x, y, z);
                if (!isSolidBlock(id)) {
                    continue;
                }

                const i32 wx = worldBaseX + x;
                const i32 wy = worldBaseY + y;
                const i32 wz = worldBaseZ + z;
                const u8 snowLvl = chunk.getSnowLevel(x, y, z);
                const f32 snowThick = static_cast<f32>(snowLvl) * 0.10f; // 10%=0.1m .. 100%=1.0m
                const glm::vec3 basePos{
                    static_cast<f32>(x),
                    static_cast<f32>(y),
                    static_cast<f32>(z),
                };

                // Helper: emits a crisp shape-conforming snow pad prism (top + exposed sides) using BlockId::Snow atlas tile!
                auto emitSnowPadBox = [&](
                    f32 minX, f32 minY, f32 minZ,
                    f32 maxX, f32 maxY, f32 maxZ,
                    bool cullS, bool cullN, bool cullE, bool cullW) {
                    if (maxX <= minX + 1e-4f || maxY <= minY + 1e-4f || maxZ <= minZ + 1e-4f) {
                        return;
                    }
                    const f32 hSpan = maxY - minY;
                    const glm::vec3 snowTint{1.0f, 1.0f, 1.0f};
                    auto emitFace = [&](i32 f) {
                        const FaceDesc& fd = kFaces[static_cast<std::size_t>(f)];
                        const u32 variant = hashBlock3D(wx, wy, wz, 200 + f) % 9U;
                        const i32 vx = static_cast<i32>(variant % 3U);
                        const i32 vy = static_cast<i32>(variant / 3U);
                        const f32 uBase = static_cast<f32>(9 * kVariantGrid + vx) * kVariantU; // Tile 9 = Snow
                        const f32 vBase = static_cast<f32>(vy) * kVariantV;
                        const glm::vec3 nrm{
                            static_cast<f32>(fd.normal.x),
                            static_cast<f32>(fd.normal.y),
                            static_cast<f32>(fd.normal.z),
                        };
                        const u32 bv = static_cast<u32>(mesh.vertices.size());
                        for (std::size_t c = 0; c < 4U; ++c) {
                            const glm::vec3 cp{
                                minX + fd.corners[c].x * (maxX - minX),
                                minY + fd.corners[c].y * hSpan,
                                minZ + fd.corners[c].z * (maxZ - minZ),
                            };
                            glm::vec2 luv{};
                            switch (f) {
                                case 0: luv = {cp.x, cp.z}; break;
                                case 2: luv = {cp.x, std::clamp(maxY - cp.y, 0.0f, 1.0f)}; break;
                                case 3: luv = {1.0f - cp.x, std::clamp(maxY - cp.y, 0.0f, 1.0f)}; break;
                                case 4: luv = {1.0f - cp.z, std::clamp(maxY - cp.y, 0.0f, 1.0f)}; break;
                                case 5: luv = {cp.z, std::clamp(maxY - cp.y, 0.0f, 1.0f)}; break;
                                default: luv = fd.localUvs[c]; break;
                            }
                            const f32 vAo = (f == 0) ? 1.00f : ((fd.corners[c].y > 0.5f) ? 0.96f : 0.87f);
                            mesh.vertices.push_back(ChunkVertex{
                                basePos + cp,
                                nrm,
                                glm::vec2{
                                    std::clamp(uBase + std::clamp(luv.x, 0.0f, 1.0f) * kVariantU, 0.0f, 1.0f),
                                    std::clamp(vBase + std::clamp(luv.y, 0.0f, 1.0f) * kVariantV, 0.0f, 1.0f),
                                },
                                snowTint,
                                0.0f,
                                vAo,
                            });
                        }
                        mesh.indices.push_back(bv + 0U);
                        mesh.indices.push_back(bv + 1U);
                        mesh.indices.push_back(bv + 2U);
                        mesh.indices.push_back(bv + 0U);
                        mesh.indices.push_back(bv + 2U);
                        mesh.indices.push_back(bv + 3U);
                    };

                    emitFace(0); // Top (+Y)
                    if (!cullS) emitFace(2);
                    if (!cullN) emitFace(3);
                    if (!cullE) emitFace(4);
                    if (!cullW) emitFace(5);
                };
                const u32 blockHash = hashBlock3D(wx, wy, wz, 0);
                // Subtle per-block organic tint jitter (+-5%) so flat plains break up naturally
                const f32 jitter = 0.94f + static_cast<f32>((blockHash >> 8U) & 0xFFU) / 255.0f * 0.12f;
                const f32 warmShift = (static_cast<f32>((blockHash >> 16U) & 0xFFU) / 255.0f - 0.5f) * 0.05f;
                const glm::vec3 baseBiome = column ? column->grassTintAt(x, z) : defaultBiome;
                const glm::vec3 biomeCol{
                    std::clamp(baseBiome.r * jitter + warmShift, 0.05f, 1.0f),
                    std::clamp(baseBiome.g * jitter, 0.05f, 1.0f),
                    std::clamp(baseBiome.b * jitter - warmShift * 0.5f, 0.05f, 1.0f),
                };
                const glm::vec3 baseSoil = column ? column->soilTintAt(x, z) : glm::vec3{1.0f};
                const glm::vec3 soilCol{
                    std::clamp(baseSoil.r * jitter, 0.55f, 1.25f),
                    std::clamp(baseSoil.g * jitter, 0.55f, 1.25f),
                    std::clamp(baseSoil.b * jitter, 0.55f, 1.25f),
                };
                const bool useSoilTint = isBiomeTintedSoil(id);

                // Fluffy crossed-X foliage cards for exposed voxel leaf blocks (drawn in Pass 1B after Early-Z opaque terrain!)
                if (isLeafBlock(id)) {
                    bool exposed = false;
                    for (i32 f = 0; f < 6; ++f) {
                        const FaceDesc& fd = kFaces[static_cast<std::size_t>(f)];
                        const BlockId nb = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, x + fd.normal.x, y + fd.normal.y, z + fd.normal.z, skipPtr);
                        if (!isLeafBlock(nb) && !isOpaqueFull(nb)) {
                            exposed = true;
                            break;
                        }
                    }
                    if (!exposed) {
                        continue;
                    }

                    const BlockId bLeaf = baseBlock(id);
                    const f32 leafTintMode = (bLeaf == BlockId::PineLeaves) ? 4.0f : 3.0f;
                    glm::vec3 leafTint = biomeCol * 0.96f;
                    if (bLeaf == BlockId::PineLeaves) {
                        leafTint = glm::vec3{0.22f * jitter, 0.39f * jitter, 0.24f * jitter};
                    } else if (bLeaf == BlockId::AutumnLeaves) {
                        leafTint = glm::vec3{0.76f * jitter, 0.42f * jitter, 0.20f * jitter};
                    }

                    const f32 jx = (static_cast<f32>(blockHash & 0x3FU) / 63.0f - 0.5f) * 0.20f;
                    const f32 jy = (static_cast<f32>((blockHash >> 6U) & 0x3FU) / 63.0f - 0.5f) * 0.16f;
                    const f32 jz = (static_cast<f32>((blockHash >> 12U) & 0x3FU) / 63.0f - 0.5f) * 0.20f;
                    const glm::vec3 center = basePos + glm::vec3{0.5f + jx, 0.5f + jy + blockYOffset(id), 0.5f + jz};
                    const f32 baseAng = (static_cast<f32>((blockHash >> 18U) & 0x3FU) / 63.0f) * 1.5707963f;
                    constexpr f32 kHalfW = 0.72f;
                    constexpr f32 kHalfH = 0.72f;

                    auto emitLeafCard = [&](f32 angleRad, f32 tiltRad, bool flipU) {
                        const f32 ca = std::cos(angleRad);
                        const f32 sa = std::sin(angleRad);
                        const f32 ct = std::cos(tiltRad);
                        const f32 st = std::sin(tiltRad);
                        const glm::vec3 rightAxis{ca * kHalfW, 0.0f, sa * kHalfW};
                        const glm::vec3 upAxis{-sa * st * kHalfH, ct * kHalfH, ca * st * kHalfH};
                        const glm::vec3 p0 = center - rightAxis - upAxis;
                        const glm::vec3 p1 = center + rightAxis - upAxis;
                        const glm::vec3 p2 = center + rightAxis + upAxis;
                        const glm::vec3 p3 = center - rightAxis + upAxis;

                        const f32 u0 = flipU ? 1.0f : 0.0f;
                        const f32 u1 = flipU ? 0.0f : 1.0f;
                        const glm::vec3 nBot = glm::normalize(glm::vec3{-sa * 0.35f, 0.72f, ca * 0.35f});
                        const glm::vec3 nTop = glm::normalize(glm::vec3{ sa * 0.25f, 0.94f, -ca * 0.25f});

                        const u32 bv = static_cast<u32>(mesh.vertices.size());
                        mesh.vertices.push_back(ChunkVertex{p0, nBot, {u0, 1.0f}, leafTint, leafTintMode, 0.76f});
                        mesh.vertices.push_back(ChunkVertex{p1, nBot, {u1, 1.0f}, leafTint, leafTintMode, 0.76f});
                        mesh.vertices.push_back(ChunkVertex{p2, nTop, {u1, 0.0f}, leafTint, leafTintMode, 1.00f});
                        mesh.vertices.push_back(ChunkVertex{p3, nTop, {u0, 0.0f}, leafTint, leafTintMode, 1.00f});
                        leafIndices.push_back(bv + 0U);
                        leafIndices.push_back(bv + 1U);
                        leafIndices.push_back(bv + 2U);
                        leafIndices.push_back(bv + 0U);
                        leafIndices.push_back(bv + 2U);
                        leafIndices.push_back(bv + 3U);
                    };

                    emitLeafCard(baseAng, 0.22f, (blockHash & 1U) != 0U);
                    emitLeafCard(baseAng + 1.5707963f, -0.22f, (blockHash & 2U) != 0U);
                    continue;
                }

                // ---------------------------------------------------------------
                // 4-Tier Voxel Stepped Roof (Pure Orthogonal Voxel Tiers + Auto Hip / Valley Corners!)
                // ---------------------------------------------------------------
                if (isRoof(id)) {
                    const BlockShape rShape = blockShape(id);
                    const BlockId nbN = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, x, y, z - 1);
                    const BlockId nbS = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, x, y, z + 1);
                    const BlockId nbW = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, x - 1, y, z);
                    const BlockId nbE = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, x + 1, y, z);
                    const BlockId nbD = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, x, y - 1, z);
                    const BlockId nbU = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, x, y + 1, z);
                    const CornerKind corner = resolveDirectionalCorner(id, nbN, nbS, nbW, nbE);

                    i32 fx = 0, fz = -1;
                    directionalFacingXZ(rShape, fx, fz);
                    const i32 rx = -fz, rz = fx;
                    const i32 lx =  fz, lz = -fx;
                    auto roofNbAt = [&](i32 dx, i32 dz) noexcept -> BlockId {
                        if (dz == -1) return nbN;
                        if (dz ==  1) return nbS;
                        if (dx == -1) return nbW;
                        return nbE;
                    };
                    const BlockId nbBack  = roofNbAt(fx, fz);
                    const BlockId nbFront = roofNbAt(-fx, -fz);
                    const BlockId nbLeft  = roofNbAt(lx, lz);
                    const BlockId nbRight = roofNbAt(rx, rz);

                    const f32 roofYOff = blockYOffset(id);
                    const bool roofShifted = isHalfYShifted(id);
                    auto roofPt = [&](f32 u, f32 py, f32 v) noexcept -> glm::vec3 {
                        f32 tx = 0.0f, tz = 0.0f;
                        directionalUvToLocalXZ(rShape, u, v, tx, tz);
                        return basePos + glm::vec3{tx, py + roofYOff, tz};
                    };
                    auto sameShiftFull = [roofShifted](BlockId nb) noexcept -> bool {
                        return isFullBlock(nb) && isOpaqueSolid(nb) && !isTilledFarmland(nb) && !isScaffold(nb) &&
                               (isHalfYShifted(nb) == roofShifted);
                    };
                    auto sameShiftRoof = [roofShifted](BlockId nb) noexcept -> bool {
                        return isRoof(nb) && (isHalfYShifted(nb) == roofShifted);
                    };
                    auto isOppositeRoof = [&](BlockId nb) noexcept -> bool {
                        if (!sameShiftRoof(nb)) return false;
                        i32 nfx = 0, nfz = 0;
                        directionalFacingXZ(blockShape(nb), nfx, nfz);
                        return nfx == -fx && nfz == -fz;
                    };

                    auto emitQuad = [&](
                        const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, const glm::vec3& p3,
                        const glm::vec2& uv0, const glm::vec2& uv1, const glm::vec2& uv2, const glm::vec2& uv3,
                        const glm::vec3& nrm, i32 appearanceFace, f32 ao0, f32 ao1, f32 ao2, f32 ao3) {
                        const FaceUvInfo uvInfo = faceAppearance(id, appearanceFace);
                        const bool faceUsesSoil = useSoilTint || (baseBlock(id) == BlockId::Grass && appearanceFace == 1);
                        const glm::vec3 faceTintCol = faceUsesSoil ? soilCol : biomeCol;
                        const f32 faceTintMode = faceUsesSoil ? 1.0f : uvInfo.tintMode;
                        const u32 variant = hashBlock3D(wx, wy, wz, appearanceFace + 1) % 9U;
                        const i32 vx = static_cast<i32>(variant % 3U);
                        const i32 vy = static_cast<i32>(variant / 3U);
                        const f32 uBase = static_cast<f32>(uvInfo.tileIndex * kVariantGrid + vx) * kVariantU;
                        const f32 vBase = static_cast<f32>(vy) * kVariantV;
                        const auto toAtlas = [&](const glm::vec2& lu) noexcept -> glm::vec2 {
                            return {
                                std::clamp(uBase + lu.x * kVariantU, 0.0f, 1.0f),
                                std::clamp(vBase + lu.y * kVariantV, 0.0f, 1.0f),
                            };
                        };
                        const u32 bv = static_cast<u32>(mesh.vertices.size());
                        mesh.vertices.push_back(ChunkVertex{p0, nrm, toAtlas(uv0), faceTintCol, faceTintMode, ao0});
                        mesh.vertices.push_back(ChunkVertex{p1, nrm, toAtlas(uv1), faceTintCol, faceTintMode, ao1});
                        mesh.vertices.push_back(ChunkVertex{p2, nrm, toAtlas(uv2), faceTintCol, faceTintMode, ao2});
                        mesh.vertices.push_back(ChunkVertex{p3, nrm, toAtlas(uv3), faceTintCol, faceTintMode, ao3});
                        mesh.indices.push_back(bv + 0U);
                        mesh.indices.push_back(bv + 1U);
                        mesh.indices.push_back(bv + 2U);
                        mesh.indices.push_back(bv + 0U);
                        mesh.indices.push_back(bv + 2U);
                        mesh.indices.push_back(bv + 3U);
                    };

                    const glm::vec3 nUp{0.0f, 1.0f, 0.0f};
                    const glm::vec3 nDown{0.0f, -1.0f, 0.0f};
                    const glm::vec3 nBack  = rotateDirectionalNormal(rShape, 0.0f, 0.0f, -1.0f);
                    const glm::vec3 nFront = rotateDirectionalNormal(rShape, 0.0f, 0.0f,  1.0f);
                    const glm::vec3 nLeft  = rotateDirectionalNormal(rShape, -1.0f, 0.0f, 0.0f);
                    const glm::vec3 nRight = rotateDirectionalNormal(rShape,  1.0f, 0.0f, 0.0f);

                    const bool roofBottomCovered = isOpaqueSolid(nbD) && (
                        !roofShifted
                            ? (isOpaqueFull(nbD) || (isTopSlab(nbD) && !isHalfYShifted(nbD)) || (isTopStair(nbD) && !isHalfYShifted(nbD)))
                            : ((isBottomSlab(nbD) && !isHalfYShifted(nbD)) ||
                               (isFullBlock(nbD) && isHalfYShifted(nbD) && !isTilledFarmland(nbD) && !isScaffold(nbD)) ||
                               (isTopStair(nbD) && isHalfYShifted(nbD))));
                    if (!roofBottomCovered) {
                        emitQuad(
                            roofPt(0, 0, 0), roofPt(1, 0, 0), roofPt(1, 0, 1), roofPt(0, 0, 1),
                            {0, 1}, {1, 1}, {1, 0}, {0, 0},
                            nDown, 1, 0.84f, 0.84f, 0.84f, 0.84f);
                    }

                    const bool topFullCovered = !roofShifted && isOpaqueFull(nbU);
                    const bool backCovered = sameShiftFull(nbBack) ||
                        ((corner == CornerKind::OuterLeft || corner == CornerKind::OuterRight) && sameShiftRoof(nbBack)) ||
                        ((corner == CornerKind::Straight || corner == CornerKind::InnerLeft || corner == CornerKind::InnerRight) && isOppositeRoof(nbBack));
                    const bool frontCovered = sameShiftFull(nbFront) ||
                        ((corner == CornerKind::InnerLeft || corner == CornerKind::InnerRight) && sameShiftRoof(nbFront));
                    const bool leftCovered = sameShiftFull(nbLeft) ||
                        (sameShiftRoof(nbLeft) && (blockShape(nbLeft) == rShape || corner == CornerKind::OuterLeft));
                    const bool rightCovered = sameShiftFull(nbRight) ||
                        (sameShiftRoof(nbRight) && (blockShape(nbRight) == rShape || corner == CornerKind::OuterRight));

                    // Precompute 4x4 voxel tier heights (each tier = 0.25m)
                    i32 tiers[4][4]{};
                    for (i32 iv = 0; iv < 4; ++iv) {
                        for (i32 iu = 0; iu < 4; ++iu) {
                            tiers[iv][iu] = roofVoxelTier(corner, iu, iv);
                        }
                    }

                    // 1) Top treads (+Y) + Front/Back risers (+/-V), horizontally merged along u for minimal tris!
                    for (i32 iv = 0; iv < 4; ++iv) {
                        const f32 v0 = static_cast<f32>(iv) * 0.25f;
                        const f32 v1 = static_cast<f32>(iv + 1) * 0.25f;

                        // Top treads (+Y)
                        i32 iu = 0;
                        while (iu < 4) {
                            const i32 h = tiers[iv][iu];
                            const bool backStep = (iv > 0 && tiers[iv - 1][iu] > h);
                            const bool leftStep = (iu > 0 && tiers[iv][iu - 1] > h);
                            const bool rightStep = (iu < 3 && tiers[iv][iu + 1] > h);
                            i32 iuEnd = iu + 1;
                            if (!leftStep && !rightStep) {
                                while (iuEnd < 4 && tiers[iv][iuEnd] == h) {
                                    const bool nbBackStep = (iv > 0 && tiers[iv - 1][iuEnd] > h);
                                    const bool nbLeftStep = (tiers[iv][iuEnd - 1] > h);
                                    const bool nbRightStep = (iuEnd < 3 && tiers[iv][iuEnd + 1] > h);
                                    if (nbBackStep != backStep || nbLeftStep || nbRightStep) break;
                                    ++iuEnd;
                                }
                            }
                            if (!(h == 4 && topFullCovered)) {
                                const f32 u0 = static_cast<f32>(iu) * 0.25f;
                                const f32 u1 = static_cast<f32>(iuEnd) * 0.25f;
                                const f32 yTop = static_cast<f32>(h) * 0.25f;
                                const f32 aoFL = leftStep ? 0.86f : 1.00f;
                                const f32 aoFR = rightStep ? 0.86f : 1.00f;
                                const f32 aoBR = (backStep || rightStep) ? 0.84f : 1.00f;
                                const f32 aoBL = (backStep || leftStep) ? 0.84f : 1.00f;
                                emitQuad(
                                    roofPt(u0, yTop, v1), roofPt(u1, yTop, v1),
                                    roofPt(u1, yTop, v0), roofPt(u0, yTop, v0),
                                    {u0, v1}, {u1, v1}, {u1, v0}, {u0, v0},
                                    nUp, 0, aoFL, aoFR, aoBR, aoBL);
                            }
                            iu = iuEnd;
                        }

                        // Front risers (+V)
                        iu = 0;
                        while (iu < 4) {
                            const i32 h = tiers[iv][iu];
                            const i32 hNext = (iv < 3) ? tiers[iv + 1][iu] : (frontCovered ? 4 : 0);
                            i32 iuEnd = iu + 1;
                            while (iuEnd < 4) {
                                const i32 h2 = tiers[iv][iuEnd];
                                const i32 hNext2 = (iv < 3) ? tiers[iv + 1][iuEnd] : (frontCovered ? 4 : 0);
                                if (h2 != h || hNext2 != hNext) break;
                                ++iuEnd;
                            }
                            if (h > hNext) {
                                const f32 u0 = static_cast<f32>(iu) * 0.25f;
                                const f32 u1 = static_cast<f32>(iuEnd) * 0.25f;
                                const f32 y0 = static_cast<f32>(hNext) * 0.25f;
                                const f32 y1 = static_cast<f32>(h) * 0.25f;
                                emitQuad(
                                    roofPt(u0, y0, v1), roofPt(u1, y0, v1),
                                    roofPt(u1, y1, v1), roofPt(u0, y1, v1),
                                    {u0, 1.0f - y0}, {u1, 1.0f - y0}, {u1, 1.0f - y1}, {u0, 1.0f - y1},
                                    nFront, 2, 0.84f, 0.84f, 0.98f, 0.98f);
                            }
                            iu = iuEnd;
                        }

                        // Back faces (-V, mainly iv == 0 outer back wall)
                        iu = 0;
                        while (iu < 4) {
                            const i32 h = tiers[iv][iu];
                            const i32 hPrev = (iv > 0) ? tiers[iv - 1][iu] : (backCovered ? 4 : 0);
                            i32 iuEnd = iu + 1;
                            while (iuEnd < 4) {
                                const i32 h2 = tiers[iv][iuEnd];
                                const i32 hPrev2 = (iv > 0) ? tiers[iv - 1][iuEnd] : (backCovered ? 4 : 0);
                                if (h2 != h || hPrev2 != hPrev) break;
                                ++iuEnd;
                            }
                            if (h > hPrev) {
                                const f32 u0 = static_cast<f32>(iu) * 0.25f;
                                const f32 u1 = static_cast<f32>(iuEnd) * 0.25f;
                                const f32 y0 = static_cast<f32>(hPrev) * 0.25f;
                                const f32 y1 = static_cast<f32>(h) * 0.25f;
                                emitQuad(
                                    roofPt(u1, y0, v0), roofPt(u0, y0, v0),
                                    roofPt(u0, y1, v0), roofPt(u1, y1, v0),
                                    {1.0f - u1, 1.0f - y0}, {1.0f - u0, 1.0f - y0}, {1.0f - u0, 1.0f - y1}, {1.0f - u1, 1.0f - y1},
                                    nBack, 2, 0.84f, 0.84f, 0.98f, 0.98f);
                            }
                            iu = iuEnd;
                        }
                    }

                    // 2) Left (-U) and Right (+U) gables & corner side risers, merged along v!
                    for (i32 iu = 0; iu < 4; ++iu) {
                        const f32 u0 = static_cast<f32>(iu) * 0.25f;
                        const f32 u1 = static_cast<f32>(iu + 1) * 0.25f;

                        // Left faces (-U)
                        i32 iv = 0;
                        while (iv < 4) {
                            const i32 h = tiers[iv][iu];
                            const i32 hLeft = (iu > 0) ? tiers[iv][iu - 1] : (leftCovered ? 4 : 0);
                            i32 ivEnd = iv + 1;
                            while (ivEnd < 4) {
                                const i32 h2 = tiers[ivEnd][iu];
                                const i32 hLeft2 = (iu > 0) ? tiers[ivEnd][iu - 1] : (leftCovered ? 4 : 0);
                                if (h2 != h || hLeft2 != hLeft) break;
                                ++ivEnd;
                            }
                            if (h > hLeft) {
                                const f32 v0 = static_cast<f32>(iv) * 0.25f;
                                const f32 v1 = static_cast<f32>(ivEnd) * 0.25f;
                                const f32 y0 = static_cast<f32>(hLeft) * 0.25f;
                                const f32 y1 = static_cast<f32>(h) * 0.25f;
                                emitQuad(
                                    roofPt(u0, y0, v0), roofPt(u0, y0, v1),
                                    roofPt(u0, y1, v1), roofPt(u0, y1, v0),
                                    {v0, 1.0f - y0}, {v1, 1.0f - y0}, {v1, 1.0f - y1}, {v0, 1.0f - y1},
                                    nLeft, 2, 0.84f, 0.84f, 0.98f, 0.98f);
                            }
                            iv = ivEnd;
                        }

                        // Right faces (+U)
                        iv = 0;
                        while (iv < 4) {
                            const i32 h = tiers[iv][iu];
                            const i32 hRight = (iu < 3) ? tiers[iv][iu + 1] : (rightCovered ? 4 : 0);
                            i32 ivEnd = iv + 1;
                            while (ivEnd < 4) {
                                const i32 h2 = tiers[ivEnd][iu];
                                const i32 hRight2 = (iu < 3) ? tiers[ivEnd][iu + 1] : (rightCovered ? 4 : 0);
                                if (h2 != h || hRight2 != hRight) break;
                                ++ivEnd;
                            }
                            if (h > hRight) {
                                const f32 v0 = static_cast<f32>(iv) * 0.25f;
                                const f32 v1 = static_cast<f32>(ivEnd) * 0.25f;
                                const f32 y0 = static_cast<f32>(hRight) * 0.25f;
                                const f32 y1 = static_cast<f32>(h) * 0.25f;
                                emitQuad(
                                    roofPt(u1, y0, v1), roofPt(u1, y0, v0),
                                    roofPt(u1, y1, v0), roofPt(u1, y1, v1),
                                    {1.0f - v1, 1.0f - y0}, {1.0f - v0, 1.0f - y0}, {1.0f - v0, 1.0f - y1}, {1.0f - v1, 1.0f - y1},
                                    nRight, 2, 0.84f, 0.84f, 0.98f, 0.98f);
                            }
                            iv = ivEnd;
                        }
                    }

                    // Shape-conforming 4-Tier Voxel Roof Snow Pad (blankets straight roofs + hip/valley corners!)
                    if (snowLvl > 0U && !topFullCovered) {
                        auto emitRoofSnowQuad = [&](
                            const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, const glm::vec3& p3,
                            const glm::vec2& uv0, const glm::vec2& uv1, const glm::vec2& uv2, const glm::vec2& uv3,
                            const glm::vec3& nrm, i32 saltFace, f32 ao0, f32 ao1, f32 ao2, f32 ao3) {
                            const u32 variant = hashBlock3D(wx, wy, wz, 210 + saltFace) % 9U;
                            const i32 vx = static_cast<i32>(variant % 3U);
                            const i32 vy = static_cast<i32>(variant / 3U);
                            const f32 uBase = static_cast<f32>(9 * kVariantGrid + vx) * kVariantU;
                            const f32 vBase = static_cast<f32>(vy) * kVariantV;
                            const auto toAtlas = [&](const glm::vec2& lu) noexcept -> glm::vec2 {
                                return {
                                    std::clamp(uBase + std::clamp(lu.x, 0.0f, 1.0f) * kVariantU, 0.0f, 1.0f),
                                    std::clamp(vBase + std::clamp(lu.y, 0.0f, 1.0f) * kVariantV, 0.0f, 1.0f),
                                };
                            };
                            const u32 bv = static_cast<u32>(mesh.vertices.size());
                            const glm::vec3 sCol{1.0f, 1.0f, 1.0f};
                            mesh.vertices.push_back(ChunkVertex{p0, nrm, toAtlas(uv0), sCol, 0.0f, ao0});
                            mesh.vertices.push_back(ChunkVertex{p1, nrm, toAtlas(uv1), sCol, 0.0f, ao1});
                            mesh.vertices.push_back(ChunkVertex{p2, nrm, toAtlas(uv2), sCol, 0.0f, ao2});
                            mesh.vertices.push_back(ChunkVertex{p3, nrm, toAtlas(uv3), sCol, 0.0f, ao3});
                            mesh.indices.push_back(bv + 0U);
                            mesh.indices.push_back(bv + 1U);
                            mesh.indices.push_back(bv + 2U);
                            mesh.indices.push_back(bv + 0U);
                            mesh.indices.push_back(bv + 2U);
                            mesh.indices.push_back(bv + 3U);
                        };

                        for (i32 iv = 0; iv < 4; ++iv) {
                            const f32 v0 = static_cast<f32>(iv) * 0.25f;
                            const f32 v1 = static_cast<f32>(iv + 1) * 0.25f;
                            for (i32 iu = 0; iu < 4; ++iu) {
                                const f32 u0 = static_cast<f32>(iu) * 0.25f;
                                const f32 u1 = static_cast<f32>(iu + 1) * 0.25f;
                                const i32 h = tiers[iv][iu];
                                const f32 y0 = static_cast<f32>(h) * 0.25f;
                                const f32 y1 = y0 + snowThick;

                                // Top (+Y) snow cap on this roof tier
                                emitRoofSnowQuad(
                                    roofPt(u0, y1, v1), roofPt(u1, y1, v1),
                                    roofPt(u1, y1, v0), roofPt(u0, y1, v0),
                                    {u0, v1}, {u1, v1}, {u1, v0}, {u0, v0},
                                    nUp, 0, 1.00f, 1.00f, 1.00f, 1.00f);

                                // Front (+V) step face of snow blanket
                                const f32 frontNbTop = (iv < 3)
                                    ? (static_cast<f32>(tiers[iv + 1][iu]) * 0.25f + snowThick)
                                    : (frontCovered ? (y1 + 0.01f) : 0.0f);
                                const f32 fy0 = std::max(y0, frontNbTop);
                                if (y1 > fy0 + 1e-4f) {
                                    emitRoofSnowQuad(
                                        roofPt(u0, fy0, v1), roofPt(u1, fy0, v1),
                                        roofPt(u1, y1, v1), roofPt(u0, y1, v1),
                                        {u0, 1.0f - fy0}, {u1, 1.0f - fy0}, {u1, 1.0f - y1}, {u0, 1.0f - y1},
                                        nFront, 2, 0.87f, 0.87f, 0.98f, 0.98f);
                                }

                                // Back (-V) step face of snow blanket
                                const f32 backNbTop = (iv > 0)
                                    ? (static_cast<f32>(tiers[iv - 1][iu]) * 0.25f + snowThick)
                                    : (backCovered ? (y1 + 0.01f) : 0.0f);
                                const f32 by0 = std::max(y0, backNbTop);
                                if (y1 > by0 + 1e-4f) {
                                    emitRoofSnowQuad(
                                        roofPt(u1, by0, v0), roofPt(u0, by0, v0),
                                        roofPt(u0, y1, v0), roofPt(u1, y1, v0),
                                        {1.0f - u1, 1.0f - by0}, {1.0f - u0, 1.0f - by0}, {1.0f - u0, 1.0f - y1}, {1.0f - u1, 1.0f - y1},
                                        nBack, 3, 0.87f, 0.87f, 0.98f, 0.98f);
                                }

                                // Left (-U) step face
                                const f32 leftNbTop = (iu > 0)
                                    ? (static_cast<f32>(tiers[iv][iu - 1]) * 0.25f + snowThick)
                                    : (leftCovered ? (y1 + 0.01f) : 0.0f);
                                const f32 ly0 = std::max(y0, leftNbTop);
                                if (y1 > ly0 + 1e-4f) {
                                    emitRoofSnowQuad(
                                        roofPt(u0, ly0, v0), roofPt(u0, ly0, v1),
                                        roofPt(u0, y1, v1), roofPt(u0, y1, v0),
                                        {v0, 1.0f - ly0}, {v1, 1.0f - ly0}, {v1, 1.0f - y1}, {v0, 1.0f - y1},
                                        nLeft, 5, 0.87f, 0.87f, 0.98f, 0.98f);
                                }

                                // Right (+U) step face
                                const f32 rightNbTop = (iu < 3)
                                    ? (static_cast<f32>(tiers[iv][iu + 1]) * 0.25f + snowThick)
                                    : (rightCovered ? (y1 + 0.01f) : 0.0f);
                                const f32 ry0 = std::max(y0, rightNbTop);
                                if (y1 > ry0 + 1e-4f) {
                                    emitRoofSnowQuad(
                                        roofPt(u1, ry0, v1), roofPt(u1, ry0, v0),
                                        roofPt(u1, y1, v0), roofPt(u1, y1, v1),
                                        {1.0f - v1, 1.0f - ry0}, {1.0f - v0, 1.0f - ry0}, {1.0f - v0, 1.0f - y1}, {1.0f - v1, 1.0f - y1},
                                        nRight, 4, 0.87f, 0.87f, 0.98f, 0.98f);
                                }
                            }
                        }
                    }
                    continue;
                }

                // ---------------------------------------------------------------
                // Sculpted 3D Plowed Farmland (Recessed Bed + 4 Undulating Ridges + Soil Clods!)
                // ---------------------------------------------------------------
                if (isTilledFarmland(id)) {
                    constexpr f32 kTroughY = 0.840f;
                    constexpr f32 kCrestBaseY = 0.954f;
                    const f32 farmYOff = blockYOffset(id);
                    const bool farmShifted = isHalfYShifted(id);
                    const glm::vec3 farmBase = basePos + glm::vec3{0.0f, farmYOff, 0.0f};

                    const BlockId nbU = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, x, y + 1, z, skipPtr);
                    const BlockId nbD = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, x, y - 1, z, skipPtr);
                    const BlockId nbS = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, x, y, z + 1, skipPtr);
                    const BlockId nbN = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, x, y, z - 1, skipPtr);
                    const BlockId nbE = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, x + 1, y, z, skipPtr);
                    const BlockId nbW = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, x - 1, y, z, skipPtr);

                    const u32 topVariant = hashBlock3D(wx, wy, wz, 1) % 9U;
                    const f32 topUBase = static_cast<f32>(34 * kVariantGrid + static_cast<i32>(topVariant % 3U)) * kVariantU;
                    const f32 topVBase = static_cast<f32>(static_cast<i32>(topVariant / 3U)) * kVariantV;
                    const auto toTopUv = [&](f32 lu, f32 lv) noexcept -> glm::vec2 {
                        return {
                            std::clamp(topUBase + lu * kVariantU, 0.0f, 1.0f),
                            std::clamp(topVBase + lv * kVariantV, 0.0f, 1.0f),
                        };
                    };

                    const u32 dirtVariant = hashBlock3D(wx, wy, wz, 3) % 9U;
                    const f32 dirtUBase = static_cast<f32>(3 * kVariantGrid + static_cast<i32>(dirtVariant % 3U)) * kVariantU;
                    const f32 dirtVBase = static_cast<f32>(static_cast<i32>(dirtVariant / 3U)) * kVariantV;
                    const auto toDirtUv = [&](f32 lu, f32 lv) noexcept -> glm::vec2 {
                        return {
                            std::clamp(dirtUBase + lu * kVariantU, 0.0f, 1.0f),
                            std::clamp(dirtVBase + lv * kVariantV, 0.0f, 1.0f),
                        };
                    };

                    auto emitFarmQuad = [&](
                        const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, const glm::vec3& p3,
                        const glm::vec2& uv0, const glm::vec2& uv1, const glm::vec2& uv2, const glm::vec2& uv3,
                        const glm::vec3& nrm,
                        const glm::vec3& c0, const glm::vec3& c1, const glm::vec3& c2, const glm::vec3& c3,
                        f32 ao0, f32 ao1, f32 ao2, f32 ao3) {
                        const u32 bv = static_cast<u32>(mesh.vertices.size());
                        mesh.vertices.push_back(ChunkVertex{p0, nrm, uv0, c0, 1.0f, ao0});
                        mesh.vertices.push_back(ChunkVertex{p1, nrm, uv1, c1, 1.0f, ao1});
                        mesh.vertices.push_back(ChunkVertex{p2, nrm, uv2, c2, 1.0f, ao2});
                        mesh.vertices.push_back(ChunkVertex{p3, nrm, uv3, c3, 1.0f, ao3});
                        if (ao0 + ao2 > ao1 + ao3) {
                            mesh.indices.push_back(bv + 0U);
                            mesh.indices.push_back(bv + 1U);
                            mesh.indices.push_back(bv + 2U);
                            mesh.indices.push_back(bv + 0U);
                            mesh.indices.push_back(bv + 2U);
                            mesh.indices.push_back(bv + 3U);
                        } else {
                            mesh.indices.push_back(bv + 1U);
                            mesh.indices.push_back(bv + 2U);
                            mesh.indices.push_back(bv + 3U);
                            mesh.indices.push_back(bv + 1U);
                            mesh.indices.push_back(bv + 3U);
                            mesh.indices.push_back(bv + 0U);
                        }
                    };

                    // 1) Solid Lower Earth Base [0..1, 0..kTroughY, 0..1] (-Y, +Z, -Z, +X, -X)
                    const glm::vec3 dirtSideTint{
                        std::clamp(0.95f * jitter, 0.78f, 1.08f),
                        std::clamp(0.93f * jitter, 0.76f, 1.06f),
                        std::clamp(0.90f * jitter, 0.74f, 1.04f),
                    };
                    const auto sideOccluded = [&](BlockId nb) noexcept -> bool {
                        if (!isOpaqueSolid(nb)) return false;
                        if (isTilledFarmland(nb) && isHalfYShifted(nb) == farmShifted) return true;
                        const BlockLocalBounds b = blockLocalBounds(nb);
                        return b.minY <= farmYOff + 1e-3f && b.maxY >= farmYOff + kTroughY - 1e-3f &&
                               b.minX <= 1e-3f && b.maxX >= 1.0f - 1e-3f &&
                               b.minZ <= 1e-3f && b.maxZ >= 1.0f - 1e-3f;
                    };
                    const bool farmBottomCovered = isOpaqueSolid(nbD) && (
                        !farmShifted
                            ? (isOpaqueFull(nbD) || (isTilledFarmland(nbD) && !isHalfYShifted(nbD)) ||
                               (isTopSlab(nbD) && !isHalfYShifted(nbD)) || (isTopStair(nbD) && !isHalfYShifted(nbD)))
                            : ((isBottomSlab(nbD) && !isHalfYShifted(nbD)) ||
                               (isFullBlock(nbD) && isHalfYShifted(nbD) && !isTilledFarmland(nbD) && !isScaffold(nbD)) ||
                               (isTopStair(nbD) && isHalfYShifted(nbD))));
                    if (!farmBottomCovered) {
                        emitFarmQuad(
                            farmBase + glm::vec3{0.0f, 0.0f, 0.0f},
                            farmBase + glm::vec3{1.0f, 0.0f, 0.0f},
                            farmBase + glm::vec3{1.0f, 0.0f, 1.0f},
                            farmBase + glm::vec3{0.0f, 0.0f, 1.0f},
                            toDirtUv(0.0f, 1.0f), toDirtUv(1.0f, 1.0f), toDirtUv(1.0f, 0.0f), toDirtUv(0.0f, 0.0f),
                            {0.0f, -1.0f, 0.0f},
                            dirtSideTint, dirtSideTint, dirtSideTint, dirtSideTint,
                            0.82f, 0.82f, 0.82f, 0.82f);
                    }
                    if (!sideOccluded(nbS)) {
                        emitFarmQuad(
                            farmBase + glm::vec3{0.0f, 0.0f, 1.0f},
                            farmBase + glm::vec3{1.0f, 0.0f, 1.0f},
                            farmBase + glm::vec3{1.0f, kTroughY, 1.0f},
                            farmBase + glm::vec3{0.0f, kTroughY, 1.0f},
                            toDirtUv(0.0f, kTroughY), toDirtUv(1.0f, kTroughY), toDirtUv(1.0f, 0.0f), toDirtUv(0.0f, 0.0f),
                            {0.0f, 0.0f, 1.0f},
                            dirtSideTint, dirtSideTint, dirtSideTint, dirtSideTint,
                            0.86f, 0.86f, 0.96f, 0.96f);
                    }
                    if (!sideOccluded(nbN)) {
                        emitFarmQuad(
                            farmBase + glm::vec3{1.0f, 0.0f, 0.0f},
                            farmBase + glm::vec3{0.0f, 0.0f, 0.0f},
                            farmBase + glm::vec3{0.0f, kTroughY, 0.0f},
                            farmBase + glm::vec3{1.0f, kTroughY, 0.0f},
                            toDirtUv(0.0f, kTroughY), toDirtUv(1.0f, kTroughY), toDirtUv(1.0f, 0.0f), toDirtUv(0.0f, 0.0f),
                            {0.0f, 0.0f, -1.0f},
                            dirtSideTint, dirtSideTint, dirtSideTint, dirtSideTint,
                            0.86f, 0.86f, 0.96f, 0.96f);
                    }
                    if (!sideOccluded(nbE)) {
                        emitFarmQuad(
                            farmBase + glm::vec3{1.0f, 0.0f, 1.0f},
                            farmBase + glm::vec3{1.0f, 0.0f, 0.0f},
                            farmBase + glm::vec3{1.0f, kTroughY, 0.0f},
                            farmBase + glm::vec3{1.0f, kTroughY, 1.0f},
                            toDirtUv(0.0f, kTroughY), toDirtUv(1.0f, kTroughY), toDirtUv(1.0f, 0.0f), toDirtUv(0.0f, 0.0f),
                            {1.0f, 0.0f, 0.0f},
                            dirtSideTint, dirtSideTint, dirtSideTint, dirtSideTint,
                            0.86f, 0.86f, 0.96f, 0.96f);
                    }
                    if (!sideOccluded(nbW)) {
                        emitFarmQuad(
                            farmBase + glm::vec3{0.0f, 0.0f, 0.0f},
                            farmBase + glm::vec3{0.0f, 0.0f, 1.0f},
                            farmBase + glm::vec3{0.0f, kTroughY, 1.0f},
                            farmBase + glm::vec3{0.0f, kTroughY, 0.0f},
                            toDirtUv(0.0f, kTroughY), toDirtUv(1.0f, kTroughY), toDirtUv(1.0f, 0.0f), toDirtUv(0.0f, 0.0f),
                            {-1.0f, 0.0f, 0.0f},
                            dirtSideTint, dirtSideTint, dirtSideTint, dirtSideTint,
                            0.86f, 0.86f, 0.96f, 0.96f);
                    }

                    // 2) Sculpted 4-Ridge Plowed Top Surface (aligned 1:1 with Tile 34's 4px furrow rows!)
                    const bool farmTopCovered = isOpaqueSolid(nbU) && isFullBlock(nbU) && !isTilledFarmland(nbU) && !isScaffold(nbU) &&
                                                (isHalfYShifted(nbU) == farmShifted);
                    if (farmTopCovered) {
                        // Covered by a full solid block above: simple flat cap at trough floor
                        emitFarmQuad(
                            farmBase + glm::vec3{0.0f, kTroughY, 1.0f},
                            farmBase + glm::vec3{1.0f, kTroughY, 1.0f},
                            farmBase + glm::vec3{1.0f, kTroughY, 0.0f},
                            farmBase + glm::vec3{0.0f, kTroughY, 0.0f},
                            toTopUv(0.0f, 1.0f), toTopUv(1.0f, 1.0f), toTopUv(1.0f, 0.0f), toTopUv(0.0f, 0.0f),
                            {0.0f, 1.0f, 0.0f},
                            dirtSideTint, dirtSideTint, dirtSideTint, dirtSideTint,
                            0.60f, 0.60f, 0.60f, 0.60f);
                        continue;
                    }

                    // Border contact AO against taller adjacent blocks (Grass/Sand/Dirt/Stone rim!)
                    const auto isTallerWall = [farmYOff](BlockId nb) noexcept -> bool {
                        return isSolidBlock(nb) && !isLeafBlock(nb) && blockLocalBounds(nb).maxY > farmYOff + 0.96f;
                    };
                    const bool wallW = isTallerWall(nbW) || isSolidBlock(sampleWithNeighbors(chunk, neighbors, column, worldBaseY, x - 1, y + 1, z, skipPtr));
                    const bool wallE = isTallerWall(nbE) || isSolidBlock(sampleWithNeighbors(chunk, neighbors, column, worldBaseY, x + 1, y + 1, z, skipPtr));
                    const bool wallN = isTallerWall(nbN) || isSolidBlock(sampleWithNeighbors(chunk, neighbors, column, worldBaseY, x, y + 1, z - 1, skipPtr));
                    const bool wallS = isTallerWall(nbS) || isSolidBlock(sampleWithNeighbors(chunk, neighbors, column, worldBaseY, x, y + 1, z + 1, skipPtr));

                    auto borderAo = [&](f32 lx, f32 lz) noexcept -> f32 {
                        f32 ao = 1.0f;
                        if (wallW && lx < 0.25f) ao *= (0.76f + 0.24f * (lx / 0.25f));
                        if (wallE && lx > 0.75f) ao *= (0.76f + 0.24f * ((1.0f - lx) / 0.25f));
                        if (wallN && lz < 0.20f) ao *= (0.74f + 0.26f * (lz / 0.20f));
                        if (wallS && lz > 0.80f) ao *= (0.74f + 0.26f * ((1.0f - lz) / 0.20f));
                        return ao;
                    };

                    // Moisture & sun-warmth gradient: dark damp furrow troughs vs warm crumbly ridge tops
                    const glm::vec3 colTrough = glm::vec3{0.80f, 0.76f, 0.73f} * jitter;
                    const glm::vec3 colCrest  = glm::vec3{1.08f, 1.05f, 1.01f} * jitter;

                    // World-grid-locked crest height so ridges undulate organically yet weld 100% seamlessly across blocks!
                    auto crestAt = [&](i32 gx2, i32 r) noexcept -> f32 {
                        const u32 h = hashBlock3D(gx2, wy, wz * 4 + r, 71);
                        const f32 d = (static_cast<f32>(h & 0xFFU) / 255.0f - 0.5f) * 0.022f;
                        return kCrestBaseY + d;
                    };

                    constexpr std::array<f32, 3> kXs{{0.0f, 0.5f, 1.0f}};
                    const bool capE = !sideOccluded(nbE);
                    const bool capW = !sideOccluded(nbW);

                    for (i32 r = 0; r < 4; ++r) {
                        const f32 z0 = static_cast<f32>(r) * 0.25f;
                        const f32 z1 = z0 + 0.0625f; // Trough end / rising slope start
                        const f32 z2 = z0 + 0.1250f; // Ridge crest start
                        const f32 z3 = z0 + 0.1875f; // Ridge crest end
                        const f32 z4 = z0 + 0.2500f; // Descending slope end

                        const std::array<f32, 3> ys{{
                            crestAt(wx * 2 + 0, r),
                            crestAt(wx * 2 + 1, r),
                            crestAt(wx * 2 + 2, r),
                        }};

                        // Emit 2 organic segments along X (x=0..0.5 and x=0.5..1.0)
                        for (std::size_t sx = 0; sx < 2U; ++sx) {
                            const f32 x0 = kXs[sx];
                            const f32 x1 = kXs[sx + 1U];
                            const f32 yc0 = ys[sx];
                            const f32 yc1 = ys[sx + 1U];

                            auto emitStrip = [&](
                                f32 za, f32 zb,
                                f32 ya0, f32 ya1, f32 yb0, f32 yb1,
                                const glm::vec3& ca, const glm::vec3& cb,
                                f32 baseAoA, f32 baseAoB) {
                                const glm::vec3 p0 = farmBase + glm::vec3{x0, yb0, zb};
                                const glm::vec3 p1 = farmBase + glm::vec3{x1, yb1, zb};
                                const glm::vec3 p2 = farmBase + glm::vec3{x1, ya1, za};
                                const glm::vec3 p3 = farmBase + glm::vec3{x0, ya0, za};
                                const glm::vec3 n1 = glm::cross(p1 - p0, p2 - p0);
                                const glm::vec3 n2 = glm::cross(p2 - p0, p3 - p0);
                                const glm::vec3 nSum = n1 + n2;
                                const glm::vec3 nrm = (glm::dot(nSum, nSum) > 1e-8f)
                                    ? glm::normalize(nSum)
                                    : glm::vec3{0.0f, 1.0f, 0.0f};
                                emitFarmQuad(
                                    p0, p1, p2, p3,
                                    toTopUv(x0, zb), toTopUv(x1, zb), toTopUv(x1, za), toTopUv(x0, za),
                                    nrm,
                                    cb, cb, ca, ca,
                                    baseAoB * borderAo(x0, zb),
                                    baseAoB * borderAo(x1, zb),
                                    baseAoA * borderAo(x1, za),
                                    baseAoA * borderAo(x0, za));
                            };

                            // Strip 0: Deep damp furrow trough (ry == 0)
                            emitStrip(z0, z1, kTroughY, kTroughY, kTroughY, kTroughY, colTrough, colTrough, 0.62f, 0.65f);
                            // Strip 1: Rising furrow slope (ry == 1, catches angled light!)
                            emitStrip(z1, z2, kTroughY, kTroughY, yc0, yc1, colTrough, colCrest, 0.66f, 0.99f);
                            // Strip 2: Sunlit crumbly ridge crest (ry == 2)
                            emitStrip(z2, z3, yc0, yc1, yc0, yc1, colCrest, colCrest, 1.00f, 1.00f);
                            // Strip 3: Descending furrow slope (ry == 3, opposite shadow flank!)
                            emitStrip(z3, z4, yc0, yc1, kTroughY, kTroughY, colCrest, colTrough, 0.99f, 0.66f);
                        }

                        // Watertight trapezoidal ridge end-caps when +X or -X edge is exposed
                        if (capE) {
                            const f32 yEnd = ys[2];
                            emitFarmQuad(
                                farmBase + glm::vec3{1.0f, kTroughY, z4},
                                farmBase + glm::vec3{1.0f, kTroughY, z1},
                                farmBase + glm::vec3{1.0f, yEnd,     z2},
                                farmBase + glm::vec3{1.0f, yEnd,     z3},
                                toDirtUv(1.0f - z4, 0.14f), toDirtUv(1.0f - z1, 0.14f),
                                toDirtUv(1.0f - z2, 0.02f), toDirtUv(1.0f - z3, 0.02f),
                                {1.0f, 0.0f, 0.0f},
                                colTrough, colTrough, colCrest, colCrest,
                                0.84f, 0.84f, 0.98f, 0.98f);
                        }
                        if (capW) {
                            const f32 yEnd = ys[0];
                            emitFarmQuad(
                                farmBase + glm::vec3{0.0f, kTroughY, z1},
                                farmBase + glm::vec3{0.0f, kTroughY, z4},
                                farmBase + glm::vec3{0.0f, yEnd,     z3},
                                farmBase + glm::vec3{0.0f, yEnd,     z2},
                                toDirtUv(z1, 0.14f), toDirtUv(z4, 0.14f),
                                toDirtUv(z3, 0.02f), toDirtUv(z2, 0.02f),
                                {-1.0f, 0.0f, 0.0f},
                                colTrough, colTrough, colCrest, colCrest,
                                0.84f, 0.84f, 0.98f, 0.98f);
                        }
                    }

                    // 3) Tiny 3D Sculpted Soil Clods resting on ridge crests for tactile close-up relief!
                    const i32 clodCount = 2 + static_cast<i32>(blockHash & 1U);
                    for (i32 ci = 0; ci < clodCount; ++ci) {
                        const u32 ch = hashBlock3D(wx, wy, wz, 130 + ci);
                        const i32 cr = static_cast<i32>(ch % 4U);
                        const f32 cx = 0.14f + static_cast<f32>((ch >> 3U) & 0x3FU) / 63.0f * 0.72f;
                        const f32 cz = static_cast<f32>(cr) * 0.25f + 0.156f +
                                       (static_cast<f32>((ch >> 9U) & 0x1FU) / 31.0f - 0.5f) * 0.045f;
                        const f32 hw = 0.028f + static_cast<f32>((ch >> 14U) & 0x0FU) / 15.0f * 0.020f;
                        const f32 hd = 0.024f + static_cast<f32>((ch >> 18U) & 0x0FU) / 15.0f * 0.016f;
                        const f32 chH = 0.022f + static_cast<f32>((ch >> 22U) & 0x0FU) / 15.0f * 0.016f;
                        const f32 yBase = kCrestBaseY - 0.022f;
                        const f32 yTop = kCrestBaseY + chH;
                        const f32 tw = hw * 0.72f;
                        const f32 td = hd * 0.72f;
                        const f32 clodTone = 0.92f + static_cast<f32>((ch >> 26U) & 0x0FU) / 15.0f * 0.22f;
                        const glm::vec3 ccTop = colCrest * clodTone;
                        const glm::vec3 ccSide = dirtSideTint * (clodTone * 0.92f);
                        const f32 u0 = std::clamp(cx - hw, 0.0f, 1.0f);
                        const f32 u1 = std::clamp(cx + hw, 0.0f, 1.0f);
                        const f32 v0 = std::clamp(cz - hd, 0.0f, 1.0f);
                        const f32 v1 = std::clamp(cz + hd, 0.0f, 1.0f);

                        // Clod Top (+Y)
                        emitFarmQuad(
                            farmBase + glm::vec3{cx - tw, yTop, cz + td},
                            farmBase + glm::vec3{cx + tw, yTop, cz + td},
                            farmBase + glm::vec3{cx + tw, yTop, cz - td},
                            farmBase + glm::vec3{cx - tw, yTop, cz - td},
                            toDirtUv(u0, v1), toDirtUv(u1, v1), toDirtUv(u1, v0), toDirtUv(u0, v0),
                            {0.0f, 1.0f, 0.0f}, ccTop, ccTop, ccTop, ccTop, 1.0f, 1.0f, 1.0f, 1.0f);
                        // Clod +Z sloped side
                        emitFarmQuad(
                            farmBase + glm::vec3{cx - hw, yBase, cz + hd},
                            farmBase + glm::vec3{cx + hw, yBase, cz + hd},
                            farmBase + glm::vec3{cx + tw, yTop,  cz + td},
                            farmBase + glm::vec3{cx - tw, yTop,  cz + td},
                            toDirtUv(u0, v1), toDirtUv(u1, v1), toDirtUv(u1, v0), toDirtUv(u0, v0),
                            glm::normalize(glm::vec3{0.0f, 0.35f, 0.94f}),
                            ccSide, ccSide, ccTop, ccTop, 0.80f, 0.80f, 0.96f, 0.96f);
                        // Clod -Z sloped side
                        emitFarmQuad(
                            farmBase + glm::vec3{cx + hw, yBase, cz - hd},
                            farmBase + glm::vec3{cx - hw, yBase, cz - hd},
                            farmBase + glm::vec3{cx - tw, yTop,  cz - td},
                            farmBase + glm::vec3{cx + tw, yTop,  cz - td},
                            toDirtUv(u0, v1), toDirtUv(u1, v1), toDirtUv(u1, v0), toDirtUv(u0, v0),
                            glm::normalize(glm::vec3{0.0f, 0.35f, -0.94f}),
                            ccSide, ccSide, ccTop, ccTop, 0.80f, 0.80f, 0.96f, 0.96f);
                        // Clod +X sloped side
                        emitFarmQuad(
                            farmBase + glm::vec3{cx + hw, yBase, cz + hd},
                            farmBase + glm::vec3{cx + hw, yBase, cz - hd},
                            farmBase + glm::vec3{cx + tw, yTop,  cz - td},
                            farmBase + glm::vec3{cx + tw, yTop,  cz + td},
                            toDirtUv(u0, v1), toDirtUv(u1, v1), toDirtUv(u1, v0), toDirtUv(u0, v0),
                            glm::normalize(glm::vec3{0.94f, 0.35f, 0.0f}),
                            ccSide, ccSide, ccTop, ccTop, 0.80f, 0.80f, 0.96f, 0.96f);
                        // Clod -X sloped side
                        emitFarmQuad(
                            farmBase + glm::vec3{cx - hw, yBase, cz - hd},
                            farmBase + glm::vec3{cx - hw, yBase, cz + hd},
                            farmBase + glm::vec3{cx - tw, yTop,  cz + td},
                            farmBase + glm::vec3{cx - tw, yTop,  cz - td},
                            toDirtUv(u0, v1), toDirtUv(u1, v1), toDirtUv(u1, v0), toDirtUv(u0, v0),
                            glm::normalize(glm::vec3{-0.94f, 0.35f, 0.0f}),
                            ccSide, ccSide, ccTop, ccTop, 0.80f, 0.80f, 0.96f, 0.96f);
                    }
                    if (snowLvl > 0U && !farmTopCovered) {
                        const f32 sy0 = 0.90f + farmYOff;
                        const f32 sy1 = sy0 + snowThick;
                        emitSnowPadBox(0.0f, sy0, 0.0f, 1.0f, sy1, 1.0f, false, false, false, false);
                    }
                    continue;
                }

                // ---------------------------------------------------------------
                // Modular Medieval Rope-Lashed Timber Scaffolding (17-Part Blockbench Model!)
                // Dynamically merges posts, opens bays, strips internal X-braces, builds 2m stories,
                // and sprouts outer wooden safety guardrails on elevated/connected walkways!
                // ---------------------------------------------------------------
                if (isScaffold(id)) {
                    const BlockId nbN  = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, x,     y,     z - 1, skipPtr);
                    const BlockId nbS  = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, x,     y,     z + 1, skipPtr);
                    const BlockId nbW  = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, x - 1, y,     z,     skipPtr);
                    const BlockId nbE  = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, x + 1, y,     z,     skipPtr);
                    const BlockId nbU  = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, x,     y + 1, z,     skipPtr);
                    const BlockId nbD  = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, x,     y - 1, z,     skipPtr);
                    const BlockId nbNW = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, x - 1, y,     z - 1, skipPtr);

                    const f32 scafYOff = blockYOffset(id);
                    const bool scafShifted = isHalfYShifted(id);
                    const auto sameScaf = [scafShifted](BlockId nb) noexcept -> bool {
                        return isScaffold(nb) && (isHalfYShifted(nb) == scafShifted);
                    };
                    const bool hasN  = sameScaf(nbN);
                    const bool hasS  = sameScaf(nbS);
                    const bool hasW  = sameScaf(nbW);
                    const bool hasE  = sameScaf(nbE);
                    const bool hasU  = sameScaf(nbU);
                    const bool hasD  = sameScaf(nbD);
                    const bool hasNW = sameScaf(nbNW);
                    const bool anyHoriz = hasN || hasS || hasW || hasE;
                    const bool supportedBelow = hasD || isSolidBlock(nbD);
                    const bool isCantilever = !supportedBelow && anyHoriz;
                    const bool extendAlongX = (hasW || hasE) && !hasN && !hasS;

                    // Slatted DIY stick deck renders on every top floor (!hasU) AND every 2m story on tall towers!
                    const bool showDeck = !hasU || ((wy & 1) == 0);
                    // Safety single-stick handrail sprouts on open-air drop-off edges of walkways & elevated towers!
                    const bool allowGuard = !hasU && (anyHoriz || hasD || !isSolidBlock(nbD));

                    const u32 varIdx = hashBlock3D(wx, wy, wz, 5) % 9U;
                    const i32 vx = static_cast<i32>(varIdx % 3U);
                    const i32 vy = static_cast<i32>(varIdx / 3U);

                    auto emitBbCube = [&](
                        const glm::vec3& bbFrom,
                        const glm::vec3& bbTo,
                        const glm::vec3& bbOrigin,
                        const glm::vec3& rotDeg,
                        i32 tileIdx,
                        const glm::vec3& tint,
                        f32 baseAo) {
                        const f32 uBase = static_cast<f32>(tileIdx * kVariantGrid + vx) * kVariantU;
                        const f32 vBase = static_cast<f32>(vy) * kVariantV;
                        const auto toUv = [&](f32 lu, f32 lv) noexcept -> glm::vec2 {
                            return {
                                std::clamp(uBase + std::clamp(lu, 0.0f, 1.0f) * kVariantU, 0.0f, 1.0f),
                                std::clamp(vBase + std::clamp(lv, 0.0f, 1.0f) * kVariantV, 0.0f, 1.0f),
                            };
                        };

                        constexpr f32 kDeg2Rad = 0.0174532925f;
                        const f32 rx = rotDeg.x * kDeg2Rad;
                        const f32 ry = rotDeg.y * kDeg2Rad;
                        const f32 rz = rotDeg.z * kDeg2Rad;
                        const f32 cx = std::cos(rx), sx = std::sin(rx);
                        const f32 cy = std::cos(ry), sy = std::sin(ry);
                        const f32 cz = std::cos(rz), sz = std::sin(rz);

                        auto rotVec = [&](glm::vec3 v) noexcept -> glm::vec3 {
                            // Euler X -> Y -> Z (matches Blockbench cube rotation!)
                            if (std::abs(rotDeg.x) > 1e-4f) {
                                const f32 ny = v.y * cx - v.z * sx;
                                const f32 nz = v.y * sx + v.z * cx;
                                v.y = ny; v.z = nz;
                            }
                            if (std::abs(rotDeg.y) > 1e-4f) {
                                const f32 nx = v.x * cy + v.z * sy;
                                const f32 nz = -v.x * sy + v.z * cy;
                                v.x = nx; v.z = nz;
                            }
                            if (std::abs(rotDeg.z) > 1e-4f) {
                                const f32 nx = v.x * cz - v.y * sz;
                                const f32 ny = v.x * sz + v.y * cz;
                                v.x = nx; v.y = ny;
                            }
                            return v;
                        };

                        auto xformPt = [&](f32 px, f32 py, f32 pz) noexcept -> glm::vec3 {
                            const glm::vec3 p = rotVec(glm::vec3{px, py, pz} - bbOrigin) + bbOrigin;
                            return basePos + glm::vec3{(p.x + 8.0f) * (1.0f / 16.0f), p.y * (1.0f / 16.0f) + scafYOff, (p.z + 8.0f) * (1.0f / 16.0f)};
                        };

                        const glm::vec3 szPx = bbTo - bbFrom;
                        const f32 uX = std::clamp(szPx.x / 16.0f, 0.08f, 1.0f);
                        const f32 uY = std::clamp(szPx.y / 16.0f, 0.08f, 1.0f);
                        const f32 uZ = std::clamp(szPx.z / 16.0f, 0.08f, 1.0f);

                        for (i32 f = 0; f < 6; ++f) {
                            const FaceDesc& fd = kFaces[static_cast<std::size_t>(f)];
                            const glm::vec3 nrm = glm::normalize(rotVec(glm::vec3{
                                static_cast<f32>(fd.normal.x),
                                static_cast<f32>(fd.normal.y),
                                static_cast<f32>(fd.normal.z),
                            }));
                            const f32 faceAo = (f == 1) ? (baseAo * 0.80f) : ((f == 0) ? baseAo : (baseAo * 0.92f));
                            const f32 spanU = (f == 0 || f == 1 || f == 2 || f == 3) ? uX : uZ;
                            const f32 spanV = (f == 0 || f == 1) ? uZ : uY;

                            const u32 bv = static_cast<u32>(mesh.vertices.size());
                            for (std::size_t c = 0; c < 4U; ++c) {
                                const f32 px = bbFrom.x + fd.corners[c].x * szPx.x;
                                const f32 py = bbFrom.y + fd.corners[c].y * szPx.y;
                                const f32 pz = bbFrom.z + fd.corners[c].z * szPx.z;
                                const glm::vec2 lu = fd.localUvs[c];
                                mesh.vertices.push_back(ChunkVertex{
                                    xformPt(px, py, pz),
                                    nrm,
                                    toUv(lu.x * spanU, lu.y * spanV),
                                    tint,
                                    1.0f,
                                    faceAo,
                                });
                            }
                            mesh.indices.push_back(bv + 0U);
                            mesh.indices.push_back(bv + 1U);
                            mesh.indices.push_back(bv + 2U);
                            mesh.indices.push_back(bv + 0U);
                            mesh.indices.push_back(bv + 2U);
                            mesh.indices.push_back(bv + 3U);
                        }
                    };

                    const glm::vec3 colPost  = glm::vec3{0.90f, 0.87f, 0.84f} * jitter; // Weathered dark oak poles
                    const glm::vec3 colRail  = glm::vec3{1.06f, 1.02f, 0.97f} * jitter; // Mid weathered rails & braces
                    const glm::vec3 colPlank = glm::vec3{1.04f, 1.01f, 0.95f} * jitter; // Warm slatted walkway planks
                    const glm::vec3 colRope  = glm::vec3{1.04f, 0.98f, 0.84f} * jitter; // Braided straw-hemp rope lashings

                    // 1) 4 Slender DIY Corner Sticks + Hemp Twine Knots
                    //    - Stacked vertically (hasU): continuous 0..16px tall vertical poles!
                    //    - Cantilevered overhang (!supportedBelow && anyHoriz): trim dangling legs cleanly to short deck pegs!
                    const f32 postBotY = isCantilever ? 11.8f : 0.0f;
                    const f32 postTopY = hasU ? 16.0f : 16.8f;
                    auto emitCornerPost = [&](f32 cx, f32 cz) {
                        emitBbCube({cx - 0.62f, postBotY, cz - 0.62f}, {cx + 0.62f, postTopY, cz + 0.62f}, {cx, 0.0f, cz}, {0, 0, 0}, 22, colPost, 0.95f);
                        emitBbCube({cx - 0.88f, 12.6f, cz - 0.88f}, {cx + 0.88f, 13.9f, cz + 0.88f}, {cx, 13.25f, cz}, {0, 0, 0}, 16, colRope, 0.94f);
                    };
                    if (!(hasW && hasN && hasNW)) emitCornerPost(-7.0f, -7.0f); // post_nw
                    if (!hasE)                    emitCornerPost( 7.0f, -7.0f); // post_ne
                    if (!hasS)                    emitCornerPost(-7.0f,  7.0f); // post_sw
                    if (!hasE && !hasS)           emitCornerPost( 7.0f,  7.0f); // post_se

                    // 2) Rustic DIY Tied-Stick Deck (auto-orients & extends seamlessly -8..+8 along BOTH X and Z!)
                    if (showDeck) {
                        constexpr std::array<std::pair<f32, f32>, 4> kSticks{{
                            {-6.4f, -4.6f}, {-2.9f, -1.1f}, {1.1f, 2.9f}, {4.6f, 6.4f}
                        }};
                        if (extendAlongX) {
                            // East-West walkway: 4 long top sticks run continuously along X (-8..+8) on 2 Z cross-sticks!
                            emitBbCube({-4.3f, 12.9f, -7.4f}, {-3.3f, 13.9f, 7.4f}, {-3.8f, 13.4f, 0.0f}, {0, 0, 0}, 22, colPost, 0.90f);
                            emitBbCube({ 3.3f, 12.9f, -7.4f}, { 4.3f, 13.9f, 7.4f}, { 3.8f, 13.4f, 0.0f}, {0, 0, 0}, 22, colPost, 0.90f);
                            for (std::size_t pi = 0; pi < kSticks.size(); ++pi) {
                                const f32 pTop = (pi % 2U == 1U) ? 14.85f : 14.80f;
                                emitBbCube({-8.0f, 13.8f, kSticks[pi].first}, {8.0f, pTop, kSticks[pi].second}, {0, 14.3f, 0}, {0, 0, 0}, 35, colPlank, 1.0f);
                            }
                            emitBbCube({-4.45f, 13.5f, -6.55f}, {-3.15f, 14.9f, -4.45f}, {-3.8f, 14.2f, -5.5f}, {0, 0, 0}, 16, colRope, 0.94f);
                            emitBbCube({ 3.15f, 13.5f,  4.45f}, { 4.45f, 14.9f,  6.55f}, { 3.8f, 14.2f,  5.5f}, {0, 0, 0}, 16, colRope, 0.94f);
                        } else {
                            // North-South walkway / 2x2+ platform / solo: 4 top sticks run continuously along Z (-8..+8),
                            // and X cross-sticks extend all the way to -8/+8 on connected W/E edges!
                            const f32 cx0 = hasW ? -8.0f : -7.4f;
                            const f32 cx1 = hasE ?  8.0f :  7.4f;
                            emitBbCube({cx0, 12.9f, -4.3f}, {cx1, 13.9f, -3.3f}, {0, 13.4f, -3.8f}, {0, 0, 0}, 22, colPost, 0.90f);
                            emitBbCube({cx0, 12.9f,  3.3f}, {cx1, 13.9f,  4.3f}, {0, 13.4f,  3.8f}, {0, 0, 0}, 22, colPost, 0.90f);
                            for (std::size_t pi = 0; pi < kSticks.size(); ++pi) {
                                const f32 pTop = (pi % 2U == 1U) ? 14.85f : 14.80f;
                                emitBbCube({kSticks[pi].first, 13.8f, -8.0f}, {kSticks[pi].second, pTop, 8.0f}, {0, 14.3f, 0}, {0, 0, 0}, 35, colPlank, 1.0f);
                            }
                            emitBbCube({-6.55f, 13.5f, -4.45f}, {-4.45f, 14.9f, -3.15f}, {-5.5f, 14.2f, -3.8f}, {0, 0, 0}, 16, colRope, 0.94f);
                            emitBbCube({ 4.45f, 13.5f,  3.15f}, { 6.55f, 14.9f,  4.45f}, { 5.5f, 14.2f,  3.8f}, {0, 0, 0}, 16, colRope, 0.94f);
                        }
                    }

                    // 3) Continuous Horizontal Perimeter Tie-Sticks on EVERY vertical story (extends -8..+8 seamlessly!)
                    {
                        const f32 rx0 = hasW ? -8.0f : -6.6f;
                        const f32 rx1 = hasE ?  8.0f :  6.6f;
                        const f32 rz0 = hasN ? -8.0f : -6.6f;
                        const f32 rz1 = hasS ?  8.0f :  6.6f;
                        if (!hasN) emitBbCube({rx0, 12.8f, -7.5f}, {rx1, 13.85f, -6.5f}, {0, 13.3f, -7.0f}, {0, 0, 0}, 36, colRail, 0.92f);
                        if (!hasS) emitBbCube({rx0, 12.8f,  6.5f}, {rx1, 13.85f,  7.5f}, {0, 13.3f,  7.0f}, {0, 0, 0}, 36, colRail, 0.92f);
                        if (!hasW) emitBbCube({-7.5f, 12.8f, rz0}, {-6.5f, 13.85f, rz1}, {-7.0f, 13.3f, 0}, {0, 0, 0}, 36, colRail, 0.92f);
                        if (!hasE) emitBbCube({ 6.5f, 12.8f, rz0}, { 7.5f, 13.85f, rz1}, { 7.0f, 13.3f, 0}, {0, 0, 0}, 36, colRail, 0.92f);
                    }

                    // 4) Diagonal Brace Sticks:
                    //    - Supported bays & stacked towers: alternating / and \ single brace sticks on exposed outer sides!
                    //    - Cantilevered overhang bridges: angled DIY knee-brace sticks bracing back into the supporting scaffold!
                    if (isCantilever) {
                        if (hasW) {
                            emitBbCube({-8.2f, 8.6f, -7.42f}, {1.6f, 9.5f, -6.58f}, {-3.3f, 9.05f, -7.0f}, {0, 0,  36.0f}, 36, colRail, 0.90f);
                            emitBbCube({-8.2f, 8.6f,  6.58f}, {1.6f, 9.5f,  7.42f}, {-3.3f, 9.05f,  7.0f}, {0, 0,  36.0f}, 36, colRail, 0.90f);
                        }
                        if (hasE) {
                            emitBbCube({-1.6f, 8.6f, -7.42f}, {8.2f, 9.5f, -6.58f}, { 3.3f, 9.05f, -7.0f}, {0, 0, -36.0f}, 36, colRail, 0.90f);
                            emitBbCube({-1.6f, 8.6f,  6.58f}, {8.2f, 9.5f,  7.42f}, { 3.3f, 9.05f,  7.0f}, {0, 0, -36.0f}, 36, colRail, 0.90f);
                        }
                        if (hasN) {
                            emitBbCube({-7.42f, 8.6f, -8.2f}, {-6.58f, 9.5f, 1.6f}, {-7.0f, 9.05f, -3.3f}, {-36.0f, 0, 0}, 36, colRail, 0.90f);
                            emitBbCube({ 6.58f, 8.6f, -8.2f}, { 7.42f, 9.5f, 1.6f}, { 7.0f, 9.05f, -3.3f}, {-36.0f, 0, 0}, 36, colRail, 0.90f);
                        }
                        if (hasS) {
                            emitBbCube({-7.42f, 8.6f, -1.6f}, {-6.58f, 9.5f, 8.2f}, {-7.0f, 9.05f,  3.3f}, { 36.0f, 0, 0}, 36, colRail, 0.90f);
                            emitBbCube({ 6.58f, 8.6f, -1.6f}, { 7.42f, 9.5f, 8.2f}, { 7.0f, 9.05f,  3.3f}, { 36.0f, 0, 0}, 36, colRail, 0.90f);
                        }
                    } else {
                        const f32 braceSign = (((wx + wy + wz) & 1) == 0) ? 1.0f : -1.0f;
                        if (!hasN) {
                            emitBbCube({-8.1f, 6.55f, -7.42f}, {8.1f, 7.45f, -6.58f}, {0, 7.0f, -7.0f}, {0, 0,  41.0f * braceSign}, 36, colRail, 0.90f);
                        }
                        if (!hasS) {
                            emitBbCube({-8.1f, 6.55f,  6.58f}, {8.1f, 7.45f,  7.42f}, {0, 7.0f,  7.0f}, {0, 0, -41.0f * braceSign}, 36, colRail, 0.90f);
                        }
                        if (!hasW) {
                            emitBbCube({-7.42f, 6.55f, -8.1f}, {-6.58f, 7.45f, 8.1f}, {-7.0f, 7.0f, 0}, { 41.0f * braceSign, 0, 0}, 36, colRail, 0.90f);
                        }
                        if (!hasE) {
                            emitBbCube({ 6.58f, 6.55f, -8.1f}, { 7.42f, 7.45f, 8.1f}, { 7.0f, 7.0f, 0}, {-41.0f * braceSign, 0, 0}, 36, colRail, 0.90f);
                        }
                    }

                    // 5) Minimal DIY Single-Stick Handrail on exposed open-air edges of walkways & elevated towers!
                    if (allowGuard) {
                        if (!hasN && !isSolidBlock(nbN)) {
                            emitBbCube({-7.55f, 16.4f, -7.55f}, {-6.45f, 22.5f, -6.45f}, {-7.0f, 19.5f, -7.0f}, {0, 0, 0}, 22, colPost, 0.98f);
                            emitBbCube({-7.72f, 20.7f, -7.72f}, {-6.28f, 22.05f, -6.28f}, {-7.0f, 21.4f, -7.0f}, {0, 0, 0}, 16, colRope, 0.96f);
                            if (!hasE) emitBbCube({6.45f, 16.4f, -7.55f}, {7.55f, 22.5f, -6.45f}, {7.0f, 19.5f, -7.0f}, {0, 0, 0}, 22, colPost, 0.98f);
                            emitBbCube({-8.0f, 20.9f, -7.45f}, {8.0f, 21.85f, -6.55f}, {0, 21.4f, -7.0f}, {0, 0, 0}, 36, colRail, 1.0f);
                        }
                        if (!hasS && !isSolidBlock(nbS)) {
                            emitBbCube({-7.55f, 16.4f, 6.45f}, {-6.45f, 22.5f, 7.55f}, {-7.0f, 19.5f, 7.0f}, {0, 0, 0}, 22, colPost, 0.98f);
                            if (!hasE) {
                                emitBbCube({6.45f, 16.4f, 6.45f}, {7.55f, 22.5f, 7.55f}, {7.0f, 19.5f, 7.0f}, {0, 0, 0}, 22, colPost, 0.98f);
                                emitBbCube({6.28f, 20.7f, 6.28f}, {7.72f, 22.05f, 7.72f}, {7.0f, 21.4f, 7.0f}, {0, 0, 0}, 16, colRope, 0.96f);
                            }
                            emitBbCube({-8.0f, 20.9f, 6.55f}, {8.0f, 21.85f, 7.45f}, {0, 21.4f, 7.0f}, {0, 0, 0}, 36, colRail, 1.0f);
                        }
                        if (!hasW && !isSolidBlock(nbW)) {
                            if (hasN || isSolidBlock(nbN)) {
                                emitBbCube({-7.55f, 16.4f, -7.55f}, {-6.45f, 22.5f, -6.45f}, {-7.0f, 19.5f, -7.0f}, {0, 0, 0}, 22, colPost, 0.98f);
                            }
                            if (hasS || isSolidBlock(nbS)) {
                                emitBbCube({-7.55f, 16.4f, 6.45f}, {-6.45f, 22.5f, 7.55f}, {-7.0f, 19.5f, 7.0f}, {0, 0, 0}, 22, colPost, 0.98f);
                            }
                            emitBbCube({-7.45f, 20.9f, -8.0f}, {-6.55f, 21.85f, 8.0f}, {-7.0f, 21.4f, 0}, {0, 0, 0}, 36, colRail, 1.0f);
                        }
                        if (!hasE && !isSolidBlock(nbE)) {
                            if (hasN || isSolidBlock(nbN)) {
                                emitBbCube({6.45f, 16.4f, -7.55f}, {7.55f, 22.5f, -6.45f}, {7.0f, 19.5f, -7.0f}, {0, 0, 0}, 22, colPost, 0.98f);
                            }
                            if (hasS || isSolidBlock(nbS)) {
                                emitBbCube({6.45f, 16.4f, 6.45f}, {7.55f, 22.5f, 7.55f}, {7.0f, 19.5f, 7.0f}, {0, 0, 0}, 22, colPost, 0.98f);
                            }
                            emitBbCube({6.55f, 20.9f, -8.0f}, {7.45f, 21.85f, 8.0f}, {7.0f, 21.4f, 0}, {0, 0, 0}, 36, colRail, 1.0f);
                        }
                    }
                    continue;
                }

                // ---------------------------------------------------------------
                // Axis-Aligned Sub-Box Meshing: Full, Slab, Wall (Auto-Corner!), VertSlab, Stair (Auto-Corner!)
                // ---------------------------------------------------------------
                auto resolveBoxesAt = [&](i32 sx, i32 sy, i32 sz, BlockId bid) noexcept -> MeshBoxList {
                    MeshBoxList list{};
                    if (isWall(bid)) {
                        const BlockId bN = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, sx, sy, sz - 1);
                        const BlockId bS = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, sx, sy, sz + 1);
                        const BlockId bW = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, sx - 1, sy, sz);
                        const BlockId bE = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, sx + 1, sy, sz);
                        const BlockBoxList wb = resolveWallBoxes(bid, bN, bS, bW, bE);
                        for (u8 i = 0; i < wb.count; ++i) {
                            list.push(wb.boxes[i]);
                        }
                    } else if (isPillar(bid)) {
                        const BlockId bN = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, sx, sy, sz - 1);
                        const BlockId bS = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, sx, sy, sz + 1);
                        const BlockId bW = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, sx - 1, sy, sz);
                        const BlockId bE = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, sx + 1, sy, sz);
                        const BlockBoxList pb = resolvePillarBoxes(bid, bN, bS, bW, bE);
                        for (u8 i = 0; i < pb.count; ++i) {
                            list.push(pb.boxes[i]);
                        }
                    } else if (isStair(bid)) {
                        const BlockId bN = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, sx, sy, sz - 1);
                        const BlockId bS = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, sx, sy, sz + 1);
                        const BlockId bW = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, sx - 1, sy, sz);
                        const BlockId bE = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, sx + 1, sy, sz);
                        return buildStairMeshBoxes(bid, resolveDirectionalCorner(bid, bN, bS, bW, bE));
                    } else if (isTilledFarmland(bid)) {
                        const f32 fOff = blockYOffset(bid);
                        list.push(BlockLocalBounds{0.0f, fOff, 0.0f, 1.0f, 0.840f + fOff, 1.0f});
                    } else if (isScaffold(bid)) {
                        // Open-frame medieval scaffolding never occludes neighboring block faces!
                    } else {
                        list.push(blockLocalBounds(bid));
                    }
                    return list;
                };

                const MeshBoxList myBoxes = resolveBoxesAt(x, y, z, id);

                for (u8 bi = 0U; bi < myBoxes.count; ++bi) {
                    const BlockLocalBounds sb = myBoxes.boxes[bi];
                    for (i32 f = 0; f < 6; ++f) {
                        // 1) Cull internal faces shared cleanly with sibling sub-boxes in the SAME voxel
                        bool culledBySibling = false;
                        for (u8 bj = 0U; bj < myBoxes.count; ++bj) {
                            if (bj != bi && isFaceOccludedBySibling(sb, myBoxes.boxes[bj], f)) {
                                culledBySibling = true;
                                break;
                            }
                        }
                        if (culledBySibling) {
                            continue;
                        }

                        const FaceDesc& fd = kFaces[static_cast<std::size_t>(f)];
                        const i32 nx = x + fd.normal.x;
                        const i32 ny = y + fd.normal.y;
                        const i32 nz = z + fd.normal.z;
                        const BlockId nb = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, nx, ny, nz, skipPtr);

                        // 2) Shape-aware culling against neighbor voxel
                        bool culled = false;
                        if (isOpaqueSolid(nb)) {
                            if (isOpaqueFull(nb)) {
                                culled = isFaceOccludedByNeighbor(sb, BlockLocalBounds{0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f}, f);
                            } else if (isRoof(nb)) {
                                if (f == 0) {
                                    const f32 nbOff = blockYOffset(nb);
                                    culled = isFaceOccludedByNeighbor(sb, BlockLocalBounds{0.0f, nbOff, 0.0f, 1.0f, 1.0f + nbOff, 1.0f}, 0);
                                }
                            } else if (((isWall(id) && (isWall(nb) || isPillar(nb))) ||
                                        (isPillar(id) && isWall(nb))) &&
                                       f >= 2 &&
                                       isHalfYShifted(id) == isHalfYShifted(nb)) {
                                const f32 nbOff = blockYOffset(nb);
                                culled = isFaceOccludedByNeighbor(sb, BlockLocalBounds{0.0f, nbOff, 0.0f, 1.0f, 1.0f + nbOff, 1.0f}, f);
                            } else {
                                const MeshBoxList nbBoxes = resolveBoxesAt(nx, ny, nz, nb);
                                for (u8 nbi = 0U; nbi < nbBoxes.count; ++nbi) {
                                    if (isFaceOccludedByNeighbor(sb, nbBoxes.boxes[nbi], f)) {
                                        culled = true;
                                        break;
                                    }
                                }
                            }
                        }
                        if (culled) {
                            continue;
                        }

                        const FaceUvInfo uvInfo = faceAppearance(id, f);
                        const bool faceUsesSoil = useSoilTint || (baseBlock(id) == BlockId::Grass && f == 1);
                        const glm::vec3 faceTintCol = faceUsesSoil ? soilCol : biomeCol;
                        const f32 faceTintMode = faceUsesSoil ? 1.0f : uvInfo.tintMode;
                        const glm::vec3 nrm{
                            static_cast<f32>(fd.normal.x),
                            static_cast<f32>(fd.normal.y),
                            static_cast<f32>(fd.normal.z),
                        };
                        // Pick 1 of 9 seamless 16x16 variants (3x3 sheet) deterministically without rotation
                        const u32 variant = hashBlock3D(wx, wy, wz, f + 1) % 9U;
                        const i32 vx = static_cast<i32>(variant % 3U);
                        const i32 vy = static_cast<i32>(variant / 3U);
                        const f32 uBase = static_cast<f32>(uvInfo.tileIndex * kVariantGrid + vx) * kVariantU;
                        const f32 vBase = static_cast<f32>(vy) * kVariantV;

                        // Internal faces (recessed inside the voxel) sample AO from same-level neighbors protruding past this plane
                        const bool isBoundaryFace =
                            (f == 0 && sb.maxY >= 0.999f) ||
                            (f == 1 && std::abs(sb.minY) <= 0.001f) ||
                            (f == 2 && sb.maxZ >= 0.999f) ||
                            (f == 3 && sb.minZ <= 0.001f) ||
                            (f == 4 && sb.maxX >= 0.999f) ||
                            (f == 5 && sb.minX <= 0.001f);
                        const glm::ivec3 aoBase = isBoundaryFace ? glm::ivec3{nx, ny, nz} : glm::ivec3{x, y, z};

                        const u32 baseVert = static_cast<u32>(mesh.vertices.size());
                        std::array<f32, 4> aoVals{};
                        for (std::size_t c = 0; c < 4U; ++c) {
                            const glm::ivec2 s = fd.aoSigns[c];
                            const glm::ivec3 p1 = aoBase + fd.tangentU * s.x;
                            const glm::ivec3 p2 = aoBase + fd.tangentV * s.y;
                            const glm::ivec3 pc = aoBase + fd.tangentU * s.x + fd.tangentV * s.y;
                            const auto occludesAo = [&](const glm::ivec3& p) noexcept -> bool {
                                const BlockId nbBlock = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, p.x, p.y, p.z);
                                if (!isSolidBlock(nbBlock)) {
                                    return false;
                                }
                                if (isBoundaryFace) {
                                    return isFullBlock(nbBlock) ||
                                           ((isWall(id) || isPillar(id)) && (isWall(nbBlock) || isPillar(nbBlock)));
                                }
                                const BlockLocalBounds nbB = blockLocalBounds(nbBlock);
                                switch (f) {
                                    case 0: return nbB.maxY > sb.maxY + 0.05f;
                                    case 1: return nbB.minY < sb.minY - 0.05f;
                                    case 2: return nbB.maxZ > sb.maxZ + 0.05f;
                                    case 3: return nbB.minZ < sb.minZ - 0.05f;
                                    case 4: return nbB.maxX > sb.maxX + 0.05f;
                                    case 5: return nbB.minX < sb.minX - 0.05f;
                                    default: return true;
                                }
                            };
                            aoVals[c] = vertexAo(occludesAo(p1), occludesAo(p2), occludesAo(pc));

                            const glm::vec3 cornerPos{
                                sb.minX + fd.corners[c].x * (sb.maxX - sb.minX),
                                sb.minY + fd.corners[c].y * (sb.maxY - sb.minY),
                                sb.minZ + fd.corners[c].z * (sb.maxZ - sb.minZ),
                            };
                            // Crop UVs cleanly to match sub-voxel dimensions so textures stay crisp & unstretched!
                            glm::vec2 luv{};
                            switch (f) {
                                case 0: luv = {cornerPos.x, cornerPos.z}; break;
                                case 1: luv = {cornerPos.x, 1.0f - cornerPos.z}; break;
                                case 2: luv = {cornerPos.x, sb.maxY - cornerPos.y}; break;
                                case 3: luv = {1.0f - cornerPos.x, sb.maxY - cornerPos.y}; break;
                                case 4: luv = {1.0f - cornerPos.z, sb.maxY - cornerPos.y}; break;
                                case 5: luv = {cornerPos.z, sb.maxY - cornerPos.y}; break;
                                default: luv = fd.localUvs[c]; break;
                            }

                            mesh.vertices.push_back(ChunkVertex{
                                basePos + cornerPos,
                                nrm,
                                glm::vec2{
                                    std::clamp(uBase + luv.x * kVariantU, 0.0f, 1.0f),
                                    std::clamp(vBase + luv.y * kVariantV, 0.0f, 1.0f),
                                },
                                faceTintCol,
                                faceTintMode,
                                aoVals[c],
                            });
                        }

                        if (aoVals[0] + aoVals[2] > aoVals[1] + aoVals[3]) {
                            mesh.indices.push_back(baseVert + 0U);
                            mesh.indices.push_back(baseVert + 1U);
                            mesh.indices.push_back(baseVert + 2U);
                            mesh.indices.push_back(baseVert + 0U);
                            mesh.indices.push_back(baseVert + 2U);
                            mesh.indices.push_back(baseVert + 3U);
                        } else {
                            mesh.indices.push_back(baseVert + 1U);
                            mesh.indices.push_back(baseVert + 2U);
                            mesh.indices.push_back(baseVert + 3U);
                            mesh.indices.push_back(baseVert + 1U);
                            mesh.indices.push_back(baseVert + 3U);
                            mesh.indices.push_back(baseVert + 0U);
                        }
                    }
                }

                // Shape-Conforming Snow Pad for Full Block, Slabs, 2-Step Stairs (straight & corners),
                // Walls (+ auto-connected arms), Pillars & VertSlabs!
                if (snowLvl > 0U && !isScaffold(id)) {
                    const BlockId nbUp = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, x, y + 1, z, skipPtr);
                    const bool fullCoverAbove = isOpaqueFull(nbUp) && !isHalfYShifted(id);
                    if (!fullCoverAbove) {
                        auto neighborCoversSnowSide = [&](i32 dx, i32 dz, f32 padTopY) noexcept -> bool {
                            const BlockId nbSame = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, x + dx, y, z + dz, skipPtr);
                            const BlockId nbDiag = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, x + dx, y + 1, z + dz, skipPtr);
                            if (padTopY > 1.001f && isOpaqueFull(nbDiag)) {
                                return true;
                            }
                            if (isOpaqueFull(nbSame)) {
                                const f32 nbBaseTop = blockLocalBounds(nbSame).maxY;
                                const u8 nbSnow = sampleSnowWithNeighbors(chunk, neighbors, x + dx, y, z + dz);
                                const f32 nbSnowTop = nbBaseTop + static_cast<f32>(nbSnow) * 0.10f;
                                if (nbSnowTop >= padTopY - 1e-3f) {
                                    return true;
                                }
                            } else if (isSlab(id) && isSlab(nbSame) && blockShape(id) == blockShape(nbSame)) {
                                const u8 nbSnow = sampleSnowWithNeighbors(chunk, neighbors, x + dx, y, z + dz);
                                const f32 nbSnowTop = blockLocalBounds(nbSame).maxY + static_cast<f32>(nbSnow) * 0.10f;
                                if (nbSnowTop >= padTopY - 1e-3f) {
                                    return true;
                                }
                            }
                            return false;
                        };

                        for (u8 bi = 0U; bi < myBoxes.count; ++bi) {
                            const BlockLocalBounds& sb = myBoxes.boxes[bi];
                            bool topCoveredBySibling = false;
                            for (u8 bj = 0U; bj < myBoxes.count; ++bj) {
                                if (bj != bi && isFaceOccludedBySibling(sb, myBoxes.boxes[bj], 0)) {
                                    topCoveredBySibling = true;
                                    break;
                                }
                            }
                            if (topCoveredBySibling) {
                                continue;
                            }
                            const f32 sy0 = sb.maxY;
                            const f32 sy1 = sy0 + snowThick;
                            const bool cullS = (sb.maxZ >= 0.999f) && neighborCoversSnowSide(0, 1, sy1);
                            const bool cullN = (sb.minZ <= 0.001f) && neighborCoversSnowSide(0, -1, sy1);
                            const bool cullE = (sb.maxX >= 0.999f) && neighborCoversSnowSide(1, 0, sy1);
                            const bool cullW = (sb.minX <= 0.001f) && neighborCoversSnowSide(-1, 0, sy1);
                            emitSnowPadBox(sb.minX, sy0, sb.minZ, sb.maxX, sy1, sb.maxZ, cullS, cullN, cullE, cullW);
                        }
                    }
                }
            }
        }
    }

    mesh.opaqueIndexCount = static_cast<u32>(mesh.indices.size());
    if (!leafIndices.empty()) {
        mesh.indices.insert(mesh.indices.end(), leafIndices.begin(), leafIndices.end());
    }
    return mesh;
}

} // namespace voxel
