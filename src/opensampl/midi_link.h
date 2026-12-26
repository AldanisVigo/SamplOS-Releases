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

// Save the UI choices together so the renderer never sees a partial routing edit.
struct TrackRoute {
    enum Mode { Global, Local, External, Both };
    Mode mode = Global;
    bool din = false;
    unsigned channel = 1;

    constexpr TrackRoute() = default;
    constexpr explicit TrackRoute(unsigned packed)
        : mode(Mode(packed & 3u)), din((packed & 4u) != 0), channel((packed >> 3) + 1) {}
    constexpr unsigned packed() const { return unsigned(mode) + (din ? 4u : 0u) + (channel - 1) * 8u; }
    constexpr unsigned destination() const {
        return mode >= External ? channel + (din ? 16u : 0u) : 0u;
    }
    constexpr bool local() const { return mode != External; }
    static constexpr unsigned maxPacked = 127;
};

struct TrackInput {
    enum Port { Off, Usb, Din };
    Port port = Off;
    unsigned channel = 0; // MIDI wire channel, 0–15.
    bool monitor = false;

    constexpr TrackInput() = default;
    constexpr explicit TrackInput(unsigned packed)
        : port(Port(packed & 3u)), channel((packed >> 2) & 15u), monitor((packed & 64u) != 0) {}
    constexpr int packed() const { return int(port) | int(channel << 2) | (monitor ? 64 : 0); }
    constexpr bool matches(Port source, int inputChannel) const {
        return port != Off && port == source && int(channel) == inputChannel;
    }
    static constexpr bool valid(int value) { return value >= 0 && value < 128 && (value & 3) != 3; }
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
        sequenceClips.fill(0);
        liveOff.fill(0);
        owners.fill({});
        liveOwners.fill(0);
        timedOwners.fill(-1);
        timedCounts.fill(0);
        nextOff = nextLiveOff = 0;
        epoch.fetch_add(1, std::memory_order_release);
    }
    unsigned generation() const { return epoch.load(std::memory_order_acquire); }

    static constexpr unsigned padOwners = 128, levelOwners = 16;

    void releaseDue(uint64_t tick, int64_t when) {
        releaseTimed(off, nextOff, tick, when);
    }

    void releaseLiveDue(uint64_t frame, int64_t when) {
        releaseTimed(liveOff, nextLiveOff, frame, when);
    }

    void releaseSequence(int64_t when) {
        releaseSequenceIf(when, [](uint64_t) { return true; });
    }

    template<class Matches>
    void releaseSequenceIf(int64_t when, const Matches& matches) {
        if (!nextOff) return;
        nextOff = 0;
        for (unsigned note = 0; note < off.size(); ++note) {
            if (!off[note]) continue;
            if (matches(sequenceClips[note])) {
                off[note] = 0;
                if (!releaseIfIdle(note, when)) return;
            } else if (!nextOff || off[note] < nextOff) nextOff = off[note];
        }
    }

    void strike(int pitch, int velocity, uint64_t end, int64_t when, uint64_t clipId = 0) {
        if (timedStrike(off, nextOff, pitch, velocity, end, when))
            sequenceClips[size_t(std::clamp(pitch, 0, 127))] = clipId;
    }

    void liveStrike(int pitch, int velocity, uint64_t end, int64_t when, int owner = -1) {
        const auto note = unsigned(std::clamp(pitch, 0, 127));
        if (!timedStrike(liveOff, nextLiveOff, pitch, velocity, end, when)) return;
        forgetTimedOwner(note);
        timedOwners[note] = owner;
        if (owner >= 0) ++timedCounts[unsigned(owner)];
    }

    void releaseLive(int64_t when) {
        for (unsigned owner = 0; owner < owners.size(); ++owner)
            if (hasOwner(owner)) releaseOwner(owner, when);
        for (unsigned note = 0; note < liveOff.size(); ++note) {
            if (!liveOff[note]) continue;
            liveOff[note] = 0;
            if (!releaseIfIdle(note, when)) return;
        }
        nextLiveOff = 0;
    }

    void hold(unsigned owner, int pitch, int velocity, int64_t when) {
        const auto note = unsigned(std::clamp(pitch, 0, 127));
        auto& bits = owners[owner][note / 64];
        const uint64_t mask = uint64_t(1) << (note % 64);
        if (bits & mask) return;
        if (!active(note) && !noteOn(note, velocity, when)) return;
        bits |= mask;
        ++liveOwners[note];
    }

    bool hasOwner(unsigned owner) const { return owners[owner][0] || owners[owner][1] || timedCounts[owner]; }

    void releaseOwner(unsigned owner, int64_t when) {
        auto& notes = owners[owner];
        for (unsigned word = 0; word < notes.size(); ++word) {
            while (notes[word]) {
                const auto bit = unsigned(__builtin_ctzll(notes[word]));
                notes[word] &= notes[word] - 1;
                const auto note = word * 64 + bit;
                --liveOwners[note];
                if (!releaseIfIdle(note, when)) return;
            }
        }
        if (!timedCounts[owner]) return;
        for (unsigned note = 0; note < liveOff.size(); ++note) {
            if (timedOwners[note] != int(owner)) continue;
            forgetTimedOwner(note);
            liveOff[note] = 0;
            if (!releaseIfIdle(note, when)) return;
        }
    }

    bool peek(NoteMessage& event) const { // MIDI thread only.
        const auto index = read.load(std::memory_order_relaxed);
        if (index == write.load(std::memory_order_acquire)) return false;
        event = queue[index % queue.size()];
        return true;
    }

    void pop() { read.fetch_add(1, std::memory_order_release); }

