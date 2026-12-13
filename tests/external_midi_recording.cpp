// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "drivers/clock_io.h"
#include "drivers/mixer.h"
#include "drivers/power_button.h"
#include <stdexcept>

int main() {
    const auto check = [](bool condition, const char* message) {
        if (!condition) throw std::runtime_error(message);
    };
    juce::ScopedJuceInitialiser_GUI gui;
    const auto root = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getNonexistentChildFile("samplos-external-midi", "");
    check(root.createDirectory().wasOk(), "create test card");
    struct RemoveTestCard {
        juce::File root;
        ~RemoveTestCard() { root.deleteRecursively(); }
    } cleanup{root};
    HardwareMixer mixer("null");
    Platform platform;
    SystemServices services;
    ClockIo clock;
    CardShare card(services);
    PowerButton power;
    JackDetect jacks("null");
    UsbAudioOutput usbOutput;
    MidiPorts ports;
    Hardware hardware{mixer, platform, services, clock, card, power, jacks, usbOutput, ports};

    auto app = std::make_unique<OpenSamplApp>(nullptr, root);
    const MidiPortInfo usb{"hw:4,0,0", "MPC Sample", "MPC Sample MIDI", "MIDI Gadget", true, true, false};
    const MidiPortInfo din{"hw:5,0,0", "External MIDI", "External MIDI", "serial-midi", true, true, false};
    const auto send = [&](const MidiPortInfo& port, uint8_t status, uint8_t note, uint8_t velocity) {
        MidiPacket packet;
        packet.size = 3;
        packet.bytes[0] = status;
        packet.bytes[1] = note;
        packet.bytes[2] = velocity;
        app->midi(port, packet);
        app->renderExternalMidi(false);
    };
    auto sample = std::make_shared<OpenSamplApp::Sample>();
    sample->stereo.assign(audio_rate, .25f);
    constexpr int drumPad = 16 + 12;
    constexpr int chromaticPad = 16 + 1;
    for (const int pad : {drumPad, chromaticPad})
        std::atomic_store(&app->slots[size_t(pad)].sample, std::shared_ptr<const OpenSamplApp::Sample>(sample));
    app->activeBank.store(1);
    app->selectedPad.store(chromaticPad);
    app->page.store(2);
    app->bpm.store(120);
    app->sequenceTempo[0].store(90);
    app->midiTick.store(700);
    app->setRecordGridTicks(-12);
    app->recordQuantizeEnabled.store(true);
    app->countInEnabled.store(false);
    app->playing.store(true);
    app->recording.store(true);

    app->studioMode.store(true);
    send(usb, 0x99, 48, 100);
    check(app->levelRecordWrite.load() == 0, "Studio must keep ownership of the gadget port");
    app->studioMode.store(false);
    send(usb, 0x99, 48, 100);
    check(app->levelRecordWrite.load() == 1, "USB computer notes must reach the recording queue");
    const auto voice = std::find_if(app->voices.begin(), app->voices.end(), [](const auto& v) {
        return v.active && v.externalNote == 48;
    });
    check(voice != app->voices.end() && voice->pad == drumPad, "channel 10 must play pad 13 in the active bank");
    voice->age = audio_rate / 2.0;
    send(usb, 0x89, 48, 0);
    check(voice->externalGateReleased, "USB note-off must release the same note");

    app->midiTick.store(1000);
    send(din, 0x90, 67, 91);
    send(din, 0x90, 67, 0);
    app->service(hardware);

    const auto drum = std::find_if(app->midiEditor.notes.begin(), app->midiEditor.notes.end(), [](const auto& note) {
        return note.lane == drumPad;
    });
    check(drum != app->midiEditor.notes.end(), "drum hit must be published to the sequencer");
    check(drum->pitch == midi_grid::drum_key_for_pad(drumPad), "the drum hit must replay at the original sample pitch");
    check(drum->start * 16 + drum->fine == 683, "USB notes must use the triplet grid");
    check(drum->durationMicro == 768, "held duration must use the sequence's tempo, not the project tempo");
    const auto chromatic = std::find_if(app->midiEditor.notes.begin(), app->midiEditor.notes.end(), [](const auto& note) {
        return note.lane == chromaticPad;
    });
    check(chromatic != app->midiEditor.notes.end() &&
          midi_grid::sampler_pitch_for_note(chromaticPad, chromatic->pitch) == 67,
          "the physical MIDI input must still record chromatic notes");

    app->recording.store(false);
    app->playing.store(false);
    app->slots[chromaticPad].muteGroup.store(0);
    app->slots[chromaticPad].portamentoMs.store(0);
    const auto liveNote = [&](int pitch) {
        return std::any_of(app->voices.begin(), app->voices.end(), [&](const auto& v) {
            return v.active && v.externalNote == pitch && v.pad == chromaticPad &&
                !v.externalGateReleased && v.muteGroupFade < 0;
        });
    };
    app->slots[chromaticPad].mono.store(true);
    for (const int pitch : {60, 64, 67}) send(usb, 0x90, uint8_t(pitch), 100);
    check(!liveNote(60) && !liveNote(64) && liveNote(67), "mono should keep the last note");
    app->midi_lost();
    app->renderExternalMidi(false);
    app->slots[chromaticPad].mono.store(false);
    for (const int pitch : {60, 64, 67}) send(usb, 0x90, uint8_t(pitch), 100);
    check(liveNote(60) && liveNote(64) && liveNote(67), "poly must sustain a USB MIDI chord");
    send(usb, 0x80, 64, 0);
    check(liveNote(60) && !liveNote(64) && liveNote(67), "releasing one chord tone must leave the others held");

    app->midi_lost();
    app->renderExternalMidi(false);
    std::atomic_store(&app->slots[0].sample, std::shared_ptr<const OpenSamplApp::Sample>(sample));
    app->captureSoundKit(0);
    app->playlistMode.store(true);
    app->page.store(7);
    app->playlistTrack.store(4);
    using Input = opensampl_midi_link::TrackInput;
    Input input;
    input.port = Input::Usb;
    input.monitor = true;
    app->arrangerTrackMidiInput[0].store(input.packed());
    input.channel = 1;
    input.monitor = false;
    app->arrangerTrackMidiInput[1].store(input.packed());
    app->arrangerTrackMidiArmed[0].store(true);
    app->arrangerTrackMidiArmed[1].store(true);
    check(app->hasArmedMidiInputs(), "MIDI inputs should arm independently of the cursor track");
    const auto press = [&](SurfaceButton button) {
        app->surface(SurfaceEvent{{}, {SurfaceInput::Kind::Button, uint8_t(button), true}});
    };
    press(SurfaceButton::SeqRecord);
    check(app->playing.load() && app->recording.load() && app->routedInputTake.load() != 0,
          "SEQ REC must start a routed take from the Arranger with armed tracks");
    app->midiAbsoluteTick.store(48);
    send(usb, 0x90, 61, 100);
    app->playlistTrack.store(5);
    send(usb, 0x90, 64, 95);
    send(usb, 0x91, 65, 80);
    send(usb, 0x92, 69, 75);
    const auto routedVoice = [&](int note, int track) {
        return std::any_of(app->voices.begin(), app->voices.end(), [&](const auto& v) {
            return v.active && !v.externalGateReleased && v.externalNote == note &&
                v.externalInputTrack == track;
        });
    };
    check(routedVoice(61, 0), "the monitored MIDI channel must play its routed track");
    check(!routedVoice(65, 1), "the armed channel with monitoring off must be silent");
    check(app->routedInputWrite.load() == 3, "only the three notes on armed channels should record");
    app->midiRenderTick.fetch_add(96);
    send(usb, 0x80, 61, 0);
    send(usb, 0x81, 65, 0);
    check(!routedVoice(61, 0) && routedVoice(64, 0),
          "releasing one chord tone must leave the other monitored tone held");
    press(SurfaceButton::Stop);
    check(!app->recording.load() && app->routedInputTake.load() == 0, "STOP must close the routed take");
    app->renderExternalMidi(false);
    app->serviceRoutedMidiInput();
    std::array<int, 2> recordedPatterns{{-1, -1}};
    for (const auto& clip : app->playlist.clips())
        if (clip.track == 0 || clip.track == 1)
            recordedPatterns[size_t(clip.track)] = opensampl_playlist::sequenceIndex(clip.source);
    check(recordedPatterns[0] >= 0 && recordedPatterns[1] >= 0 && recordedPatterns[0] != recordedPatterns[1],
          "each armed track must create a clip with its own sequence");
    for (size_t track = 0; track < recordedPatterns.size(); ++track) {
        const auto note = std::find_if(app->midiEditor.notes.begin(), app->midiEditor.notes.end(), [&](const auto& n) {
            return n.pattern == recordedPatterns[track];
        });
        check(note != app->midiEditor.notes.end() && note->durationMicro == 96 &&
              midi_grid::sampler_pitch_for_note(0, note->pitch) == (track ? 65 : 61),
              "each recorded clip must store the correct pitch and duration");
    }
    const auto heldTone = std::find_if(app->midiEditor.notes.begin(), app->midiEditor.notes.end(), [&](const auto& n) {
        return n.pattern == recordedPatterns[0] && midi_grid::sampler_pitch_for_note(0, n.pitch) == 64;
    });
    check(heldTone != app->midiEditor.notes.end() && heldTone->durationMicro == 96,
          "stopping the take must finalize a still-held chord tone on its original track");
    check(app->playlistTrack.load() == 5, "recording multiple tracks must preserve arranger focus");

    app->playing.store(false);
    app->recording.store(false);
    app->arrangerTrackMidiSource[1].store(8);
    app->projectNameDraft = "Track MIDI Inputs";
    check(app->saveProject(), "save track MIDI input settings");
    const auto project = app->projectCurrentFile;
    check(project.loadFileAsString().startsWith("OPENSAMPL 73"), "identify track MIDI input projects");
    app = std::make_unique<OpenSamplApp>(nullptr, root);
    check(app->loadProjectFile(project), "reload track MIDI input settings");
    check(app->arrangerTrackMidiInput[0].load() == (Input::Usb | 64) &&
          app->arrangerTrackMidiInput[1].load() == input.packed() &&
          app->arrangerTrackMidiSource[1].load() == 8 &&
          !app->arrangerTrackMidiArmed[0].load() && !app->arrangerTrackMidiArmed[1].load(),
          "save routes and monitoring while clearing session record arms on load");
}
