#pragma once
// Real-time-safe interpolation bridge for a preloaded attack and one of 32
// independently scheduled WAV lanes. The loader owns the immutable attack cache
// and the scheduler; the audio thread owns this cursor and its buffer leases.
#include "opensampl/wav_attack_cache.h"
#include "opensampl/wav_multi_voice_scheduler.h"
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace opensampl_stream {
class WavMultiVoiceCursor {
public:
    WavMultiVoiceCursor(const WavAttackCache& attack, WavMultiVoiceScheduler& scheduler,
                        size_t lane) noexcept : attack_(attack), scheduler_(scheduler), lane_(lane) {}
    WavMultiVoiceCursor(const WavMultiVoiceCursor&) = delete;
    WavMultiVoiceCursor& operator=(const WavMultiVoiceCursor&) = delete;
    ~WavMultiVoiceCursor() { endBlock(); }

    void endBlock() noexcept { if (lease_.slot >= 0) scheduler_.release(lease_); lease_ = {}; }
    void request(uint64_t frame) noexcept { scheduler_.request(lane_, frame); }
    bool frame(uint64_t index, float& left, float& right) noexcept {
        if (index >= attack_.sourceFrames) return false;
        if (attack_.frame(index, left, right)) return true;
        if (lease_.slot < 0 || index < lease_.start || index - lease_.start >= lease_.frames) {
            endBlock();
            lease_ = scheduler_.acquire(lane_, index);
            if (lease_.slot < 0) {
                scheduler_.request(lane_, index);
                return false;
            }
        }
        const size_t offset = size_t(index - lease_.start) * 2;
        left = lease_.stereo[offset]; right = lease_.stereo[offset + 1];
        // Ask the worker to refill before the next block boundary.
        if (index + 1024 >= lease_.start + lease_.frames && index + 1 < attack_.sourceFrames)
            scheduler_.request(lane_, index + 1);
        return true;
    }
    // Match the RAM renderer's linear interpolation, including boundary crossing.
    // Missing frames return false rather than silently treating them as zero.
    bool interpolate(double position, uint64_t endExclusive, float& left, float& right) noexcept {
        if (!std::isfinite(position) || position < 0 || endExclusive == 0 ||
            position >= double(endExclusive) || endExclusive > attack_.sourceFrames) return false;
        const auto index = uint64_t(position);
        const auto next = index + 1 < endExclusive ? index + 1 : index;
        float l0, r0, l1, r1;
        if (!frame(index, l0, r0) || !frame(next, l1, r1)) return false;
        const float fraction = float(position - double(index));
        left = l0 + (l1 - l0) * fraction;
        right = r0 + (r1 - r0) * fraction;
        return true;
    }
private:
    const WavAttackCache& attack_;
    WavMultiVoiceScheduler& scheduler_;
    size_t lane_;
    WavMultiVoiceScheduler::View lease_{};
};
} // namespace opensampl_stream
