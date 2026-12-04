// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace opensampl_rolling {

// The audio thread owns the write cursor. A service-thread snapshot can copy
// from this ring without pinning or stalling it, using the extra frames as
// headroom and checking that the writer never reached the requested region.
class StereoHistory {
public:
    StereoHistory(size_t frames, size_t headroom)
        : samples(frames + headroom), retainedFrames(frames) {}

    void push(const int32_t* pcm, size_t frames) noexcept {
        for (size_t i = 0; i < frames; ++i) {
            const uint32_t left = uint32_t(pcm[i * 2]) >> 16;
            const uint32_t right = uint32_t(pcm[i * 2 + 1]) >> 16;
            samples[writeIndex].store(left | (right << 16), std::memory_order_relaxed);
            if (++writeIndex == samples.size()) writeIndex = 0;
        }
        written += frames;
        end.store(written, std::memory_order_release);
    }

    uint64_t latest() const noexcept { return end.load(std::memory_order_acquire); }

    bool copy(uint64_t through, std::vector<uint32_t>& destination) const {
        const uint64_t begin = through - std::min<uint64_t>(through, retainedFrames);
        if (through == begin || latest() - begin >= samples.size()) return false;
        destination.resize(size_t(through - begin));
        size_t index = size_t(begin % samples.size());
        for (auto& frame : destination) {
            frame = samples[index].load(std::memory_order_relaxed);
            if (++index == samples.size()) index = 0;
        }
        // Leave one callback of margin for writes that precede publishing end.
        return latest() - begin < samples.size() - writerMargin;
    }

    static constexpr size_t writerMargin = 128;
private:
    static_assert(std::atomic<uint32_t>::is_always_lock_free);
    std::vector<std::atomic<uint32_t>> samples;
    size_t retainedFrames;
    size_t writeIndex = 0;
    uint64_t written = 0;
    std::atomic<uint64_t> end {0};
};

} // namespace opensampl_rolling
