// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "opensampl/opensampl_audio_block.h"
#include "opensampl/arranger_input_capture.h"
#include "opensampl/shared_fx_drive.h"
#include "opensampl/shared_fx_limiter.h"
#include "opensampl/shared_fx_processor.h"
#include "opensampl/shared_fx_time.h"
#include "opensampl/shared_compressor.h"
#include "opensampl/sample_pad_playback.h"
#include "opensampl/arrangement_playback_handoff.h"

using opensampl_audio::ratchetDivisions;

template<class AudioWindowFor, class AddClipBus>
struct OpenSamplApp::ClipMixFrame {
    const std::vector<opensampl_playlist::Clip>& playbackClips;
    const bool& arrangerForBlock;
    const std::shared_ptr<const std::vector<OpenSamplApp::AudioWindow, std::allocator<OpenSamplApp::AudioWindow>>>& playbackWindows;
    const double& audioClipRateDenominator;
    std::array<ReadyAudioClip, 64>& readyAudioClips;
    size_t& readyAudioCount;
    const bool& cacheAudioClips;
    const AudioWindowFor& audioWindowFor;
    const AddClipBus& addClipBus;
    const double& currentArrangerTick;
};

template<class AudioWindowFor, class AddClipBus>
void OpenSamplApp::mixClipFrame(const ClipMixFrame<AudioWindowFor, AddClipBus>& state) {
    namespace routing = opensampl_routing;
    namespace kfx = opensampl_knob_fx;
    // Disk-backed Arranger audio: timeline position determines source position,
    // so starting in the middle of a clip seeks correctly. No file I/O here.
    if (state.arrangerForBlock &&
        playing.load(std::memory_order_relaxed) && state.playbackWindows) {
        const auto mixClip = [&](const auto& clip, const AudioWindow* playbackWindow) {
            const double local = state.currentArrangerTick - double(clip.position);
            if (local < 0.0 || local >= double(clip.length)) return;
            const double sourceTick = opensampl_playlist::audioSourceTick(clip, local);
            if (sourceTick < 0) return;
            const double position = sourceTick * 60.0 * double(playbackWindow->sampleRate) / state.audioClipRateDenominator;
            const int64_t index = int64_t(position) - playbackWindow->firstFrame;
            const auto& pcm = *playbackWindow->pcm;
            if (index < 0 || size_t(index)*2 >= pcm.size()) return;
            const float fraction = float(position - std::floor(position));
            const size_t at = size_t(index)*2;
            const size_t next = std::min(at + 2, pcm.size() - 2);
            // Keep source audio flowing into the channel FX even when the
            // channel is muted or another channel is soloed. The post-FX
            // bus gate below is the single point of mute/solo enforcement.
            // This preserves delay/reverb state during temporary muting.
            const size_t channel=size_t(clip.track);
            const float gain = float(opensampl_playlist::envelope(clip,int64_t(local))) * arrangerGain[channel].load(std::memory_order_relaxed);
            const float pan=arrangerPan[channel].load(std::memory_order_relaxed);
            const float l=(float(pcm[at])*(1.f-fraction) + pcm[next]*fraction)*gain*std::min(1.f,1.f-pan);
            const float r=(float(pcm[at+1])*(1.f-fraction) + pcm[next+1]*fraction)*gain*std::min(1.f,1.f+pan);
            state.addClipBus(channel, l, r);
        };
        if (state.cacheAudioClips) {
            for (size_t i = 0; i < state.readyAudioCount; ++i)
                mixClip(*state.readyAudioClips[i].clip, state.readyAudioClips[i].window);
        } else {
            for (const auto& clip : state.playbackClips)
                if (const auto* window = state.audioWindowFor(clip)) mixClip(clip, window);
        }
    }
}
