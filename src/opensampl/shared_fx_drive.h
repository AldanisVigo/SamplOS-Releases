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

// The caller owns per-instance routing, wet/dry mix and bypass.
struct DriveCoefficients {
    float boost = 1.f;
    float normalization = 1.f;
    float inverseNormalization = 1.f;
};
inline DriveCoefficients driveCoefficients(float amount) noexcept {
    const float boost = 1.f + std::clamp(amount, 0.f, 1.f) * 9.f;
    const float normalization = std::tanh(boost);
    return {boost, normalization, 1.f / normalization};
}
inline void processDrive(float& left, float& right, const DriveCoefficients& drive) noexcept {
    left = std::tanh(left * drive.boost) * drive.inverseNormalization;
    right = std::tanh(right * drive.boost) * drive.inverseNormalization;
}
inline void processDrive(float& left, float& right, float amount) noexcept {
    processDrive(left, right, driveCoefficients(amount));
}
} // namespace opensampl_fx
