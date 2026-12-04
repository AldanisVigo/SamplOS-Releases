#pragma once
// Nonblocking read-ahead primitive. One producer worker and one realtime consumer.
// Slots are leased explicitly: the worker never overwrites a slot held by audio.
#include "opensampl/wav_stream_reader.h"
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <thread>
#include <vector>

namespace opensampl_stream {
class WavReadAheadWorker {
public:
    static constexpr size_t kFramesPerBlock = 4096;
    static constexpr size_t kSlots = 3;
    struct BlockView { const float* stereo = nullptr; size_t frames = 0; uint64_t start = 0; int slot = -1; };
    explicit WavReadAheadWorker(WavDescriptor source) : source_(std::move(source)) {}
    ~WavReadAheadWorker() { stop(); }
    WavReadAheadWorker(const WavReadAheadWorker&) = delete;
    WavReadAheadWorker& operator=(const WavReadAheadWorker&) = delete;
    bool start() {
        if (!source_.valid() || thread_.joinable()) return false;
        stopping_.store(false, std::memory_order_release);
        thread_ = std::thread([this] { run(); });
        return true;
    }
    void stop() {
        stopping_.store(true, std::memory_order_release);
        if (thread_.joinable()) thread_.join();
    }
    // RT safe: no allocations, locks, syscalls or waiting. Latest request wins.
    void request(uint64_t frame) noexcept {
        requested_.store(frame, std::memory_order_relaxed);
        sequence_.fetch_add(1, std::memory_order_release);
    }
    // RT safe. The returned pointer remains valid until release() is called.
    BlockView acquire(uint64_t frame) noexcept {
        for (size_t i = 0; i < kSlots; ++i) {
            int expected = Ready;
            if (!slots_[i].state.compare_exchange_strong(expected, Reading, std::memory_order_acq_rel)) continue;
            if (frame >= slots_[i].start && frame - slots_[i].start < slots_[i].frames)
                return {slots_[i].data.data() + (frame - slots_[i].start) * 2,
                        slots_[i].frames - size_t(frame - slots_[i].start), frame, int(i)};
            slots_[i].state.store(Ready, std::memory_order_release);
        }
        underruns_.fetch_add(1, std::memory_order_relaxed);
        return {};
    }
    void release(BlockView view) noexcept {
        if (view.slot >= 0 && view.slot < int(kSlots))
            slots_[size_t(view.slot)].state.store(Ready, std::memory_order_release);
    }
    uint64_t underruns() const noexcept { return underruns_.load(std::memory_order_relaxed); }
    uint64_t blocksLoaded() const noexcept { return loaded_.load(std::memory_order_relaxed); }
private:
    enum : int { Empty = 0, Writing = 1, Ready = 2, Reading = 3 };
    struct Slot {
        std::atomic<int> state{Empty};
        uint64_t start = 0;
        size_t frames = 0;
        std::array<float, kFramesPerBlock * 2> data{};
    };
    void run() {
        uint64_t seen = 0;
        std::vector<float> decoded;
        decoded.reserve(kFramesPerBlock * 2);
        while (!stopping_.load(std::memory_order_acquire)) {
            const uint64_t current = sequence_.load(std::memory_order_acquire);
            if (current == seen) { std::this_thread::sleep_for(std::chrono::milliseconds(1)); continue; }
            seen = current;
            const uint64_t frame = requested_.load(std::memory_order_relaxed);
            if (frame >= source_.frames()) continue;
            const uint64_t blockStart = (frame / kFramesPerBlock) * kFramesPerBlock;
            for (uint64_t offset = 0; offset < 2 * kFramesPerBlock; offset += kFramesPerBlock) {
                const uint64_t begin = blockStart + offset;
                if (begin >= source_.frames()) break;
                bool cached = false;
                for (const auto& slot : slots_) {
                    const int state = slot.state.load(std::memory_order_acquire);
                    if ((state == Ready || state == Reading) && slot.start == begin) { cached = true; break; }
                }
                if (cached) continue;
                Slot* target = nullptr;
                for (auto& slot : slots_) {
                    int expected = Empty;
                    if (slot.state.compare_exchange_strong(expected, Writing, std::memory_order_acq_rel)) { target = &slot; break; }
                }
                if (!target) {
                    for (auto& slot : slots_) {
                        int expected = Ready;
                        if (slot.state.compare_exchange_strong(expected, Writing, std::memory_order_acq_rel)) { target = &slot; break; }
                    }
                }
                if (!target) break; // All slots currently held by the consumer.
                const size_t n = size_t(std::min<uint64_t>(kFramesPerBlock, source_.frames() - begin));
                if (readFrames(source_, begin, n, decoded)) {
                    std::copy(decoded.begin(), decoded.end(), target->data.begin());
                    target->start = begin;
                    target->frames = n;
                    target->state.store(Ready, std::memory_order_release);
                    loaded_.fetch_add(1, std::memory_order_relaxed);
                } else target->state.store(Empty, std::memory_order_release);
            }
        }
    }
    WavDescriptor source_;
    std::array<Slot, kSlots> slots_{};
    std::atomic<bool> stopping_{false};
    std::atomic<uint64_t> requested_{0}, sequence_{0}, underruns_{0}, loaded_{0};
    std::thread thread_;
};
} // namespace opensampl_stream
