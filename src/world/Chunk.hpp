#pragma once

#include "core/Types.hpp"

#include <algorithm>
#include <array>
#include <memory>

namespace voxel {

/// Contiguous 16x16x16 Pure 3D Cubic Chunk (8 KiB base + lazy 4 KiB snow-pad overlay, pure CPU).
class Chunk {
public:
    static constexpr u8 kMaxSnowLevel = 10U; // 0 = 0%, 1 = 10%, 2 = 20%, ..., 10 = 100% (1.0 block)

    Chunk() noexcept = default;
    ~Chunk() noexcept = default;

    Chunk(const Chunk& other)
        : blocks_(other.blocks_),
          solidCount_(other.solidCount_),
          snowPadCount_(other.snowPadCount_) {
        if (other.snowPads_) {
            snowPads_ = std::make_unique<std::array<u8, static_cast<std::size_t>(kChunkVolume)>>(*other.snowPads_);
        }
    }

    Chunk& operator=(const Chunk& other) {
        if (this != &other) {
            blocks_ = other.blocks_;
            solidCount_ = other.solidCount_;
            snowPadCount_ = other.snowPadCount_;
            if (other.snowPads_) {
                snowPads_ = std::make_unique<std::array<u8, static_cast<std::size_t>(kChunkVolume)>>(*other.snowPads_);
            } else {
                snowPads_.reset();
            }
        }
        return *this;
    }

    Chunk(Chunk&&) noexcept = default;
    Chunk& operator=(Chunk&&) noexcept = default;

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
            if (id == BlockId::Air && snowPads_) {
                const std::size_t idx = indexOf(x, y, z);
                if ((*snowPads_)[idx] != 0U) {
                    (*snowPads_)[idx] = 0U;
                    if (snowPadCount_ > 0) --snowPadCount_;
                    if (snowPadCount_ == 0) snowPads_.reset();
                }
            }
        }
    }

    [[nodiscard]] u8 getSnowLevel(i32 x, i32 y, i32 z) const noexcept {
        if (!snowPads_ || !inBounds(x, y, z)) {
            return 0U;
        }
        return (*snowPads_)[indexOf(x, y, z)];
    }

    /// Sets snow pad depth level [0..10] (= 0%..100% of 1 block) on the block at (x, y, z).
    /// Lazily allocates storage on first non-zero pad and frees it automatically when count drops to 0.
    bool setSnowLevel(i32 x, i32 y, i32 z, u8 level) {
        if (!inBounds(x, y, z)) {
            return false;
        }
        const u8 clamped = std::min<u8>(level, kMaxSnowLevel);
        const std::size_t idx = indexOf(x, y, z);
        if (!snowPads_) {
            if (clamped == 0U) {
                return false;
            }
            snowPads_ = std::make_unique<std::array<u8, static_cast<std::size_t>(kChunkVolume)>>();
            snowPads_->fill(0U);
            (*snowPads_)[idx] = clamped;
            snowPadCount_ = 1;
            return true;
        }
        const u8 prev = (*snowPads_)[idx];
        if (prev == clamped) {
            return false;
        }
        (*snowPads_)[idx] = clamped;
        if (prev == 0U && clamped > 0U) {
            ++snowPadCount_;
        } else if (prev > 0U && clamped == 0U) {
            if (snowPadCount_ > 0) --snowPadCount_;
            if (snowPadCount_ == 0) {
                snowPads_.reset();
            }
        }
        return true;
    }

    [[nodiscard]] bool hasAnySnowPads() const noexcept { return snowPadCount_ > 0 && snowPads_ != nullptr; }
    [[nodiscard]] i32 snowPadCount() const noexcept { return snowPadCount_; }

    void fill(BlockId id) noexcept {
        blocks_.fill(id);
        if (id == BlockId::Air) {
            snowPads_.reset();
            snowPadCount_ = 0;
        }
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
    std::unique_ptr<std::array<u8, static_cast<std::size_t>(kChunkVolume)>> snowPads_;
    i32 solidCount_ = 0;
    i32 snowPadCount_ = 0;
};

} // namespace voxel
