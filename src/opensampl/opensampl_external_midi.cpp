// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include <functional>

void OpenSamplApp::receiveExternalMidi(const MidiPortInfo& port, const MidiPacket& packet) {
    if (packet.size != 3 || typedArrangementEnabled.load(std::memory_order_relaxed)) return;
    const unsigned status = packet.bytes[0] & 0xf0;
    const int note = packet.bytes[1];
    const int value = packet.bytes[2];
    const bool allOff = status == 0xb0 && (note == 120 || note == 123);
    const bool expression = status == 0xe0 || (status == 0xb0 && note == 64);
    if ((status != 0x80 && status != 0x90 && !allOff && !expression) || note >= 128 || value >= 128) return;
    const unsigned write = externalNoteWrite.load(std::memory_order_relaxed);
    if (write - externalNoteRead.load(std::memory_order_acquire) >= externalNotes.size()) {
        externalMidiPanic.store(true, std::memory_order_release);
        return;
    }
    externalNotes[write % externalNotes.size()] = {
        std::hash<std::string>{}(port.address), int(packet.bytes[0] & 15), note, value, status
    };
    externalNoteWrite.store(write + 1, std::memory_order_release);
}

void OpenSamplApp::renderExternalMidi(bool discard) {
    const unsigned through = externalNoteWrite.load(std::memory_order_acquire);
    unsigned read = externalNoteRead.load(std::memory_order_relaxed);
    const auto release = [&](Voice& voice) {
        voice.externalGateReleased = true;
        voice.keygroupPedalHeld = false;
        finishVoiceRecording(voice);
        if (!voice.nativeKeygroup && !voice.instrument && (voice.soundKit ? (*voice.soundKit)[voice.pad].gated : slots[voice.pad].gated.load()))
            voice.durationSeconds = std::max(.010, voice.age / double(audio_rate));
    };
    if (externalMidiPanic.exchange(false, std::memory_order_acquire) || discard) {
        for (unsigned i = 0; i < activeVoiceCount; ++i) {
            auto& voice = voices[activeVoiceIndices[i]];
            if (voice.active && voice.externalNote >= 0) release(voice);
        }
        keygroupMidiChannels.fill({});
        read = through;
    }
    for (; read != through; ++read) {
        const auto event = externalNotes[read % externalNotes.size()];
        auto channel = std::find_if(keygroupMidiChannels.begin(), keygroupMidiChannels.end(), [&](const auto& state) {
            return state.channel == event.channel && state.port == event.port;
        });
        if (channel == keygroupMidiChannels.end()) {
            channel = std::find_if(keygroupMidiChannels.begin(), keygroupMidiChannels.end(),
                                   [](const auto& state) { return state.channel < 0; });
            if (channel == keygroupMidiChannels.end())
                channel = keygroupMidiChannels.begin() + (event.port + size_t(event.channel)) % keygroupMidiChannels.size();
            *channel = {event.port, event.channel};
        }
        const bool pedal = event.status == 0xb0 && event.note == 64;
        const bool bend = event.status == 0xe0;
        const bool allOff = event.status == 0xb0 && !pedal;
        const bool noteOn = event.status == 0x90 && event.velocity > 0;
        if (pedal) channel->sustain = event.velocity >= 64;
        if (bend) {
            const int centered = ((event.velocity << 7) | event.note) - 8192;
            channel->bend = std::exp2(double(centered) / 8192.0 * (2.0 / 12.0));
        }
        for (unsigned i = 0; i < activeVoiceCount; ++i) {
            auto& voice = voices[activeVoiceIndices[i]];
            if (!voice.active || voice.externalNote < 0 || voice.externalPort != event.port ||
                voice.externalChannel != event.channel) continue;
            if (bend) {
                if (voice.nativeKeygroup) voice.keygroupBend = channel->bend;
            } else if (pedal) {
                if (voice.nativeKeygroup && !channel->sustain && voice.keygroupPedalHeld) release(voice);
            } else if (allOff || voice.externalNote == event.note) {
                if (voice.nativeKeygroup && !allOff && !noteOn && channel->sustain) {
                    voice.externalGateReleased = true;
                    voice.keygroupPedalHeld = true;
                } else {
                    release(voice);
                    if (voice.nativeKeygroup && allOff && event.note == 120)
                        voice.muteGroupFade = opensampl_mute_group::fadeFrames;
                }
            }
        }
        if (!noteOn) continue;
        const int pattern = activePattern.load(std::memory_order_relaxed);
        const auto instrument = std::atomic_load(&sequenceInstruments[size_t(pattern)]);
        int pad = std::clamp(selectedPad.load(std::memory_order_relaxed), 0, 127);
        int pitch = event.note;
        if (!instrument && event.channel == 9 && event.note >= 36 && event.note <= 51) {
            pad = activeBank.load(std::memory_order_relaxed) * 16 + event.note - 36;
            pitch = 60;
        }
        const int track = playlistMode.load(std::memory_order_relaxed) ? liveUsbTrack() : -1;
        auto* voice = startVoice(unsigned(pad), unsigned(event.velocity), true, pitch,
                                 16, 0, track, track >= 0 ? pattern : -1, 0, false, instrument ? event.note : -1, -1, 0, {},
                                 nullptr, false, true, 0, PadNoteOrigin::External, 0, event.port, event.channel);
        if (!voice) continue;
        forVoiceStrike(*voice, [&](Voice& member) {
            member.durationSeconds = -1.0;
            member.externalPort = event.port;
            member.externalChannel = event.channel;
            member.externalNote = event.note;
            member.externalGateReleased = false;
            member.keygroupPedalHeld = false;
            if (member.nativeKeygroup) member.keygroupBend = channel->bend;
        });
        if (!playing.load(std::memory_order_relaxed) || !recording.load(std::memory_order_relaxed) ||
            (!sequenceRecordReady.load(std::memory_order_acquire) && countInEnabled.load(std::memory_order_relaxed)))
            continue;
        const bool arranger = playlistMode.load(std::memory_order_relaxed);
        const auto clip = arranger ? levelsRecordClipId.load(std::memory_order_relaxed) : 0;
        if (arranger && !clip) continue; // An automation take has no MIDI clip.
        const unsigned output = levelRecordWrite.load(std::memory_order_relaxed);
        if (output - levelRecordRead.load(std::memory_order_acquire) >= levelRecordCapacity) continue;
        const int64_t position = arranger ? midiAbsoluteTick.load(std::memory_order_relaxed) -
            levelsRecordClipStart.load(std::memory_order_relaxed) : midiTick.load(std::memory_order_relaxed);
        if (arranger && position < 0) continue;
        const int grid = recordQuantizeEnabled.load(std::memory_order_relaxed) ?
            midi_grid::recordGrid(recordGridTicks.load(std::memory_order_relaxed)) : 0;
        auto timing = midi_grid::record_onset(position, grid, clip ? 0 : sequenceLengthTicks(pattern));
        if (arranger && arrangerLoopEnabled.load(std::memory_order_relaxed) &&
            levelsRecordClipStart.load(std::memory_order_relaxed) + timing.tick >= arrangerLoopEndTick())
            timing = {int(position), 0};
        // Sample strikes use the same pitch relative to middle C as
        // 16 Levels. The recording queue applies the lane's drum key.
        const int recordedPitch = pitch;
        levelRecorded[output % levelRecordCapacity] = {
            pad, recordedPitch, event.velocity, timing.tick, pattern, 256, clip, false,
            midiRenderTick.load(std::memory_order_relaxed) + uint64_t(timing.forward),
            stopGeneration.load(std::memory_order_relaxed)
        };
        voice->synthNote = recordedPitch;
        voice->levelRecordPitch = recordedPitch;
        voice->synthRecordOnset = timing.tick;
        voice->synthRecordPattern = pattern;
        voice->synthRecordClip = clip;
        voice->synthRecordAge = voice->age;
        const double syncTempo = midiClockRunning.load(std::memory_order_acquire) ? midiClock.read().tempo() : 0.;
        voice->synthRecordTempo = syncTempo > 0. ? syncTempo :
            arranger ? bpm.load(std::memory_order_relaxed) : tempoForSequence(pattern);
        levelRecordWrite.store(output + 1, std::memory_order_release);
    }
    externalNoteRead.store(read, std::memory_order_release);
}
