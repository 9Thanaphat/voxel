#pragma once

#include "core/Types.hpp"

#include <deque>
#include <functional>
#include <utility>

namespace voxel::vk {

/// Frame-indexed deferred resource destruction queue (pure CPU, backend-agnostic).
/// Guarantees GPU resources are destroyed only after all in-flight command buffers
/// referencing them have finished executing on the GPU.
class DeferredDeletionQueue {
public:
    explicit DeferredDeletionQueue(u32 framesInFlight = 2U) noexcept
        : framesInFlight_(framesInFlight > 0U ? framesInFlight : 1U) {}

    ~DeferredDeletionQueue() noexcept { flushAll(); }

    DeferredDeletionQueue(const DeferredDeletionQueue&) = delete;
    DeferredDeletionQueue& operator=(const DeferredDeletionQueue&) = delete;

    DeferredDeletionQueue(DeferredDeletionQueue&& other) noexcept
        : framesInFlight_(other.framesInFlight_),
          entries_(std::move(other.entries_)) {}

    DeferredDeletionQueue& operator=(DeferredDeletionQueue&& other) noexcept {
        if (this != &other) {
            flushAll();
            framesInFlight_ = other.framesInFlight_;
            entries_ = std::move(other.entries_);
        }
        return *this;
    }

    /// Schedules `fn` to run once `currentFrame + framesInFlight` has completed.
    void enqueue(u64 currentFrame, std::function<void()> fn) {
        if (!fn) {
            return;
        }
        entries_.push_back(Entry{currentFrame + static_cast<u64>(framesInFlight_), std::move(fn)});
    }

    /// Runs and removes all queued callbacks whose retireFrame <= completedFrame.
    /// Entries with the same retireFrame execute in LIFO order so dependent views/layouts
    /// enqueued after parent objects are released cleanly.
    std::size_t flushCompleted(u64 completedFrame) noexcept {
        std::size_t executed = 0U;
        std::deque<Entry> remaining;
        std::deque<Entry> ready;

        for (auto& entry : entries_) {
            if (entry.retireFrame <= completedFrame) {
                ready.push_back(std::move(entry));
            } else {
                remaining.push_back(std::move(entry));
            }
        }

        entries_ = std::move(remaining);

        for (auto it = ready.rbegin(); it != ready.rend(); ++it) {
            if (it->fn) {
                it->fn();
                ++executed;
            }
        }
        return executed;
    }

    /// Immediately runs all queued callbacks in reverse (LIFO) order.
    /// Call only after `vkDeviceWaitIdle`.
    std::size_t flushAll() noexcept {
        std::size_t executed = 0U;
        auto local = std::move(entries_);
        entries_.clear();
        for (auto it = local.rbegin(); it != local.rend(); ++it) {
            if (it->fn) {
                it->fn();
                ++executed;
            }
        }
        return executed;
    }

    [[nodiscard]] std::size_t pendingCount() const noexcept { return entries_.size(); }
    [[nodiscard]] u32 framesInFlight() const noexcept { return framesInFlight_; }

private:
    struct Entry {
        u64 retireFrame = 0U;
        std::function<void()> fn;
    };

    u32 framesInFlight_ = 2U;
    std::deque<Entry> entries_;
};

} // namespace voxel::vk
