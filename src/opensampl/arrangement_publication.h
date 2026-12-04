// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
// Control-thread-only transactional legacy Song -> immutable arrangement publication.
// This is an explicit publication API; the host must invoke it after edits.
#include "opensampl/arrangement_midi_extract.h"
#include "opensampl/arrangement_playlist_sync.h"
#include "opensampl/arrangement_callback_bridge.h"
#include <memory>
#include <string>

namespace opensampl_arrangement {
struct PublicationResult {
    bool ok=false;
    std::string error;
};
inline PublicationResult publishLegacySong(
    ArrangementCallbackBridge& bridge,
    const opensampl_playlist::Playlist& playlist,
    const std::array<int,32>& trackTypes,
    const std::vector<midi_grid::Note>& notes) {
    // The Song UI writes numeric clip sources ("1".."8"), while typed
    // patterns and the drum renderer use "pattern-1".."pattern-8". Convert
    // only the immutable publication copy, preserving the legacy playlist.
    // Without this, publication fails and an older typed snapshot may remain.
    opensampl_playlist::Playlist canonical=playlist;
    for (const auto& clip : playlist.clips()) {
        if (clip.kind != opensampl_playlist::Kind::Pattern) continue;
        if (clip.source.size() == 1 && clip.source[0] >= '1' && clip.source[0] <= '8') {
            auto updated=clip;
            updated.source="pattern-"+clip.source;
            if (!canonical.update(clip.id,updated))
                return {false,"Could not canonicalize pattern clip source"};
        }
    }
    auto midi=extractLegacyMidiPatterns(canonical,trackTypes,notes);
    if(!midi.ok)return {false,midi.error};
    auto synced=syncLegacyPlaylist(canonical,trackTypes,midi.patterns);
    if(!synced.ok)return {false,synced.error};
    auto immutable=std::make_shared<const Arrangement>(std::move(synced.arrangement));
    if(!bridge.publishArrangement(std::move(immutable)))
        return {false,"Arrangement snapshot mailbox is full"};
    return {true,{}};
}
} // namespace opensampl_arrangement
