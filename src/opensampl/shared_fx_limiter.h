// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>
namespace opensampl_fx {
// Stereo-linked, non-lookahead peak limiter. State is owned by the calling pad/track.
inline void processLimiter(float& left, float& right, float& envelope,
                           float ceiling, float attackCoefficient,
                           float releaseCoefficient) noexcept {
    ceiling = std::clamp(ceiling, 0.0001f, 1.0f);
    const float peak = std::max(std::abs(left), std::abs(right));
    const float coefficient = peak > envelope ? attackCoefficient : releaseCoefficient;
    envelope += (peak - envelope) * std::clamp(coefficient, 0.0f, 1.0f);
    const float gain = envelope > ceiling ? ceiling / envelope : 1.0f;
    left = std::clamp(left * gain, -ceiling, ceiling);
    right = std::clamp(right * gain, -ceiling, ceiling);
}
}
