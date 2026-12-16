// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include <stdexcept>

int main() {
    const auto check = [](bool condition, const char* message) {
        if (!condition) throw std::runtime_error(message);
    };

    Session session;
    auto app = std::make_unique<OpenSamplApp>();
    app->attach(session);
    app->bpm.store(300);
    app->midiOutRoute.store(OpenSamplApp::MidiRoute::Usb);
    app->page.store(7);
    app->classicSongOpen.store(true);
    app->sequenceBars[0].store(2);
    app->classicSong = {{0, 2, 2, 2}, {1, 1, 1, 1}};

    auto sample = std::make_shared<OpenSamplApp::Sample>();
    sample->rate = audio_rate;
    sample->stereo.assign(audio_rate * 2 * 4, .15f);
    for (unsigned pad : {0, 1, 2, 3})
        std::atomic_store(&app->slots[pad].sample, std::shared_ptr<const OpenSamplApp::Sample>(sample));
    app->slots[0].linkedPad.store(3);
    app->captureSoundKit(0);
    app->captureSoundKit(1);

    const auto bar = app->sequenceBarTicks(0);
    const int downbeatPitch = midi_grid::drum_key_for_pad(0);
    const int outgoingPitch = downbeatPitch + 1;
    app->midiEditor.add(0, downbeatPitch, bar / 16, 16, 100, 0);
    app->midiEditor.add(0, outgoingPitch, (2 * bar - 64) / 16, 16, 100, 0);
    app->publishMidi();
    app->patterns[1][1][0].store(100);

    const MidiEvent play{0x90, surface_buttons[size_t(SurfaceButton::Play)].number, 127};
    check(app->classicSongSurface({play, surface_input(play)}), "Song Mode should handle Play");
    check(app->playing.load(), "Play should start the song");
    AudioBlock input{}, output{};
    const auto advance = [&](int64_t tick) {
        for (int block = 0; block < 1024 && app->midiAbsoluteTick.load() <= tick; ++block)
            app->render(input, output);
        check(app->midiAbsoluteTick.load() > tick, "Song Mode should reach the requested tick");
    };
    const auto sounding = [&](unsigned pad, int64_t segmentStart) {
        return std::any_of(app->voices.begin(), app->voices.end(), [&](const auto& voice) {
            return voice.active && voice.pad == pad && voice.songSegmentStart == segmentStart;
        });
    };

    const auto drainMidi = [&] {
        std::vector<std::pair<int, bool>> notes;
        opensampl_midi_link::NoteMessage message;
        while (app->midiNoteOutput.peek(message)) {
            notes.emplace_back(message.note, message.velocity != 0);
            app->midiNoteOutput.pop();
        }
        return notes;
    };

    advance(0);
    check(sounding(0, 0) && sounding(3, 0), "the trimmed first bar should trigger the note and its linked pad");
    check(app->startVoice(2, 100) != nullptr, "a live pad should sound during the song");

    advance(bar - 40);
    const auto beforeRepeat = drainMidi();
    check(!beforeRepeat.empty() && beforeRepeat.back() == std::make_pair(outgoingPitch, true),
          "the outgoing MIDI note must still be held just before the repeat");

    advance(bar);
    const auto atRepeat = drainMidi();
    check(atRepeat == std::vector{std::make_pair(outgoingPitch, false), std::make_pair(downbeatPitch, true)},
          "the outgoing MIDI note must turn off before the next downbeat");
    check(sounding(0, bar) && sounding(3, bar), "the repeat must start its own voices");
    check(!sounding(0, 0) && !sounding(3, 0), "the repeat must retire both outgoing voices");
    check(sounding(2, -1), "the repeat must leave the live pad alone");

    advance(2 * bar);
    check(!sounding(0, bar) && !sounding(3, bar), "the next row must retire the previous sequence");
    check(sounding(1, 2 * bar), "the second sequence must strike on its first tick");
    check(sounding(2, -1), "the row change must leave the live pad alone");
}
