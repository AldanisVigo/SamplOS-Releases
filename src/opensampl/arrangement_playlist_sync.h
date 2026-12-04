// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
// Control-thread-only conversion of the legacy Song timeline to a typed arrangement.
// Pattern notes must be supplied by the host; never invent silent patterns.
#include "opensampl/arrangement_tracks.h"
#include <array>
#include <string>
#include <vector>

namespace opensampl_arrangement {
struct PlaylistSyncResult {
    bool ok=false;
    std::string error;
    Arrangement arrangement;
};

inline PlaylistSyncResult syncLegacyPlaylist(
    const opensampl_playlist::Playlist& playlist,
    const std::array<int,32>& trackTypes,
    const std::vector<Pattern>& resolvedPatterns) {
    PlaylistSyncResult result;
    Arrangement candidate;
    for(size_t i=0;i<trackTypes.size();++i) {
        if(trackTypes[i]<0 || trackTypes[i]>4) {
            result.error="Invalid track type"; return result;
        }
        Track track;
        track.id=int(i);
        track.type=TrackType(trackTypes[i]);
        track.name="Track " + std::to_string(i+1);
        if(!candidate.addTrack(std::move(track))) {
            result.error="Could not create track"; return result;
        }
    }
    for(const auto& pattern:resolvedPatterns) {
        if(!candidate.addPattern(pattern)) {
            result.error="Invalid or duplicate pattern"; return result;
        }
    }
    for(const auto& clip:playlist.clips()) {
        if(clip.track<0 || clip.track>=int(trackTypes.size())) {
            result.error="Clip is outside the eight-track Song editor"; return result;
        }
        if(!candidate.addClip(clip)) {
            result.error="Unresolved pattern or incompatible clip type"; return result;
        }
    }
    result.ok=true;
    result.arrangement=std::move(candidate);
    return result;
}
} // namespace opensampl_arrangement
