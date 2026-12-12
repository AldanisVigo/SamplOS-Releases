// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
// Offline/host arrangement mixer. Audio files must be decoded before calling render().
// No filesystem I/O or heap allocation in the per-sample render path.
#include "opensampl/arrangement_instrument_renderer.h"
#include "opensampl/arrangement_drum_renderer.h"
#include <map>
#include <vector>
#include <string>
#include <cmath>

namespace opensampl_arrangement {
struct AudioAsset {
    int sampleRate=48000;
    std::vector<float> interleavedStereo;
    size_t frames() const { return interleavedStereo.size()/2; }
};
class AudioMixer {
public:
    // Audio-thread callback for per-track processing. Install only while stopped.
    // Invoked once per track per sample, before mute/solo gating. Must not allocate.
    using TrackProcessor = void (*)(void*, int, float&, float&);
    void setTrackProcessorWhileStopped(TrackProcessor callback, void* context) noexcept {
        trackProcessor = callback;
        trackProcessorContext = context;
    }
    using TrackFrame = std::array<std::array<float, 2>, 64>;
    using FrameTap = void (*)(void*, const TrackFrame&);
    void setFrameTapWhileStopped(FrameTap callback, void* context) noexcept {
        frameTap = callback;
        frameTapContext = context;
    }
    using OutputRouter = void (*)(void*, const std::array<std::array<float, 2>, 64>&, float&, float&);
    void setOutputRouterWhileStopped(OutputRouter callback, void* context) noexcept {
        outputRouter = callback;
        outputRouterContext = context;
    }
    // Typed drum post-voice pad/track processing. Install before audio starts.
    // Unlike the track processor, this runs before the drum bus is summed into
    // the track, and receives a stable (trackId, sourcePad) identity.
    void setDrumPadBusProcessorWhileStopped(DrumRenderer::PadBusProcessor callback,
                                            void* context=nullptr) noexcept {
        drums.setPadBusProcessor(callback, context);
    }
    void setSourceDrumPadBusProcessorWhileStopped(DrumRenderer::SourcePadBusProcessor callback,
                                                  void* context=nullptr) noexcept {
        drums.setSourcePadBusProcessor(callback, context);
    }
    void setSampleRate(int rate) { sampleRate=std::max(8000,rate); synth.setSampleRate(float(sampleRate)); drums.setSampleRate(sampleRate); }
    void reset() { synth.reset(); drums.reset(); }
    void setAudioAsset(std::string name, AudioAsset asset) { assets[std::move(name)]=std::move(asset); }
    InstrumentRenderer& instruments() { return synth; }
    DrumRenderer& drumKits() { return drums; }
    // Renders one continuous timeline segment. Caller must supply a validated immutable
    // arrangement and monotonically increasing frame positions for stateful synth playback.
    void render(const Arrangement& a, int64_t startFrame, int frames, double bpm, float* stereo) {
        if(!stereo || frames<=0 || startFrame<0 || bpm<=0)return;
        const double ticksPerFrame=double(ticksPerBeat)*bpm/(60.0*sampleRate);
        for(int i=0;i<frames;++i) {
            const int64_t frame=startFrame+i;
            const double timelineTick = frame * ticksPerFrame;
            const Tick tick = Tick(std::floor(timelineTick));
            const double tickFraction = timelineTick - double(tick);
            const Tick prev=frame?Tick(std::floor((frame-1)*ticksPerFrame)):-1;
            // Dispatch every tick crossed by this sample, including at low sample
            // rates/high BPM. Two passes preserve note-off-before-note-on ordering.
            if(tick>prev) {
                schedule(a,prev+1,tick+1,[&](const Event& e) {
                    if(e.kind==EventKind::NoteOff)synth.dispatch(a,e);
                }, true);
                schedule(a,prev+1,tick+1,[&](const Event& e) {
                    if(e.kind==EventKind::NoteOn){synth.dispatch(a,e);drums.trigger(e,bpm);}
                }, true);
            }
            // Automation values are normalized 0..1; 0.5 means unity gain.
            // Apply to every audio-producing track type, not just audio clips.
            std::array<float,64> automatedGain{};
            automatedGain.fill(1.f);
            for(const auto& lane:a.automation) {
                if(lane.parameter=="track.gain" && lane.trackId>=0 && lane.trackId<64 && !lane.points.empty())
                    automatedGain[size_t(lane.trackId)] *= automationValue(lane,tick)*2.f;
            }
            std::array<std::array<float,2>,64> buses{};
            synth.nextBuses(a,buses,&automatedGain);
            drums.nextBuses(a,buses,&automatedGain,bpm);
            for(const auto& clip:a.clips.clips()) {
                const Track* t=a.track(clip.track);
                if(!t || (t->type!=TrackType::Audio && t->type!=TrackType::Mixed) || t->id<0 || t->id>=64)continue;
                const Tick local=tick-clip.position;
                if(local<0 || local>=clip.length)continue;
                auto asset=assets.find(clip.source);
                if(asset==assets.end() || asset->second.frames()==0)continue;
                const double srcTick=audioSourceTick(clip,double(local) + tickFraction);
                if(srcTick<0)continue;
                // Use whole ticks for clip and loop boundaries, and retain the
                // fractional tick so PCM advances on every rendered frame.
                const double seconds = srcTick * 60.0 /
                    (double(ticksPerBeat) * bpm);
                const double pos=seconds*asset->second.sampleRate;
                const size_t idx=size_t(pos);
                if(idx>=asset->second.frames())continue;
                const size_t idx2=std::min(idx+1,asset->second.frames()-1);
                const float alpha=float(pos-double(idx));
                const auto& pcm=asset->second.interleavedStereo;
                float gain=t->gain*float(envelope(clip,local));
                gain*=automatedGain[size_t(t->id)];
                const float pan=std::clamp(t->pan,-1.f,1.f);
                if (t->id >= 0 && t->id < 64) {
                    buses[size_t(t->id)][0]+=((1-alpha)*pcm[2*idx]+alpha*pcm[2*idx2])*gain*std::sqrt((1-pan)*.5f);
                    buses[size_t(t->id)][1]+=((1-alpha)*pcm[2*idx+1]+alpha*pcm[2*idx2+1])*gain*std::sqrt((1+pan)*.5f);
                }
            }
            if (frameTap) frameTap(frameTapContext, buses);
            float l=0.f,r=0.f;
            for (const auto& track : a.tracks) {
                if (track.id < 0 || track.id >= 64 || track.type == TrackType::Automation) continue;
                auto& bus = buses[size_t(track.id)];
                if (trackProcessor) trackProcessor(trackProcessorContext, track.id, bus[0], bus[1]);
                // Keep the processor fed when a track is muted or another is soloed.
                if (audible(a, track)) { l += bus[0]; r += bus[1]; }
            }
            if (outputRouter) outputRouter(outputRouterContext, buses, l, r);
            stereo[2*i]=l; stereo[2*i+1]=r;
        }
    }
private:
    FrameTap frameTap = nullptr;
    void* frameTapContext = nullptr;
    OutputRouter outputRouter = nullptr;
    void* outputRouterContext = nullptr;
    TrackProcessor trackProcessor=nullptr;
    void* trackProcessorContext=nullptr;
    int sampleRate=48000;
    InstrumentRenderer synth;
    DrumRenderer drums;
    std::map<std::string,AudioAsset> assets;
};
} // namespace opensampl_arrangement
