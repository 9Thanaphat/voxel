#include "world/PaintOverlaySystem.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace voxel {

glm::vec3 paintFaceLocalPos(
    const BlockLocalBounds& b,
    u8 faceDir,
    f32 u,
    f32 v,
    f32 eps) noexcept {
    const f32 sx = b.maxX - b.minX;
    const f32 sy = b.maxY - b.minY;
    const f32 sz = b.maxZ - b.minZ;
    switch (faceDir) {
        case 0U: // +Y: u -> +X, v -> +Z
            return {b.minX + u * sx, b.maxY + eps, b.minZ + v * sz};
        case 1U: // -Y: u -> +X, v -> -Z
            return {b.minX + u * sx, b.minY - eps, b.maxZ - v * sz};
        case 2U: // +Z: u -> +X, v -> -Y
            return {b.minX + u * sx, b.maxY - v * sy, b.maxZ + eps};
        case 3U: // -Z: u -> -X, v -> -Y
            return {b.maxX - u * sx, b.maxY - v * sy, b.minZ - eps};
        case 4U: // +X: u -> -Z, v -> -Y
            return {b.maxX + eps, b.maxY - v * sy, b.maxZ - u * sz};
        case 5U: // -X: u -> +Z, v -> -Y
            return {b.minX - eps, b.maxY - v * sy, b.minZ + u * sz};
        default:
            return {b.minX + u * sx, b.maxY + eps, b.minZ + v * sz};
    }
}

void hitPointToPaintPixel(
    const glm::vec3& localHitPos,
    const BlockLocalBounds& b,
    u8 faceDir,
    i32& outPx,
    i32& outPy) noexcept {
    const f32 sx = std::max(b.maxX - b.minX, 1e-4f);
    const f32 sy = std::max(b.maxY - b.minY, 1e-4f);
    const f32 sz = std::max(b.maxZ - b.minZ, 1e-4f);

    const f32 nx = std::clamp((localHitPos.x - b.minX) / sx, 0.0f, 1.0f);
    const f32 ny = std::clamp((localHitPos.y - b.minY) / sy, 0.0f, 1.0f);
    const f32 nz = std::clamp((localHitPos.z - b.minZ) / sz, 0.0f, 1.0f);

    f32 u = 0.0f;
    f32 v = 0.0f;
    switch (faceDir) {
        case 0U: u = nx;        v = nz;        break; // +Y
        case 1U: u = nx;        v = 1.0f - nz; break; // -Y
        case 2U: u = nx;        v = 1.0f - ny; break; // +Z
        case 3U: u = 1.0f - nx; v = 1.0f - ny; break; // -Z
        case 4U: u = 1.0f - nz; v = 1.0f - ny; break; // +X
        case 5U: u = nz;        v = 1.0f - ny; break; // -X
        default: u = nx;        v = nz;        break;
    }

    outPx = std::clamp(static_cast<i32>(std::floor(u * static_cast<f32>(kPaintFaceRes))), 0, kPaintFaceRes - 1);
    outPy = std::clamp(static_cast<i32>(std::floor(v * static_cast<f32>(kPaintFaceRes))), 0, kPaintFaceRes - 1);
}

PaintPixelRect computeBrushPixelRect(PaintBrushMode mode, i32 px, i32 py) noexcept {
    const i32 cx = std::clamp(px, 0, kPaintFaceRes - 1);
    const i32 cy = std::clamp(py, 0, kPaintFaceRes - 1);
    switch (mode) {
        case PaintBrushMode::Px1:
            return PaintPixelRect{cx, cy, cx + 1, cy + 1};
        case PaintBrushMode::Px2: {
            const i32 x0 = std::clamp(cx, 0, kPaintFaceRes - 2);
            const i32 y0 = std::clamp(cy, 0, kPaintFaceRes - 2);
            return PaintPixelRect{x0, y0, x0 + 2, y0 + 2};
        }
        case PaintBrushMode::Px4: {
            const i32 x0 = std::clamp(cx - 1, 0, kPaintFaceRes - 4);
            const i32 y0 = std::clamp(cy - 1, 0, kPaintFaceRes - 4);
            return PaintPixelRect{x0, y0, x0 + 4, y0 + 4};
        }
        case PaintBrushMode::Face:
        case PaintBrushMode::Block:
            return PaintPixelRect{0, 0, kPaintFaceRes, kPaintFaceRes};
    }
    return PaintPixelRect{cx, cy, cx + 1, cy + 1};
}

