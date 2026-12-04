// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>

namespace opensampl_fx {
// Peak deviation from the shaper's small-signal response. Normalize by the
// driven signal, then weight by the part of the shaper actually mixed in.
inline float saturationLoad(float linear, float shaped, float mix) noexcept {
    return std::clamp(std::abs(linear - shaped) / std::max(.001f, std::abs(linear)), 0.f, 1.f) * mix;
}

// Shared, stateless stereo drive kernel used by pad and arranger insert paths.
// The caller owns per-instance routing, wet/dry mix and bypass.
inline void processDrive(float& left, float& right, float amount) noexcept {
    const float boost = 1.0f + std::clamp(amount, 0.0f, 1.0f) * 9.0f;
    const float norm = 1.0f / std::tanh(boost);
    left = std::tanh(left * boost) * norm;
    right = std::tanh(right * boost) * norm;
}
} // namespace opensampl_fx
