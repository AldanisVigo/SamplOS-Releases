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

template<class DuckTarget, class ShowsSpectrum, class MeterInstrument, class ApplyKnobFx, class TrackNeedsSignal, class MarkPad, class DuckAndColor, class AddClipBus, class FinishMixStage>
struct OpenSamplApp::PadMixFrame {
    const bool& transportPlaying;
    const bool& looperOwnsClick;
    std::array<uint8_t, 128>& postInsertMask;
    std::array<bool, 128>& postAdvancesInSilence;
    std::array<uint8_t, 128>& externalPadMask;
    std::array<std::array<VoiceInsertSnapshot, padInsertSlots>, 128>& voiceInsertSnapshot;
    const int& duckSource;
    const bool& duckActive;
    const DuckTarget& duckTarget;
    const int& meteredInstrument;
    int& instrumentDisplayBus;
    const bool& instrumentFxAnalyzing;
    const int& instrumentAnalyzedSlot;
    const bool& trackFxAnalyzing;
    const ShowsSpectrum& showsSpectrum;
    const MeterInstrument& meterInstrument;
    std::array<std::array<std::shared_ptr<FxTimeState>, padInsertSlots>, 128>& timeStates;
    const bool& sequenceMonitorForBlock;
    const float& effectTempo;
    uint32_t& activeInstrumentBuses;
    const bool& arrangerForBlock;
    std::array<int, opensampl_knob_fx::knobCount>& knobFxPadTargets;
    std::array<bool, opensampl_knob_fx::knobCount>& knobPadCanTail;
    std::array<int8_t, 128>& knobFxPadSlot;
    std::array<float, 128>& processedSequencePadL;
    std::array<float, 128>& processedSequencePadR;
    const int& sampleEqPad;
    const int& analyzedPad;
    const int& analyzedSlot;
    const bool& padEqAnalyzer;
    VoiceInsertMeters& insertMeters;
    const float& gainBoost;
    const float& driveNorm;
    const float& filterCoeff;
    const ApplyKnobFx& applyKnobFx;
    const TrackNeedsSignal& trackNeedsSignal;
    std::array<std::array<opensampl_routing::Stereo, opensampl_knob_fx::knobCount>, arrangerTrackCount>& knobFxTrackBus;
    const MarkPad& markPad;
    uint32_t& touchedKnobTracks;
    int& transportPattern;
    float& left;
    float& right;
    std::array<float, 128>& padMixL;
    std::array<float, 128>& padMixR;
    std::array<uint64_t, 2>& activePadMask;
    float& duckPeak;
    float& sampleEqMono;
    bool& hasProcessedSequencePads;
    const DuckAndColor& duckAndColor;
    const double& lfoBeatsPerFrame;
    const AddClipBus& addClipBus;
    const FinishMixStage& finishMixStage;
};

