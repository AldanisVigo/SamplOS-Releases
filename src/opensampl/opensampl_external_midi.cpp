// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include <functional>

void OpenSamplApp::receiveExternalMidi(const MidiPortInfo& port, const MidiPacket& packet) {
    if (packet.size != 3 || typedArrangementEnabled.load(std::memory_order_relaxed)) return;
    const unsigned status = packet.bytes[0] & 0xf0;
    const int note = packet.bytes[1];
    const int value = packet.bytes[2];
    const bool allOff = status == 0xb0 && (note == 120 || note == 123);
    if ((status != 0x80 && status != 0x90 && !allOff) || note >= 128 || value >= 128) return;
    const unsigned write = externalNoteWrite.load(std::memory_order_relaxed);
    if (write - externalNoteRead.load(std::memory_order_acquire) >= externalNotes.size()) {
        externalMidiPanic.store(true, std::memory_order_release);
        return;
    }
    externalNotes[write % externalNotes.size()] = {
        std::hash<std::string>{}(port.address), int(packet.bytes[0] & 15), allOff ? -1 : note,
        status == 0x90 ? value : 0
    };
    externalNoteWrite.store(write + 1, std::memory_order_release);
}

void OpenSamplApp::renderExternalMidi(bool discard) {
    const unsigned through = externalNoteWrite.load(std::memory_order_acquire);
    unsigned read = externalNoteRead.load(std::memory_order_relaxed);
    const auto release = [&](Voice& voice) {
        voice.externalGateReleased = true;
        finishVoiceRecording(voice);
        if (!voice.instrument && (voice.soundKit ? (*voice.soundKit)[voice.pad].gated : slots[voice.pad].gated.load()))
            voice.durationSeconds = std::max(.010, voice.age / double(audio_rate));
    };
    if (externalMidiPanic.exchange(false, std::memory_order_acquire) || discard) {
        for (unsigned i = 0; i < activeVoiceCount; ++i) {
            auto& voice = voices[activeVoiceIndices[i]];
            if (voice.active && voice.externalNote >= 0) release(voice);
        }
        read = through;
    }
    for (; read != through; ++read) {
        const auto event = externalNotes[read % externalNotes.size()];
        for (unsigned i = 0; i < activeVoiceCount; ++i) {
            auto& voice = voices[activeVoiceIndices[i]];
            if (voice.active && voice.externalNote >= 0 && voice.externalPort == event.port &&
                voice.externalChannel == event.channel && (event.note < 0 || voice.externalNote == event.note))
                release(voice);
        }
        if (event.velocity == 0) continue;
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
            recordGridTicks.load(std::memory_order_relaxed) * 16 : 0;
        auto timing = midi_grid::record_onset(position, grid, clip ? 0 : sequenceLengthTicks(pattern));
        if (arranger && arrangerLoopEnabled.load(std::memory_order_relaxed) &&
            levelsRecordClipStart.load(std::memory_order_relaxed) + timing.tick >= arrangerLoopEndTick())
            timing = {int(position), 0};
        const int recordedPitch = instrument ? event.note :
            event.channel == 9 && event.note >= 36 && event.note <= 51 ? midi_grid::drum_key_for_pad(pad) : pitch;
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
        levelRecordWrite.store(output + 1, std::memory_order_release);
    }
    externalNoteRead.store(read, std::memory_order_release);
}
