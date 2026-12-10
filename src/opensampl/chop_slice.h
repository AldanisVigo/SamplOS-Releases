// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <cmath>

namespace opensampl {
struct ChopSlice {
    float start = 0.f, end = 0.f, semitones = 0.f;
    bool reverse = false;

    bool active() const noexcept { return end > start; }
    bool valid() const noexcept {
        if (start == 0.f && end == 0.f) return semitones == 0.f && !reverse;
        return start >= 0.f && end <= 1.f && active() &&
            std::isfinite(semitones) && std::abs(semitones) <= 25.f;
    }
};
}
