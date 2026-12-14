// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <vector>

namespace dsp {

// One producer and one consumer. Reset only when both have stopped.
template<class Sample>
class StereoFrameQueue {
public:
    explicit StereoFrameQueue(size_t frames) : capacity(frames), samples(frames * 2) {}

    void reset() noexcept {
        read.store(0, std::memory_order_relaxed);
        write.store(0, std::memory_order_relaxed);
    }

    bool push(const Sample* source, size_t frames) noexcept {
        if (!frames) return true;
        const auto start = write.load(std::memory_order_relaxed);
        if (frames > capacity - (start - read.load(std::memory_order_acquire))) return false;
        const size_t offset = start % capacity;
        const size_t first = std::min(frames, capacity - offset);
        std::copy_n(source, first * 2, samples.data() + offset * 2);
        if (first < frames)
            std::copy_n(source + first * 2, (frames - first) * 2, samples.data());
        write.store(start + frames, std::memory_order_release);
        return true;
    }

    size_t pop(Sample* destination, size_t maxFrames) noexcept {
        const auto start = read.load(std::memory_order_relaxed);
        const size_t frames = std::min(maxFrames, write.load(std::memory_order_acquire) - start);
        if (!frames) return 0;
        const size_t offset = start % capacity;
        const size_t first = std::min(frames, capacity - offset);
        std::copy_n(samples.data() + offset * 2, first * 2, destination);
        if (first < frames)
            std::copy_n(samples.data(), (frames - first) * 2, destination + first * 2);
        read.store(start + frames, std::memory_order_release);
        return frames;
    }

private:
    static_assert(std::atomic<size_t>::is_always_lock_free);
    const size_t capacity;
    std::vector<Sample> samples;
    std::atomic<size_t> read {0}, write {0};
};

} // namespace dsp
