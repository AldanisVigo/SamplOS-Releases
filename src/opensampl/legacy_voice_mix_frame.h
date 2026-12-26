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

template<class RefreshExtendedBus, class DuckTarget, class MeterInstrument, class RackHasSignal, class ConfigureInstrumentBus, class TrackNeedsSignal, class VoiceClip, class MarkPad, class DuckAndColor, class AddClipBus>
struct OpenSamplApp::VoiceMixFrame {
    const int& looperInstrumentSequence;
    const std::shared_ptr<const opensampl_instruments::Assignment>& looperInstrument;
    std::array<std::array<float, 3>, 128>& voiceEqGains;
    std::array<bool, 128>& voiceEqReady;
    std::array<uint8_t, 128>& voiceInsertMask;
    std::array<uint8_t, 128>& extendedPadMask;
    std::array<std::array<VoiceInsertSnapshot, padInsertSlots>, 128>& voiceInsertSnapshot;
    const RefreshExtendedBus& refreshExtendedBus;
    const VoicePadControls& voicePadControls;
    const float& voiceEqLowCoeff;
    const float& voiceEqHighCoeff;
    const int& duckSource;
    const bool& duckActive;
    const DuckTarget& duckTarget;
    std::array<float, 128>& blockPeakL;
    std::array<float, 128>& blockPeakR;
    const MeterInstrument& meterInstrument;
    const bool& sequenceMonitorForBlock;
    const float& effectTempo;
    const RackHasSignal& rackHasSignal;
    const ConfigureInstrumentBus& configureInstrumentBus;
    uint32_t& activeInstrumentBuses;
    const bool& arrangerForBlock;
    bool& anySolo;
    std::array<bool, opensampl_knob_fx::knobCount>& knobPadCanTail;
    std::array<int8_t, 128>& knobFxPadSlot;
    std::array<float, 128>& processedSequencePadL;
    std::array<float, 128>& processedSequencePadR;
    const int& sampleEqPad;
    VoiceInsertMeters& insertMeters;
    const bool& livePadMixer;
    const int& playingPadKit;
    const TrackNeedsSignal& trackNeedsSignal;
    std::array<std::array<opensampl_routing::Stereo, opensampl_knob_fx::knobCount>, arrangerTrackCount>& knobFxTrackBus;
    const VoiceClip& voiceClip;
    std::array<InstrumentVoiceRoute, std::tuple_size<decltype(OpenSamplApp::voices)>::value>& instrumentRoutes;
    const MarkPad& markPad;
    uint32_t& touchedKnobTracks;
    int& transportPattern;
    unsigned int& frame;
    float& left;
    float& right;
    std::array<float, 128>& padMixL;
    std::array<float, 128>& padMixR;
    std::array<uint64_t, 2>& activePadMask;
    float& sampleEqMono;
    float& duckPeak;
    bool& hasProcessedSequencePads;
    const DuckAndColor& duckAndColor;
    float& looperInstrumentL;
    float& looperInstrumentR;
    const double& lfoBeatsPerFrame;
    const AddClipBus& addClipBus;
    const double& currentArrangerTick;
};

