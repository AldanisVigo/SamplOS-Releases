// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include <stdexcept>

namespace {
struct Ports : MidiOutput {
    std::vector<MidiPortInfo> devices {
        {"usb", "fmidi", "USB MIDI", "MIDI Gadget", true, true, false},
        {"din", "MIDI", "External MIDI", "SerialMIDI", true, true, false}
    };
    std::vector<std::pair<std::string, MidiPacket>> sent;
    Clock::time_point wake {};
    const std::vector<MidiPortInfo>& ports() const override { return devices; }
    bool send(const std::string& address, const MidiPacket& packet) override {
        sent.emplace_back(address, packet);
        return true;
    }
    bool sync(bool) override { return false; }
    void wake_at(Clock::time_point at) override { wake = at; }
};
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void exerciseLiveOutput() {
    auto app = std::make_unique<OpenSamplApp>();
    app->bpm.store(130); // The fixed render windows below assume this tempo.
    Ports ports;
    AudioBlock input{}, output{};
    constexpr int channel = 3;
    app->midiOutRoute.store(OpenSamplApp::MidiRoute::Usb);
    app->midiOutChannel.store(channel);
    const auto pad = [&](int index, bool down) {
        const MidiEvent event{0x99, surface_pad_notes[size_t(index)], uint8_t(down ? 100 : 0)};
        app->surface({event, {}, index});
    };
    const auto advance = [&](int blocks) {
        for (int i = 0; i < blocks; ++i) app->render(input, output);
        app->midi_output(ports, App::Clock::now() + std::chrono::seconds(1));
    };
    const auto noteCount = [&](bool on) {
        const auto status = uint8_t((on ? 0x90 : 0x80) | (channel - 1));
        return std::count_if(ports.sent.begin(), ports.sent.end(), [&](const auto& event) {
            return event.first == "usb" && event.second.bytes[0] == status;
        });
    };
    const auto noteOns = [&] {
        std::vector<int> notes;
        for (const auto& event : ports.sent)
            if (event.second.bytes[0] == 0x92) notes.push_back(event.second.bytes[1]);
        return notes;
    };

    app->page.store(0);
    pad(0, true);
    advance(1);
    pad(0, false);
    advance(1);
    check(ports.sent.empty(), "live output must be opt-in");
    app->liveMidiOutEnabled.store(true);
    pad(12, true);
    advance(1);
    check(!app->playing.load() && noteOns() == std::vector<int>{60},
          "pad 13 must trigger its sequencer pitch while stopped, even with an empty sampler pad");
    pad(12, false);
    advance(1);
    check(noteCount(false) == 1 && ports.sent.back().second.bytes[1] == 60, "send a pad release");
    ports.sent.clear();
    pad(0, true);
    pad(0, false);
    advance(6);
    check(noteOns() == std::vector<int>{48} && noteCount(false) == 1, "capture a fast tap within one audio block");

    app->levelsSourcePad.store(0);
    app->page.store(9);
    for (int mode = 0; mode < 8; ++mode) {
        app->levelsMode.store(mode);
        app->progressionStrum.store(mode == 5 ? 127 : 0);
        app->progressionStrumDown.store(mode == 5);
        advance(1);
        ports.sent.clear();
        const bool rhythmic = mode == 2 || mode == 6 || mode == 7;
        pad(mode == 2 ? 7 : 0, true);
        advance(mode == 5 ? 72 : mode == 6 ? 780 : rhythmic ? 240 : 3);
        const auto notes = noteOns();
        check(!notes.empty(), "every 16 Levels mode must transmit while stopped");
        if (mode == 4)
            check(notes == std::vector<int>({48, 52, 55}), "Chords should send every tone");
        if (mode == 5)
            check(notes.size() >= 3 && notes.front() > notes.back() && noteCount(false) == 0,
                  "a downward strum must hold all its chord tones");
        if (rhythmic) check(notes.size() >= 2, "rhythmic modes must repeat while held");
        if (mode == 6) check(notes.size() >= 5, "pattern notes must continue after the first bar");
        pad(mode == 2 ? 7 : 0, false);
        advance(1);
        check(noteCount(false) == noteCount(true), "each sounded note must be released");
        const auto total = ports.sent.size();
        advance(24);
        check(ports.sent.size() == total, "released pads must stop their generated notes");
    }

    const auto knob = [&](SurfaceControl control, uint8_t value) {
        const MidiEvent event{0xb0, surface_controls[size_t(control)].number, value};
        app->surface({event, surface_input(event)});
    };
    const auto pitch = [&](int key) {
        ports.sent.clear();
        pad(key, true);
        advance(1);
        const auto sent = noteOns();
        pad(key, false);
        advance(1);
        return sent;
    };
    app->levelsMode.store(0);
    advance(1);
    check(pitch(5) == std::vector<int>{50}, "Chromatic should retain the original Pitch layout");
    knob(SurfaceControl::K1, 22); // D
    knob(SurfaceControl::K2, 7);  // Major
    check(pitch(3) == std::vector<int>{50} && pitch(5) == std::vector<int>{54},
          "Pitch must send the selected key and major scale");
    knob(SurfaceControl::K2, 14); // Natural Minor
    check(pitch(5) == std::vector<int>{53} && pitch(2) == std::vector<int>{48},
          "Pitch must send minor scale degrees above and below the root");
    knob(SurfaceControl::K3, 75); // +1 octave
    check(pitch(5) == std::vector<int>{65}, "Pitch must retain octave transposition");
    knob(SurfaceControl::K1, 0);
    knob(SurfaceControl::K3, 60);
    app->levelsMode.store(4);
    advance(1);
    ports.sent.clear();
    pad(0, true); // Major and minor triads share their root and fifth.
    pad(1, true);
    advance(1);
    check(noteCount(true) == 4, "shared chord pitches should use a single held note");
    pad(0, false);
    advance(1);
    check(noteCount(false) == 1, "releasing one chord must preserve the other chord's shared pitches");
    app->liveMidiOutEnabled.store(false);
    advance(1);
    check(noteCount(false) == 4, "disabling live output must release every remaining pitch");
}


void exerciseArrangerRouting() {
    using TrackRoute = opensampl_midi_link::TrackRoute;
    juce::File root = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getNonexistentChildFile("samplos-track-midi", "");
    check(root.createDirectory().wasOk(), "create isolated project storage");
    struct RemoveTestCard {
        juce::File path;
        ~RemoveTestCard() { path.deleteRecursively(); }
    } cleanup{root};
    auto app = std::make_unique<OpenSamplApp>(nullptr, root);
    Ports ports;
    AudioBlock in{}, out{};
    const auto progress = [&](int blocks) {
        for (int i = 0; i < blocks; ++i) app->render(in, out);
        app->midi_output(ports, App::Clock::now() + std::chrono::seconds(1));
    };
    const auto route = [&](int track, TrackRoute::Mode mode, bool din, unsigned channel) {
        TrackRoute choice;
        choice.mode = mode;
        choice.din = din;
        choice.channel = channel;
        app->arrangerTrackMidi[size_t(track)].store(int(choice.packed()));
    };
    const auto hasPacket = [&](const std::string& address, unsigned channel, int pitch, bool down) {
        return std::any_of(ports.sent.begin(), ports.sent.end(), [&](const auto& entry) {
            return entry.first == address && entry.second.bytes[0] == ((down ? 0x90u : 0x80u) | (channel - 1)) &&
                entry.second.bytes[1] == pitch;
        });
    };
    const auto hasLocalVoice = [&](int track) {
        return std::any_of(app->voices.begin(), app->voices.end(), [&](const auto& voice) {
            return voice.active && voice.arrangerTrack == track;
        });
    };

    app->page.store(3);
    app->arrangerMixerOpen.store(true);
    app->arrangerMixerChannel.store(0);
    const auto button = [&](SurfaceButton button) {
        const MidiEvent msg{0x90, surface_buttons[size_t(button)].number, 127};
        return app->arrangerRoutingSurface({msg, surface_input(msg)});
    };
    const auto knob = [&](SurfaceControl control, uint8_t value) {
        const MidiEvent msg{0xb0, surface_controls[size_t(control)].number, value};
        return app->arrangerRoutingSurface({msg, surface_input(msg)});
    };
    app->shiftHeld.store(true);
    check(button(SurfaceButton::TopRight), "open track Routing");
    app->shiftHeld.store(false);
    check(button(SurfaceButton::TopMiddle) && app->arrangerMidiRoutingOpen, "open the MIDI Routing page");
    check(knob(SurfaceControl::K1, 64) && knob(SurfaceControl::K2, 0) && knob(SurfaceControl::K3, 8),
          "edit playback mode, destination, and channel with the three knobs");
    const TrackRoute edited(unsigned(app->arrangerTrackMidi[0].load()));
    check(edited.mode == TrackRoute::External && !edited.din && edited.channel == 2, "set External Only on USB-C channel 2");
    check(button(SurfaceButton::TopLeft) && !app->arrangerMidiRoutingOpen && button(SurfaceButton::TopLeft),
          "return from MIDI Routing to the mixer");
    app->page.store(7);
    app->arrangerMixerOpen.store(false);
    app->playlistMode.store(true);
    app->playlistTrack.store(2);
    app->bpm.store(120);
    route(1,TrackRoute::Both,true,5);
    route(2,TrackRoute::Local,false,1);
    auto sample = std::make_shared<OpenSamplApp::Sample>();
    sample->stereo.assign(audio_rate * 2, .15f);
    for (int track = 0; track < 3; ++track) {
        std::atomic_store(&app->slots[0].sample, std::shared_ptr<const OpenSamplApp::Sample>(sample));
        app->captureSoundKit(track);
        app->midiEditor.add(0, 60 + track, 0, 24 + track * 12, 100, track);
        opensampl_playlist::Clip clip;
        clip.track = track;
        clip.source = std::to_string(track + 1);
        check(app->playlist.add(clip) != 0, "add simultaneous Arranger clips");
    }
    app->publishMidi();
    app->publishPlaylist();
    app->midiOutRoute.store(OpenSamplApp::MidiRoute::Usb);
    app->midiOutChannel.store(10);
    app->playing.store(true);
    progress(2);
    check(hasPacket("usb", 2, 60, true) && hasPacket("din", 5, 61, true) && ports.sent.size() == 2,
          "explicit routes must play independently and the selected Local Only track must block global output");
    check(!hasLocalVoice(0) && hasLocalVoice(1) && hasLocalVoice(2),
          "External Only suppresses the local voice while Both and Local Only keep theirs");

    app->arrangerMuted[0].store(true);
    ports.sent.clear();
    progress(1);
    check(ports.sent.size() == 1 && hasPacket("usb", 2, 60, false),
          "muting one MIDI track must release its note without cutting the other route");
    app->playing.store(false);
    progress(1);
    check(hasPacket("din", 5, 61, false), "transport stop releases remaining track notes");

    app->arrangerMuted[0].store(false);
    app->arrangerSolo[1].store(true);
    app->arrangerSeekTick.store(0);
    app->playing.store(true);
    ports.sent.clear();
    progress(2);
    check(ports.sent.size() == 1 && hasPacket("din", 5, 61, true), "solo must filter external tracks just as it filters local tracks");

    app->playing.store(false);
    progress(1);
    app->arrangerSolo[1].store(false);
    route(1,TrackRoute::Both,false,2);
    app->midiEditor.notes[1].pitch = 60;
    app->publishMidi();
    app->arrangerSeekTick.store(0);
    app->playing.store(true);
    ports.sent.clear();
    progress(2);
    check(ports.sent.size() == 1 && hasPacket("usb", 2, 60, true), "overlapping tracks on the same MIDI pitch must share its gate");
    app->arrangerMuted[0].store(true);
    progress(1);
    check(ports.sent.size() == 1, "muting one member of a shared gate must leave the other note held");
    app->playing.store(false);
    progress(1);
    check(ports.sent.size() == 2 && hasPacket("usb", 2, 60, false), "release the shared pitch when its last owner stops");

    app->arrangerMuted[0].store(false);
    check(app->moveArrangerTrack(1, 3), "reorder stopped tracks");
    check(TrackRoute(unsigned(app->arrangerTrackMidi[3].load())).destination() == 2,
          "a moved track must retain its MIDI route");
    check(app->resetEmptyProject(), "reset fixture before checking project serialization");
    check(app->arrangerTrackMidi[3].load() == 0, "a new project resets track MIDI routes");
    route(0,TrackRoute::External,false,2);
    route(3,TrackRoute::Both,true,5);
    app->projectNameDraft = "Track Routing";
    check(app->saveProject(), "save per-track MIDI routes");
    const auto file = app->projectCurrentFile;
    check(file.loadFileAsString().startsWith("OPENSAMPL 72"), "identify the saved track routing format");
    app = std::make_unique<OpenSamplApp>(nullptr, root);
    check(app->loadProjectFile(file) &&
          TrackRoute(unsigned(app->arrangerTrackMidi[0].load())).destination() == 2 &&
          TrackRoute(unsigned(app->arrangerTrackMidi[3].load())).destination() == 21 &&
          app->arrangerTrackMidi[2].load() == 0, "project reopening must restore each route independently");
}

}

