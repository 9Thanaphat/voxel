#include "world/VoronoiFracture.hpp"

#include <glm/geometric.hpp>
#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace voxel {

namespace {

constexpr f32 kAtlasMaterials = 60.0f;
constexpr i32 kVariantGrid = 3;
constexpr f32 kVariantU = 1.0f / (kAtlasMaterials * static_cast<f32>(kVariantGrid));
constexpr f32 kVariantV = 1.0f / static_cast<f32>(kVariantGrid);
constexpr std::size_t kMaxActiveShards = 360U;

[[nodiscard]] u32 xorshift32(u32& state) noexcept {
    u32 x = (state == 0U) ? 0x9E3779B9U : state;
    x ^= x << 13U;
    x ^= x >> 17U;
    x ^= x << 5U;
    state = x;
    return x;
}

[[nodiscard]] f32 rand01(u32& state) noexcept {
    return static_cast<f32>(xorshift32(state) & 0x00FFFFFFU) / 16777215.0f;
}

[[nodiscard]] i32 shardTileIndex(BlockId id, i32 faceDir) noexcept {
    switch (baseBlock(id)) {
        case BlockId::Grass:             return (faceDir == 0) ? 31 : 3;
        case BlockId::Dirt:              return 3;
        case BlockId::Subsoil:           return 4;
        case BlockId::Gravel:            return 5;
        case BlockId::Sand:              return 6;
        case BlockId::Stone:             return 7;
        case BlockId::DeepStone:         return 8;
        case BlockId::Snow:              return 9;
        case BlockId::Clay:              return 10;
        case BlockId::Podzol:            return (faceDir == 0) ? 11 : 3;
        case BlockId::ForestLitter:      return (faceDir == 0) ? 12 : 3;
        case BlockId::Mud:               return 13;
        case BlockId::DryDirt:           return 14;
        case BlockId::RedSand:           return 15;
        case BlockId::Sandstone:         return 16;
        case BlockId::RedSandstone:      return 17;
        case BlockId::Terracotta:        return 18;
        case BlockId::Limestone:         return 19;
        case BlockId::MossyStone:        return (faceDir >= 0) ? 20 : 7;
        case BlockId::Ice:               return 21;
        case BlockId::OakLog:            return 22;
        case BlockId::PineLog:           return 23;
        case BlockId::BirchLog:          return 24;
        case BlockId::OakLeaves:         return 26;
        case BlockId::PineLeaves:        return 26;
        case BlockId::AutumnLeaves:      return 27;
        case BlockId::Granite:           return 28;
        case BlockId::Basalt:            return 29;
        case BlockId::OchreTerracotta:   return 30;
        case BlockId::HeatherGrass:      return (faceDir == 0) ? 31 : 3;
        case BlockId::StoneBrick:        return 32;
        case BlockId::CrackedStoneBrick: return 33;
        case BlockId::Farmland:          return (faceDir == 0) ? 34 : 3;
        case BlockId::OakPlanks:         return 35;
        case BlockId::PinePlanks:        return 36;
        case BlockId::MapleLog:          return 37;
        case BlockId::SakuraLog:         return 38;
        case BlockId::AcaciaLog:         return 39;
        case BlockId::WillowLog:         return 40;
        case BlockId::RedwoodLog:        return 41;
        case BlockId::CypressLog:        return 42;
        case BlockId::DeadwoodLog:       return 43;
        case BlockId::Scaffold:          return 35;
        case BlockId::CopperOre:         return 44;
        case BlockId::RiverPebbles:      return 45;
        case BlockId::AlluvialSilt:      return 46;
        case BlockId::Slate:             return 47;
        case BlockId::Shale:             return 48;
        case BlockId::Chalk:             return 49;
        case BlockId::Scree:             return 50;
        case BlockId::PackedGlacierIce:  return 51;
        case BlockId::WetMossyCobble:    return 52;
        case BlockId::SulfurCrust:       return 53;
        case BlockId::Travertine:        return 54;
        case BlockId::BasaltScoria:      return 55;
        case BlockId::SaltCrust:         return 56;
        case BlockId::VolcanicAsh:       return 57;
        case BlockId::JungleLog:         return 58;
        case BlockId::PalmLog:           return 59;
        case BlockId::Air:               break;
    }
    return 7;
}

void buildTangentBasis(const glm::vec3& n, glm::vec3& outT, glm::vec3& outB) noexcept {
    const glm::vec3 ref = (std::abs(n.y) < 0.9f) ? glm::vec3{0.0f, 1.0f, 0.0f} : glm::vec3{1.0f, 0.0f, 0.0f};
    outT = glm::normalize(glm::cross(ref, n));
    outB = glm::cross(n, outT);
}

/// Emits one crisp Minecraft-style cubic mini-voxel sampling a random 4x4 sub-patch of `tile`.
void appendMinecraftMiniCube(
    std::vector<ShardVertex>& outVerts,
    f32 halfSize,
    i32 tile,
    i32 varX,
    i32 varY,
    f32 subU0,
    f32 subV0) {
    const f32 baseU = static_cast<f32>(tile * kVariantGrid + varX) * kVariantU;
    const f32 baseV = static_cast<f32>(varY) * kVariantV;
    constexpr f32 kPatchSpan = 0.25f; // Crisp 4x4 pixel sub-patch out of 16x16 tile!
    const f32 u0 = baseU + subU0 * kVariantU;
    const f32 u1 = baseU + (subU0 + kPatchSpan) * kVariantU;
    const f32 v0 = baseV + subV0 * kVariantV;
    const f32 v1 = baseV + (subV0 + kPatchSpan) * kVariantV;

    const f32 h = halfSize;
    auto pushQuad = [&](const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, const glm::vec3& p3, const glm::vec3& n) {
        outVerts.push_back(ShardVertex{p0, n, {u0, v1}});
        outVerts.push_back(ShardVertex{p1, n, {u1, v1}});
        outVerts.push_back(ShardVertex{p2, n, {u1, v0}});
        outVerts.push_back(ShardVertex{p0, n, {u0, v1}});
        outVerts.push_back(ShardVertex{p2, n, {u1, v0}});
        outVerts.push_back(ShardVertex{p3, n, {u0, v0}});
    };

    // +Y, -Y, +Z, -Z, +X, -X (CCW outward winding)
    pushQuad({-h,  h,  h}, { h,  h,  h}, { h,  h, -h}, {-h,  h, -h}, { 0,  1,  0});
    pushQuad({-h, -h, -h}, { h, -h, -h}, { h, -h,  h}, {-h, -h,  h}, { 0, -1,  0});
    pushQuad({-h, -h,  h}, { h, -h,  h}, { h,  h,  h}, {-h,  h,  h}, { 0,  0,  1});
    pushQuad({ h, -h, -h}, {-h, -h, -h}, {-h,  h, -h}, { h,  h, -h}, { 0,  0, -1});
    pushQuad({ h, -h,  h}, { h, -h, -h}, { h,  h, -h}, { h,  h,  h}, { 1,  0,  0});
    pushQuad({-h, -h, -h}, {-h, -h,  h}, {-h,  h,  h}, {-h,  h, -h}, {-1,  0,  0});
}

/// Evaluates Minecraft-style 10-stage 16x16 pixelated block crack mask (`stage` in [0..9]).
[[nodiscard]] std::array<u16, 16> buildMinecraftCrackMask16x16(i32 stage) noexcept {
    std::array<u16, 16> rows{};
    const i32 s = std::clamp(stage, 0, 9);

    auto setPx = [&](i32 x, i32 y) noexcept {
        if (x >= 0 && x < 16 && y >= 0 && y < 16) {
            rows[static_cast<std::size_t>(y)] |= static_cast<u16>(1U << x);
        }
    };

    // Classic Minecraft branching jagged pixel crack paths radiating from center (7, 7)
    struct CrackStep { i8 x; i8 y; i8 minStage; };
    static constexpr CrackStep kCrackPixels[] = {
        // Stage 0: initial center fracture core
        {7, 7, 0}, {8, 7, 0}, {7, 8, 0}, {6, 7, 0}, {8, 8, 0}, {7, 6, 0},
        // Stage 1: short jagged cracks sprouting
        {6, 6, 1}, {9, 7, 1}, {7, 9, 1}, {5, 6, 1}, {9, 8, 1}, {8, 6, 1},
        // Stage 2: 3 primary arms extend
        {5, 5, 2}, {4, 5, 2}, {10, 8, 2}, {10, 9, 2}, {6, 9, 2}, {6, 10, 2}, {8, 5, 2}, {9, 5, 2},
        // Stage 3: arms reach mid-face + 4th arm
        {4, 4, 3}, {3, 4, 3}, {11, 9, 3}, {11, 10, 3}, {5, 10, 3}, {5, 11, 3}, {9, 4, 3}, {10, 4, 3},
        {6, 8, 3}, {5, 8, 3}, {4, 8, 3},
        // Stage 4: secondary forks + center widening
        {3, 3, 4}, {12, 10, 4}, {4, 11, 4}, {4, 12, 4}, {10, 3, 4}, {11, 3, 4},
        {3, 8, 4}, {3, 9, 4}, {7, 5, 4}, {7, 4, 4}, {6, 4, 4}, {9, 6, 4}, {10, 6, 4},
        // Stage 5: cracks reach near edges + cross-splits
        {2, 3, 5}, {2, 2, 5}, {12, 11, 5}, {13, 11, 5}, {3, 12, 5}, {3, 13, 5},
        {11, 2, 5}, {12, 2, 5}, {2, 9, 5}, {2, 10, 5}, {11, 6, 5}, {12, 6, 5}, {12, 5, 5},
        {8, 9, 5}, {8, 10, 5}, {9, 10, 5}, {6, 3, 5}, {6, 2, 5},
        // Stage 6: arms hit border edges + thick jagged junctions
        {1, 2, 6}, {1, 1, 6}, {13, 12, 6}, {14, 12, 6}, {2, 13, 6}, {2, 14, 6},
        {12, 1, 6}, {13, 1, 6}, {1, 10, 6}, {13, 5, 6}, {14, 5, 6}, {9, 11, 6}, {9, 12, 6},
        {10, 12, 6}, {5, 2, 6}, {5, 1, 6}, {5, 7, 6}, {4, 7, 6}, {8, 4, 6},
        // Stage 7: wide spiderweb cross-fractures
        {0, 1, 7}, {14, 13, 7}, {15, 13, 7}, {1, 14, 7}, {1, 15, 7}, {13, 0, 7},
        {0, 10, 7}, {14, 4, 7}, {15, 4, 7}, {10, 13, 7}, {10, 14, 7}, {4, 1, 7},
        {4, 0, 7}, {3, 6, 7}, {2, 6, 7}, {1, 6, 7}, {11, 7, 7}, {12, 7, 7}, {13, 7, 7},
        {7, 11, 7}, {7, 12, 7}, {7, 13, 7},
        // Stage 8: heavy shattering across the whole 16x16 face
        {0, 6, 8}, {14, 7, 8}, {15, 8, 8}, {7, 14, 8}, {7, 15, 8}, {8, 13, 8}, {11, 14, 8}, {11, 15, 8},
        {2, 5, 8}, {1, 5, 8}, {11, 5, 8}, {13, 3, 8}, {14, 2, 8}, {3, 10, 8}, {4, 13, 8}, {5, 14, 8},
        {8, 2, 8}, {8, 1, 8}, {9, 1, 8}, {9, 0, 8},
        // Stage 9: critical shatter web right before breaking
        {6, 5, 9}, {9, 9, 9}, {5, 9, 9}, {10, 7, 9}, {10, 5, 9}, {4, 6, 9}, {6, 11, 9}, {6, 12, 9},
        {12, 9, 9}, {13, 9, 9}, {14, 9, 9}, {2, 11, 9}, {1, 12, 9}, {3, 2, 9}, {2, 1, 9}, {15, 1, 9},
    };

    for (const CrackStep& st : kCrackPixels) {
        if (st.minStage <= s) {
            setPx(st.x, st.y);
        }
    }
    return rows;
}

} // namespace

