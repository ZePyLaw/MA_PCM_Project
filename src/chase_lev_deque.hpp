#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>

// Bounded single-owner Chase-Lev work-stealing deque.
// The owner alone calls push_bottom()/pop_bottom(). Any other thread
// may call steal_top(). Elements are stable indices into WorkPool.
//
// The ring is allocated before workers start, and never resized.
// Each slot is atomic to avoid a data race on stale, failed steals
// after ring reuse. A failed push does not publish the item: the
// scheduler must put it into a separate fallback queue.
class alignas(64) ChaseLevDeque {
public:
    static constexpr std::uint32_t EMPTY = UINT32_MAX;

    explicit ChaseLevDeque(std::size_t capacity = 8192)
        : capacity_(capacity), mask_(capacity - 1),
          slots_(new std::atomic<std::uint32_t>[capacity]) {
        if (capacity < 2 || (capacity & (capacity - 1)) != 0)
            throw std::invalid_argument("ChaseLevDeque capacity must be a power of two");
        reset();
    }

    ChaseLevDeque(const ChaseLevDeque&) = delete;
    ChaseLevDeque& operator=(const ChaseLevDeque&) = delete;

    // Call only after all workers have stopped.
    void reset() noexcept {
        top_.store(0, std::memory_order_relaxed);
        bottom_.store(0, std::memory_order_relaxed);
    }

    // The owner publishes a frame at the bottom. False means full.
    bool push_bottom(std::uint32_t item) noexcept {
        const std::int64_t b = bottom_.load(std::memory_order_relaxed);
        const std::int64_t t = top_.load(std::memory_order_acquire);
        if (b - t >= static_cast<std::int64_t>(capacity_))
            return false;
        slots_[static_cast<std::size_t>(b) & mask_].store(item, std::memory_order_relaxed);
        bottom_.store(b + 1, std::memory_order_release);
        return true;
    }

    // Only the owner calls this. On the final element, it races
    // with thieves using CAS on top_, so exactly one thread wins.
    std::uint32_t pop_bottom() noexcept {
        const std::int64_t b = bottom_.load(std::memory_order_relaxed) - 1;
        bottom_.store(b, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_seq_cst);
        const std::int64_t t = top_.load(std::memory_order_relaxed);
        if (t <= b) {
            std::uint32_t item = slots_[static_cast<std::size_t>(b) & mask_].load(std::memory_order_relaxed);
            if (t == b) {
                std::int64_t expected = t;
                if (!top_.compare_exchange_strong(expected, t + 1,
                         std::memory_order_seq_cst, std::memory_order_relaxed))
                    item = EMPTY;
                bottom_.store(b + 1, std::memory_order_relaxed);
            }
            return item;
        }
        bottom_.store(b + 1, std::memory_order_relaxed);
        return EMPTY;
    }

    // Called by thieves. A failed CAS means someone else won.
    std::uint32_t steal_top() noexcept {
        const std::int64_t t = top_.load(std::memory_order_acquire);
        std::atomic_thread_fence(std::memory_order_seq_cst);
        const std::int64_t b = bottom_.load(std::memory_order_acquire);
        if (t >= b)
            return EMPTY;
        const std::uint32_t item = slots_[static_cast<std::size_t>(t) & mask_].load(std::memory_order_relaxed);
        std::int64_t expected = t;
        if (top_.compare_exchange_strong(expected, t + 1,
                std::memory_order_seq_cst, std::memory_order_relaxed))
            return item;
        return EMPTY;
    }

private:
    const std::size_t capacity_;
    const std::size_t mask_;
    std::unique_ptr<std::atomic<std::uint32_t>[]> slots_;
    alignas(64) std::atomic<std::int64_t> top_{0};
    alignas(64) std::atomic<std::int64_t> bottom_{0};
};