int main() {
    juce::ScopedJuceInitialiser_GUI gui;
    auto app = std::make_unique<OpenSamplApp>();
    Ports ports;
    AudioBlock input{}, output{};
    const auto now = App::Clock::now();
    constexpr auto pulse = std::chrono::nanoseconds(20'833'333);
    const auto send = [&](size_t port, uint8_t byte, App::Clock::time_point at) {
        MidiPacket packet;
        packet.size = 1;
        packet.bytes[0] = byte;
        packet.timestamp_ns = uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(at.time_since_epoch()).count());
        app->midi(ports.devices[port], packet);
    };
    app->page.store(2);
    send(0, 0xfa, now);
    send(0, 0xf8, now);
    check(!app->playing.load(), "external transport is off by default");
    app->midiClockEnabled.store(true);
    send(1, 0xfa, now);
    send(1, 0xf8, now);
    check(!app->playing.load(), "the clock setting follows USB-C only");
    send(0, 0xf8, now);
    send(0, 0xf8, now + pulse);
    check(!app->playing.load(), "clock pulses alone must not start transport");
    send(0, 0xfa, now + 2 * pulse);
    check(!app->playing.load(), "start must wait for its first clock");
    app->recording.store(true);
    app->countInEnabled.store(true);
    send(0, 0xf8, now + 2 * pulse);
    check(app->playing.load() && app->recording.load() && app->arrangerSeekTick.load() == 0,
          "USB Start must rewind and keep record armed");
    send(0, 0xf8, now + 3 * pulse);
    const auto timing = app->midiClock.read();
    check(timing.pulses == 1 && std::abs(timing.tempo() - 120.) < .001, "24 clock pulses per quarter imply 120 BPM");
    check(timing.renderTempo(timing.pulseTime, timing.renderOrigin) > 120., "a late renderer should catch up gradually");
    app->render(input, output);
    check(app->sequenceRecordReady.load() && app->midiTick.load() > 0,
          "an external downbeat must bypass the local recording count-in and advance playback");
    app->midiAbsoluteTick.store(320);
    send(0, 0xfc, now + 4 * pulse);
    check(!app->playing.load() && !app->recording.load() && app->midiClockResumeTick == 320,
          "Stop must finish the take and retain a continue position");
    send(0, 0xfb, now + 5 * pulse);
    send(0, 0xf8, now + 5 * pulse);
    check(app->playing.load() && app->arrangerSeekTick.load() == 320, "Continue must resume from Stop");
    app->midi_output(ports, now + std::chrono::seconds(1));
    check(!app->playing.load(), "a missing clock must stop playback");
    check(ports.sent.empty(), "clock following must not transmit when MIDI Out is off");

    app->midiClockEnabled.store(false);
    app->midiOutRoute.store(OpenSamplApp::MidiRoute::Usb);
    app->midiOutChannel.store(4);
    app->midiEditor.add(0, 60, 0, 16, 100, 0);
    app->midiEditor.add(0, 64, 0, 16, 90, 0);
    app->publishMidi();
    app->playing.store(true);
    app->arrangerSeekTick.store(0);
    app->render(input, output);
    const auto future = App::Clock::now() + std::chrono::seconds(1);
    app->midi_output(ports, App::Clock::now());
    check(ports.sent.empty() && ports.wake != App::Clock::time_point{}, "note output should wait for the playback timestamp");
    app->midi_output(ports, future);
    check(ports.sent.size() == 2 && ports.sent[0].first == "usb" &&
          ports.sent[0].second.bytes[0] == 0x93 && ports.sent[0].second.bytes[1] == 60 &&
          ports.sent[1].second.bytes[1] == 64, "send the sequenced chord through USB on channel 4");
    for (int i = 0; i < 60; ++i) app->render(input, output);
    app->midi_output(ports, future);
    check(ports.sent.size() == 4 && ports.sent[2].second.bytes[0] == 0x83 &&
          ports.sent[3].second.bytes[0] == 0x83, "release both notes at their sequenced duration");

    app->midiOutRoute.store(OpenSamplApp::MidiRoute::Din);
    app->arrangerSeekTick.store(0);
    app->render(input, output);
    app->midi_output(ports, future);
    check(ports.sent.size() == 6 && ports.sent[4].first == "din",
          "changing the destination must route new notes to the TRS output");
    app->playing.store(false);
    app->midi_output(ports, future);
    check(ports.sent.size() == 8 && ports.sent[6].second.bytes[0] == 0x83 &&
          ports.sent[7].second.bytes[0] == 0x83, "stopping must release held external voices");

    exerciseLiveOutput();
    exerciseArrangerRouting();
}