void spawnVoronoiBlockFracture(
    const glm::ivec3& blockPos,
    BlockId block,
    u32 rngSeed,
    std::vector<VoronoiShard>& outShards) {
    if (!isSolidBlock(block)) {
        return;
    }

    const BlockLocalBounds b = blockLocalBounds(block);
    const f32 extX = std::max(0.1f, b.maxX - b.minX);
    const f32 extY = std::max(0.1f, b.maxY - b.minY);
    const f32 extZ = std::max(0.1f, b.maxZ - b.minZ);

    u32 rng = rngSeed ^
              (static_cast<u32>(blockPos.x) * 73856093U) ^
              (static_cast<u32>(blockPos.y) * 19349663U) ^
              (static_cast<u32>(blockPos.z) * 83492791U);

    // Classic Minecraft stratified grid of crisp small textured mini-cubes!
    const i32 nx = (extX < 0.70f) ? 2 : 3;
    const i32 ny = (extY < 0.70f) ? 2 : 3;
    const i32 nz = (extZ < 0.70f) ? 2 : 3;

    const glm::vec3 blockCenter{
        b.minX + extX * 0.5f,
        b.minY + extY * 0.5f,
        b.minZ + extZ * 0.5f,
    };
    const glm::vec3 blockOrigin{
        static_cast<f32>(blockPos.x),
        static_cast<f32>(blockPos.y),
        static_cast<f32>(blockPos.z),
    };
    const i32 varX = static_cast<i32>(xorshift32(rng) % static_cast<u32>(kVariantGrid));
    const i32 varY = static_cast<i32>(xorshift32(rng) % static_cast<u32>(kVariantGrid));

    for (i32 iy = 0; iy < ny; ++iy) {
        for (i32 iz = 0; iz < nz; ++iz) {
            for (i32 ix = 0; ix < nx; ++ix) {
                const f32 fx = b.minX + ((static_cast<f32>(ix) + 0.15f + rand01(rng) * 0.70f) / static_cast<f32>(nx)) * extX;
                const f32 fy = b.minY + ((static_cast<f32>(iy) + 0.15f + rand01(rng) * 0.70f) / static_cast<f32>(ny)) * extY;
                const f32 fz = b.minZ + ((static_cast<f32>(iz) + 0.15f + rand01(rng) * 0.70f) / static_cast<f32>(nz)) * extZ;
                const glm::vec3 localPos{fx, fy, fz};

                const f32 halfSize = 0.048f + rand01(rng) * 0.036f; // ~0.10m .. 0.17m crisp voxel crumbs
                const i32 faceSample = (iy == ny - 1) ? 0 : 2;
                const i32 tile = shardTileIndex(block, faceSample);
                const f32 subU = rand01(rng) * 0.72f;
                const f32 subV = rand01(rng) * 0.72f;

                VoronoiShard crumb{};
                crumb.pos = blockOrigin + localPos;
                crumb.radius = halfSize;
                crumb.age = 0.0f;
                crumb.maxAge = 0.42f + rand01(rng) * 0.30f;

                glm::vec3 outDir = localPos - blockCenter;
                const f32 outLen = glm::length(outDir);
                outDir = (outLen > 1e-3f) ? (outDir / outLen) : glm::vec3{rand01(rng) - 0.5f, 0.5f, rand01(rng) - 0.5f};

                const f32 spd = 1.15f + rand01(rng) * 1.65f;
                crumb.vel = glm::vec3{
                    outDir.x * spd + (rand01(rng) - 0.5f) * 0.9f,
                    std::max(0.65f, outDir.y * spd * 0.75f) + 1.35f + rand01(rng) * 1.15f,
                    outDir.z * spd + (rand01(rng) - 0.5f) * 0.9f,
                };
                crumb.angVel = glm::vec3{
                    (rand01(rng) - 0.5f) * 8.0f,
                    (rand01(rng) - 0.5f) * 8.0f,
                    (rand01(rng) - 0.5f) * 8.0f,
                };
                crumb.localVerts.reserve(36U);
                appendMinecraftMiniCube(crumb.localVerts, halfSize, tile, varX, varY, subU, subV);
                outShards.push_back(std::move(crumb));
            }
        }
    }

    if (outShards.size() > kMaxActiveShards) {
        const std::size_t excess = outShards.size() - kMaxActiveShards;
        outShards.erase(outShards.begin(), outShards.begin() + static_cast<std::ptrdiff_t>(excess));
    }
}

