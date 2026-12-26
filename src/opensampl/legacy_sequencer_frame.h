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

template<class OutputTime, class TrackPlaysLocally, class SendSequencedNote, class TriggerMidiNotes, class StepAtTick, class TrackNeedsSignal, class UpdateTiming, class PlayPadRepeats>
struct OpenSamplApp::SequencerFrame {
    AudioBlock& output;
    const bool& exportForBlock;
    const OutputTime& outputTime;
    const int& repeatDivisionForBlock;
    const bool& normalPadRepeat;
    bool& capturing;
    const bool& captureArrangerForBlock;
    const bool& arpMode;
    const int& arpRate;
    const bool& arpHeld;
    const bool& idleRepeat;
    const std::shared_ptr<LooperTake>& loopTake;
    const bool& arrangerLoopCountIn;
    const bool& monitorLooper;
    const bool& looperOwnsClick;
    const double& syncTempo;
    const bool& sequenceMonitorForBlock;
    const std::shared_ptr<const std::vector<opensampl_playlist::Clip, std::allocator<opensampl_playlist::Clip>>>& songClips;
    const std::shared_ptr<const opensampl_playlist::PlaybackIndex>& playback;
    const bool& playlistModeForBlock;
    const bool& arrangerForBlock;
    const int& sequenceOutTrack;
    uint32_t& activeMidiTracks;
    const TrackPlaysLocally& trackPlaysLocally;
    const bool& sequenceOut;
    int64_t& midiOutWhen;
    uint64_t& midiOutTick;
    int& midiOutDurationLimit;
    const SendSequencedNote& sendSequencedNote;
    const int& swing;
    const bool& livePadErase;
    const TriggerMidiNotes& triggerMidiNotes;
    const StepAtTick& stepAtTick;
    const TrackNeedsSignal& trackNeedsSignal;
    int& transportPattern;
    Meter& meter;
    int& transportLength;
    int& barTicks;
    double& transportTempo;
    const UpdateTiming& updateTiming;
    const opensampl_playlist::Clip* const& repeatClip;
    const PlayPadRepeats& playPadRepeats;
    unsigned int& frame;
    int32_t& inputL;
    int32_t& inputR;
    const bool& running;
    const int& selectedRepeat;
    const bool& syncedRatchet;
};