private:
    using Deadlines = std::array<uint64_t, 128>;

    bool active(unsigned note) const { return off[note] || liveOff[note] || liveOwners[note]; }

    bool noteOn(unsigned note, int velocity, int64_t when) {
        return enqueue(uint8_t(note), uint8_t(std::clamp(velocity, 1, 127)), when);
    }

    bool releaseIfIdle(unsigned note, int64_t when) {
        return active(note) || enqueue(uint8_t(note), 0, when);
    }

    void releaseTimed(Deadlines& ends, uint64_t& next, uint64_t position, int64_t when) {
        if (!next || position < next) return;
        next = 0;
        for (unsigned note = 0; note < ends.size(); ++note) {
            auto& end = ends[note];
            if (!end) continue;
            if (end <= position) {
                end = 0;
                if (&ends == &liveOff) forgetTimedOwner(note);
                if (!releaseIfIdle(note, when)) return;
            } else if (!next || end < next) next = end;
        }
    }

    bool timedStrike(Deadlines& ends, uint64_t& next, int pitch, int velocity, uint64_t end, int64_t when) {
        const auto note = unsigned(std::clamp(pitch, 0, 127));
        if (active(note) && !enqueue(uint8_t(note), 0, when)) return false;
        if (!noteOn(note, velocity, when)) return false;
        ends[note] = end;
        if (!next || end < next) next = end;
        return true;
    }

    void forgetTimedOwner(unsigned note) {
        const auto owner = timedOwners[note];
        if (owner >= 0) --timedCounts[unsigned(owner)];
        timedOwners[note] = -1;
    }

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
    Deadlines off {}, liveOff {};
    std::array<uint64_t, 128> sequenceClips {};
    std::array<std::array<uint64_t, 2>, padOwners + levelOwners> owners {};
    std::array<uint8_t, 128> liveOwners {};
    std::array<int, 128> timedOwners = [] {
        std::array<int, 128> result {};
        result.fill(-1);
        return result;
    }();
    std::array<uint8_t, padOwners + levelOwners> timedCounts {};
    uint64_t nextOff = 0, nextLiveOff = 0;
    std::atomic<unsigned> epoch {1}, read {0}, write {0};
    std::array<NoteMessage, 512> queue {};
};
}
