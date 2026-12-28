#pragma once

#include "core/Types.hpp"

#include <array>

namespace voxel {

/// Contiguous 16x16x16 Pure 3D Cubic Chunk (4 KiB, pure CPU).
class Chunk {
public:
    Chunk() noexcept = default;

    [[nodiscard]] static constexpr bool inBounds(i32 x, i32 y, i32 z) noexcept {
        return x >= 0 && x < kChunkSize &&
               y >= 0 && y < kChunkSize &&
               z >= 0 && z < kChunkSize;
    }

    [[nodiscard]] static constexpr std::size_t indexOf(i32 x, i32 y, i32 z) noexcept {
        return static_cast<std::size_t>(
            x + z * kChunkSize + y * kChunkArea);
    }

    [[nodiscard]] BlockId get(i32 x, i32 y, i32 z) const noexcept {
        if (!inBounds(x, y, z)) {
            return BlockId::Air;
        }
        return blocks_[indexOf(x, y, z)];
    }

    void set(i32 x, i32 y, i32 z, BlockId id) noexcept {
        if (inBounds(x, y, z)) {
            blocks_[indexOf(x, y, z)] = id;
        }
    }

    void fill(BlockId id) noexcept {
        blocks_.fill(id);
    }

    [[nodiscard]] bool isAllAir() const noexcept { return solidCount_ == 0; }
    [[nodiscard]] i32 solidCount() const noexcept { return solidCount_; }
    void recomputeSolidCount() noexcept {
        i32 count = 0;
        for (const BlockId b : blocks_) {
            if (b != BlockId::Air) {
                ++count;
            }
        }
        solidCount_ = count;
    }

private:
    std::array<BlockId, static_cast<std::size_t>(kChunkVolume)> blocks_{};
    i32 solidCount_ = 0;
};

} // namespace voxel
