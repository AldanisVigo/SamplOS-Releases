// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
// Prepare all audio clip assets before enabling the typed arrangement callback.
// Control/setup thread ONLY, with the device audio callback stopped.
#include "opensampl/arrangement_transport.h"
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace opensampl_arrangement {
struct AssetPreflightResult {
    bool ok = false;
    size_t loaded = 0;
    std::string failedSource;
};

// Audio clip sources currently contain filesystem paths. Decode every unique
// source first, then register the complete batch. A malformed/missing file
// cannot leave the mixer half-populated. Existing assets are not removed.
// Never invoke while the device callback is running, even if paused.
inline AssetPreflightResult prepareArrangementAudioWhileStopped(
    const Arrangement& arrangement, ArrangementTransport& transport,
    size_t maxFramesPerAsset = 48000u * 60u * 5u,
    size_t maxTotalFrames = 48000u * 60u * 15u) {
    AssetPreflightResult result;
    if (transport.isPlaying()) return result;
    std::map<std::string, AudioAsset> staged;
    size_t totalFrames = 0;
    for (const auto& clip : arrangement.clips.clips()) {
        if (clip.kind != opensampl_playlist::Kind::Audio) continue;
        const auto* track = arrangement.track(clip.track);
        if (!track || (track->type != TrackType::Audio && track->type != TrackType::Mixed) || clip.source.empty()) {
            result.failedSource = clip.source;
            return result;
        }
        if (staged.find(clip.source) != staged.end()) continue;
        AudioAsset decoded;
        if (!loadWavAsset(clip.source, decoded, maxFramesPerAsset) ||
            decoded.frames() > maxTotalFrames - totalFrames) {
            result.failedSource = clip.source;
            return result;
        }
        totalFrames += decoded.frames();
        staged.emplace(clip.source, std::move(decoded));
    }
    result.loaded = staged.size();
    for (auto& entry : staged)
        transport.audioMixer().setAudioAsset(entry.first, std::move(entry.second));
    result.ok = true;
    return result;
}
} // namespace opensampl_arrangement
