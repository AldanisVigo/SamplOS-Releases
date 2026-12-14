// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "surface/controls.h"
#include "surface/pads.h"
#include <stdexcept>

int main() {
    const auto check = [](bool condition, const char* message) {
        if (!condition) throw std::runtime_error(message);
    };
    juce::ScopedJuceInitialiser_GUI gui;
    const auto root = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getNonexistentChildFile("samplos-chop-audit", "");
    check(bool(root.createDirectory()), "create test card");
    struct RemoveTestCard {
        juce::File root;
        ~RemoveTestCard() { root.deleteRecursively(); }
    } cleanup{root};
    const auto file = root.getChildFile("source.wav");
    const std::vector<float> stereo(96000);
    check(OpenSamplApp::writeFloatWav(file, stereo.data(), stereo.size() / 2, 48000), "write source WAV");
    auto app = std::make_unique<OpenSamplApp>(nullptr, root);
    check(app->assignFile(0, file, false), "load source WAV");
    app->projectNameDraft = "Unedited";
    check(app->saveProject(), "save an unedited legacy-format project");
    const auto legacy = app->projectCurrentFile;

    const auto send = [&](SurfaceButton key, bool down, bool syncing = false) {
        const MidiEvent midi{0x90, surface_buttons[unsigned(key)].number, uint8_t(down ? 127 : 0)};
        app->surface({midi, surface_input(midi), -1, syncing, 0});
    };
    const auto press = [&](SurfaceButton key) {
        send(key, true);
        send(key, false);
    };
    const auto pad = [&](int index, bool down) {
        const MidiEvent midi{0x99, surface_pad_notes[size_t(index)], uint8_t(down ? 127 : 0)};
        app->surface({midi, {}, index});
    };
    const auto knob = [&](SurfaceControl key, int value) {
        const MidiEvent midi{0xb0, surface_controls[size_t(key)].number, uint8_t(value)};
        app->surface({midi, surface_input(midi)});
    };

    press(SurfaceButton::Chop);
    app->manualSliceStarts[0].store(0.f);
    app->manualSliceEnds[0].store(.5f);
    app->manualSliceStarts[1].store(.5f);
    app->manualSliceEnds[1].store(1.f);
    app->manualSliceCount.store(2);
    check(app->projectHasUnsavedChanges(), "new markers must mark the project dirty");
    app->setManualChopEdge(1, true, .6f, 2, true);
    app->setManualChopEdge(1, true, .7f, 2, true);
    app->undoManualChop(false);
    check(app->manualSliceStarts[1].load() == .5f && app->manualSliceEnds[0].load() == .5f,
          "one undo must revert the whole shared-edge gesture");
    app->undoManualChop(true);
    check(app->manualSliceStarts[1].load() == .7f, "redo must restore the edited edge");
    app->undoManualChop(false);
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
    send(SurfaceButton::Shift, true);
    press(SurfaceButton::Chop);
    send(SurfaceButton::Shift, false);
    pad(15, true);
    pad(15, false);
    check(app->editTab.load() == 3 && !app->tuningChops(),
          "opening Tune from the tool grid edits the pad even after tuning its chops");
    app->surface({fader, surface_input(fader)});
    check((*std::atomic_load(&app->playbackSoundKits[0]))[0].pitch == 12,
          "pad tuning publishes to the sequence kit");
    press(SurfaceButton::TopRight);
    check(app->sampleEditTask.valid() && !app->tuneAnalysis.valid(),
          "B3 in Pad Tune queues a pitch render instead of key analysis");
    press(SurfaceButton::Sample);
    const auto* padVoice = app->startVoice(0, 127);
    check(padVoice && std::abs(padVoice->increment * audio_rate / padVoice->sample->rate - 2.) < .0001,
          "pad playback uses the new pitch after leaving Sample Edit");
    app->slots[0].pitch.store(0);
    app->publishSampleEditFields(0, 3, 0);
    app->sampleEditTask.wait();
    app->serviceSampleEdit();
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
    app->refreshThresholdPreview(0);
    SurfaceLights thresholdLights;
    app->lights(thresholdLights, OpenSamplApp::Clock::now());
    unsigned litSlices = 0;
    thresholdLights.update([&](const MidiPacket& packet) {
        if (packet.size == 12 && packet.bytes[7] < 16 &&
            (packet.bytes[8] || packet.bytes[9] || packet.bytes[10]))
            litSlices |= 1u << packet.bytes[7];
        return true;
    }, 128);
    check(litSlices == 1, "Threshold lights only the single playable slice when the source has no transients");
    pad(0, true);
    pad(0, false);
    check(bool(std::atomic_load(&app->previewPublished)), "Threshold can audition the uncut source");
    app->thresholdBoundaries = {0.f, .5f, 1.f};
    std::atomic_store(&app->slots[1].sample, std::atomic_load(&app->slots[0].sample));
    app->refreshThresholdPreview(1);
    check(app->thresholdBoundaries.size() == 2, "manual Threshold adjustments cannot leak to a different pad using the same WAV");

    // Queue assignment, then switch away before the periodic service processes it.
    press(SurfaceButton::TopRight);
    check(app->chopRequested.has_value(), "assignment should be queued");
    press(SurfaceButton::Sample);
    check(!std::atomic_load(&app->previewPublished), "leaving Chop releases the previous slice audition");
    app->chooseSequence(1);
    app->serviceChopAssignment();
    check(!app->chopRequested && app->activePattern.load() == 1 &&
          !std::atomic_load(&app->slots[0].sample), "a delayed assignment must not affect a new sequence");
    app->chooseSequence(0);
    press(SurfaceButton::Chop);
    if (app->thresholdChopMode) {
        send(SurfaceButton::Shift, true);
        press(SurfaceButton::TopMiddle);
        send(SurfaceButton::Shift, false);
    }
    check(app->manualChopMode.load() && app->manualSliceCount.load() == 2,
          "returning to the source must restore manual slices");
    press(SurfaceButton::TopMiddle);
    press(SurfaceButton::TopMiddle);
    app->chopTuneSelected = 0;
    app->midiEditor.notes.clear();
    app->publishMidi();
    app->surface({fader, surface_input(fader)});
    check(app->projectHasUnsavedChanges(), "unrecorded tuning must mark the project dirty");
    app->projectNameDraft = "Tuned";
    check(app->saveProject(), "save unrecorded tune");
    const auto tuned = app->projectCurrentFile;
    check(tuned.loadFileAsString().startsWith("OPENSAMPL 69"), "write manual tuning format");
    app = std::make_unique<OpenSamplApp>(nullptr, root);
    check(app->loadProjectFile(tuned), "a fresh app must open tuned project");
    app->page.store(0);
    press(SurfaceButton::Chop);
    const auto* restored = app->stagedChopTune(0, 0, 0);
    check(app->manualSliceCount.load() == 2 && restored && restored->pitch.load() == 12,
          "unrecorded manual slice tuning and markers must survive project reopen");
    check(app->loadProjectFile(legacy) && app->savedManualChops.empty(),
          "older projects must still open without tune data from the previous project");
    app->page.store(0);
    press(SurfaceButton::Chop);
    send(SurfaceButton::Shift, true);
    press(SurfaceButton::TopMiddle);
    app->slots[0].chopCount.store(4);
    for (int i = 0; i <= 4; ++i) app->slots[0].chopPositions[size_t(i)].store(float(i) / 4);
    send(SurfaceButton::Shift, false);
    pad(1, true);
    pad(1, false);
    knob(SurfaceControl::K3, 64);
    send(SurfaceButton::Shift, true);
    press(SurfaceButton::TopRight);
    send(SurfaceButton::Shift, false);
    check(app->slots[0].chopCount.load() == 3 && app->slots[0].chopPositions[1].load() == .25f,
          "merge removes the focused right edge, not the selected slice's left edge");
    app->chooseSequence(1);
    app->chooseSequence(0);
    check(app->slots[0].chopCount.load() == 3 && app->slots[0].chopPositions[2].load() == .75f,
          "the merged region must survive a sequence switch");
    app->slots[0].start.store(.9999f);
    app->slots[0].end.store(.99991f);
    const auto before = std::atomic_load(&app->slots[1].sample);
    check(!app->chopSample(0), "a narrow trim must not create empty duplicate slices");
    check(std::atomic_load(&app->slots[1].sample) == before, "invalid Regions assignment must keep the destination bank intact");

    check(app->loadProjectFile(legacy), "start the hardware sequence-switch scenario");
    app->page.store(0);
    app->chooseSequence(1);
    const auto nextFile = root.getChildFile("sequence-two.wav");
    check(file.copyFileTo(nextFile) && app->assignFile(4, nextFile, false),
          "load a different sample on a non-first pad in sequence two");
    const auto targetSample = (*app->sequenceKits[1])[4].sample;
    app->chooseSequence(0);
    press(SurfaceButton::Chop);
    app->manualSliceStarts[0].store(0.f);
    app->manualSliceEnds[0].store(.25f);
    app->manualSliceCount.store(1);
    const auto oldSample = app->manualSourceSample;

    send(SurfaceButton::Shift, true);
    press(SurfaceButton::Seq);
    send(SurfaceButton::Shift, false);
    pad(1, true);
    pad(1, false);
    check(app->activePattern.load() == 1 && app->page.load() == 2 && !app->manualChopMode.load(),
          "selecting the new sequence must close the old Chop session");
    pad(4, true);
    pad(4, false);
    check(app->selectedPad.load() == 4, "the pad press must select the source in the new sequence");
    // Simulate a stale live audition slot at the same pad index.
    std::atomic_store(&app->slots[4].sample, oldSample);
    press(SurfaceButton::Chop);
    check(app->activePattern.load() == 1 && app->chopWorkspaceSequence == 1 &&
          app->manualChopSource.load() == 4 && app->manualSourceSample == targetSample &&
          app->manualSliceCount.load() == 0,
          "Chop must use the pressed pad in the current sequence, independent of the old audition");
    press(SurfaceButton::Sample);
    app->chooseSequence(0);
    press(SurfaceButton::Chop);
    check(app->manualSourceSample == oldSample && app->manualSliceCount.load() == 1 &&
          app->manualSliceEnds[0].load() == .25f, "the earlier sequence must keep its own workspace");
    press(SurfaceButton::PadBank);
    check(app->selectedPad.load() != app->manualChopSource.load(), "change the ordinary pad bank during Chop");
    juce::Image frame(juce::Image::RGB, 320, 240, true);
    juce::Graphics graphics(frame);
    app->draw(graphics);
    check(app->sampleEditWaveSource.lock() == oldSample, "Manual Chop still displays the original source");
    for (auto& created : app->sequenceCreated) created.store(true);
    check(!app->assignManualChopsToNewSequence() && app->manualChopAssignError &&
          std::string_view(app->manualChopAssignError) == "NO FREE SEQUENCE",
          "Manual Chop explains when the project has no destination sequence");
}