template<class DuckTarget, class ShowsSpectrum, class MeterInstrument, class ApplyKnobFx, class TrackNeedsSignal, class MarkPad, class DuckAndColor, class AddClipBus, class FinishMixStage>
void OpenSamplApp::mixPadFrame(const PadMixFrame<DuckTarget, ShowsSpectrum, MeterInstrument, ApplyKnobFx, TrackNeedsSignal, MarkPad, DuckAndColor, AddClipBus, FinishMixStage>& state) {
    namespace routing = opensampl_routing;
    namespace kfx = opensampl_knob_fx;
    // New effects process the summed pad signal once per output frame and
    // retain their independent histories through overlapping pad strikes.
    for (auto pending = activeExtendedPadBuses; pending; pending &= pending - 1) {
        const auto index = unsigned(__builtin_ctzll(pending));
        auto& bus = extendedPadBuses[index];
        if (mixFxStopped || bus.tail <= 0 || (bus.track >= 0 && !state.arrangerForBlock) ||
            (state.sequenceMonitorForBlock && bus.track >= 0 && bus.sequence == state.transportPattern)) {
            bus.release(extendedPadFx);
            activeExtendedPadBuses &= ~(uint64_t(1) << index);
            continue;
        }
        float l = std::exchange(bus.left, 0.f), r = std::exchange(bus.right, 0.f);
        bus.process(extendedPadFx, float(audio_rate), state.effectTempo, instrumentMixerBlock, state.transportPlaying,
            &arrangerSidechainFrame, l, r);
        --bus.tail;
        const auto pad = unsigned(bus.pad);
        if (bus.track >= 0) {
            if (state.duckActive) {
                if (int(pad) == state.duckSource) state.duckPeak = std::max(state.duckPeak, std::max(std::abs(l), std::abs(r)));
                else if (state.duckTarget(pad)) state.duckAndColor(l, r);
            }
            const auto track = size_t(bus.track);
            const int target = state.knobFxPadSlot[pad];
            if (target >= 0) {
                auto& targetBus = state.knobFxTrackBus[track][size_t(target)];
                targetBus.l += l; targetBus.r += r;
                state.touchedKnobTracks |= uint32_t(1) << track;
                if (state.knobPadCanTail[size_t(target)]) knobFxTrackTail[track][size_t(target)] = 2 * audio_rate;
            } else {
                const float gain = arrangerGain[track].load(std::memory_order_relaxed);
                const float pan = arrangerPan[track].load(std::memory_order_relaxed);
                state.addClipBus(track, l * gain * std::min(1.f, 1.f - pan), r * gain * std::min(1.f, 1.f + pan));
            }
        } else {
            state.markPad(state.activePadMask, pad);
            if (bus.saved) {
                state.hasProcessedSequencePads = true;
                state.processedSequencePadL[pad] += l; state.processedSequencePadR[pad] += r;
            } else { state.padMixL[pad] += l; state.padMixR[pad] += r; }
        }
    }
    ++sampleLfoFrame;
    sampleLfoBeats += state.lfoBeatsPerFrame;
    // Fade a stolen instrument's last dry sample through its own chain.
    // Sending it straight to the track would bypass gain staging and FX.
    for (unsigned index = 0; index < stolenVoiceTailCount;) {
        auto& tail = stolenVoiceTails[index];
        if (tail.instrumentBus < 0) {
            ++index;
            continue;
        }
        auto& bus = instrumentMixerBuses[size_t(tail.instrumentBus)];
        if (bus.sequence == tail.instrumentSequence && bus.track == (tail.track >= 0 ? tail.track : -1)) {
            const float gain = float(tail.frames--) / float(stealFadeFrames);
            bus.left += tail.left * gain;
            bus.right += tail.right * gain;
            bus.lastInputFrame = instrumentMixerFrame;
            bus.tail = std::max(bus.tail, 1u);
            state.activeInstrumentBuses |= uint32_t(1) << unsigned(tail.instrumentBus);
        } else {
            tail.frames = 0;
        }
        if (!tail.frames) tail = stolenVoiceTails[--stolenVoiceTailCount];
        else ++index;
    }
    for (uint32_t pending = state.activeInstrumentBuses; pending; pending &= pending - 1) {
        const auto index = unsigned(__builtin_ctz(pending));
        auto& bus = instrumentMixerBuses[index];
        if (bus.track >= 0 && (!state.arrangerForBlock || !state.trackNeedsSignal(bus.track))) {
            bus.chain.clearTails();
            bus.tail = 0;
            state.activeInstrumentBuses &= ~(uint32_t(1) << index);
            bus.left = bus.right = 0.f;
            continue;
        }
        float l = std::exchange(bus.left, 0.f), r = std::exchange(bus.right, 0.f);
        bus.chain.visualizedSlot = state.instrumentFxAnalyzing && bus.sequence == state.meteredInstrument ? state.instrumentAnalyzedSlot : -1;
        bus.chain.processPrepared(l, r, float(audio_rate));
        state.meterInstrument(bus.sequence, l, r);
        if (state.instrumentFxAnalyzing && bus.sequence == state.meteredInstrument) {
            state.instrumentDisplayBus = int(index);
            if (state.showsSpectrum(int(bus.chain.slots[size_t(state.instrumentAnalyzedSlot)].type))) {
                eqAnalyzerAudio[eqAnalyzerCursor++ & (eqAnalyzerSize - 1)].store(.5f * (l + r), std::memory_order_relaxed);
            }
        }
        if (!--bus.tail) state.activeInstrumentBuses &= ~(uint32_t(1) << index);
        if (bus.track >= 0) {
            const auto row = size_t(bus.track);
            const float gain = arrangerGain[row].load(std::memory_order_relaxed);
            const float pan = arrangerPan[row].load(std::memory_order_relaxed);
            state.addClipBus(row, l * gain * std::min(1.f, 1.f - pan), r * gain * std::min(1.f, 1.f + pan));
        } else {
            state.left += l;
            state.right += r;
        }
    }
    state.finishMixStage(0);
    state.touchedKnobTracks |= knobFxTailTracks;
    knobFxTailTracks = 0;
    while (state.touchedKnobTracks) {
        const size_t track = size_t(__builtin_ctz(state.touchedKnobTracks));
        state.touchedKnobTracks &= state.touchedKnobTracks - 1;
        const float gain = arrangerGain[track].load(std::memory_order_relaxed);
        const float pan = arrangerPan[track].load(std::memory_order_relaxed);
        for (size_t target = 0; target < state.knobFxPadTargets.size(); ++target) {
            auto& bus = state.knobFxTrackBus[track][target];
            auto& tail = knobFxTrackTail[track][target];
            if (!state.knobPadCanTail[target]) tail = 0;
            if (state.knobFxPadTargets[target] >= 0 && (bus.l != 0.f || bus.r != 0.f || tail)) {
                state.applyKnobFx(state.knobFxPadTargets[target], knobFxTrackPads[track], bus.l, bus.r);
                if (tail && --tail) knobFxTailTracks |= uint32_t(1) << track;
                state.addClipBus(track, bus.l * gain * std::min(1.f, 1.f-pan), bus.r * gain * std::min(1.f, 1.f+pan));
            }
            bus = {};
        }
    }
    for (unsigned index = 0; index < stolenVoiceTailCount;) {
        auto& tail = stolenVoiceTails[index];
        if (tail.instrumentBus >= 0) {
            ++index;
            continue;
        }
        const float gain = float(tail.frames--) / float(stealFadeFrames);
        if (tail.track >= 0) {
            state.addClipBus(size_t(tail.track), tail.left * gain, tail.right * gain);
        } else if (tail.track == -2) {
            state.left += tail.left * gain;
            state.right += tail.right * gain;
        } else {
            state.markPad(state.activePadMask, tail.pad);
            state.padMixL[tail.pad] += tail.left * gain;
            state.padMixR[tail.pad] += tail.right * gain;
        }
        if (!tail.frames) tail = stolenVoiceTails[--stolenVoiceTailCount];
        else ++index;
    }
    // Post-voice processors ring out until transport STOP.
    if (!mixFxStopped) for (unsigned word = 0; word < state.activePadMask.size(); ++word) {
        for (auto pending = state.activePadMask[word]; pending; pending &= pending - 1) {
            const unsigned pad = word * 64u + unsigned(__builtin_ctzll(pending));
            float l = state.padMixL[pad], r = state.padMixR[pad];
            unsigned mask = state.postInsertMask[pad];
            if (mask && !state.postAdvancesInSilence[pad] && !postPadHasSignal[pad]) {
                if (l != 0.f || r != 0.f) postPadHasSignal[pad] = true;
                else mask = 0;
            } else if (mask && (l != 0.f || r != 0.f)) postPadHasSignal[pad] = true;
            for (unsigned slots = mask; slots; slots &= slots - 1) {
                const size_t slotIndex = size_t(__builtin_ctz(slots));
                const auto& settings = state.voiceInsertSnapshot[pad][slotIndex];
                const int type = settings.type;
                const float amountFx = std::clamp(settings.amount, 0.0f, 1.0f);
                const float mix = std::clamp(settings.wet, 0.0f, 1.0f);
                const float dryL = l, dryR = r;
                if (type == 16) { // Shared stereo-linked gate on the pad insert bus.
                    opensampl_fx::processGate(l, r, insertGateState[pad][slotIndex], amountFx);
                } else if (type == 17) { // Shared stereo-linked de-esser on the pad insert bus.
                    opensampl_fx::processDeEsserWithCoefficient(l, r, insertDeEsserState[pad][slotIndex], settings.prepared->deEsserCoefficient, amountFx);
                } else if (type == 15) { // Six cascaded stereo peaking biquads (transposed direct form II).
                    for (int band=0;band<6;++band) {
                        const auto [b0,b1,b2,a1,a2] = settings.prepared->eq[size_t(band)];
                        auto& st=eq6State[pad][slotIndex][size_t(band)];
                        const float yl=b0*l+st.z1L;
                        st.z1L=b1*l-a1*yl+st.z2L; st.z2L=b2*l-a2*yl;
                        const float yr=b0*r+st.z1R;
                        st.z1R=b1*r-a1*yr+st.z2R; st.z2R=b2*r-a2*yr;
                        l=yl; r=yr;
                    }
                } else if (type == 11) { // Linked peak limiter, ~2ms attack / 80ms release.
                    auto& env = insertLimiterEnvelope[pad][slotIndex];
                    const auto& cached = *settings.prepared;
                    opensampl_fx::ProcessorState processorState {env};
                    opensampl_fx::ProcessorParameters processorParams {};
                    processorParams.ceiling = cached.limiterCeiling;
                    processorParams.limiterAttack = 1.0f / (0.002f * float(audio_rate));
                    processorParams.limiterRelease = cached.limiterRelease;
                    opensampl_fx::processShared(opensampl_fx::Effect::Limiter,
                        l, r, processorState, processorParams);
                    env = processorState.envelope;
                } else if (type == 12) { // Equal-power auto-pan, ~0.15-8Hz.
                    auto& timeState = state.timeStates[pad][slotIndex];
                    if (!timeState) continue;
                    timeState->phase += settings.prepared->autoPanStep;
                    if (timeState->phase >= 1.0f) timeState->phase -= 1.0f;
                    const float depth = settings.timeExtras[0];
                    const float p = std::sin(6.28318530718f * timeState->phase)*depth;
                    const float gl = std::sqrt(std::max(0.0f, (1.0f - p) * 0.5f));
                    const float gr = std::sqrt(std::max(0.0f, (1.0f + p) * 0.5f));
                    const float mono = (l + r) * 0.5f;
                    l = mono * gl * 1.41421356f;
                    r = mono * gr * 1.41421356f;
                } else { // Feedback delay / diffuse multitap reverb.
                    auto& timeState = state.timeStates[pad][slotIndex];
                    if (!timeState) continue;
                    opensampl_fx::processTimeFx(type == 14, l, r, *timeState,
                        float(audio_rate), amountFx,
                        settings.timeExtras[0],
                        settings.timeExtras[1],
                        settings.timeExtras[2]);
                }
                if (!state.trackFxAnalyzing && !state.instrumentFxAnalyzing && int(pad) == state.analyzedPad && int(slotIndex) == state.analyzedSlot)
                    state.insertMeters.measure(dryL, dryR, l, r, mix);
                l = dryL + (l - dryL) * mix;
                r = dryR + (r - dryR) * mix;
                if (type == 11 && int(pad) == state.analyzedPad && int(slotIndex) == state.analyzedSlot) {
                    const float before = std::max(std::abs(dryL), std::abs(dryR));
                    const float after = std::max(std::abs(l), std::abs(r));
                    if (before > 1.e-5f) state.insertMeters.limiterReduction = std::max(state.insertMeters.limiterReduction, 1.f - after / before);
                }
            }
            if (state.hasProcessedSequencePads) {
                l += std::exchange(state.processedSequencePadL[pad], 0.f);
                r += std::exchange(state.processedSequencePadR[pad], 0.f);
            }
            for (unsigned pendingFx = state.externalPadMask[pad]; pendingFx; pendingFx &= pendingFx - 1) {
                const auto fx = size_t(__builtin_ctz(pendingFx));
                const auto& settings = state.voiceInsertSnapshot[pad][fx];
                const auto& plugin = settings.plugin;
                plugin.process(plugin.context, l, r, std::clamp(settings.wet, 0.f, 1.f), state.effectTempo, state.transportPlaying);
            }
            if (state.knobFxPadSlot[pad] >= 0)
                state.applyKnobFx(int(pad), knobFxPads, l, r);
            // Tap the selected pad AFTER its insert chain (before master FX).
            // Capture only while its EQ 6 detail screen is open.
            if (state.padEqAnalyzer && int(pad) == state.analyzedPad) {
                eqAnalyzerAudio[eqAnalyzerCursor & (eqAnalyzerSize-1)]
                    .store(0.5f*(l+r), std::memory_order_relaxed);
                ++eqAnalyzerCursor;
                eqAnalyzerWrite.store(eqAnalyzerCursor, std::memory_order_release);
            }
            if (state.duckActive) {
                if (int(pad) == state.duckSource) state.duckPeak = std::max(state.duckPeak, std::max(std::abs(l), std::abs(r)));
                else if (state.duckTarget(pad)) state.duckAndColor(l, r);
            }
            state.left += l;
            state.right += r;
        }
    }
    if (state.sampleEqPad >= 0)
        sampleEqAnalyzerAudio[sampleEqAnalyzerCursor++ & (eqAnalyzerSize - 1)].store(state.sampleEqMono, std::memory_order_relaxed);
    state.left = std::tanh(state.left * state.gainBoost) / state.driveNorm;
    state.right = std::tanh(state.right * state.gainBoost) / state.driveNorm;
    filterL += state.filterCoeff * (state.left - filterL);
    filterR += state.filterCoeff * (state.right - filterR);
    state.left = filterL; state.right = filterR;
    if (state.looperOwnsClick) clickSamplesLeft = 0;
    if (clickSamplesLeft > 0) {
        const float progress = float(clickSamplesLeft) / float(std::max(1u, audio_rate / 45));
        const float click = std::sin(float(clickPhase)) * progress * (clickAccent ? 0.32f : 0.22f);
        state.left += click;
        state.right += click;
        clickPhase += 6.283185307179586 * (clickAccent ? 1450.0 : 1000.0) / double(audio_rate);
        --clickSamplesLeft;
    }
}