void spawnVoronoiChipBurst(
    const glm::ivec3& blockPos,
    const glm::ivec3& faceNormal,
    BlockId block,
    u32 rngSeed,
    u8 chipCount,
    std::vector<VoronoiShard>& outShards) {
    if (!isSolidBlock(block) || chipCount == 0U) {
        return;
    }

    const BlockLocalBounds b = blockLocalBounds(block);
    const glm::vec3 blockOrigin{
        static_cast<f32>(blockPos.x),
        static_cast<f32>(blockPos.y),
        static_cast<f32>(blockPos.z),
    };
    glm::vec3 nrm{
        static_cast<f32>(faceNormal.x),
        static_cast<f32>(faceNormal.y),
        static_cast<f32>(faceNormal.z),
    };
    if (glm::dot(nrm, nrm) < 0.25f) {
        nrm = glm::vec3{0.0f, 1.0f, 0.0f};
    } else {
        nrm = glm::normalize(nrm);
    }

    glm::vec3 tanU{0.0f};
    glm::vec3 tanV{0.0f};
    buildTangentBasis(nrm, tanU, tanV);

    const glm::vec3 halfExt{
        0.5f * (b.maxX - b.minX),
        0.5f * (b.maxY - b.minY),
        0.5f * (b.maxZ - b.minZ),
    };
    const glm::vec3 centerLocal{
        0.5f * (b.minX + b.maxX),
        0.5f * (b.minY + b.maxY),
        0.5f * (b.minZ + b.maxZ),
    };
    const glm::vec3 faceCenter = blockOrigin + centerLocal + nrm * (glm::dot(glm::abs(nrm), halfExt) + 0.04f);

    u32 rng = rngSeed ^
              (static_cast<u32>(blockPos.x) * 73856093U) ^
              (static_cast<u32>(blockPos.y) * 19349663U) ^
              (static_cast<u32>(blockPos.z) * 83492791U);
    const i32 varX = static_cast<i32>(xorshift32(rng) % static_cast<u32>(kVariantGrid));
    const i32 varY = static_cast<i32>(xorshift32(rng) % static_cast<u32>(kVariantGrid));
    const i32 faceDir = (faceNormal.y > 0) ? 0 : 2;
    const i32 tile = shardTileIndex(block, faceDir);

    for (u8 ci = 0U; ci < chipCount; ++ci) {
        const f32 halfSize = 0.032f + rand01(rng) * 0.024f; // Tiny crisp Minecraft digging crumbs
        const f32 spreadU = (rand01(rng) - 0.5f) * 0.62f;
        const f32 spreadV = (rand01(rng) - 0.5f) * 0.62f;

        VoronoiShard chip{};
        chip.pos = faceCenter + tanU * spreadU + tanV * spreadV;
        chip.radius = halfSize;
        chip.age = 0.0f;
        chip.maxAge = 0.30f + rand01(rng) * 0.24f;
        chip.vel = nrm * (1.25f + rand01(rng) * 1.45f) +
                   tanU * ((rand01(rng) - 0.5f) * 1.95f) +
                   tanV * ((rand01(rng) - 0.5f) * 1.95f) +
                   glm::vec3{0.0f, 1.35f + rand01(rng) * 1.15f, 0.0f};
        chip.angVel = glm::vec3{
            (rand01(rng) - 0.5f) * 10.0f,
            (rand01(rng) - 0.5f) * 10.0f,
            (rand01(rng) - 0.5f) * 10.0f,
        };
        chip.localVerts.reserve(36U);
        appendMinecraftMiniCube(chip.localVerts, halfSize, tile, varX, varY, rand01(rng) * 0.72f, rand01(rng) * 0.72f);
        outShards.push_back(std::move(chip));
    }

    if (outShards.size() > kMaxActiveShards) {
        const std::size_t excess = outShards.size() - kMaxActiveShards;
        outShards.erase(outShards.begin(), outShards.begin() + static_cast<std::ptrdiff_t>(excess));
    }
}

