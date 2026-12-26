// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "sample_edit_trim.h"
#include <iostream>
#include <stdexcept>

namespace {
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
}

int main() {
    juce::ScopedJuceInitialiser_GUI gui;
    juce::TemporaryFile storage;
    const auto root = storage.getFile();
    check(root.createDirectory().wasOk(), "create test storage");
    struct Cleanup {
        juce::File directory;
        ~Cleanup() { directory.deleteRecursively(); }
    } cleanup {root};
    checkSampleEditTrim(root);

    const auto app = std::make_unique<OpenSamplApp>(nullptr, root);
    const auto emit = [&](MidiEvent event, int pad = -1) { app->surface({event, surface_input(event), pad}); };
    const auto button = [&](SurfaceButton control, bool down) {
        emit({uint8_t(down ? 0x90 : 0x80), surface_buttons[size_t(control)].number, uint8_t(down ? 127 : 0)});
    };
    const auto press = [&](SurfaceButton control) {
        button(control, true);
        button(control, false);
    };
    const auto cc = [&](SurfaceControl knob, int value) {
        emit({0xb0, surface_controls[size_t(knob)].number, uint8_t(value)});
    };
    const auto wheel = [&](int detents) { cc(SurfaceControl::Wheel, detents & 127); };
    const auto fader = [&](int value) { cc(SurfaceControl::Fader, value); };
    auto sample = std::make_shared<OpenSamplApp::Sample>();
    sample->stereo.assign(8192, .2f);
    sample->rate = audio_rate;
    const auto wav = root.getChildFile("Test sample.wav");
    check(OpenSamplApp::writeFloatWav(wav, sample->stereo.data(), sample->frames(), audio_rate),
          "write audition fixture");
    sample->path = wav.getFullPathName();
    sample->name = "Test sample";
    auto& slot = app->slots[0];
    std::atomic_store(&slot.sample, std::shared_ptr<const OpenSamplApp::Sample>(sample));
    app->captureSoundKitPad(0, 0);
    press(SurfaceButton::Sample);
    fader(76);
    const float mainPadLevel = slot.gain.load();
    check(mainPadLevel > 0.f && mainPadLevel < 1.f, "set the source pad level on MAIN");
    app->previewVolume.store(0.f);
    app->master.store(.5f);
    const auto tap = [&](int pad) {
        emit({0x99, surface_pad_notes[size_t(pad)], 127}, pad);
        emit({0x89, surface_pad_notes[size_t(pad)], 0}, pad);
    };
    const auto checkAudition = [&](float scale, const char* message) {
        std::array<int32_t, 128> frames {};
        app->mixBrowserPreview(frames.data(), frames.size() / 2);
        const auto actual = frames.back() / 2147483647.0;
        check(std::abs(actual - .2 * mainPadLevel * .5 * scale) < .00001, message);
    };

    press(SurfaceButton::Chop);
    if (app->manualChopMode.load()) {
        button(SurfaceButton::Shift, true);
        press(SurfaceButton::TopMiddle);
        button(SurfaceButton::Shift, false);
    }
    check(!app->manualChopMode.load() && !app->thresholdChopMode, "enter automatic Chop");
    tap(1);
    checkAudition(1.f, "automatic Chop follows the source pad level instead of the physical slice pad");
    button(SurfaceButton::Shift, true);
    press(SurfaceButton::TopMiddle);
    button(SurfaceButton::Shift, false);
    app->serviceChopAssignment();
    tap(0);
    checkAudition(1.f, "threshold Chop follows the MAIN pad level");
    button(SurfaceButton::Shift, true);
    press(SurfaceButton::TopMiddle);
    button(SurfaceButton::Shift, false);
    tap(0);
    tap(0);
    checkAudition(1.f, "a manual Chop slice follows the MAIN pad level");
    press(SurfaceButton::TopMiddle);
    press(SurfaceButton::TopMiddle);
    check(app->tuningChops(), "open the recorded slice Tune view");
    tap(0);
    checkAudition(1.f, "slice Tune preview follows the MAIN pad level");
    press(SurfaceButton::Sample);

    app->page.store(1);
    app->openPadWaveEditor();
    press(SurfaceButton::Play);
    checkAudition(1.f, "Wave Edit playback follows the MAIN pad level");
    app->clipEditorWaveform.wait();
    app->serviceClipEditor();
    press(SurfaceButton::TopMiddle);
    checkAudition(1.f, "Wave Edit range preview follows the MAIN pad level");
    press(SurfaceButton::TopLeft);

    app->editTab.store(4);
    app->editControl.store(3);
    press(SurfaceButton::TopLeft);
    check(app->editTab.load() == 3 && app->editControl.load() == 2,
          "an Envelope field does not leave Tune focused on a read-only row");
    app->editControl.store(0);
    wheel(-1);
    check(app->editControl.load() == 2, "Tune wraps across the editable controls");
    press(SurfaceButton::WheelPush);
    check(app->editControl.load() == 0, "Tune push skips read-only key and BPM");
    fader(64);
    button(SurfaceButton::Shift, true);
    fader(65);
    check(slot.pitch.load() == 1, "one fine fader step changes pitch by one semitone");
    fader(64);
    check(slot.pitch.load() == 0, "fine fader steps work in both directions");
    button(SurfaceButton::Shift, false);

    app->editTab.store(5);
    app->sampleEq6Parameter = 0;
    fader(1);
    wheel(1);
    check(app->sampleEq6Parameter == 1, "move to the EQ gain field");
    const float gain = app->sampleEq6Parameters(0)[1];
    button(SurfaceButton::Shift, true);
    fader(100);
    check(app->sampleEq6Parameters(0)[1] == gain, "EQ gain starts from its own fader baseline");
    fader(101);
    check(app->sampleEq6Parameters(0)[1] > gain, "second move edits EQ gain");
    button(SurfaceButton::Shift, false);

    app->clearEditHistory();
    app->editTab.store(4);
    app->editControl.store(0);
    const float initialDecay = slot.decay.load();
    fader(52);
    const float changedAttack = slot.attack.load();
    wheel(1);
    fader(84);
    check(app->editUndo.size() == 2, "consecutive fader edits to attack and decay undo separately");
    button(SurfaceButton::Shift, true);
    press(SurfaceButton::Minus);
    check(slot.attack.load() == changedAttack && slot.decay.load() == initialDecay,
          "undo restores decay and keeps the preceding attack edit");
    button(SurfaceButton::Shift, false);

    app->editTab.store(12);
    app->editControl.store(2);
    press(SurfaceButton::WheelPush);
    check(app->editControl.load() == 0, "Articulations skips its empty fourth field");
    fader(0);
    button(SurfaceButton::Shift, true);
    fader(1);
    check(slot.articulation.load() == 1, "fine fader moves articulation mode by one choice");
    button(SurfaceButton::Shift, false);

    app->editTab.store(2);
    button(SurfaceButton::Shift, true);
    press(SurfaceButton::TopRight);
    button(SurfaceButton::Shift, false);
    check(app->padLayersOpen, "open Pad Layers from the hardware shortcut");
    wheel(1);
    check(app->padLayerRow == 1, "select an empty layer");
    press(SurfaceButton::TopRight);
    const auto randomLayers = std::atomic_load(&slot.layers);
    check(randomLayers && randomLayers->mode == OpenSamplApp::LayerPlay::Random,
          "change pad-wide layer mode on an empty row");
    wheel(-1);
    cc(SurfaceControl::K3, 64);
    check(std::atomic_load(&slot.layers)->layers[0].gain == 1.f, "layer midpoint sets unity gain");
    cc(SurfaceControl::K3, 127);
    const auto layers = std::atomic_load(&slot.layers);
    check(layers->layers[0].gain == 2.f, "layer knob reaches the imported gain ceiling");
    press(SurfaceButton::TopMiddle);
    checkAudition(2.f, "layer audition combines its own gain with the MAIN pad level");
    cc(SurfaceControl::K3, 127);
    check(std::atomic_load(&slot.layers) == layers, "unchanged control value leaves the snapshot intact");
    emit({0x99, 36, 127}, 0);
    emit({0x89, 36, 46}, 0);
    check(!app->padLayerConsumed[0], "nonzero note-off velocity releases modal pad capture");

    const auto keygroup = std::make_shared<const OpenSamplApp::KeygroupProgram>();
    std::atomic_store(&slot.keygroup, keygroup);
    cc(SurfaceControl::K3, 0);
    press(SurfaceButton::TopRight);
    check(std::atomic_load(&slot.layers) == layers, "keygroup inspection does not edit its unused drum layers");
    press(SurfaceButton::TopLeft);
    app->page.store(0);
    app->playlistMode.store(false);
    app->playing.store(true);
    app->midiAbsoluteTick.store(80);
    const int past = app->midiEditor.add(0, 60, 4, 1, 100);
    const int crossed = app->midiEditor.add(0, 60, 6, 1, 100);
    const int future = app->midiEditor.add(0, 60, 8, 1, 100);
    const int other = app->midiEditor.add(1, 61, 6, 1, 100);
    const int otherSequence = app->midiEditor.add(0, 60, 6, 1, 100, 1);
    button(SurfaceButton::Erase, true);
    emit({0x99, 36, 127}, 0);
    app->midiAbsoluteTick.store(112);
    press(SurfaceButton::PadBank);
    emit({0x89, 36, 64}, 0);
    const auto exists = [&](int id) {
        return std::any_of(app->midiEditor.notes.begin(), app->midiEditor.notes.end(),
                           [&](const auto& note) { return note.id == id; });
    };
    check(!exists(crossed) && exists(past) && exists(future) && exists(other) && exists(otherSequence),
          "live erase removes only the arm-to-release interval for the original pad and sequence");
    check(!app->erasePadHeld[0].load(), "a bank change cannot leave the original pad armed");
    button(SurfaceButton::Erase, false);
    std::cout << "Sample Edit controls passed\n";
}
