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

template<class OutputTime, class SendTimedLive>
struct OpenSamplApp::LevelFrame {
    const bool& liveOut;
    const int& liveLevelMode;
    const uint64_t& liveBase;
    const OutputTime& outputTime;
    const int& repeatDivisionForBlock;
    const int& performanceUsbTrack;
    const int& performanceUsbSequence;
    double& transportTempo;
    const SendTimedLive& sendTimedLive;
    unsigned int& frame;
    const bool& running;
    unsigned requestedStop;
};

template<class OutputTime, class SendTimedLive>
bool OpenSamplApp::renderLevelFrame(const LevelFrame<OutputTime, SendTimedLive>& state) {
    namespace routing = opensampl_routing;
    namespace kfx = opensampl_knob_fx;
    // 16 Levels performance runs independently of transport and count-in.
    // While a Patterns pad is held, schedule another bar at each bar boundary.
    // Releasing the pad stops future bars (already-triggered sample tails ring out).
    const int heldPattern = levelsHeldPattern.load(std::memory_order_relaxed);
    if (heldPattern < 0 || levelsMode.load(std::memory_order_relaxed) != 6 || page.load(std::memory_order_relaxed) != 9) {
        levelLoopKey = -1;
    } else if (levelLoopKey == heldPattern) {
        levelLoopFrames -= 1.0;
        if (levelLoopFrames <= 0.0) {
            static constexpr unsigned masks[16] = {
                0x1111,0x5555,0xffff,0xaaaa,0x9249,0x2492,0x3333,0xcccc,
                0x8888,0x2222,0x4924,0x8421,0x0f0f,0xf0f0,0x5a5a,0xf777
            };
            const double beat = double(audio_rate) * 60.0 / double(state.transportTempo);
            for (int step=0; step<16; ++step) if (masks[heldPattern] & (1u << step)) {
                const uint64_t free = ~levelHitMask;
                if (!free) break;
                const size_t index = size_t(__builtin_ctzll(free));
                auto& hit = levelHits[index];
                hit = {beat * double(step) / 4.0, 60, 100, 128, step == 0, true, heldPattern != 0, heldPattern};
                hit.quantizeOffset = step * 256;
                hit.mode = 6;
                hit.physicalKey = heldPattern;
                hit.press = levelsPadPress[size_t(heldPattern)].load(std::memory_order_relaxed);
                levelHitMask |= uint64_t(1) << index;
            }
            levelLoopFrames += beat * 4.0;
        }
    }
    const bool ratchetMode = page.load(std::memory_order_relaxed) == 9 &&
        levelsMode.load(std::memory_order_relaxed) == 2;
    const int selectedRepeat = state.repeatDivisionForBlock;
    const bool syncedRatchet = ratchetMode && state.running && selectedRepeat > 0;
    // Ratchet alone and stopped audition keep the existing pad-relative rolls.
    if (ratchetMode && !syncedRatchet) {
        const double beat = double(audio_rate) * 60.0 /
            double(state.transportTempo);
        for (int key = 0; key < 16; ++key) {
            const size_t pad = size_t(key);
            if (!levelsPadHeld[pad].load(std::memory_order_acquire)) {
                ratchetPadArmed[pad] = false;
                continue;
            }
            const bool first = !ratchetPadArmed[pad];
            if (first) {
                ratchetPadFramesLeft[pad] = 0.0;
                ratchetPadArmed[pad] = true;
            }
            // Pad 1 follows Note Repeat exactly; higher pads double/triple/
            // quadruple/etc. the density, capped at 1/128-note resolution.
            const int count = selectedRepeat > 0
                ? std::min(128, selectedRepeat * ratchetDivisions[key])
                : ratchetDivisions[key];
            if (ratchetPadFramesLeft[pad] <= 0.0) {
                if (const uint64_t free = ~levelHitMask) {
                    const size_t index = size_t(__builtin_ctzll(free));
                    auto& hit = levelHits[index];
                    hit = {0.0,60,std::clamp(levelsPadVelocity[pad].load(std::memory_order_relaxed),1,127),
                           std::max(1,4096/count/2),false};
                    if (!first) hit.maxGrid = 4096 / count;
                    hit.firstRepeat = first && selectedRepeat > 0;
                    hit.mode = 2;
                    hit.physicalKey = key;
                    hit.press = levelsPadPress[pad].load(std::memory_order_relaxed);
                    levelHitMask |= uint64_t(1) << index;
                }
                ratchetPadFramesLeft[pad] += beat * 4.0 / double(count);
            }
            ratchetPadFramesLeft[pad] -= 1.0;
        }
    } else {
        ratchetPadArmed.fill(false);
    }
    // 16 Levels note repeat follows the selected global Note Repeat rate.
    // Ratchet uses that rate when enabled, otherwise its pad-specific division.
    // Patterns intentionally retain their own rhythmic masks.
    const int repeatMode = levelsMode.load(std::memory_order_relaxed);
    const int repeatDivision = state.repeatDivisionForBlock;
    if (page.load(std::memory_order_relaxed) == 9 && repeatDivision > 0 &&
        (repeatMode == 3 || repeatMode == 4 || repeatMode == 5)) {
        const double interval = double(audio_rate) * 60.0 * 4.0 /
            (double(state.transportTempo) * double(repeatDivision));
        for (int key = 0; key < 16; ++key) {
            if (!levelsPadHeld[size_t(key)].load(std::memory_order_acquire)) {
                levelsRepeatArmed[size_t(key)] = false;
                continue;
            }
            const bool first = !levelsRepeatArmed[size_t(key)];
            if (first) {
                levelsRepeatFramesLeft[size_t(key)] = 0.0;
                levelsRepeatArmed[size_t(key)] = true;
            }
            if (levelsRepeatFramesLeft[size_t(key)] <= 0.0) {
                scheduleLevelGesture({repeatMode, key, levelsPadVelocity[size_t(key)].load(std::memory_order_relaxed),
                                      progressionStrum.load(std::memory_order_relaxed)},
                                     first ? midi_grid::microticks_per_bar : 4096 / repeatDivision, first);
                levelsRepeatFramesLeft[size_t(key)] += interval;
            }
            levelsRepeatFramesLeft[size_t(key)] -= 1.0;
        }
    } else {
        levelsRepeatArmed.fill(false);
    }
    // Performance hits are scheduled in audio frames, not UI-thread timers.
    for (uint64_t pending = levelHitMask; pending; pending &= pending - 1) {
        const size_t index = size_t(__builtin_ctzll(pending));
        auto& hit = levelHits[index];
        if (hit.pattern && (levelsHeldPattern.load(std::memory_order_acquire) != hit.patternKey ||
            levelsMode.load(std::memory_order_relaxed) != 6 || page.load(std::memory_order_relaxed) != 9)) {
            levelHitMask &= ~(uint64_t(1) << index);
            continue;
        }
        if (hit.frames <= 0.0) {
            const int source = std::clamp(levelsSourcePad.load(std::memory_order_relaxed),0,127);
            const auto levelInstrument = std::atomic_load(&sequenceInstruments[size_t(activePattern.load(std::memory_order_relaxed))]);
            const bool liveHit = state.liveOut && state.liveLevelMode >= 0 && hit.mode == state.liveLevelMode &&
                hit.physicalKey >= 0 && hit.press == levelsPadPress[size_t(hit.physicalKey)].load(std::memory_order_relaxed);
            if (liveHit) {
                const int pitch = levelInstrument ? hit.pitch : midi_grid::drum_key_for_pad(source) + hit.pitch - 60;
                const bool padDown = levelsPadHeld[size_t(hit.physicalKey)].load(std::memory_order_acquire);
                const int owner = padDown ? int(opensampl_midi_link::NoteOutput::padOwners) + hit.physicalKey : -1;
                if (hit.duration > 0) state.sendTimedLive(state.frame, pitch, hit.velocity, hit.duration, owner);
                else if (hit.repeating && padDown && state.repeatDivisionForBlock > 0)
                    state.sendTimedLive(state.frame, pitch, hit.velocity, 2048 / state.repeatDivisionForBlock, owner);
                else if (!hit.repeating && padDown) {
                    if (hit.firstTone) midiNoteOutput.releaseOwner(unsigned(owner), state.outputTime(state.frame));
                    midiNoteOutput.hold(unsigned(owner), pitch, hit.velocity, state.outputTime(state.frame));
                } else if (!hit.repeating && !hit.delayed) {
                    midiNoteOutput.liveStrike(pitch, hit.velocity, state.liveBase + state.frame + audio_rate / 100, state.outputTime(state.frame));
                }
            }
            Voice* sounding = nullptr;
            if (hit.direct && !levelInstrument) {
                // The normal pad's voice index is known to work on the
                // device. Preserve the performance pitch and MIDI gate.
                sounding = startVoice(unsigned(source), unsigned(hit.velocity), true, hit.pitch,
                                      0, 0, state.performanceUsbTrack, state.performanceUsbSequence, 0, false, -1, -1, 0, {}, -1,
                                      nullptr, false, true, 0, hit.pitchedPad ? PadNoteOrigin::Levels : PadNoteOrigin::Other);
                if (sounding) forVoiceStrike(*sounding, [&](Voice& member) {
                    member.durationSeconds = hit.duration < 0 ? -1.0 : double(hit.duration) * 60.0 /
                        (double(state.transportTempo) * 1024.0);
                });
            } else {
                sounding = startVoice(unsigned(source),unsigned(hit.velocity),true,hit.pitch,
                           std::max(1,(hit.duration+15)/16),std::max(1,hit.duration),
                           state.performanceUsbTrack, state.performanceUsbSequence, 0, hit.progression, -1, -1, 0, {}, -1,
                           nullptr, false, true, 0, hit.pitchedPad ? PadNoteOrigin::Levels : PadNoteOrigin::Other);
                if (sounding) {
                    if (hit.duration < 0) forVoiceStrike(*sounding, [](Voice& member) { member.durationSeconds = -1.0; });
                    if (sounding->instrument) sounding->synthLevelKey = hit.physicalKey;
                }
            }
            // Every tone of a held keygroup chord shares the physical
            // trigger's gate. Keep this independent of the single-note
            // origin used for portamento.
            const bool keygroupGate = sounding && sounding->nativeKeygroup &&
                hit.duration < 0 && hit.physicalKey >= 0;
            const bool followsNote = hit.followPad || keygroupGate ||
                (sounding && sounding->noteOrigin == PadNoteOrigin::Levels);
            if (sounding && followsNote) forVoiceStrike(*sounding, [&](Voice& member) {
                member.synthLevelKey = hit.physicalKey;
            });
            if (sounding)
                levelVoiceStarts.fetch_add(1, std::memory_order_relaxed);
            else levelMissingSamples.fetch_add(1, std::memory_order_relaxed);
            // The first 16 Levels gesture can arrive in the same audio block
            // as REC starts the transport. With count-in OFF, it must not
            // be discarded while the transport publishes its ready flag.
            // With count-in ON, preserve the one-bar pre-roll gate.
            const bool earlyLevelDownbeat = countInGraceWindow.load(std::memory_order_acquire) &&
                countInEnabled.load(std::memory_order_relaxed);
            const bool levelTakeReady = sequenceRecordReady.load(std::memory_order_acquire) ||
                earlyLevelDownbeat ||
                (!countInEnabled.load(std::memory_order_relaxed) &&
                 recording.load(std::memory_order_relaxed) &&
                 playing.load(std::memory_order_relaxed));
            if (recording.load(std::memory_order_relaxed) && playing.load(std::memory_order_relaxed)
                && levelTakeReady) {
                const unsigned w = levelRecordWrite.load(std::memory_order_relaxed);
                if (w - levelRecordRead.load(std::memory_order_acquire) < levelRecordCapacity) {
                    const bool arranger = levelsFromArranger.load(std::memory_order_relaxed);
                    const auto clipId = arranger ? levelsRecordClipId.load(std::memory_order_relaxed) : 0;
                    const int64_t clipStart = levelsRecordClipStart.load(std::memory_order_relaxed);
                    const int64_t absolute = midiAbsoluteTick.load(std::memory_order_relaxed);
                    const int64_t localTick = arranger ? absolute - clipStart : midiTick.load(std::memory_order_relaxed);
                    if (arranger && (!clipId || localTick < 0)) {
                        levelHitMask &= ~(uint64_t(1) << index);
                        continue;
                    }
                    const int microtick = int(std::clamp<int64_t>(localTick, 0, midi_grid::max_record_microticks - 1));
                    const int pattern = activePattern.load(std::memory_order_relaxed);
                    const int grid = (hit.firstRepeat || recordQuantizeEnabled.load(std::memory_order_relaxed))
                        ? midi_grid::recordGrid(recordGridTicks.load(std::memory_order_relaxed)) : 0;
                    const int loopLength = clipId ? 0 :
                        sequenceLengthTicks(pattern);
                    auto timing = earlyLevelDownbeat ? midi_grid::RecordOnset{arranger ? microtick : 0, 0} :
                        midi_grid::record_onset(microtick, midi_grid::gridStep(grid) <= hit.maxGrid ? grid : 0,
                                               loopLength, hit.quantizeOffset);
                    if (arranger && arrangerLoopEnabled.load(std::memory_order_relaxed) &&
                        clipStart + timing.tick >= arrangerLoopEndTick()) timing = {microtick, 0};
                    const int onset = timing.tick;
                    levelRecorded[w % levelRecordCapacity] = {source, hit.pitch, hit.velocity,
                        onset, pattern, std::max(256, hit.duration), clipId, false,
                        midiRenderTick.load(std::memory_order_relaxed) + uint64_t(timing.forward), state.requestedStop};
                    const bool padHold = keygroupGate || (sounding && !levelInstrument && followsNote &&
                        (sounding->soundKit ? (*sounding->soundKit)[size_t(source)].gated :
                                             slots[size_t(source)].gated.load(std::memory_order_relaxed)));
                    if (sounding && (levelInstrument || padHold || sounding->noteOrigin == PadNoteOrigin::Levels) && hit.duration < 0) {
                        sounding->levelRecordPitch = sounding->instrument ? sounding->synthNote : hit.pitch;
                        sounding->synthRecordOnset = onset;
                        sounding->synthRecordPattern = pattern;
                        sounding->synthRecordClip = clipId;
                        sounding->synthRecordAge = sounding->age;
                        sounding->synthRecordTempo = state.transportTempo;
                    }
                    levelRecordWrite.store(w+1,std::memory_order_release);
                }
            }
            levelHitMask &= ~(uint64_t(1) << index);
        } else hit.frames -= 1.0;
    }
    return syncedRatchet;
}
