// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <algorithm>
#include <array>

namespace opensampl_sample_pad {
inline constexpr std::array<int, 6> repeatsPerBeat {{1, 2, 3, 4, 6, 8}};
inline float fadeGain(double elapsed, double length, float in, float out) noexcept {
    if (length <= 0.) return 1.f;
    const float start = in > 0.f ? std::clamp(float(elapsed / (length * in)), 0.f, 1.f) : 1.f;
    const float end = out > 0.f ? std::clamp(float((length - elapsed) / (length * out)), 0.f, 1.f) : 1.f;
    return start * end;
}
}
