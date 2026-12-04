// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
// Bounded, single-producer audio-thread / single-consumer service-thread capture.
// Caller must stop capture and observe the audio callback before releasing storage.
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <vector>
namespace opensampl_preview {
class Capture {
public:
    explicit Capture(size_t capacityFrames=48000*2) : samples(capacityFrames*2) {}
    void start() noexcept { read.store(0); write.store(0); overflow.store(false); enabled.store(true, std::memory_order_release); }
    void stop() noexcept { enabled.store(false, std::memory_order_release); }
    bool isEnabled() const noexcept { return enabled.load(std::memory_order_acquire); }
    bool didOverflow() const noexcept { return overflow.load(std::memory_order_acquire); }
    // Called only from the audio callback; signed 32-bit interleaved stereo master.
    void push(const int32_t* source, size_t frames) noexcept {
        if (!isEnabled() || !source) return;
        const size_t w=write.load(std::memory_order_relaxed);
        const size_t r=read.load(std::memory_order_acquire);
        const size_t cap=samples.size()/2;
        if (frames>cap-(w-r)) { overflow.store(true,std::memory_order_release); enabled.store(false,std::memory_order_release); return; }
        for(size_t i=0;i<frames*2;++i) samples[((w*2+i)%samples.size())]=source[i];
        write.store(w+frames,std::memory_order_release);
    }
    // Called only from service thread. Returns frames read.
    size_t pop(int32_t* dest,size_t maxFrames) noexcept {
        if(!dest) return 0;
        const size_t r=read.load(std::memory_order_relaxed);
        const size_t w=write.load(std::memory_order_acquire);
        const size_t n=std::min(maxFrames,w-r);
        for(size_t i=0;i<n*2;++i) dest[i]=samples[((r*2+i)%samples.size())];
        read.store(r+n,std::memory_order_release);
        return n;
    }
private:
    std::vector<int32_t> samples;
    std::atomic<size_t> read{0},write{0};
    std::atomic<bool> enabled{false},overflow{false};
};
}
