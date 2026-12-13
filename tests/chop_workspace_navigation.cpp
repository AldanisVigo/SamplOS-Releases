// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "surface/controls.h"
#include <stdexcept>

int main() {
    const auto check = [](bool condition, const char* message) {
        if (!condition) throw std::runtime_error(message);
    };
    auto app = std::make_unique<OpenSamplApp>();
    auto sample = std::make_shared<OpenSamplApp::Sample>();
    sample->rate = 48000;
    sample->stereo.resize(96000);
    std::atomic_store(&app->slots[0].sample, std::shared_ptr<const OpenSamplApp::Sample>(sample));

    const auto send = [&](SurfaceButton key, bool down, bool syncing = false) {
        const MidiEvent midi{0x90, surface_buttons[unsigned(key)].number, uint8_t(down ? 127 : 0)};
        app->surface({midi, surface_input(midi), -1, syncing, 0});
    };
    const auto press = [&](SurfaceButton key) {
        send(key, true);
        send(key, false);
    };

    press(SurfaceButton::Chop);
    app->manualSliceStarts[0].store(0.f);
    app->manualSliceEnds[0].store(.5f);
    app->manualSliceStarts[1].store(.5f);
    app->manualSliceEnds[1].store(1.f);
    app->manualSliceCount.store(2);
    app->slots[0].chopMarker.store(1);
    app->chopMarkerSelected.store(true);
    const int note = app->midiEditor.add(0, 60, 0, 16, 100, 0);
    for (auto& event : app->midiEditor.notes)
        if (event.id == note) event.chop = {.5f, 1.f, 3.f, false};
    const int other = app->midiEditor.add(0, 60, 16, 16, 100, 0);
    for (auto& event : app->midiEditor.notes)
        if (event.id == other) event.chop = {0.f, .5f, -3.f, false};
    app->publishMidi();

    press(SurfaceButton::TopMiddle);
    check(!app->manualChopMode.load(), "manual audition must end outside Chop");
    press(SurfaceButton::TopMiddle);
    check(app->tuningChops() && app->chopTuneSelected == 1 &&
          app->chopTuneSlots[1].pitch.load() == 3, "Tune must restore the selected recorded slice pitch");
    const MidiEvent fader{0xb0, surface_controls[unsigned(SurfaceControl::Fader)].number, 95};
    app->surface({fader, surface_input(fader)});
    press(SurfaceButton::Sample);
    check(app->page.load() == 0 && !app->manualChopMode.load(), "main must use the normal kit");
    for (const auto& event : std::atomic_load(&app->midiPlayback)->notes) {
        if (event.id == note) check(event.chop.semitones == 12.f, "recorded pitch must survive leaving Sample Edit");
        if (event.id == other) check(event.chop.semitones == -3.f, "other slices must retain their pitch");
    }
    press(SurfaceButton::Chop);
    press(SurfaceButton::TopLeft);
    press(SurfaceButton::TopMiddle);
    check(app->manualChopMode.load() && app->manualSliceCount.load() == 2 &&
          app->manualSliceStarts[1].load() == .5f, "tab navigation must restore manual chop markers");

    send(SurfaceButton::Shift, true);
    send(SurfaceButton::TopMiddle, true, true);
    check(app->manualChopMode.load(), "surface state sync must not change Chop mode");
    press(SurfaceButton::TopMiddle);
    press(SurfaceButton::TopMiddle);
    send(SurfaceButton::Shift, false);
    check(app->thresholdChopMode && !app->manualChopMode.load(), "explicit mode change must work");
    press(SurfaceButton::TopLeft);
    press(SurfaceButton::TopMiddle);
    check(app->thresholdChopMode, "tab navigation must restore the selected mode");
}
