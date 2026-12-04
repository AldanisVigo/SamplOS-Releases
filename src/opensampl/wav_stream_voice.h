#pragma once
// RT-safe bridge between immutable WAV attack data and a background read-ahead worker.
// Ownership: loader thread constructs the attack cache and starts the worker;
// audio thread owns StreamVoiceCursor and calls sample() and endBlock().
#include "opensampl/wav_attack_cache.h"
#include "opensampl/wav_read_ahead_worker.h"
#include <algorithm>
#include <atomic>
#include <cstdint>

namespace opensampl_stream {
class StreamVoiceCursor {
public:
    StreamVoiceCursor(const WavAttackCache& attack, WavReadAheadWorker& worker) noexcept
        : attack_(attack), worker_(worker) {}
    ~StreamVoiceCursor() { endBlock(); }
    StreamVoiceCursor(const StreamVoiceCursor&) = delete;
    StreamVoiceCursor& operator=(const StreamVoiceCursor&) = delete;
    // Call at buffer boundaries; never holds a disk-backed lease across buffers.
    void endBlock() noexcept {
        if (lease_.slot >= 0) worker_.release(lease_);
        lease_ = {};
    }
    // A miss returns silence and schedules read-ahead; never waits for storage.
    // The caller must interpolate using adjacent samples as usual.
    bool sample(uint64_t frame, float& l, float& r) noexcept {
        if (attack_.frame(frame, l, r)) return true;
        if (lease_.slot >= 0 && frame >= lease_.start && frame - lease_.start < lease_.frames) {
            const size_t offset = size_t(frame - lease_.start) * 2;
            l = lease_.stereo[offset]; r = lease_.stereo[offset + 1];
            return true;
        }
        endBlock();
        lease_ = worker_.acquire(frame);
        if (lease_.slot >= 0) {
            if (frame + 1 < attack_.sourceFrames)
                worker_.request(frame + std::min<uint64_t>(WavReadAheadWorker::kFramesPerBlock, attack_.sourceFrames - frame - 1));
            l = lease_.stereo[0]; r = lease_.stereo[1];
            return true;
        }
        worker_.request(frame);
        l = r = 0.0f;
        misses_.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    uint64_t misses() const noexcept { return misses_.load(std::memory_order_relaxed); }
private:
    const WavAttackCache& attack_;
    WavReadAheadWorker& worker_;
    WavReadAheadWorker::BlockView lease_{};
    std::atomic<uint64_t> misses_{0};
};
} // namespace opensampl_stream
