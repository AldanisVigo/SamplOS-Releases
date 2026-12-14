// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
// Bounded, single-producer audio-thread / single-consumer service-thread capture.
// Caller must stop capture and observe the audio callback before releasing storage.
#include "dsp/stereo_frame_queue.h"
#include <cstdint>
namespace opensampl_preview {
class Capture {
public:
    explicit Capture(size_t capacityFrames = 48000 * 2) : samples(capacityFrames) {}
    void start() noexcept {
        samples.reset();
        overflow.store(false, std::memory_order_relaxed);
        enabled.store(true, std::memory_order_release);
    }
    void stop() noexcept { enabled.store(false, std::memory_order_release); }
    bool isEnabled() const noexcept { return enabled.load(std::memory_order_acquire); }
    bool didOverflow() const noexcept { return overflow.load(std::memory_order_acquire); }
    // Called only from the audio callback; signed 32-bit interleaved stereo master.
    void push(const int32_t* source, size_t frames) noexcept {
        if (!isEnabled() || !source) return;
        if (!samples.push(source, frames)) {
            overflow.store(true, std::memory_order_release);
            stop();
        }
    }
    // Called only from service thread. Returns frames read.
    size_t pop(int32_t* destination, size_t maxFrames) noexcept {
        return destination ? samples.pop(destination, maxFrames) : 0;
    }
private:
    dsp::StereoFrameQueue<int32_t> samples;
    std::atomic<bool> enabled {false}, overflow {false};
};
}