void buildCarvedVoronoiBlockMesh(
    const glm::ivec3& blockPos,
    const glm::ivec3& /*faceNormal*/,
    BlockId block,
    f32 damage01,
    std::vector<ShardVertex>& outVerts) {
    outVerts.clear();
    if (!isSolidBlock(block) || damage01 <= 0.01f) {
        return;
    }

    // Minecraft-style 10-stage pixelated crack overlay across all 6 faces of the intact block!
    const i32 stage = std::clamp(static_cast<i32>(std::floor(std::clamp(damage01, 0.0f, 0.999f) * 10.0f)), 0, 9);
    const std::array<u16, 16> mask = buildMinecraftCrackMask16x16(stage);

    const BlockLocalBounds b = blockLocalBounds(block);
    const glm::vec3 origin{
        static_cast<f32>(blockPos.x),
        static_cast<f32>(blockPos.y),
        static_cast<f32>(blockPos.z),
    };
    constexpr f32 kBias = 0.0035f; // Sit cleanly above intact block faces (zero z-fighting!)
    const f32 x0 = origin.x + b.minX;
    const f32 x1 = origin.x + b.maxX;
    const f32 y0 = origin.y + b.minY;
    const f32 y1 = origin.y + b.maxY;
    const f32 z0 = origin.z + b.minZ;
    const f32 z1 = origin.z + b.maxZ;
    const f32 dx = x1 - x0;
    const f32 dy = y1 - y0;
    const f32 dz = z1 - z0;

    auto emitFaceCrack = [&](const glm::vec3& fOrigin, const glm::vec3& uVec, const glm::vec3& vVec, const glm::vec3& nrm) {
        for (i32 py = 0; py < 16; ++py) {
            const u16 bits = mask[static_cast<std::size_t>(py)];
            if (bits == 0U) {
                continue;
            }
            const f32 vA = static_cast<f32>(py) / 16.0f;
            const f32 vB = static_cast<f32>(py + 1) / 16.0f;
            i32 px = 0;
            while (px < 16) {
                if ((bits & static_cast<u16>(1U << px)) == 0U) {
                    ++px;
                    continue;
                }
                const i32 runStart = px;
                while (px < 16 && (bits & static_cast<u16>(1U << px)) != 0U) {
                    ++px;
                }
                const f32 uA = static_cast<f32>(runStart) / 16.0f;
                const f32 uB = static_cast<f32>(px) / 16.0f;

                const glm::vec3 p0 = fOrigin + uVec * uA + vVec * vA;
                const glm::vec3 p1 = fOrigin + uVec * uB + vVec * vA;
                const glm::vec3 p2 = fOrigin + uVec * uB + vVec * vB;
                const glm::vec3 p3 = fOrigin + uVec * uA + vVec * vB;
                constexpr glm::vec2 kMidUv{0.5f, 0.5f};

                outVerts.push_back(ShardVertex{p0, nrm, kMidUv});
                outVerts.push_back(ShardVertex{p1, nrm, kMidUv});
                outVerts.push_back(ShardVertex{p2, nrm, kMidUv});
                outVerts.push_back(ShardVertex{p0, nrm, kMidUv});
                outVerts.push_back(ShardVertex{p2, nrm, kMidUv});
                outVerts.push_back(ShardVertex{p3, nrm, kMidUv});
            }
        }
    };

    // CCW outward winding for all 6 faces of the block's exact bounding box
    emitFaceCrack({x0, y1 + kBias, z1}, { dx, 0, 0}, {0, 0, -dz}, { 0,  1,  0}); // +Y
    emitFaceCrack({x0, y0 - kBias, z0}, { dx, 0, 0}, {0, 0,  dz}, { 0, -1,  0}); // -Y
    emitFaceCrack({x0, y0, z1 + kBias}, { dx, 0, 0}, {0, dy,  0}, { 0,  0,  1}); // +Z
    emitFaceCrack({x1, y0, z0 - kBias}, {-dx, 0, 0}, {0, dy,  0}, { 0,  0, -1}); // -Z
    emitFaceCrack({x1 + kBias, y0, z1}, {0, 0, -dz}, {0, dy,  0}, { 1,  0,  0}); // +X
    emitFaceCrack({x0 - kBias, y0, z0}, {0, 0,  dz}, {0, dy,  0}, {-1,  0,  0}); // -X
}

