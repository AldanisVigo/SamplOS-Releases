#pragma once
// 32 independent streaming lanes with per-lane WAV sources, serviced by one I/O thread.
// Loader owns source lifetime. Audio thread owns request/acquire/release calls.
// Each lane has three separately leased blocks; no disk I/O or allocations on audio thread.
#include "opensampl/wav_stream_reader.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <thread>
#include <memory>
#include <utility>
#include <vector>

namespace opensampl_stream {
class WavMultiVoiceScheduler {
public:
    static constexpr size_t kVoices = 32;
    static constexpr size_t kFramesPerBlock = 4096;
    static constexpr size_t kBuffersPerVoice = 3;
    struct View { const float* stereo = nullptr; size_t frames = 0; uint64_t start = 0; int slot = -1; int voice = -1; };
    explicit WavMultiVoiceScheduler(WavDescriptor source) : defaultSource_(std::move(source)) {
        for (auto& lane : lanes_) lane.source = defaultSource_;
    }
    // Loader/control thread only, before start(). No audio callback allocations.
    // Each lane may address a different WAV, including separate samples on the same SD card.
    bool configureVoice(size_t voice, WavDescriptor source) {
        if (voice >= kVoices || thread_.joinable() || !source.valid()) return false;
        lanes_[voice].source = std::move(source);
        return true;
    }
    ~WavMultiVoiceScheduler() { stop(); }
    WavMultiVoiceScheduler(const WavMultiVoiceScheduler&) = delete;
    WavMultiVoiceScheduler& operator=(const WavMultiVoiceScheduler&) = delete;
    bool start() {
        if (thread_.joinable()) return false;
        for (const auto& lane : lanes_) if (!lane.source.valid()) return false;
        stopping_.store(false, std::memory_order_release);
        thread_ = std::thread([this] { run(); });
        return true;
    }
    bool startDynamic() {
        if (thread_.joinable()) return false;
        stopping_.store(false, std::memory_order_release);
        thread_ = std::thread([this] { run(); });
        return true;
    }
    // Dynamic leases are owned exclusively by the audio thread. Source identity
    // travels with each buffer, so a late read cannot play on a reused lane.
    int claim(std::shared_ptr<const WavDescriptor> source) noexcept {
        for (size_t voice = 0; voice < kVoices; ++voice) {
            const uint32_t bit = uint32_t(1) << voice;
            if (claimed_ & bit) continue;
            claimed_ |= bit;
            std::atomic_store(&lanes_[voice].dynamic, std::move(source));
            request(voice, 0);
            return int(voice);
        }
        return -1;
    }
    void unclaim(int voice) noexcept {
        if (voice < 0 || voice >= int(kVoices)) return;
        std::atomic_store(&lanes_[size_t(voice)].dynamic, std::shared_ptr<const WavDescriptor>{});
        claimed_ &= ~(uint32_t(1) << voice);
    }
    void stop() {
        stopping_.store(true, std::memory_order_release);
        if (thread_.joinable()) thread_.join();
    }
    // Request is an RT-safe atomic store. A voice's latest position supersedes its own older request,
    // but never cancels any other voice's request.
    void request(size_t voice, uint64_t frame) noexcept {
        if (voice >= kVoices) return;
        auto& lane = lanes_[voice];
        lane.frame.store(frame, std::memory_order_relaxed);
        lane.generation.fetch_add(1, std::memory_order_release);
    }
    View acquire(size_t voice, uint64_t frame, const WavDescriptor* identity = nullptr) noexcept {
        if (voice >= kVoices) return {};
        auto& lane = lanes_[voice];
        for (size_t i = 0; i < kBuffersPerVoice; ++i) {
            auto& slot = lane.slots[i];
            int expected = Ready;
            if (!slot.state.compare_exchange_strong(expected, Leased, std::memory_order_acq_rel)) continue;
            if (slot.identity.get() == identity && frame >= slot.start && frame - slot.start < slot.frames)
                return {slot.samples.data() + 2 * (frame - slot.start),
                        slot.frames - size_t(frame - slot.start), frame, int(i), int(voice)};
            slot.state.store(Ready, std::memory_order_release);
        }
        underruns_.fetch_add(1, std::memory_order_relaxed);
        return {};
    }
    void release(View view) noexcept {
        if (view.voice >= 0 && view.voice < int(kVoices) &&
            view.slot >= 0 && view.slot < int(kBuffersPerVoice))
            lanes_[size_t(view.voice)].slots[size_t(view.slot)].state.store(Ready, std::memory_order_release);
    }
    uint64_t underruns() const noexcept { return underruns_.load(std::memory_order_relaxed); }
    uint64_t loadedBlocks() const noexcept { return loaded_.load(std::memory_order_relaxed); }
private:
    enum : int { Empty, Writing, Ready, Leased };
    struct Slot {
        std::atomic<int> state{Empty};
        uint64_t start = 0;
        std::shared_ptr<const WavDescriptor> identity;
        size_t frames = 0;
        std::array<float, kFramesPerBlock * 2> samples{};
    };
    struct Lane {
        std::atomic<uint64_t> frame{0}, generation{0};
        WavDescriptor source;
        std::shared_ptr<const WavDescriptor> dynamic;
        std::array<Slot, kBuffersPerVoice> slots{};
    };
    void fill(size_t voice, uint64_t begin, std::vector<float>& decoded,
              const std::shared_ptr<const WavDescriptor>& identity, uint64_t requested) {
        auto& lane = lanes_[voice];
        const auto& source = identity ? *identity : lane.source;
        if (begin >= source.frames()) return;
        for (auto& slot : lane.slots) {
            const int state = slot.state.load(std::memory_order_acquire);
            if ((state == Ready || state == Leased) && slot.start == begin && slot.identity == identity) return;
        }
        Slot* target = nullptr;
        for (auto& slot : lane.slots) {
            int expected = Empty;
            if (slot.state.compare_exchange_strong(expected, Writing, std::memory_order_acq_rel)) { target = &slot; break; }
        }
        if (!target) for (auto& slot : lane.slots) {
            if (slot.state.load(std::memory_order_acquire) != Ready) continue;
            // Retain the requested block and its predecessor when prefetching.
            if (slot.identity == identity && (slot.start == requested ||
                (requested >= kFramesPerBlock && slot.start == requested - kFramesPerBlock))) continue;
            int expected = Ready;
            if (slot.state.compare_exchange_strong(expected, Writing, std::memory_order_acq_rel)) { target = &slot; break; }
        }
        if (!target) return; // All slots leased; never overwrite audio-owned memory.
        const size_t count = size_t(std::min<uint64_t>(kFramesPerBlock, source.frames() - begin));
        if (readFrames(source, begin, count, decoded)) {
            std::copy(decoded.begin(), decoded.end(), target->samples.begin());
            target->start = begin;
            target->identity = identity;
            target->frames = count;
            target->state.store(Ready, std::memory_order_release);
            loaded_.fetch_add(1, std::memory_order_relaxed);
        } else target->state.store(Empty, std::memory_order_release);
    }
    void run() {
        std::array<uint64_t, kVoices> seen{};
        std::vector<float> decoded;
        decoded.reserve(kFramesPerBlock * 2);
        size_t next = 0;
        while (!stopping_.load(std::memory_order_acquire)) {
            bool didWork = false;
            // Round-robin prevents a hot voice from starving quieter voices.
            for (size_t n = 0; n < kVoices; ++n) {
                const size_t voice = (next + n) % kVoices;
                auto& lane = lanes_[voice];
                const uint64_t generation = lane.generation.load(std::memory_order_acquire);
                if (generation == seen[voice]) continue;
                seen[voice] = generation;
                const uint64_t frame = lane.frame.load(std::memory_order_relaxed);
                const auto identity = std::atomic_load(&lane.dynamic);
                if (frame >= (identity ? identity->frames() : lane.source.frames())) continue;
                const uint64_t begin = frame / kFramesPerBlock * kFramesPerBlock;
                fill(voice, begin, decoded, identity, begin);
                if (begin <= UINT64_MAX - kFramesPerBlock)
                    fill(voice, begin + kFramesPerBlock, decoded, identity, begin);
                didWork = true;
            }
            next = (next + 1) % kVoices;
            if (!didWork) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    uint32_t claimed_ = 0;
    WavDescriptor defaultSource_;
    std::array<Lane, kVoices> lanes_{};
    std::atomic<bool> stopping_{false};
    std::atomic<uint64_t> underruns_{0}, loaded_{0};
    std::thread thread_;
};
} // namespace opensampl_stream
