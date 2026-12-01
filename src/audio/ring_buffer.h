#pragma once
// Single-producer / single-consumer lock-free ring buffer.
// Allocated once at construction; push/pop never allocate, so the audio thread stays real-time safe.

#include <atomic>
#include <cstddef>
#include <memory>
#include <algorithm>

namespace th::audio {

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4324)  // padding is intended: keeps the indices on separate cache lines
#endif

template <typename T>
class RingBuffer {
public:
    // Capacity is rounded up to a power of two.
    explicit RingBuffer(std::size_t min_capacity) {
        std::size_t cap = 1;
        while (cap < min_capacity) cap <<= 1;
        capacity_ = cap;
        mask_ = cap - 1;
        data_ = std::make_unique<T[]>(cap);
    }

    RingBuffer(const RingBuffer&) = delete;
    RingBuffer& operator=(const RingBuffer&) = delete;

    std::size_t capacity() const noexcept { return capacity_; }

    std::size_t size() const noexcept {
        return write_.load(std::memory_order_acquire) - read_.load(std::memory_order_acquire);
    }

    // Producer only. Returns the number of items written (less than n if the buffer is full;
    // dropped items are counted in dropped()).
    std::size_t push(const T* src, std::size_t n) noexcept {
        const std::size_t w = write_.load(std::memory_order_relaxed);
        const std::size_t r = read_.load(std::memory_order_acquire);
        const std::size_t free_space = capacity_ - (w - r);
        const std::size_t count = std::min(n, free_space);
        const std::size_t start = w & mask_;
        const std::size_t first = std::min(count, capacity_ - start);
        std::copy_n(src, first, data_.get() + start);
        std::copy_n(src + first, count - first, data_.get());
        write_.store(w + count, std::memory_order_release);
        if (count < n) dropped_.fetch_add(n - count, std::memory_order_relaxed);
        return count;
    }

    // Consumer only. Returns the number of items read.
    std::size_t pop(T* dst, std::size_t n) noexcept {
        const std::size_t r = read_.load(std::memory_order_relaxed);
        const std::size_t w = write_.load(std::memory_order_acquire);
        const std::size_t count = std::min(n, w - r);
        const std::size_t start = r & mask_;
        const std::size_t first = std::min(count, capacity_ - start);
        std::copy_n(data_.get() + start, first, dst);
        std::copy_n(data_.get(), count - first, dst + first);
        read_.store(r + count, std::memory_order_release);
        return count;
    }

    std::size_t dropped() const noexcept { return dropped_.load(std::memory_order_relaxed); }

private:
    std::unique_ptr<T[]> data_;
    std::size_t capacity_ = 0;
    std::size_t mask_ = 0;
    alignas(64) std::atomic<std::size_t> write_{0};
    alignas(64) std::atomic<std::size_t> read_{0};
    alignas(64) std::atomic<std::size_t> dropped_{0};
};

#ifdef _MSC_VER
#pragma warning(pop)
#endif

}  // namespace th::audio
