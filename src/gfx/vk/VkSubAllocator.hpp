#pragma once

#include "core/Types.hpp"

#include <algorithm>
#include <optional>
#include <vector>

namespace voxel::vk {

/// Contiguous allocation slice inside a GPU Mega-Buffer (element-indexed or byte-indexed).
struct SubAllocation {
    u64 offset = 0U;
    u64 count = 0U;

    [[nodiscard]] constexpr bool valid() const noexcept { return count > 0U; }
};

/// Pure-CPU coalescing free-list sub-allocator for GPU Mega-Buffers (vertex/index pools).
/// Adjacent freed blocks merge automatically in O(freeListSize) to prevent fragmentation.
class VkSubAllocator {
public:
    explicit VkSubAllocator(u64 totalCapacity = 0U) { reset(totalCapacity); }

    void reset(u64 totalCapacity) {
        totalCapacity_ = totalCapacity;
        usedCount_ = 0U;
        freeBlocks_.clear();
        if (totalCapacity > 0U) {
            freeBlocks_.push_back(SubAllocation{0U, totalCapacity});
        }
    }

    /// Allocates a contiguous slice of `count` elements (with optional power-of-two `alignment`).
    [[nodiscard]] std::optional<SubAllocation> allocate(u64 count, u64 alignment = 1U) {
        if (count == 0U) {
            return SubAllocation{0U, 0U};
        }
        const u64 align = std::max<u64>(alignment, 1U);

        // Best-fit search across free blocks to keep large contiguous runs intact.
        std::size_t bestIdx = freeBlocks_.size();
        u64 bestRemainder = UINT64_MAX;
        u64 bestAlignedOffset = 0U;

        for (std::size_t i = 0U; i < freeBlocks_.size(); ++i) {
            const auto& blk = freeBlocks_[i];
            const u64 aligned = (blk.offset + align - 1U) & ~(align - 1U);
            const u64 pad = aligned - blk.offset;
            if (pad <= blk.count && (blk.count - pad) >= count) {
                const u64 rem = blk.count - pad - count;
                if (rem < bestRemainder) {
                    bestRemainder = rem;
                    bestIdx = i;
                    bestAlignedOffset = aligned;
                    if (rem == 0U) {
                        break;
                    }
                }
            }
        }

        if (bestIdx == freeBlocks_.size()) {
            return std::nullopt;
        }

        const SubAllocation orig = freeBlocks_[bestIdx];
        const u64 pad = bestAlignedOffset - orig.offset;
        const u64 tailOffset = bestAlignedOffset + count;
        const u64 tailCount = (orig.offset + orig.count) - tailOffset;

        freeBlocks_.erase(freeBlocks_.begin() + static_cast<std::ptrdiff_t>(bestIdx));
        if (pad > 0U) {
            freeBlocks_.insert(
                freeBlocks_.begin() + static_cast<std::ptrdiff_t>(bestIdx),
                SubAllocation{orig.offset, pad});
            ++bestIdx;
        }
        if (tailCount > 0U) {
            freeBlocks_.insert(
                freeBlocks_.begin() + static_cast<std::ptrdiff_t>(bestIdx),
                SubAllocation{tailOffset, tailCount});
        }

        usedCount_ += count;
        return SubAllocation{bestAlignedOffset, count};
    }

    /// Frees a previously allocated slice and coalesces with adjacent free neighbors.
    void free(const SubAllocation& alloc) {
        if (alloc.count == 0U) {
            return;
        }
        usedCount_ = (usedCount_ >= alloc.count) ? (usedCount_ - alloc.count) : 0U;

        auto it = std::lower_bound(
            freeBlocks_.begin(),
            freeBlocks_.end(),
            alloc.offset,
            [](const SubAllocation& blk, u64 off) { return blk.offset < off; });

        it = freeBlocks_.insert(it, alloc);

        // Coalesce with next block if contiguous.
        if (it + 1 != freeBlocks_.end() && (it->offset + it->count) == (it + 1)->offset) {
            it->count += (it + 1)->count;
            freeBlocks_.erase(it + 1);
        }
        // Coalesce with previous block if contiguous.
        if (it != freeBlocks_.begin()) {
            auto prev = it - 1;
            if ((prev->offset + prev->count) == it->offset) {
                prev->count += it->count;
                freeBlocks_.erase(it);
            }
        }
    }

    [[nodiscard]] u64 capacity() const noexcept { return totalCapacity_; }
    [[nodiscard]] u64 used() const noexcept { return usedCount_; }
    [[nodiscard]] u64 freeTotal() const noexcept { return totalCapacity_ - usedCount_; }
    [[nodiscard]] std::size_t freeBlockCount() const noexcept { return freeBlocks_.size(); }

private:
    u64 totalCapacity_ = 0U;
    u64 usedCount_ = 0U;
    std::vector<SubAllocation> freeBlocks_;
};

} // namespace voxel::vk
