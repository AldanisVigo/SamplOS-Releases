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
    const auto button = [&](SurfaceButton which, bool down) {
        const MidiEvent midi{uint8_t(down ? 0x90 : 0x80), surface_buttons[size_t(which)].number,
                             uint8_t(down ? 127 : 0)};
        app->surface({midi, surface_input(midi)});
    };
    const auto press = [&](SurfaceButton which) {
        button(which, true);
        button(which, false);
    };
    const auto tap = [&](int pad) {
        app->surface({{0x99, surface_pad_notes[size_t(pad)], 127}, {}, pad});
        app->surface({{0x89, surface_pad_notes[size_t(pad)], 0}, {}, pad});
    };
    const auto click = [&](int x, int y) {
        int screenY = 0;
        while (screenY < 240 && app->displayContentY(screenY) < y) ++screenY;
        app->remotePointerPress(x, screenY, 0);
        app->remotePointerRelease();
    };

    app->sequenceCreated[15].store(true);
    app->sequenceCreated[16].store(true);
    app->sequenceBars[16].store(3);
    app->activeBank.store(3);
    button(SurfaceButton::Shift, true);
    tap(11);
    button(SurfaceButton::Shift, false);
    check(app->classicSongOpen.load(), "enter Song Mode from the Arranger");
    press(SurfaceButton::TopLeft);
    check(app->classicSongView == OpenSamplApp::SongView::Picker && app->classicSongBank.load() == 0,
          "B1 opens the add grid at bank A");
    app->displayLayout.store(OpenSamplApp::DisplayLayout::Overlay);
    click(20, 200);
    click(250, 112);
    tap(3);
    check(app->classicSong.size() == 2 && app->classicSong[0].sequence == 0 &&
          app->classicSong[1].sequence == 15 && !app->sequenceCreated[3].load(),
          "bottom left is A1, top right is A16, and empty pads leave the list alone");
    press(SurfaceButton::PadBank);
    tap(0);
    tap(0);
    check(app->classicSong.size() == 4 && app->classicSong[2].sequence == 16 &&
          app->classicSong[2].lastBar == 3 && app->classicSong[3].sequence == 16 &&
          app->classicSongView == OpenSamplApp::SongView::Picker &&
          app->activeBank.load() == 3 && app->activePattern.load() == 0,
          "Bank lets multiple taps append sequences without changing the active kit");
    click(25, 231);
    check(app->classicSongView == OpenSamplApp::SongView::List, "B1 Back closes the add grid");
    press(SurfaceButton::TopMiddle);
    press(SurfaceButton::Erase);
    check(app->classicSong.size() == 2 && app->sequenceCreated[16].load(),
          "B2 and Erase each remove the highlighted entry in one press");
    button(SurfaceButton::Shift, true);
    press(SurfaceButton::Minus);
    button(SurfaceButton::Shift, false);
    check(app->classicSong.size() == 3 && app->classicSong.back().sequence == 16,
          "undo restores the removed row");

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
