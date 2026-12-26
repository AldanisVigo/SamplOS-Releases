// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <algorithm>
#include <iterator>
#include <opensampl-harmony-data.h>

namespace opensampl_harmony {

inline constexpr int harmonyGenreCount = int(std::size(genres));

inline const Progression& selectedProgression(int genre, int index) {
    const auto& category = genres[genre];
    return progressions[category.entries[std::clamp(index, 0, category.count - 1)]];
}

inline int progressionIndexForId(int genre, int id) {
    const auto& category = genres[genre];
    for (int i = 0; i < category.count; ++i)
        if (progressions[category.entries[i]].id == id) return i;
    return -1;
}

} // namespace opensampl_harmony
