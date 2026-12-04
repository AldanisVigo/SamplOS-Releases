// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "opensampl/arranger_advanced_fx.h"
#include "opensampl/shared_fx_dynamics.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iosfwd>
#include <iterator>
#include <vector>

namespace opensampl_knob_fx {
constexpr int knobCount = 3;
constexpr int master = 128;
constexpr int maxTakes = 512;
constexpr int maxPoints = 65536;
constexpr int64_t maxTick = 256LL * 16384;
// IDs are stored in project files. Append effects to preserve saved assignments.
enum Effect { Off, LowPass, HighPass, Drive, Crush, Delay, TapeDelay, Reverb,
    Ensemble, MultiChorus, Phaser, Flanger, Chorus, Tremolo, BusComp, Limiter,
    Pumper, Transient, Gate, SoftClip, Amp, ChewedDrive, AutoIR, Tape, Vinyl,
    MPC3000, MPC60, SP1200, SP1200Ring, PingPongDelay, RoomReverb, PlateReverb, Count };
inline constexpr const char* names[] = {"Off", "Low-pass", "High-pass", "Drive",
    "Bitcrusher", "Stereo Delay", "Tape Delay", "Reverb", "Ensemble", "Multi-Chorus",
    "Phaser", "Flanger", "Chorus", "Tremolo", "Bus Compressor", "Limiter",
    "Pumper", "Transient Shaper", "Noise Gate", "Soft Clipper", "Amp Sim",
    "Chewed Drive", "Auto IR", "Tape", "Vinyl", "MPC 3000", "MPC 60", "SP-1200",
    "SP-1200 Ring", "Ping-Pong Delay", "Room Reverb", "Plate Reverb"};
static_assert(std::size(names) == Count);
constexpr int64_t externalBase = int64_t{1} << 32;
bool hasTail(int effect) noexcept;

struct Setting {
    int64_t effect = Off;
    int target = master, amount = 0;
    int64_t packed() const { return (effect << 16) | (target << 8) | amount; }
    static Setting unpack(int64_t value) { return {value >> 16, int((value >> 8) & 255), int(value & 255)}; }
    bool valid() const {
        const bool builtIn = effect >= Off && effect < Count;
        const bool external = effect >= externalBase && effect < 2 * externalBase;
        return (builtIn || external) && target >= 0 && target <= master && amount >= 0 && amount <= 127;
    }
};
struct Point {
    int64_t offset = 0;
    int knob = 0, amount = 0;
    std::array<int, knobCount> levels {};
};
struct Take {
    int64_t start = 0, end = 0;
    std::array<Setting, knobCount> settings {};
    std::vector<Point> points;
    unsigned knobs = 0;
};
using Timeline = std::vector<Take>;

inline std::array<Setting, knobCount> at(const Timeline& timeline, int64_t tick) {
    std::array<const Take*, knobCount> active {};
    for (const auto& take : timeline) {
        if (tick < take.start || tick >= take.end) continue;
        for (size_t knob = 0; knob < active.size(); ++knob)
            if ((take.knobs & (1u << knob)) && (!active[knob] || take.start >= active[knob]->start))
                active[knob] = &take;
    }
    std::array<Setting, knobCount> settings {};
    for (size_t knob = 0; knob < active.size(); ++knob) {
        if (!active[knob]) continue;
        const auto& take = *active[knob];
        settings[knob] = take.settings[knob];
        const auto it = std::upper_bound(take.points.begin(), take.points.end(), tick - take.start,
            [](int64_t offset, const Point& point) { return offset < point.offset; });
        if (it != take.points.begin()) settings[knob].amount = std::prev(it)->levels[knob];
    }
    return settings;
}

struct StereoState {
    static constexpr unsigned length = 16384;
    std::array<float, length> left {}, right {};
    size_t cursor = 0;
    unsigned age = 0, sample = 0;
    int route = -1, advancedType = 0;
    float amount = 0.f, phase = 0.f, envelope = 0.f, fast = 0.f, gain = 1.f;
    std::array<float, 2> low {}, held {};
    std::array<std::array<float, 8>, 2> ir {};
    uint32_t random = 0x31415926u;
    opensampl_fx::GateState gate;
    opensampl_fx::AdvancedInsert advanced;
    void reset() noexcept { route = -1; }
};
using StereoBank = std::array<StereoState, knobCount>;
inline void reset(StereoBank& states) noexcept {
    for (auto& state : states) state.reset();
}
void process(Setting, StereoState&, float& left, float& right, int rate, float bpm = 120.f) noexcept;

void write(std::ostream&, const std::array<Setting, knobCount>&, const Timeline&);
bool read(std::istream&, std::array<Setting, knobCount>&, Timeline&, int savedKnobs);
}
