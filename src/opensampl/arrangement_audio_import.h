// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
// Control-thread import coordinator. Call only when the audio callback is stopped.
// Does not perform file I/O on the real-time thread or mutate an active snapshot.
#include "opensampl/arrangement_editor.h"
#include "opensampl/arrangement_transport.h"
#include <string>

namespace opensampl_arrangement {
struct AudioImportRequest {
    int trackId = -1;
    std::string assetId;
    std::string wavPath;
    Tick position = 0;
    Tick duration = 0;
};

// The caller must stop the device callback, not merely pause transport playback.
// The asset ID must be unique per imported file. The caller is responsible for
// publishing the updated arrangement snapshot and persisting the source path.
inline bool importAudioClipWhileStopped(Arrangement& arrangement,
                                        ArrangementTransport& transport,
                                        const AudioImportRequest& request) {
    const auto* track = arrangement.track(request.trackId);
    if (!track || (track->type != TrackType::Audio && track->type != TrackType::Mixed) || request.assetId.empty() ||
        request.wavPath.empty() || request.position < 0 || request.duration <= 0 ||
        transport.isPlaying()) return false;
    // Avoid duplicate source IDs: the mixer asset map does not expose an
    // atomic rollback API, so replacing existing assets here is prohibited.
    for (const auto& clip : arrangement.clips.clips())
        if (clip.kind == opensampl_playlist::Kind::Audio && clip.source == request.assetId)
            return false;
    if (!transport.importWavWhileStopped(request.assetId, request.wavPath)) return false;
    ArrangementEditor editor(arrangement);
    return editor.addAudioClip(request.trackId, request.assetId,
                               request.position, request.duration);
}
} // namespace opensampl_arrangement
