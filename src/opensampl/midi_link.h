// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstddef>

namespace opensampl_midi_link {
constexpr double nanosPerMinute = 60'000'000'000.0;
constexpr int pulsesPerQuarter = 24;
constexpr double ticksPerPulse = 1024.0 / pulsesPerQuarter;
constexpr int64_t clockTimeout = 500'000'000;

struct ClockSnapshot {
    int64_t pulseTime = 0;
    int64_t period = 0;
    uint64_t pulses = 0;
    uint64_t renderOrigin = 0;

    double tempo() const { return period ? nanosPerMinute / (pulsesPerQuarter * period) : 0.; }

    double renderTempo(int64_t now, uint64_t rendered) const {
        const double bpm = tempo();
        if (!bpm || !pulseTime) return 0.;
        const double sincePulse = double(std::clamp<int64_t>(now - pulseTime, 0, 2 * period)) / period;
        const double position = double(renderOrigin) + (double(pulses) + sincePulse) * ticksPerPulse;
        // Steer the render clock instead of skipping ticks or firing notes twice.
        const double correction = std::clamp((position - double(rendered)) / 384.0, -.15, .15);
        return bpm * (1. + correction);
    }
};

class ClockInput {
public:
    void pulse(int64_t time) {
        if (latest && time > latest) {
            const int64_t interval = time - latest;
            if (interval > clockTimeout) period = 0;
            else if (interval >= 6'250'000 && interval <= 125'000'000)
                period = period ? (period * 3 + interval) / 4 : interval;
        }
        latest = time;
        displayPeriod.store(period, std::memory_order_relaxed);
        if (running) {
            frame.pulseTime = time;
            frame.period = period;
            ++frame.pulses;
            publish();
        }
    }

    void start(uint64_t origin) {
        running = true;
        frame = {latest, period, 0, origin};
        publish();
    }

    void stop() {
        running = false;
        frame = {};
        publish();
    }

    void reset() { latest = period = 0; stop(); }

    ClockSnapshot read() const {
        const auto version = revision.load(std::memory_order_acquire);
        if (version & 1u) return {};
        const ClockSnapshot copy{pulseTime.load(std::memory_order_relaxed), pulsePeriod.load(std::memory_order_relaxed),
                                 pulseIndex.load(std::memory_order_relaxed), renderOrigin.load(std::memory_order_relaxed)};
        std::atomic_thread_fence(std::memory_order_acquire);
        return version == revision.load(std::memory_order_relaxed) ? copy : ClockSnapshot{};
    }

    int64_t lastPulse() const { return latest; } // MIDI thread only.
    bool following() const { return running; } // MIDI thread only.
    double incomingTempo() const {
        const auto duration = displayPeriod.load(std::memory_order_relaxed);
        return duration ? nanosPerMinute / (pulsesPerQuarter * duration) : 0.;
    }

private:
    void publish() {
        revision.fetch_add(1, std::memory_order_acq_rel);
        pulseTime.store(frame.pulseTime, std::memory_order_relaxed);
        pulsePeriod.store(frame.period, std::memory_order_relaxed);
        pulseIndex.store(frame.pulses, std::memory_order_relaxed);
        renderOrigin.store(frame.renderOrigin, std::memory_order_relaxed);
        displayPeriod.store(period, std::memory_order_relaxed);
        revision.fetch_add(1, std::memory_order_release);
    }

    int64_t latest = 0, period = 0;
    bool running = false;
    ClockSnapshot frame {};
    std::atomic<unsigned> revision {0};
    std::atomic<int64_t> pulseTime {0}, pulsePeriod {0}, displayPeriod {0};
    std::atomic<uint64_t> pulseIndex {0}, renderOrigin {0};
};

struct NoteMessage {
    int64_t when = 0;
    unsigned generation = 0;
    uint8_t note = 0, velocity = 0;
};

class NoteOutput {
public:
    void reset() { // Audio thread only.
        off.fill(0);
        nextOff = 0;
        epoch.fetch_add(1, std::memory_order_release);
    }
    unsigned generation() const { return epoch.load(std::memory_order_acquire); }

    void releaseDue(uint64_t tick, int64_t when) {
        if (!nextOff || tick < nextOff) return;
        nextOff = 0;
        for (std::size_t note = 0; note < off.size(); ++note) {
            auto& end = off[note];
            if (!end) continue;
            if (end <= tick) {
                end = 0;
                if (!enqueue(uint8_t(note), 0, when)) return;
            } else if (!nextOff || end < nextOff) nextOff = end;
        }
    }

    void strike(int pitch, int velocity, uint64_t end, int64_t when) {
        const auto note = uint8_t(std::clamp(pitch, 0, 127));
        if (off[note] && !enqueue(note, 0, when)) return;
        if (!enqueue(note, uint8_t(std::clamp(velocity, 1, 127)), when)) return;
        off[note] = end;
        if (!nextOff || end < nextOff) nextOff = end;
    }

    bool peek(NoteMessage& event) const { // MIDI thread only.
        const auto index = read.load(std::memory_order_relaxed);
        if (index == write.load(std::memory_order_acquire)) return false;
        event = queue[index % queue.size()];
        return true;
    }

    void pop() { read.fetch_add(1, std::memory_order_release); }

private:
    bool enqueue(uint8_t note, uint8_t velocity, int64_t when) {
        const auto index = write.load(std::memory_order_relaxed);
        if (index - read.load(std::memory_order_acquire) == queue.size()) {
            reset();
            return false;
        }
        queue[index % queue.size()] = {when, generation(), note, velocity};
        write.store(index + 1, std::memory_order_release);
        return true;
    }
    std::array<uint64_t, 128> off {};
    uint64_t nextOff = 0;
    std::atomic<unsigned> epoch {1}, read {0}, write {0};
    std::array<NoteMessage, 512> queue {};
};
}
