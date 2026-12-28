#include "world/ChunkMesher.hpp"

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>

namespace voxel {

namespace {

constexpr f32 kAtlasMaterials = 32.0f;
constexpr i32 kVariantGrid = 3; // 3x3 = 9 seamless 16x16 tile variants per material
constexpr f32 kVariantU = 1.0f / (kAtlasMaterials * static_cast<f32>(kVariantGrid));
constexpr f32 kVariantV = 1.0f / static_cast<f32>(kVariantGrid);

struct FaceUvInfo {
    i32 tileIndex = 0;
    f32 tintMode = 0.0f;
};

[[nodiscard]] constexpr bool isLeafBlock(BlockId id) noexcept {
    const BlockId b = baseBlock(id);
    return b == BlockId::OakLeaves || b == BlockId::PineLeaves || b == BlockId::AutumnLeaves;
}

[[nodiscard]] constexpr bool isOpaqueSolid(BlockId id) noexcept {
    return isSolidBlock(id) && !isLeafBlock(id);
}

[[nodiscard]] constexpr bool isOpaqueFull(BlockId id) noexcept {
    return isFullBlock(id) && !isLeafBlock(id);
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
    i32 z) noexcept {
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
    const SurfaceColumn* column) {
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

    for (i32 y = 0; y < kChunkSize; ++y) {
        for (i32 z = 0; z < kChunkSize; ++z) {
            for (i32 x = 0; x < kChunkSize; ++x) {
                const BlockId id = chunk.get(x, y, z);
                if (!isSolidBlock(id)) {
                    continue;
                }
                const bool slab = isSlab(id);
                const bool topSlab = isTopSlab(id);
                const bool botSlab = isBottomSlab(id);
                const f32 minH = blockMinHeight(id);
                const f32 topH = blockTopHeight(id);

                const i32 wx = worldBaseX + x;
                const i32 wy = worldBaseY + y;
                const i32 wz = worldBaseZ + z;
                const glm::vec3 basePos{
                    static_cast<f32>(x),
                    static_cast<f32>(y),
                    static_cast<f32>(z),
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

                // Fluffy crossed-X foliage cards for exposed voxel leaf blocks (drawn in Pass 1B after Early-Z opaque terrain!)
                if (isLeafBlock(id)) {
                    bool exposed = false;
                    for (i32 f = 0; f < 6; ++f) {
                        const FaceDesc& fd = kFaces[static_cast<std::size_t>(f)];
                        const BlockId nb = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, x + fd.normal.x, y + fd.normal.y, z + fd.normal.z);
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
                    const glm::vec3 center = basePos + glm::vec3{0.5f + jx, 0.5f + jy, 0.5f + jz};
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

                for (i32 f = 0; f < 6; ++f) {
                    const FaceDesc& fd = kFaces[static_cast<std::size_t>(f)];
                    const i32 nx = x + fd.normal.x;
                    const i32 ny = y + fd.normal.y;
                    const i32 nz = z + fd.normal.z;
                    const BlockId nb = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, nx, ny, nz);

                    // Slab-aware face culling supporting Full, BottomSlab [0..0.5], and TopSlab [0.5..1.0]
                    bool culled = false;
                    if (botSlab) {
                        if (f == 0) {
                            culled = false;
                        } else if (f == 1) {
                            culled = isOpaqueFull(nb) || (isTopSlab(nb) && isOpaqueSolid(nb));
                        } else {
                            culled = isOpaqueFull(nb) || (isBottomSlab(nb) && isOpaqueSolid(nb));
                        }
                    } else if (topSlab) {
                        if (f == 0) {
                            culled = isOpaqueFull(nb) || (isBottomSlab(nb) && isOpaqueSolid(nb));
                        } else if (f == 1) {
                            culled = false;
                        } else {
                            culled = isOpaqueFull(nb) || (isTopSlab(nb) && isOpaqueSolid(nb));
                        }
                    } else {
                        if (f == 0) {
                            culled = isOpaqueFull(nb) || (isBottomSlab(nb) && isOpaqueSolid(nb));
                        } else if (f == 1) {
                            culled = isOpaqueFull(nb) || (isTopSlab(nb) && isOpaqueSolid(nb));
                        } else {
                            culled = isOpaqueFull(nb);
                        }
                    }
                    if (culled) {
                        continue;
                    }

                    const FaceUvInfo uvInfo = faceAppearance(id, f);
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

                    // Internal slab faces (bottom-slab +Y or top-slab -Y) sample AO from same-level neighbors
                    const bool internalSlabFace = (botSlab && f == 0) || (topSlab && f == 1);
                    const glm::ivec3 aoBase = internalSlabFace ? glm::ivec3{x, y, z} : glm::ivec3{nx, ny, nz};

                    const u32 baseVert = static_cast<u32>(mesh.vertices.size());
                    std::array<f32, 4> aoVals{};
                    for (std::size_t c = 0; c < 4U; ++c) {
                        const glm::ivec2 s = fd.aoSigns[c];
                        const glm::ivec3 p1 = aoBase + fd.tangentU * s.x;
                        const glm::ivec3 p2 = aoBase + fd.tangentV * s.y;
                        const glm::ivec3 pc = aoBase + fd.tangentU * s.x + fd.tangentV * s.y;
                        const auto occludesAo = [&](const glm::ivec3& p) noexcept -> bool {
                            const BlockId b = sampleWithNeighbors(chunk, neighbors, column, worldBaseY, p.x, p.y, p.z);
                            if (botSlab && f == 0) return isFullBlock(b) || isTopSlab(b);
                            if (topSlab && f == 1) return isFullBlock(b) || isBottomSlab(b);
                            return isSolidBlock(b);
                        };
                        aoVals[c] = vertexAo(occludesAo(p1), occludesAo(p2), occludesAo(pc));

                        glm::vec3 cornerPos = fd.corners[c];
                        glm::vec2 luv = fd.localUvs[c];
                        if (slab) {
                            cornerPos.y = minH + cornerPos.y * (topH - minH);
                            if (f >= 2) {
                                // Keep top half of side texture (v in [0.0 .. 0.5]) so grass overhang stays crisp & unstretched!
                                luv.y *= 0.5f;
                            }
                        }

                        mesh.vertices.push_back(ChunkVertex{
                            basePos + cornerPos,
                            nrm,
                            glm::vec2{uBase + luv.x * kVariantU, vBase + luv.y * kVariantV},
                            biomeCol,
                            uvInfo.tintMode,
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
        }
    }

    mesh.opaqueIndexCount = static_cast<u32>(mesh.indices.size());
    if (!leafIndices.empty()) {
        mesh.indices.insert(mesh.indices.end(), leafIndices.begin(), leafIndices.end());
    }
    return mesh;
}

} // namespace voxel
