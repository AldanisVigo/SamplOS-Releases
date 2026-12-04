// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

namespace opensampl_mute_group {
inline constexpr int maxGroup = 16;
inline constexpr int fadeFrames = 64;

inline float fadeGain(int& remaining) noexcept {
    if (remaining < 0) return 1.f;
    if (remaining == 0) return 0.f;
    return float(remaining--) / float(fadeFrames);
}
}