void PaintOverlaySystem::clear() noexcept {
    if (!faces_.empty()) {
        faces_.clear();
        ++version_;
    }
}

bool PaintOverlaySystem::paintFaceRect(
    const glm::ivec3& blockPos,
    u8 faceDir,
    const PaintPixelRect& rect,
    u32 rgba) {
    if (faceDir >= 6U) {
        return false;
    }
    const bool erasing = ((rgba >> 24U) == 0U);
    const u32 storedRgba = erasing ? 0U : rgba;
    const PaintFaceKey key{blockPos.x, blockPos.y, blockPos.z, faceDir};

    auto it = faces_.find(key);
    if (erasing && it == faces_.end()) {
        return false;
    }
    if (it == faces_.end()) {
        it = faces_.emplace(key, PaintFaceCanvas{}).first;
    }

    PaintFaceCanvas& canvas = it->second;
    bool changed = false;
    const i32 x0 = std::clamp(rect.x0, 0, kPaintFaceRes);
    const i32 y0 = std::clamp(rect.y0, 0, kPaintFaceRes);
    const i32 x1 = std::clamp(rect.x1, x0, kPaintFaceRes);
    const i32 y1 = std::clamp(rect.y1, y0, kPaintFaceRes);

    for (i32 y = y0; y < y1; ++y) {
        for (i32 x = x0; x < x1; ++x) {
            const std::size_t idx = static_cast<std::size_t>(y * kPaintFaceRes + x);
            const u32 prev = canvas.rgba[idx];
            if (prev == storedRgba) {
                continue;
            }
            const bool prevOpaque = ((prev >> 24U) != 0U);
            const bool nextOpaque = ((storedRgba >> 24U) != 0U);
            if (!prevOpaque && nextOpaque) {
                ++canvas.opaqueCount;
            } else if (prevOpaque && !nextOpaque && canvas.opaqueCount > 0U) {
                --canvas.opaqueCount;
            }
            canvas.rgba[idx] = storedRgba;
            changed = true;
        }
    }

    if (canvas.opaqueCount == 0U) {
        faces_.erase(it);
    }
    if (changed) {
        ++version_;
    }
    return changed;
}

bool PaintOverlaySystem::applyBrush(
    const glm::ivec3& blockPos,
    u8 faceDir,
    i32 px,
    i32 py,
    PaintBrushMode mode,
    u32 rgba) {
    if (mode == PaintBrushMode::Block) {
        bool any = false;
        const PaintPixelRect full{0, 0, kPaintFaceRes, kPaintFaceRes};
        for (u8 fd = 0U; fd < 6U; ++fd) {
            if (paintFaceRect(blockPos, fd, full, rgba)) {
                any = true;
            }
        }
        return any;
    }
    const PaintPixelRect rect = computeBrushPixelRect(mode, px, py);
    return paintFaceRect(blockPos, faceDir, rect, rgba);
}

bool PaintOverlaySystem::clearBlock(const glm::ivec3& blockPos) {
    bool any = false;
    for (u8 fd = 0U; fd < 6U; ++fd) {
        const PaintFaceKey key{blockPos.x, blockPos.y, blockPos.z, fd};
        if (faces_.erase(key) > 0U) {
            any = true;
        }
    }
    if (any) {
        ++version_;
    }
    return any;
}

u32 PaintOverlaySystem::samplePixel(const glm::ivec3& blockPos, u8 faceDir, i32 px, i32 py) const noexcept {
    if (faceDir >= 6U || px < 0 || px >= kPaintFaceRes || py < 0 || py >= kPaintFaceRes) {
        return 0U;
    }
    const auto it = faces_.find(PaintFaceKey{blockPos.x, blockPos.y, blockPos.z, faceDir});
    if (it == faces_.end()) {
        return 0U;
    }
    return it->second.rgba[static_cast<std::size_t>(py * kPaintFaceRes + px)];
}

