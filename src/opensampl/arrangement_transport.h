// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
// Audio-thread-owned transport for the typed arrangement mixer.
// This is a host-tested integration adapter; it is not yet connected to
// OpenSamplApp::render() or the physical MPC transport.
#include "opensampl/arrangement_audio_mixer.h"
#include "opensampl/arrangement_wav_loader.h"
#include <algorithm>
#include <cstdint>
#include <memory>

namespace opensampl_arrangement {
class ArrangementTransport {
public:
    explicit ArrangementTransport(int rate=48000) { setSampleRate(rate); }
    void setSampleRate(int rate) {
        sampleRate=std::max(8000,rate);
        mixer.setSampleRate(sampleRate);
        resetPlayback();
    }
    void setBpm(double value) { if (std::isfinite(value) && value>=20.0 && value<=400.0) bpm=value; }
    // Must be called while the audio callback is stopped or via a safe
    // handoff on the control thread; never mutate Arrangement during render.
    void setArrangement(std::shared_ptr<const Arrangement> value) {
        arrangement=std::move(value);
        arrangementView=arrangement.get();
        resetPlayback();
    }
    // Audio-thread-only pointer handoff; caller guarantees immutable lifetime.
    void setArrangementView(const Arrangement* value) noexcept {
        arrangementView=value;
        resetPlayback();
    }
    AudioMixer& audioMixer() { return mixer; }
    // Control/setup thread only, while the audio callback is stopped.
    // Decode completely before registering: never perform file I/O in process().
    // A failed import leaves any previously registered asset untouched.
    bool importWavWhileStopped(const std::string& assetId, const std::string& path,
                               size_t maxFrames=48000u*60u*30u) {
        if (playing || assetId.empty()) return false;
        AudioAsset decoded;
        if (!loadWavAsset(path, decoded, maxFrames)) return false;
        mixer.setAudioAsset(assetId, std::move(decoded));
        return true;
    }
    void play() { playing=true; }
    void stop() { playing=false; resetPlayback(); }
    void pause() { playing=false; }
    bool isPlaying() const { return playing; }
    int64_t positionFrames() const { return framePosition; }
    void seek(int64_t frame) { framePosition=std::max<int64_t>(0,frame); mixer.reset(); }
    // Fill, rather than accumulate, to avoid leaking stale audio when paused.
    // The caller owns an interleaved stereo buffer of at least 2*frames floats.
    void process(float* output, int frames) {
        if (!output || frames<=0) return;
        std::fill_n(output,size_t(frames)*2,0.f);
        if (!playing || !arrangementView) return;
        // Split before signed frame counter overflow. No heap allocation here.
        const int64_t room=INT64_MAX-framePosition;
        if (room<frames) { playing=false; return; }
        mixer.render(*arrangementView,framePosition,frames,bpm,output);
        framePosition+=frames;
    }
private:
    void resetPlayback() { framePosition=0; mixer.reset(); }
    AudioMixer mixer;
    std::shared_ptr<const Arrangement> arrangement;
    const Arrangement* arrangementView=nullptr;
    int sampleRate=48000;
    double bpm=120.0;
    int64_t framePosition=0;
    bool playing=false;
};
} // namespace opensampl_arrangement
