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

template<class DuckAndColor>
struct OpenSamplApp::TrackMixFrame {
    const int& bounceTrack;
    const bool& groupBounce;
    float& groupPeak;
    AudioBlock& bouncedAudio;
    const bool& alignedForBlock;
    const int& duckTrackSource;
    const uint32_t& duckTrackTargets;
    const bool& duckActive;
    const bool& arrangerForBlock;
    const opensampl_routing::Routing& routingState;
    const bool& routeMix;
    std::array<float, arrangerTrackCount>& trackPeakL;
    std::array<float, arrangerTrackCount>& trackPeakR;
    std::array<float, opensampl_routing::buses>& busPeakL;
    std::array<float, opensampl_routing::buses>& busPeakR;
    int& trackEqAnalyzer;
    uint32_t& mixTrackMask;
    uint32_t& trackSilentFxMask;
    uint32_t& trackServiceMask;
    opensampl_routing::Frame& routed;
    unsigned int& frame;
    float& left;
    float& right;
    float& duckPeak;
    const DuckAndColor& duckAndColor;
    std::array<float, arrangerTrackCount>& clipBusL;
    std::array<float, arrangerTrackCount>& clipBusR;
    uint32_t& activeTrackMask;
};

template<class DuckAndColor>
void OpenSamplApp::mixTrackFrame(const TrackMixFrame<DuckAndColor>& state) {
    namespace routing = opensampl_routing;
    namespace kfx = opensampl_knob_fx;
    // Process each active track once per frame. Tracks with inserts remain
    // scheduled through silence so their delay and reverb tails can ring.
    if (!mixFxStopped && state.arrangerForBlock) {
        if (state.duckActive && state.duckTrackSource >= 0) {
            const size_t key = size_t(state.duckTrackSource);
            state.duckPeak = std::max(std::abs(state.clipBusL[key]), std::abs(state.clipBusR[key]));
        }
        if (state.routeMix) state.routed = {};
        for (uint32_t remaining = arrangerSidechainSources; remaining; remaining &= remaining - 1) {
            const size_t key = size_t(__builtin_ctz(remaining));
            arrangerSidechainFrame[key] = std::max(std::abs(state.clipBusL[key]), std::abs(state.clipBusR[key]));
        }
        float stemL = 0.f, stemR = 0.f;
        for (uint32_t pending = state.mixTrackMask & state.activeTrackMask; pending; pending &= pending - 1) {
            const size_t channel = size_t(__builtin_ctz(pending));
            const bool audible = state.routingState.sourceEnabled[channel];
            // Pattern voices and audio clips share the same track FX bus.
            float fxL=state.clipBusL[channel], fxR=state.clipBusR[channel];
            auto& chain = arrangerChannelFx[channel];
            if (chain.hasActiveSlots) {
                const uint32_t bit = uint32_t(1) << channel;
                const bool hasInput = fxL != 0.f || fxR != 0.f;
                if (hasInput && chain.silenceSensitiveSlots)
                    state.trackSilentFxMask |= bit;
                if (state.trackSilentFxMask & bit) state.trackServiceMask |= bit;
                if (hasInput || (state.trackSilentFxMask & bit))
                    chain.processPrepared(fxL, fxR, float(audio_rate));
            }
            if (state.duckActive && int(channel) != state.duckTrackSource && (state.duckTrackTargets & (uint32_t(1) << channel)))
                state.duckAndColor(fxL, fxR);
            if (state.bounceTrack >= 0) {
                stemL += fxL;
                stemR += fxR;
            }
            if (state.alignedForBlock) alignedWriter.tap(channel, state.frame, fxL, fxR);
            if (state.trackEqAnalyzer == int(channel)) {
                eqAnalyzerAudio[eqAnalyzerCursor & (eqAnalyzerSize-1)].store(.5f*(fxL+fxR),std::memory_order_relaxed);
                ++eqAnalyzerCursor;
            }
            constexpr float peakDecay = .999f;
            if (fxL != 0.f || fxR != 0.f) state.trackServiceMask |= uint32_t(1) << channel;
            state.trackPeakL[channel] = std::max(audible ? std::abs(fxL) : 0.f, state.trackPeakL[channel] * peakDecay);
            state.trackPeakR[channel] = std::max(audible ? std::abs(fxR) : 0.f, state.trackPeakR[channel] * peakDecay);
            if (state.routeMix) state.routed.addTrack(state.routingState, channel, fxL, fxR);
            else if (audible) { state.left+=fxL; state.right+=fxR; }
        }
        if (state.bounceTrack >= 0) {
            if (state.groupBounce) state.groupPeak = std::max({state.groupPeak, std::abs(stemL), std::abs(stemR)});
            const double headroom = state.groupBounce ? mixBounceHeadroom : 1.;
            const double scale = 2147483647.0;
            state.bouncedAudio[2 * state.frame] = int32_t(std::clamp(double(stemL) / headroom, -1., 1.) * scale);
            state.bouncedAudio[2 * state.frame + 1] = int32_t(std::clamp(double(stemR) / headroom, -1., 1.) * scale);
        }
        if (state.routeMix) {
            state.routed.finish(state.routingState, [&](size_t bus, float& l, float& r) {
                const size_t channel = routing::legacyFxChannels + bus;
                arrangerChannelFx[channel].processPrepared(l, r, float(audio_rate));
                if (state.trackEqAnalyzer == int(channel))
                    eqAnalyzerAudio[eqAnalyzerCursor++ & (eqAnalyzerSize - 1)].store(.5f * (l + r), std::memory_order_relaxed);
            });
            if (state.alignedForBlock) {
                for (size_t i = 0; i < routing::returns; ++i) {
                    const auto index = routing::subs + i;
                    const auto& control = state.routingState.bus[index];
                    if (control.hasEffects && !control.muted && (!state.routingState.soloReturn || control.solo)) {
                        const auto& signal = state.routed.bus[index];
                        alignedWriter.tap(opensampl_export::AlignedWriter::returnBase + i, state.frame, signal.l, signal.r);
                    }
                }
            }
            if (usbTracksActive) writeUsbTrackFrame(state.routed, state.frame);
            state.left += state.routed.master.l;
            state.right += state.routed.master.r;
            for (size_t bus = 0; bus < state.routed.bus.size(); ++bus) {
                state.busPeakL[bus] = std::max(state.busPeakL[bus], std::abs(state.routed.bus[bus].l));
                state.busPeakR[bus] = std::max(state.busPeakR[bus], std::abs(state.routed.bus[bus].r));
            }
        }
    }
}
