// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <algorithm>
#include <cmath>
#include <utility>

namespace opensampl {

inline int trimMarkerFrame(float position, int frames, bool start) {
    return start ? int(std::floor(position * (frames - 1))) : int(std::ceil(position * frames));
}

inline float trimMarkerPosition(int frame, int frames, bool start) {
    const float position = float(double(frame) / (start ? frames - 1 : frames));
    const int actual = trimMarkerFrame(position, frames, start);
    if (actual == frame) return position;
    return std::nextafter(position, actual < frame ? 1.f : 0.f);
}

inline std::pair<int, int> trimMarkerRange(float start, float end, int frames) {
    const int first = trimMarkerFrame(std::clamp(start, 0.f, 1.f), frames, true);
    const int last = std::clamp(trimMarkerFrame(end, frames, false), first + 1, frames);
    return {first, last};
}

} // namespace opensampl
