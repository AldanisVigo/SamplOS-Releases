// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
// Legacy MIDI carries the sounding pitch and the sample pad lane separately.
// Map only drum tracks, and reject ambiguous pitch->pad assignments.
#include "opensampl/midi_grid.h"
#include <array>
#include <map>
#include <utility>
#include <vector>
namespace opensampl_arrangement {
struct LegacyPadMapping {
    bool ok=true;
    std::vector<std::pair<int,int>> trackPitch;
    std::vector<int> pads;
};
inline LegacyPadMapping legacyPadMapping(const std::array<int,32>& trackTypes,
                                        const std::vector<midi_grid::Note>& notes) {
    LegacyPadMapping result;
    std::map<std::pair<int,int>,int> seen;
    for (int track=0;track<32;++track) {
        if(trackTypes[size_t(track)]!=0)continue;
        for(const auto& note:notes) {
            if(note.lane<0||note.lane>=128||note.pitch<0||note.pitch>=128)continue;
            const auto key=std::make_pair(track,note.pitch);
            const auto inserted=seen.emplace(key,note.lane);
            if(!inserted.second && inserted.first->second!=note.lane) {
                result.ok=false;
                result.trackPitch.clear();result.pads.clear();
                return result;
            }
        }
    }
    for(const auto& entry:seen) {
        result.trackPitch.push_back(entry.first);
        result.pads.push_back(entry.second);
    }
    return result;
}
}