template<class OutputTime, class TrackPlaysLocally, class SendSequencedNote, class TriggerMidiNotes, class StepAtTick, class TrackNeedsSignal, class UpdateTiming, class PlayPadRepeats>
bool OpenSamplApp::renderSequencerFrame(const SequencerFrame<OutputTime, TrackPlaysLocally, SendSequencedNote, TriggerMidiNotes, StepAtTick, TrackNeedsSignal, UpdateTiming, PlayPadRepeats>& state) {
    namespace routing = opensampl_routing;
    namespace kfx = opensampl_knob_fx;
    if (state.running) {
        if (countInBeats != 0) {
            const double framesPerBeat = double(audio_rate) * 60.0 / double(state.transportTempo) * 4.0 / state.meter.unit;
            if (beatFramesLeft <= 0.0) {
                if (countInBeats > 0) {
                    clickSamplesLeft = std::max(1, int(audio_rate / 45));
                    clickPhase = 0.0;
                    clickAccent = countInBeats == (state.capturing && arrangerCapture.load(std::memory_order_relaxed)
                        ? 4 : state.meter.beats);
                    --countInBeats;
                    countInRemaining.store(countInBeats + 1, std::memory_order_relaxed);
                    if (countInBeats == 0) countInBeats = -1;
                } else {
                    countInBeats = 0;
                    countInRemaining.store(0, std::memory_order_relaxed);
                    midiPhase = 0.0;
                    if (state.arrangerLoopCountIn) {
                        auto expected = LooperState::CountIn;
                        state.loopTake->state.compare_exchange_strong(expected, LooperState::Recording,
                                                                std::memory_order_release);
                    } else {
                        midiTick.store((state.playlistModeForBlock || state.sequenceMonitorForBlock) ?
                            int(midiAbsoluteTick.load(std::memory_order_relaxed) % state.transportLength) : 0,
                            std::memory_order_relaxed);
                    }
                    sequenceRecordReady.store(true, std::memory_order_release);
                }
                beatFramesLeft += framesPerBeat;
            }
            beatFramesLeft -= 1.0;
        }
        // Accept slightly early first-chord strikes in the final 150 ms before beat one.
        // This flag is published by the audio clock, not a UI wall timer.
        countInGraceWindow.store(countInBeats == -1 && beatFramesLeft <= double(audio_rate) * 0.150,
                                 std::memory_order_release);
        if (countInBeats != 0) {
            // Count-in occupies one bar before sequence playback.
            if (clickSamplesLeft > 0) {
                const float progress = float(clickSamplesLeft) / float(std::max(1u, audio_rate / 45));
                const float click = std::sin(float(clickPhase)) * progress * (clickAccent ? 0.32f : 0.22f);
                state.output[2 * state.frame] = int32_t(click * 2147483647.0f);
                state.output[2 * state.frame + 1] = state.output[2 * state.frame];
                clickPhase += 6.283185307179586 * (clickAccent ? 1450.0 : 1000.0) / double(audio_rate);
                --clickSamplesLeft;
            } else { state.output[2 * state.frame] = 0; state.output[2 * state.frame + 1] = 0; }
            if (state.arrangerLoopCountIn && state.monitorLooper) {
                float left = float(state.output[2 * state.frame]) / 2147483648.0f;
                float right = left;
                mixLooper(*state.loopTake, float(state.inputL) / 2147483648.f, float(state.inputR) / 2147483648.f,
                          true, left, right);
                state.output[2 * state.frame] = int32_t(double(std::clamp(left, -1.f, 1.f)) * 2147483647.0);
                state.output[2 * state.frame + 1] = int32_t(double(std::clamp(right, -1.f, 1.f)) * 2147483647.0);
            }
            return false;
        }
        // The Arranger and sequences share quarter-note ticks. Each transport
        // converts those ticks to samples using its current tempo.
        const double framesPerMidiTick = double(audio_rate) * 60.0 /
            ((state.syncTempo > 0. ? state.syncTempo : double(state.transportTempo)) * 1024.0);
        if (midiPhase <= 0.0) {
            const uint64_t renderedTick = midiRenderTick.fetch_add(1, std::memory_order_relaxed) + 1;
            const int tick = midiTick.load(std::memory_order_relaxed);
            if (state.sequenceOut || state.activeMidiTracks) {
                state.midiOutTick = renderedTick;
                state.midiOutWhen = state.outputTime(unsigned(state.frame));
                state.midiOutDurationLimit = std::max(1, state.transportLength - tick);
                if (state.sequenceOut) midiNoteOutput.releaseDue(state.midiOutTick, state.midiOutWhen);
                for (auto pending = state.activeMidiTracks; pending; pending &= pending - 1)
                    arrangerMidiNotes[size_t(__builtin_ctz(pending))].releaseDue(state.midiOutTick, state.midiOutWhen);
            }
            if ((state.normalPadRepeat || state.syncedRatchet || state.arpHeld) && !state.exportForBlock) {
                const int64_t absolute = midiAbsoluteTick.load(std::memory_order_relaxed);
                const bool record = recording.load(std::memory_order_relaxed) &&
                    (!state.playlistModeForBlock || (state.repeatClip && absolute >= state.repeatClip->position));
                int repeatTick = state.playlistModeForBlock ? int(absolute) : tick;
                int loopRemaining = state.transportLength - tick;
                if (record && state.repeatClip) {
                    const auto local = absolute - state.repeatClip->position;
                    const auto loopLength = state.repeatClip->loop
                        ? std::min(state.repeatClip->loopLength, state.repeatClip->sourceLength - state.repeatClip->sourceOffset) : 0;
                    repeatTick = int(state.repeatClip->sourceOffset +
                        (loopLength > 0 ? (local + state.repeatClip->loopPhase) % loopLength : local));
                    loopRemaining = loopLength > 0
                        ? int(state.repeatClip->sourceOffset + loopLength - repeatTick) : midi_grid::max_record_microticks;
                    if (arrangerLoopEnabled.load(std::memory_order_relaxed))
                        loopRemaining = std::min<int64_t>(loopRemaining, arrangerLoopEndTick() - absolute);
                }
                auto hit = midi_grid::RepeatHit{};
                unsigned ratchetVelocity = 0;
                int ratchetKey = -1;
                if (state.syncedRatchet) {
                    for (size_t key = 0; key < levelsPadHeld.size(); ++key) {
                        if (!levelsPadHeld[key].load(std::memory_order_acquire)) continue;
                        const int division = std::min(128, state.selectedRepeat * ratchetDivisions[key]);
                        const auto candidate = midi_grid::repeatHitAt(repeatTick, division, state.swing, 2);
                        if (candidate.tick < 0) continue;
                        // All Ratchet pads play the same source. Coincident subdivisions
                        // produce one strike, with the shorter gate of the overlapping rolls.
                        if (hit.tick < 0 || candidate.duration < hit.duration) hit = candidate;
                        const int velocity = std::clamp(levelsPadVelocity[key].load(std::memory_order_relaxed), 1, 127);
                        if (unsigned(velocity) > ratchetVelocity) {
                            ratchetVelocity = unsigned(velocity);
                            ratchetKey = int(key);
                        }
                    }
                } else {
                    hit = midi_grid::repeatHitAt(repeatTick, state.arpMode ? state.arpRate : state.repeatDivisionForBlock, state.swing);
                }
                hit.duration = std::clamp(hit.duration, 1, std::max(1, loopRemaining));
                state.playPadRepeats(state.frame, hit, record, renderedTick, record && state.repeatClip ? state.repeatClip->id : 0,
                               absolute, ratchetVelocity, ratchetKey);
            }

            const bool clickEnabled = !state.exportForBlock && !state.looperOwnsClick &&
                metronomeEnabled.load(std::memory_order_relaxed);
            const auto absolute = midiAbsoluteTick.load(std::memory_order_relaxed);
            auto clickMeter = state.meter;
            int64_t clickTick = state.playlistModeForBlock ? absolute : tick;
            int clickTrack = int(playlistTrackTypes.size());
            if (!state.playlistModeForBlock) {
                int pattern = state.transportPattern;
                int sourceTick = tick;
                int64_t songSegmentStart = -1;
                if (state.songClips) {
                    const auto after = std::upper_bound(state.songClips->begin(), state.songClips->end(), absolute,
                        [](int64_t position, const auto& clip) { return position < clip.position; });
                    if (after != state.songClips->begin()) {
                        const auto& clip = *std::prev(after);
                        pattern = opensampl_playlist::sequenceIndex(clip.source);
                        const int64_t local = absolute - clip.position;
                        sourceTick = int(opensampl_playlist::sourceTick(clip, local));
                        if (sourceTick >= 0 && pattern >= 0) {
                            const int64_t repeatTick = local % clip.loopLength;
                            songSegmentStart = absolute - repeatTick;
                            state.midiOutDurationLimit = int(std::min<int64_t>(clip.loopLength - repeatTick,
                                                                        midi_grid::max_record_microticks));
                            if (repeatTick == 0) {
                                // Retire only the outgoing Song voices, before striking the new downbeat.
                                for (unsigned i = 0; i < activeVoiceCount; ++i) {
                                    const unsigned index = activeVoiceIndices[i];
                                    if (voices[index].active && voices[index].songSegmentStart >= 0)
                                        retireVoice(index, true);
                                }
                            }
                            if (clickEnabled) {
                                clickMeter = meters[size_t(sequenceMeter[size_t(pattern)].load(std::memory_order_relaxed))];
                                clickTick = sourceTick;
                            }
                        }
                    }
                }
                if (sourceTick >= 0) {
                    const bool hasNotes = state.triggerMidiNotes(pattern, sourceTick, -1, 0, renderedTick, songSegmentStart);
                    const int step = state.stepAtTick(sourceTick % (state.songClips ? sequenceBarTicks(pattern) : state.barTicks));
                    if (step >= 0 && !hasNotes) {
                        for (unsigned pad = 0; pad < 128; ++pad) {
                            if (state.livePadErase && erasePadHeld[pad].load(std::memory_order_relaxed)) continue;
                            const auto velocity = patterns[size_t(pattern)][pad][size_t(step)].load(std::memory_order_relaxed);
                            if (velocity) {
                                const int pitch = midi_grid::drum_key_for_pad(int(pad));
                                startVoice(pad, velocity, true, 60, 16, 0, -1, pattern, 0, false, pitch, -1, 0, {},
                                           songSegmentStart);
                                state.sendSequencedNote(-1, pitch, velocity, 256);
                            }
                        }
                    }
                }
            }
            // Playlist timeline is independent of the pattern loop. Each
            // clip can start at any bar and references an existing pattern.
            if (state.arrangerForBlock) {
                state.playback->visitPatterns(absolute, [&](const auto& clip, int pattern) {
                    if (clip.muted) return;
                    // A placed copy of the auditioned sequence must not double its notes.
                    if (state.sequenceMonitorForBlock && pattern == state.transportPattern) return;
                    // The legacy sampler is the sole owner of pattern playback.
                    // Audio and automation tracks must never trigger drum voices;
                    // their renderers will be connected through the typed engine.
                    if (clip.track < 0 || clip.track >= int(playlistTrackTypes.size()) ||
                        (!state.trackNeedsSignal(clip.track) && !(state.activeMidiTracks & (uint32_t(1) << clip.track)))) return;
                    const int type = playlistTrackTypes[size_t(clip.track)].load(std::memory_order_relaxed);
                    if (!allowsPattern(type)) return;
                    const int64_t local = absolute - clip.position;
                    const int64_t source = opensampl_playlist::sourceTick(clip, local);
                    if (source < 0) return;
                    const int64_t patternLength = int64_t(sequenceLengthTicks(pattern));
                    const int64_t patternTick = source % patternLength;
                    // A single click follows the uppermost audible pattern
                    // track when clips overlap, including trims and loops.
                    if (!state.sequenceMonitorForBlock && clickEnabled && clip.track < clickTrack) {
                        clickTrack = clip.track;
                        clickMeter = meters[size_t(sequenceMeter[size_t(pattern)].load(std::memory_order_relaxed))];
                        clickTick = patternTick;
                    }
                    if ((state.activeMidiTracks & (uint32_t(1) << clip.track)) || (state.sequenceOut && clip.track == state.sequenceOutTrack)) {
                        int64_t remaining = clip.length - local;
                        if (arrangerLoopEnabled.load(std::memory_order_relaxed))
                            remaining = std::min(remaining, arrangerLoopEndTick() - absolute);
                        state.midiOutDurationLimit = int(std::clamp<int64_t>(remaining, 1, midi_grid::max_record_microticks));
                    }
                    if (state.triggerMidiNotes(pattern, int(patternTick), clip.track, clip.id, renderedTick)) return;
                    if (const int step = state.stepAtTick(int(patternTick) % sequenceBarTicks(pattern)); step >= 0) {
                        for (unsigned pad = 0; pad < 128; ++pad) {
                            const auto velocity = patterns[size_t(pattern)][pad][step].load(std::memory_order_relaxed);
                            if (velocity) {
                                const int pitch = midi_grid::drum_key_for_pad(int(pad));
                                if (state.trackPlaysLocally(clip.track))
                                    startVoice(pad, velocity, true, 60, 16, 0, clip.track, pattern, clip.id, false, pitch);
                                state.sendSequencedNote(clip.track, pitch, velocity, 256, clip.id);
                            }
                        }
                    }
                });
            }
            if (clickEnabled) {
                const int beatTicks = 4 * opensampl_playlist::ticksPerBeat / clickMeter.unit;
                if (clickTick % beatTicks == 0) {
                    clickSamplesLeft = std::max(1, int(audio_rate / 45));
                    clickPhase = 0.0;
                    clickAccent = clickTick % (beatTicks * clickMeter.beats) == 0;
                }
            }
            midiPhase += framesPerMidiTick;
            const int nextTick = (tick + 1) % state.transportLength;
            midiTick.store(nextTick, std::memory_order_relaxed);
            if (nextTick % 256 == 0) currentStep.store(nextTick / 256, std::memory_order_relaxed);
            if (!state.songClips && !state.arrangerForBlock && nextTick == 0 && songMode.load(std::memory_order_relaxed)) {
                songPosition.store((songPosition.load(std::memory_order_relaxed) + 1) %
                                   std::max(1, songLength.load()), std::memory_order_relaxed);
                state.transportPattern = audibleSequence();
                state.updateTiming();
                beatFramesLeft = 0.0;
                    }
            const bool vocalTake = state.capturing && state.captureArrangerForBlock;
            const int64_t nextAbsoluteTick = midiAbsoluteTick.load(std::memory_order_relaxed) + 1;
            const int64_t vocalEnd = vocalTake ? arrangerCaptureEndTick.load(std::memory_order_relaxed) : 0;
            if (vocalEnd > 0 && nextAbsoluteTick >= vocalEnd) {
                // A WAV is linear. Close it at the boundary and let the transport loop.
                state.capturing = false;
                requestCaptureStop();
            }
            if (!state.exportForBlock && state.arrangerForBlock &&
                arrangerLoopEnabled.load(std::memory_order_relaxed) &&
                (!vocalTake || vocalEnd > 0)) {
                midiAbsoluteTick.store(nextAbsoluteTick >= arrangerLoopEndTick() ? arrangerLoopStartTick() : nextAbsoluteTick,
                                       std::memory_order_relaxed);
            } else {
                const auto nextAbsolute = midiAbsoluteTick.fetch_add(1, std::memory_order_relaxed) + 1;
                if (state.songClips && nextAbsolute >= state.songClips->back().position + state.songClips->back().length) {
                    playing.store(false, std::memory_order_relaxed);
                    stopGeneration.fetch_add(1, std::memory_order_release);
                    silenceMixFxRequested.store(true, std::memory_order_release);
                }
            }
        }
        midiPhase -= 1.0;

    }
    if (state.idleRepeat && !state.running) {
        if (idleRepeatPhase <= 0.0) {
            state.playPadRepeats(state.frame, midi_grid::repeatHitAt(idleRepeatTick, state.arpMode ? state.arpRate : state.repeatDivisionForBlock, state.swing),
                           false, 0, 0, 0);
            idleRepeatTick = (idleRepeatTick + 1) % midi_grid::microticks_per_bar;
            idleRepeatPhase += double(audio_rate) * 60.0 / (double(state.transportTempo) * 1024.0);
        }
        idleRepeatPhase -= 1.0;
    }
    return true;
}
