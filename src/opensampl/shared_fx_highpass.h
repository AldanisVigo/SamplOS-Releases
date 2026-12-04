// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <algorithm>
namespace opensampl_fx {
// Stereo one-pole high-pass with per-instance low-pass accumulator.
// Coefficient is computed by the caller from its sample rate and cutoff.
inline void processHighPass(float& left, float& right, float& lowL,
                            float& lowR, float coefficient) noexcept {
    const float c = std::clamp(coefficient, 0.f, 1.f);
    lowL += c * (left - lowL);
    lowR += c * (right - lowR);
    left -= lowL;
    right -= lowR;
}
}
