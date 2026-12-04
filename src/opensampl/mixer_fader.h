// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <algorithm>
#include <cmath>

namespace opensampl_fader {

inline float gain(float position, float maximum = 2.f) noexcept {
    const float p = std::clamp(position, 0.f, 1.f);
    if (p == 0.f) return 0.f;
    if (p == 1.f) return maximum;
    const float unity = maximum > 1.f ? .75f : 1.f;
    // Give the useful part of the throw finer resolution while keeping
    // unity below the upper stop on channels that can add gain.
    if (p <= unity) return std::pow(10.f, -3.f * std::pow(1.f - p / unity, 1.6f));
    return std::pow(maximum, (p - unity) / (1.f - unity));
}

inline float position(float gain, float maximum = 2.f) noexcept {
    if (gain <= .001f) return 0.f;
    if (gain >= maximum) return 1.f;
    const float unity = maximum > 1.f ? .75f : 1.f;
    if (gain <= 1.f)
        return unity * (1.f - std::pow(-std::log10(gain) / 3.f, 1.f / 1.6f));
    return unity + (1.f - unity) * std::log(gain) / std::log(maximum);
}

}
