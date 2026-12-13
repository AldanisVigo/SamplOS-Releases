// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include <stdexcept>

int main() {
    const auto check = [](bool condition, const char* message) {
        if (!condition) throw std::runtime_error(message);
    };
    juce::ScopedJuceInitialiser_GUI gui;
    auto app = std::make_unique<OpenSamplApp>();
    const auto press = [&](SurfaceButton button) {
        for (const bool down : {true, false}) {
            const MidiEvent event{0x90, surface_buttons[size_t(button)].number, uint8_t(down ? 127 : 0)};
            app->surface({event, surface_input(event)});
        }
    };

    const auto pad = [&](int index, bool down) {
        const MidiEvent event{0x99, surface_pad_notes[size_t(index)], uint8_t(down ? 100 : 0)};
        app->surface({event, surface_input(event), index});
    };

    auto windpipe = std::make_shared<opensampl_instruments::Assignment>();
    windpipe->type = opensampl_instruments::Instrument::Windpipe;
    std::atomic_store(&app->sequenceInstruments[0],
                      std::shared_ptr<const opensampl_instruments::Assignment>(windpipe));
    opensampl_playlist::Clip clip;
    clip.kind = opensampl_playlist::Kind::Pattern;
    clip.source = "1";
    clip.position = 0;
    clip.length = clip.sourceLength = 4096;
    check(app->playlist.add(std::move(clip)) != 0, "create Windpipe clip");
    app->publishPlaylist();

    constexpr int sourcePad = 12;
    app->chooseSequence(1);
    auto sample = std::make_shared<OpenSamplApp::Sample>();
    sample->stereo.assign(8192, .25f);
    std::atomic_store(&app->slots[sourcePad].sample, std::shared_ptr<const OpenSamplApp::Sample>(sample));
    app->captureSoundKit(1);
    app->page.store(0);
    check(app->usesArrangerPlayback(0), "Main must have an Arranger timeline to reproduce the bug");
    app->playlistMode.store(true);
    pad(sourcePad, true);
    pad(sourcePad, false);
    app->levelsMode.store(2);
    press(SurfaceButton::SixteenLevels);
    press(SurfaceButton::SeqRecord);
    check(app->recording.load() && app->activePattern.load() == 1 &&
          app->levelsRecordClipId.load() == 0 && !app->playlistMode.load(),
          "REC from Main's 16 Levels must arm sequence 2 without selecting the Windpipe clip");

    app->countInEnabled.store(false);
    press(SurfaceButton::Play);
    AudioBlock input{}, output{};
    app->render(input, output);
    pad(5, true);
    app->render(input, output);
    check(app->levelRecordWrite.load() > 0, "Ratchet must enqueue a note");
    const auto& note = app->levelRecorded[0];
    check(note.pattern == 1 && note.pad == sourcePad && note.clipId == 0,
          "the roll must record the 808 on pad 13 in sequence 2");
    check(std::any_of(app->voices.begin(), app->voices.end(), [&](const auto& voice) {
        return voice.active && voice.pad == sourcePad && voice.sample == sample && !voice.instrument;
    }), "the recorded strike must monitor the 808 sample");
    pad(5, false);
    press(SurfaceButton::Stop);
    app->render(input, output);
    app->noteRepeatLatched.store(true);
    press(SurfaceButton::SeqRecord);
    press(SurfaceButton::Play);
    pad(5, true);
    app->render(input, output);
    check(app->repeatWrite.load() > 0, "transport-synced Ratchet must enqueue a note");
    const auto& repeat = app->repeatQueue[0];
    check(repeat.pattern == 1 && repeat.pad == sourcePad && repeat.clipId == 0,
          "transport-synced Ratchet must also record the selected sample sequence");
    pad(5, false);
    press(SurfaceButton::Stop);
    press(SurfaceButton::SixteenLevels);
    app->page.store(7);
    press(SurfaceButton::SixteenLevels);
    check(app->usesArrangerPlayback(9), "opening 16 Levels from Arranger must keep timeline recording");
}
