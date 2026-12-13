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
}
