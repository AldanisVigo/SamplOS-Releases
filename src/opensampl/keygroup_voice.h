// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace opensampl_keygroup {
struct Envelope {
    float attack = 0.001f, hold = 0.f, decay = 0.f, sustain = 1.f, release = .03f;
    float attackShape = 0.f, decayShape = 0.f, releaseShape = 0.f;
    bool oneShot = false;
};

// XPM stores normalized controls. This curve approximates the MPC's
// nonlinear time control and leaves the envelope independent of sample pitch.
inline float envelopeTime(float control) {
    return 10.f * control * control * control;
}

inline float curve(float progress, float shape) {
    // A monotonic quadratic blend with exact endpoints.
    return progress + shape * progress * (1.f - progress);
}

inline float heldLevel(const Envelope& envelope, float seconds) {
    if (seconds < envelope.attack)
        return curve(seconds / envelope.attack, envelope.attackShape);
    seconds -= envelope.attack;
    if (envelope.oneShot && seconds < envelope.hold) return 1.f;
    if (envelope.oneShot) seconds -= envelope.hold;
    if (seconds < envelope.decay)
        return 1.f + (envelope.sustain - 1.f) * curve(seconds / envelope.decay, envelope.decayShape);
    return envelope.sustain;
}

inline float releaseLevel(const Envelope& envelope, float startLevel, float elapsed) {
    const float progress = std::min(1.f, elapsed / envelope.release);
    return startLevel * (1.f - curve(progress, envelope.releaseShape));
}

inline float cubic(const std::vector<float>& stereo, double position, size_t begin, size_t end, unsigned channel) {
    const size_t at = size_t(position);
    const float t = float(position - double(at));
    const float a = stereo[2 * std::max(begin, at > 0 ? at - 1 : 0) + channel];
    const float b = stereo[2 * at + channel];
    const float c = stereo[2 * std::min(end - 1, at + 1) + channel];
    const float d = stereo[2 * std::min(end - 1, at + 2) + channel];
    return b + .5f * t * (c - a + t * (2.f * a - 5.f * b + 4.f * c - d +
        t * (3.f * (b - c) + d - a)));
}
}