void updateVoronoiShards(
    std::vector<VoronoiShard>& shards,
    f32 dt,
    const std::function<BlockId(i32, i32, i32)>& sampleBlock,
    std::vector<ShardVertex>& outRenderVerts) {
    outRenderVerts.clear();
    if (shards.empty()) {
        return;
    }

    const f32 stepDt = std::min(dt, 0.05f);
    for (std::size_t i = 0; i < shards.size();) {
        VoronoiShard& s = shards[i];
        s.age += stepDt;
        if (s.age >= s.maxAge) {
            shards[i] = std::move(shards.back());
            shards.pop_back();
            continue;
        }

        // Gravity & light air drag
        s.vel.y -= 18.5f * stepDt;
        s.vel *= std::exp(-0.55f * stepDt);

        const glm::vec3 nextPos = s.pos + s.vel * stepDt;

        // Voxel ground / slab bounce
        const i32 bx = static_cast<i32>(std::floor(nextPos.x));
        const i32 by = static_cast<i32>(std::floor(nextPos.y - s.radius));
        const i32 bz = static_cast<i32>(std::floor(nextPos.z));
        const BlockId below = sampleBlock(bx, by, bz);
        if (isSolidBlock(below)) {
            const BlockLocalBounds bb = blockLocalBounds(below);
            const f32 lx = nextPos.x - static_cast<f32>(bx);
            const f32 lz = nextPos.z - static_cast<f32>(bz);
            const bool withinFootprint =
                (lx >= bb.minX - s.radius && lx <= bb.maxX + s.radius &&
                 lz >= bb.minZ - s.radius && lz <= bb.maxZ + s.radius);
            const f32 floorY = static_cast<f32>(by) + bb.maxY + s.radius;
            if (withinFootprint && nextPos.y < floorY && s.vel.y < 0.0f) {
                s.pos.x = nextPos.x;
                s.pos.z = nextPos.z;
                s.pos.y = floorY;
                s.vel.y = -s.vel.y * 0.30f;
                if (std::abs(s.vel.y) < 0.55f) {
                    s.vel.y = 0.0f;
                }
                s.vel.x *= 0.72f;
                s.vel.z *= 0.72f;
                s.angVel *= 0.76f;
            } else {
                s.pos = nextPos;
            }
        } else {
            s.pos = nextPos;
        }

        // Integrate gentle cube tumble
        const f32 angMag = glm::length(s.angVel);
        if (angMag > 1e-4f) {
            const glm::quat dq = glm::angleAxis(angMag * stepDt, s.angVel / angMag);
            s.rot = glm::normalize(dq * s.rot);
        }

        // Crisp shrink-out over final 0.18s
        const f32 remain = s.maxAge - s.age;
        const f32 scale = (remain < 0.18f) ? std::clamp(remain / 0.18f, 0.0f, 1.0f) : 1.0f;
        const glm::mat3 rotMat = glm::mat3_cast(s.rot);

        outRenderVerts.reserve(outRenderVerts.size() + s.localVerts.size());
        for (const ShardVertex& lv : s.localVerts) {
            outRenderVerts.push_back(ShardVertex{
                s.pos + (rotMat * (lv.pos * scale)),
                rotMat * lv.normal,
                lv.uv,
            });
        }

        ++i;
    }
}

} // namespace voxel
