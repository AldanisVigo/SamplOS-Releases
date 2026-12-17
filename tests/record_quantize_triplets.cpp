// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include <stdexcept>

int main() {
    const auto check = [](bool condition, const char* message) {
        if (!condition) throw std::runtime_error(message);
    };
    using namespace midi_grid;
    constexpr int eighthTriplet = -12;
    check(gridLine(1, eighthTriplet) == 341 && gridLine(2, eighthTriplet) == 683 &&
          gridLine(3, eighthTriplet) == 1024, "three eighth-note triplets must land on the beat");
    for (const int division : recordDivisions) {
        if (division >= 0) continue;
        for (int bar = 0; bar <= 256; ++bar) {
            const int tick = bar * microticks_per_bar;
            check(record_onset(tick, division).tick == tick, "triplet drift across bars");
        }
        for (int index = 0; index < -division; ++index) {
            const int tick = gridLine(index, division);
            check(record_onset(tick, division).tick == tick && gridCeil(tick, division) == tick,
                  "rounded triplet point must stay put when quantized again");
        }
    }
    const auto wrapped = record_onset(4095, eighthTriplet, 4096);
    check(wrapped.tick == 0 && wrapped.forward == 1, "looping take must wrap to the downbeat");
    check(record_onset(1018, eighthTriplet, 0, 9).tick == 1033, "repeat offset must anchor the triplet grid");

    juce::ScopedJuceInitialiser_GUI gui;
    const auto root = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getNonexistentChildFile("samplos-record-triplets", "");
    check(bool(root.createDirectory()), "create test card");
    struct RemoveTestCard {
        juce::File root;
        ~RemoveTestCard() { root.deleteRecursively(); }
    } cleanup{root};
    auto app = std::make_unique<OpenSamplApp>(nullptr, root);
    const auto checkNewProject = [&] {
        check(app->bpm.load() == 90 && app->tempoForSequence(0) == 90, "new projects should start at 90 BPM");
        check(app->recordQuantizeEnabled.load() && app->recordGridTicks.load() == 16 &&
              app->midiEditor.quantizeTicks == 16 && app->lastRecordGridTicks == 16,
              "new projects should start with record quantize and 1/16 TC");
        check(app->metronomeEnabled.load() && app->countInEnabled.load(),
              "new projects should start with metronome and count-in enabled");
    };
    checkNewProject();
    const auto press = [&](SurfaceButton button) {
        for (const bool down : {true, false}) {
            const MidiEvent event{0x90, surface_buttons[size_t(button)].number, uint8_t(down ? 127 : 0)};
            app->surface({event, surface_input(event)});
        }
    };
    press(SurfaceButton::Seq);
    app->setRecordGridTicks(0); // Check the full B3 cycle starting at Off.
    for (const int expected : recordDivisions) {
        press(SurfaceButton::TopRight);
        check(app->recordGridTicks.load() == expected, "B3 must offer all straight and triplet divisions");
    }
    for (int i = 0; i < 4; ++i) press(SurfaceButton::TopRight);
    check(app->recordGridTicks.load() == eighthTriplet, "select 1/8T");
    app->recordQuantizeEnabled.store(true);
    app->midiTick.store(700);
    app->recordPadNote(0, drum_key_for_pad(0), 100);
    check(!app->midiEditor.notes.empty(), "record a pad strike");
    const auto& note = app->midiEditor.notes.back();
    check(note.start * 16 + note.fine == 683, "recorded pad hit must land on the triplet");
    app->bpm.store(111);
    app->recordQuantizeEnabled.store(false);
    app->metronomeEnabled.store(false);
    app->countInEnabled.store(false);
    app->projectNameDraft = "Triplets";
    check(app->saveProject(), "save triplet grid");
    const auto file = app->projectCurrentFile;
    check(file.loadFileAsString().startsWith("OPENSAMPL 70"), "new format must identify a triplet grid");
    app = std::make_unique<OpenSamplApp>(nullptr, root);
    check(app->loadProjectFile(file) && app->recordGridTicks.load() == eighthTriplet &&
          app->lastRecordGridTicks == eighthTriplet, "restore the selection and last division");
    check(app->bpm.load() == 111 && !app->recordQuantizeEnabled.load() &&
          !app->metronomeEnabled.load() && !app->countInEnabled.load(),
          "a saved project must keep its tempo and recording settings");
    check(app->levelsPitchScale.load() == 14, "legacy projects default to the Chromatic Pitch layout");
    app->levelsPitchScale.store(1);
    app->projectNameDraft = "Pitch Scale";
    check(app->saveProject(), "save the Pitch scale with triplet timing");
    const auto scaleProject = app->projectCurrentFile;
    check(scaleProject.loadFileAsString().startsWith("OPENSAMPL 71"), "identify a saved Pitch scale");
    app = std::make_unique<OpenSamplApp>(nullptr, root);
    check(app->loadProjectFile(scaleProject) && app->levelsPitchScale.load() == 1 &&
          app->recordGridTicks.load() == eighthTriplet, "restore the Pitch scale and keep triplet timing");
    check(app->resetEmptyProject(), "start a new project after opening a saved project");
    checkNewProject();
}
