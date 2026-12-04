// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <algorithm>
#include <cstdint>
#include <limits>

namespace opensampl_arranger {
constexpr int lastCursorBar = 255;

constexpr int cursorBarAfterTurn(int bar, int delta) {
    return std::clamp(bar + delta, 0, lastCursorBar);
}

constexpr int trackAfterTurn(int track, int delta, int count) {
    const int step = (delta > 0) - (delta < 0);
    return std::clamp(track + step, 0, std::max(0, count - 1));
}

constexpr int64_t grabbedClipPosition(int bar, int barTicks, int64_t originalPosition) {
    return int64_t(bar) * barTicks + originalPosition % barTicks;
}

template <typename Iterator, typename Index>
uint64_t clipAtBar(Iterator first, Iterator last, int track, int64_t start,
                   int ticksPerBar, Index index) {
    uint64_t selected = 0;
    auto best = std::numeric_limits<int64_t>::max();
    for (auto item = first; item != last; ++item) {
        const auto position = int64_t(item->position);
        const auto length = int64_t(item->length);
        if (item->track != track || position >= start + ticksPerBar ||
            (position <= start && length <= start - position)) continue;
        const auto distance = position >= start ? position - start : start - position;
        if (distance <= best) {
            best = distance;
            selected = index(item);
        }
    }
    return selected;
}
}