template<class RefreshExtendedBus, class DuckTarget, class MeterInstrument, class RackHasSignal, class ConfigureInstrumentBus, class TrackNeedsSignal, class VoiceClip, class MarkPad, class DuckAndColor, class AddClipBus>
void OpenSamplApp::mixVoiceFrame(const VoiceMixFrame<RefreshExtendedBus, DuckTarget, MeterInstrument, RackHasSignal, ConfigureInstrumentBus, TrackNeedsSignal, VoiceClip, MarkPad, DuckAndColor, AddClipBus>& state) {
    namespace routing = opensampl_routing;
    namespace kfx = opensampl_knob_fx;
    for (unsigned activeIndex = 0; activeIndex < activeVoiceCount; ++activeIndex) {
        const unsigned voiceIndex = activeVoiceIndices[activeIndex];
        auto& voice = voices[voiceIndex];
        const unsigned pad = voice.pad;
        const auto& control = state.voicePadControls[pad];
        const PadAssignment* sound = voice.soundKit ? &(*voice.soundKit)[pad] : nullptr;
        if (!voice.active || (!voice.sample && !voice.instrument)) continue;
        const bool useSavedMixer = sound && !(state.livePadMixer && voice.soundSequence == state.playingPadKit);
        if (!voice.instrument && ((useSavedMixer ? sound->muted : slots[pad].muted.load(std::memory_order_relaxed)) ||
            (state.anySolo && !solo[pad].load(std::memory_order_relaxed)))) {
            voice.active = false;
            continue;
        }
        const auto* patternClip = voice.arrangerClipId ? state.voiceClip(voiceIndex) : nullptr;
        if (patternClip && patternClip->muted) {
            retireVoice(voiceIndex, true);
            continue;
        }
        if (voice.arrangerClipId &&
            (!state.arrangerForBlock || !state.trackNeedsSignal(voice.arrangerTrack) || !patternClip ||
             (state.sequenceMonitorForBlock && voice.soundSequence == state.transportPattern))) {
            voice.active = false;
            opensampl_knob_fx::ExternalFx::stopInstrument(voice.pluginVoice);
            if (voice.instrument) {
                voice.xland.reset();
                voice.instrument.reset();
            }
            releaseArrangerPadTimeFx(voice);
            continue;
        }
        const auto& slot = slots[pad];
        const double stretch = voice.chop ? 1.0 : sound ? sound->stretch : control.stretch;
        const double ageSeconds = voice.age / double(audio_rate);
        const float basePan = (useSavedMixer ? sound->pan : control.pan) + voice.notePan;
        // A live voice can follow edits to its own kit. Once another
        // sequence is selected, keep the sounding pad's captured settings.
        const bool liveLfo = !voice.chop && !voice.instrument && !sound &&
            voice.lfoSequence == state.playingPadKit;
        const auto lfo = liveLfo ? readPadLfo(slot) : voice.lfo;
        const float depth = lfo.depth;
        const int modTarget = lfo.target;
        float modulation = 0.f;
        if (depth > 0.f) {
            const double cycles = opensampl_sample_lfo::cycles(lfo.rate, lfo.division,
                lfo.free ? double(sampleLfoFrame - voice.lfoOrigin.frame) / audio_rate : ageSeconds,
                lfo.free ? sampleLfoBeats - voice.lfoOrigin.beats : voice.lfoBeats);
            modulation = depth * opensampl_sample_lfo::value(lfo.shape, cycles);
        }
        const float pan = std::clamp(basePan +
            (modTarget == opensampl_sample_lfo::Pan ? modulation / 12.f : 0.f), -1.f, 1.f);
        const float padGain = useSavedMixer ? sound->gain : control.gain;
        float voiceL = 0.f, voiceR = 0.f;
        bool sourceEnded = false;
        if (!renderVoiceSource(voice, control, sound, state.frame, state.effectTempo, stretch, ageSeconds,
                               padGain, voiceL, voiceR, sourceEnded)) continue;
        if (modTarget == opensampl_sample_lfo::Cutoff && depth > 0.f)
            voice.lfoFilter.process(voiceL, voiceR, modulation, depth, float(audio_rate));
        voice.age += 1.0;
        voice.lfoBeats += state.lfoBeatsPerFrame;
        float clipEnvelope = voice.arrangerClipId == 0 ? 1.f : 0.f;
        const bool routed = state.arrangerForBlock && voice.arrangerTrack >= 0 &&
            voice.arrangerTrack < arrangerTrackCount;
        if (routed && patternClip) {
            const int64_t localTick = int64_t(std::floor(state.currentArrangerTick - double(patternClip->position)));
            clipEnvelope = float(opensampl_playlist::envelope(*patternClip, localTick));
        }
        if (voice.instrument) {
            const int track = routed ? voice.arrangerTrack : -1;
            const int sequence = voice.instrumentSequence;
            const float l = voiceL * clipEnvelope * (1.f - std::max(0.f, voice.notePan));
            const float r = voiceR * clipEnvelope * (1.f + std::min(0.f, voice.notePan));
            // Tap live notes before shared mixer inserts, where Arranger
            // playback can share the same instrument and track.
            if (sequence == state.looperInstrumentSequence && voice.instrument == state.looperInstrument &&
                !voice.arrangerClipId && (!voice.sequenced || voice.externalNote >= 0 || voice.synthLevelKey >= 0)) {
                state.looperInstrumentL += l;
                state.looperInstrumentR += r;
            }
            const auto& rack = voice.instrument->mixerInserts;
            auto& route = state.instrumentRoutes[voiceIndex];
            if (route.instrument != voice.instrument.get() || route.track != track)
                route = {voice.instrument.get(), track, -1, state.rackHasSignal(rack)};
            auto* bus = route.bus < 0 ? nullptr : &instrumentMixerBuses[size_t(route.bus)];
            if (bus && (bus->sequence != sequence || bus->track != track)) bus = nullptr;
            if (!bus && route.inserts) {
                auto* available = static_cast<InstrumentMixerBus*>(nullptr);
                for (auto& candidate : instrumentMixerBuses) {
                    if (candidate.sequence == sequence && candidate.track == track) { bus = &candidate; break; }
                    if (!candidate.tail || candidate.lastInputFrame != instrumentMixerFrame) {
                        if (!available || candidate.tail < available->tail) available = &candidate;
                    }
                }
                if (!bus && available) {
                    bus = available;
                    bus->chain.clearTails();
                    bus->sequence = sequence;
                    bus->track = track;
                    bus->configuredBlock = instrumentMixerBlock - 1;
                }
                route.bus = bus ? int(bus - instrumentMixerBuses.data()) : -1;
            }
            if (bus) {
                if (bus->configuredBlock != instrumentMixerBlock)
                    state.configureInstrumentBus(*bus, rack);
                bus->lastInputFrame = instrumentMixerFrame;
                bus->left += l;
                bus->right += r;
                bus->tail = bus->tailFrames;
                state.activeInstrumentBuses |= uint32_t(1) << (bus - instrumentMixerBuses.data());
            } else if (routed) {
                state.meterInstrument(sequence, l, r);
                const auto row = size_t(track);
                const float gain = arrangerGain[row].load(std::memory_order_relaxed);
                const float pan = arrangerPan[row].load(std::memory_order_relaxed);
                voice.lastLeft = l * gain * std::min(1.f, 1.f - pan);
                voice.lastRight = r * gain * std::min(1.f, 1.f + pan);
                state.addClipBus(row, voice.lastLeft, voice.lastRight);
            } else {
                state.meterInstrument(sequence, l, r);
                voice.lastLeft = l;
                voice.lastRight = r;
                state.left += l;
                state.right += r;
            }
            voice.lastInstrumentBus = bus ? int(bus - instrumentMixerBuses.data()) : -1;
            if (bus) {
                voice.lastLeft = l;
                voice.lastRight = r;
            }
            voice.lastTrack = routed ? track : -2;
            continue;
        }
        if (routed && voice.hasTimeFx) {
            voiceL *= clipEnvelope;
            voiceR *= clipEnvelope;
        }
        // Dedicated per-pad three-band EQ (low/mid/high).
        voice.eqLpL += state.voiceEqLowCoeff * (voiceL - voice.eqLpL);
        voice.eqLpR += state.voiceEqLowCoeff * (voiceR - voice.eqLpR);
        voice.eqHpL += state.voiceEqHighCoeff * (voiceL - voice.eqHpL);
        voice.eqHpR += state.voiceEqHighCoeff * (voiceR - voice.eqHpR);
        if (!sound && !state.voiceEqReady[pad]) {
            state.voiceEqGains[pad][0] = std::pow(10.0f, slot.eqLow.load(std::memory_order_relaxed) / 20.0f);
            state.voiceEqGains[pad][1] = std::pow(10.0f, slot.eqMid.load(std::memory_order_relaxed) / 20.0f);
            state.voiceEqGains[pad][2] = std::pow(10.0f, slot.eqHigh.load(std::memory_order_relaxed) / 20.0f);
            state.voiceEqReady[pad] = true;
        }
        const auto& gains = sound ? voice.sequenceEqGains : state.voiceEqGains[pad];
        const float gl = gains[0];
        const float gm = gains[1];
        const float gh = gains[2];
        voiceL = voice.eqLpL * gl + (voice.eqHpL - voice.eqLpL) * gm + (voiceL - voice.eqHpL) * gh;
        voiceR = voice.eqLpR * gl + (voice.eqHpR - voice.eqLpR) * gm + (voiceR - voice.eqHpR) * gh;
        if (voice.sampleEq6) for (auto& band : voice.sampleEq6Bands) band.process(voiceL, voiceR);
        if (int(pad) == state.sampleEqPad) state.sampleEqMono += .5f * (voiceL + voiceR);
        processVoiceInserts(voice, state.voiceInsertMask[pad], state.voiceInsertSnapshot[pad], state.insertMeters, voiceL, voiceR);
        const float muteGroupGain = opensampl_mute_group::fadeGain(voice.muteGroupFade) *
            opensampl_sample_lfo::levelGain(modTarget, modulation, depth);
        float channelL = voiceL * muteGroupGain * (1.0f - std::max(0.0f, pan));
        float channelR = voiceR * muteGroupGain * (1.0f + std::min(0.0f, pan));
        state.blockPeakL[pad] = std::max(state.blockPeakL[pad], std::abs(channelL));
        state.blockPeakR[pad] = std::max(state.blockPeakR[pad], std::abs(channelR));
        bool extendedBus = false;
        if (voice.insertKit ? voice.hasExtendedFx : state.extendedPadMask[pad] != 0) {
            const int source = voice.insertKit ? voice.soundSequence : -1;
            const int track = routed ? voice.arrangerTrack : -1;
            int busIndex = -1;
            for (auto pending = activeExtendedPadBuses; pending; pending &= pending - 1) {
                const auto index = unsigned(__builtin_ctzll(pending));
                const auto& bus = extendedPadBuses[index];
                if (bus.sequence == source && bus.track == track && bus.pad == int(pad)) {
                    busIndex = int(index); break;
                }
            }
            if (busIndex < 0 && activeExtendedPadBuses != ~uint64_t(0)) {
                busIndex = int(__builtin_ctzll(~activeExtendedPadBuses));
                auto& bus = extendedPadBuses[size_t(busIndex)];
                bus.sequence = source; bus.track = track; bus.pad = int(pad); bus.saved = bool(voice.insertKit);
                activeExtendedPadBuses |= uint64_t(1) << unsigned(busIndex);
            }
            if (busIndex >= 0) {
                auto& bus = extendedPadBuses[size_t(busIndex)];
                if (bus.block != instrumentMixerBlock) {
                    bus.block = instrumentMixerBlock;
                    state.refreshExtendedBus(bus, voice.insertKit.get());
                }
                const float envelope = routed && !voice.hasTimeFx ? clipEnvelope : 1.f;
                bus.left += channelL * envelope;
                bus.right += channelR * envelope;
                bus.tail = bus.tailLength;
                extendedBus = true;
            }
        }
        if (extendedBus) {
            voice.lastLeft = voice.lastRight = 0.f;
        } else if (routed) {
            if (state.duckActive) {
                if (int(pad) == state.duckSource)
                    state.duckPeak = std::max(state.duckPeak, std::max(std::abs(channelL), std::abs(channelR)));
                else if (state.duckTarget(pad)) state.duckAndColor(channelL, channelR);
            }
            const size_t track = size_t(voice.arrangerTrack);
            const float envelope = voice.hasTimeFx ? 1.f : clipEnvelope;
            const float gain = arrangerGain[track].load(std::memory_order_relaxed);
            const float trackPan = arrangerPan[track].load(std::memory_order_relaxed);
            voice.lastLeft = channelL * (gain * envelope) * std::min(1.0f, 1.0f-trackPan);
            voice.lastRight = channelR * (gain * envelope) * std::min(1.0f, 1.0f+trackPan);
            voice.lastTrack = voice.arrangerTrack;
            const int target = state.knobFxPadSlot[pad];
            if (target >= 0) {
                const auto slot = size_t(target);
                auto& bus = state.knobFxTrackBus[track][slot];
                bus.l += channelL * envelope;
                bus.r += channelR * envelope;
                state.touchedKnobTracks |= uint32_t(1) << track;
                if (state.knobPadCanTail[slot]) knobFxTrackTail[track][slot] = 2 * audio_rate;
            } else {
                state.addClipBus(track, voice.lastLeft, voice.lastRight);
            }
        } else {
            voice.lastLeft = channelL;
            voice.lastRight = channelR;
            voice.lastTrack = -1;
            if (voice.insertKit) {
                state.hasProcessedSequencePads = true;
                state.markPad(state.activePadMask, pad);
                state.processedSequencePadL[pad] += channelL;
                state.processedSequencePadR[pad] += channelR;
            } else {
                state.markPad(state.activePadMask, pad);
                state.padMixL[pad] += channelL;
                state.padMixR[pad] += channelR;
            }
        }
        if (voice.instrument || sourceEnded) continue;
        if (voice.glideFrames)
            voice.increment = --voice.glideFrames ? voice.increment * voice.glideFactor : voice.glideTarget;
        double speed = voice.increment * stretch;
        if (modTarget == opensampl_sample_lfo::Pitch && modulation != 0.f)
            speed *= std::exp2(double(modulation) / 12.);
        if (voice.nativeKeygroup) speed *= voice.keygroupBend;
        voice.position += voice.reverse ? -speed : speed;
    }
}
