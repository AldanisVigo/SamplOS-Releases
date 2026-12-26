// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "opensampl/arranger_input_fx.h"
#include <array>
#include <cmath>
#include <cstddef>

namespace opensampl_project {

constexpr int inputSlotCount = int(opensampl_input_fx::inputSlots);
constexpr int trackSlotCount = int(opensampl_input_fx::trackSlots);
// Older project blocks contain the original slot count for each channel.
constexpr int legacyArrangerSlotCount(bool input) { return input ? inputSlotCount : trackSlotCount; }

// Manual Chop can leave a count from its working markers beside an older
// Regions table. Recover the complete, ordered range represented by that table.
inline int savedChopRegionCount(const std::array<float, 17>& positions) {
    if (!std::isfinite(positions[0]) || std::abs(positions[0]) > .00001f) return 0;
    for (int i = 1; i < int(positions.size()); ++i) {
        const float position = positions[size_t(i)];
        if (!std::isfinite(position) || position <= positions[size_t(i - 1)] || position > 1.00001f)
            return 0;
        if (std::abs(position - 1.f) <= .00001f) return i >= 2 ? i : 0;
    }
    return 0;
}

} // namespace opensampl_project