i32 PaintOverlaySystem::nearestPaletteIndex(u32 rgba) noexcept {
    if ((rgba >> 24U) == 0U) {
        return 0; // Transparent Eraser
    }
    const i32 r = static_cast<i32>(rgba & 0xFFU);
    const i32 g = static_cast<i32>((rgba >> 8U) & 0xFFU);
    const i32 b = static_cast<i32>((rgba >> 16U) & 0xFFU);
    i32 bestIdx = 1;
    i32 bestDist = std::numeric_limits<i32>::max();
    for (std::size_t i = 1U; i < kPaintPalette.size(); ++i) {
        const i32 dr = r - static_cast<i32>(kPaintPalette[i].r);
        const i32 dg = g - static_cast<i32>(kPaintPalette[i].g);
        const i32 db = b - static_cast<i32>(kPaintPalette[i].b);
        const i32 d2 = dr * dr + dg * dg + db * db;
        if (d2 < bestDist) {
            bestDist = d2;
            bestIdx = static_cast<i32>(i);
        }
    }
    return bestIdx;
}

PaintOverlayMeshData PaintOverlaySystem::buildMesh(
    const std::function<BlockId(i32, i32, i32)>& getBlock) const {
    PaintOverlayMeshData out{};
    if (faces_.empty()) {
        return out;
    }
    out.vertices.reserve(faces_.size() * 16U);
    out.indices.reserve(faces_.size() * 24U);

    constexpr f32 kInvRes = 1.0f / static_cast<f32>(kPaintFaceRes);
    constexpr f32 kFaceOffset = 0.0015f;

    for (const auto& [key, canvas] : faces_) {
        if (canvas.opaqueCount == 0U || key.faceDir >= 6U) {
            continue;
        }
        const BlockId hostBlock = getBlock ? getBlock(key.x, key.y, key.z) : BlockId::Stone;
        if (!isSolidBlock(hostBlock)) {
            continue;
        }
        const glm::ivec3 nInt = normalFromFaceDir(key.faceDir);
        auto isFullOpaque = [](BlockId blk) noexcept -> bool {
            const BlockId bb = baseBlock(blk);
            return isFullBlock(blk) && isSolidBlock(blk) &&
                   bb != BlockId::OakLeaves && bb != BlockId::PineLeaves && bb != BlockId::AutumnLeaves &&
                   !isTilledFarmland(blk) && !isScaffold(blk);
        };
        if (getBlock && isFullOpaque(hostBlock) && !isHalfYShifted(hostBlock)) {
            const BlockId nb = getBlock(key.x + nInt.x, key.y + nInt.y, key.z + nInt.z);
            if (isFullOpaque(nb) && !isHalfYShifted(nb)) {
                continue; // Completely occluded between two full opaque blocks
            }
        }

        const BlockLocalBounds b = blockLocalBounds(hostBlock);
        const glm::vec3 blockOrigin{static_cast<f32>(key.x), static_cast<f32>(key.y), static_cast<f32>(key.z)};
        const glm::vec3 nrm{static_cast<f32>(nInt.x), static_cast<f32>(nInt.y), static_cast<f32>(nInt.z)};

        // 2D greedy rectangle merge across 16x16 pixel grid -> 1 quad for solid Face/Block fills!
        std::array<u8, static_cast<std::size_t>(kPaintFaceRes * kPaintFaceRes)> visited{};
        for (i32 y = 0; y < kPaintFaceRes; ++y) {
            for (i32 x = 0; x < kPaintFaceRes; ++x) {
                const std::size_t startIdx = static_cast<std::size_t>(y * kPaintFaceRes + x);
                if (visited[startIdx] != 0U) {
                    continue;
                }
                const u32 col = canvas.rgba[startIdx];
                if ((col >> 24U) == 0U) {
                    continue; // Transparent -> zero overlay geometry!
                }

                i32 w = 1;
                while (x + w < kPaintFaceRes) {
                    const std::size_t i2 = static_cast<std::size_t>(y * kPaintFaceRes + (x + w));
                    if (visited[i2] != 0U || canvas.rgba[i2] != col) {
                        break;
                    }
                    ++w;
                }

                i32 h = 1;
                while (y + h < kPaintFaceRes) {
                    bool rowMatch = true;
                    for (i32 dx = 0; dx < w; ++dx) {
                        const std::size_t i2 = static_cast<std::size_t>((y + h) * kPaintFaceRes + (x + dx));
                        if (visited[i2] != 0U || canvas.rgba[i2] != col) {
                            rowMatch = false;
                            break;
                        }
                    }
                    if (!rowMatch) {
                        break;
                    }
                    ++h;
                }

                for (i32 dy = 0; dy < h; ++dy) {
                    for (i32 dx = 0; dx < w; ++dx) {
                        visited[static_cast<std::size_t>((y + dy) * kPaintFaceRes + (x + dx))] = 1U;
                    }
                }

                const f32 u0 = static_cast<f32>(x) * kInvRes;
                const f32 u1 = static_cast<f32>(x + w) * kInvRes;
                const f32 v0 = static_cast<f32>(y) * kInvRes;
                const f32 v1 = static_cast<f32>(y + h) * kInvRes;

                const glm::vec3 p0 = blockOrigin + paintFaceLocalPos(b, key.faceDir, u0, v1, kFaceOffset);
                const glm::vec3 p1 = blockOrigin + paintFaceLocalPos(b, key.faceDir, u1, v1, kFaceOffset);
                const glm::vec3 p2 = blockOrigin + paintFaceLocalPos(b, key.faceDir, u1, v0, kFaceOffset);
                const glm::vec3 p3 = blockOrigin + paintFaceLocalPos(b, key.faceDir, u0, v0, kFaceOffset);

                const glm::vec4 c{
                    static_cast<f32>(col & 0xFFU) / 255.0f,
                    static_cast<f32>((col >> 8U) & 0xFFU) / 255.0f,
                    static_cast<f32>((col >> 16U) & 0xFFU) / 255.0f,
                    static_cast<f32>((col >> 24U) & 0xFFU) / 255.0f,
                };

                const u32 bv = static_cast<u32>(out.vertices.size());
                out.vertices.push_back(PaintOverlayVertex{p0, nrm, c});
                out.vertices.push_back(PaintOverlayVertex{p1, nrm, c});
                out.vertices.push_back(PaintOverlayVertex{p2, nrm, c});
                out.vertices.push_back(PaintOverlayVertex{p3, nrm, c});
                out.indices.push_back(bv + 0U);
                out.indices.push_back(bv + 1U);
                out.indices.push_back(bv + 2U);
                out.indices.push_back(bv + 0U);
                out.indices.push_back(bv + 2U);
                out.indices.push_back(bv + 3U);
            }
        }
    }
    return out;
}

std::vector<SavedPaintFace> PaintOverlaySystem::exportSavedFaces() const {
    std::vector<SavedPaintFace> out;
    out.reserve(faces_.size());
    for (const auto& [key, canvas] : faces_) {
        if (canvas.opaqueCount == 0U) {
            continue;
        }
        out.push_back(SavedPaintFace{key.x, key.y, key.z, key.faceDir, canvas.rgba});
    }
    return out;
}

void PaintOverlaySystem::importSavedFaces(const std::vector<SavedPaintFace>& faces) {
    faces_.clear();
    faces_.reserve(faces.size());
    for (const SavedPaintFace& sf : faces) {
        if (sf.faceDir >= 6U) {
            continue;
        }
        PaintFaceCanvas canvas{};
        canvas.rgba = sf.rgba;
        u16 cnt = 0U;
        for (const u32 c : canvas.rgba) {
            if ((c >> 24U) != 0U) {
                ++cnt;
            }
        }
        if (cnt == 0U) {
            continue;
        }
        canvas.opaqueCount = cnt;
        faces_.emplace(PaintFaceKey{sf.x, sf.y, sf.z, sf.faceDir}, canvas);
    }
    ++version_;
}

} // namespace voxel
