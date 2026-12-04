#pragma once
// Loader-thread-only attack preload. Audio thread only reads the immutable result.
#include "opensampl/wav_stream_reader.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace opensampl_stream {
struct WavAttackCache {
    static constexpr size_t kAttackFrames = 8192;
    std::vector<float> stereo;
    uint64_t sourceFrames = 0;
    bool valid() const noexcept { return sourceFrames != 0 && stereo.size() >= 2; }
    size_t cachedFrames() const noexcept { return stereo.size() / 2; }
    // RT safe: returns false on a cache miss, never performs I/O or allocation.
    bool frame(uint64_t index, float& left, float& right) const noexcept {
        if (index >= cachedFrames()) return false;
        left = stereo[size_t(index) * 2];
        right = stereo[size_t(index) * 2 + 1];
        return true;
    }
};
inline bool preloadWavAttack(const WavDescriptor& descriptor, WavAttackCache& result) {
    if (!descriptor.valid()) return false;
    WavAttackCache next;
    next.sourceFrames = descriptor.frames();
    const size_t count = size_t(std::min<uint64_t>(next.sourceFrames, WavAttackCache::kAttackFrames));
    if (!readFrames(descriptor, 0, count, next.stereo)) return false;
    result = std::move(next);
    return true;
}
} // namespace opensampl_stream
