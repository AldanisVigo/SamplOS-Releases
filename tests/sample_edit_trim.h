// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "opensampl/opensampl_app.h"
#include "surface/pads.h"
#include <stdexcept>

inline void checkSampleEditTrim(const juce::File& root) {
    const auto check = [](bool condition, const char* message) {
        if (!condition) throw std::runtime_error(message);
    };
    using namespace opensampl_sample_edit;
    std::vector<float> waveform(294 * 128 * 2);
    waveform[(10 * 128 + 7) * 2 + 1] = -.95f; // Between coarse samples, right channel only.
    const auto exact = measureWaveform(waveform, {0., 1.}, indexWaveformPeaks(waveform));
    check(exact[9] == 0.f && exact[10] == .95f && exact[11] == 0.f,
          "peak overview keeps a one-frame transient in its pixel column");
    const WaveformView zoomed {.25, .75};
    check(zoomed.column(.249) == -1 && zoomed.column(.751) == -1 &&
          zoomed.column(.25) == 0 && zoomed.column(.75) == waveformColumns - 1,
          "hide markers just outside the visible waveform");

    constexpr int frames = 32000;
    const auto sampleFile = root.getChildFile("trim-test.wav");
    check(OpenSamplApp::writeFloatWav(sampleFile, waveform.data(), frames, 48000), "write trim sample");
    const auto app = std::make_unique<OpenSamplApp>(nullptr, root);
    check(app->assignFile(0, sampleFile, false), "load trim sample");
    check(app->padPlayhead[0].load() < 0.f, "a fresh editor has no playback cursor");
    const auto emit = [&](MidiEvent midi, int pad = -1, bool syncing = false) {
        app->surface({midi, surface_input(midi), pad, syncing});
    };
    const auto key = [&](SurfaceButton button, bool down) {
        emit({0x90, surface_buttons[size_t(button)].number, uint8_t(down ? 127 : 0)});
    };
    const auto cc = [&](SurfaceControl knob, int value, bool syncing = false) {
        emit({0xb0, surface_controls[size_t(knob)].number, uint8_t(value)}, -1, syncing);
    };
    key(SurfaceButton::Shift, true);
    key(SurfaceButton::Chop, true);
    key(SurfaceButton::Chop, false);
    key(SurfaceButton::Shift, false);
    emit({0x99, surface_pad_notes[12], 127}, 12);
    emit({0x89, surface_pad_notes[12], 0}, 12);
    check(app->page.load() == 1 && app->editTab.load() == 0, "open Trim from the Sample Edit grid");
    auto& slot = app->slots[0];
    const auto first = [&] { return int(std::floor(slot.start.load() * (frames - 1))); };
    const auto last = [&] { return int(std::ceil(slot.end.load() * frames)); };
    cc(SurfaceControl::Wheel, 127);
    check(app->editControl.load() == 2, "Trim wraps through Start, End and Zoom only");
    cc(SurfaceControl::K1, 64, true);
    cc(SurfaceControl::K3, 64, true);
    key(SurfaceButton::Shift, true);
    cc(SurfaceControl::K1, 65);
    check(first() == 1 && app->editControl.load() == 0, "K1 moves Start by one frame with Shift");
    cc(SurfaceControl::K3, 63);
    check(last() == frames - 1 && app->editControl.load() == 1, "K3 moves End by one frame with Shift");
    cc(SurfaceControl::Wheel, 127);
    check(last() == frames - 2, "Shift and wheel nudge the selected marker by a frame");
    key(SurfaceButton::Shift, false);
    cc(SurfaceControl::Wheel, 1);
    check(app->editControl.load() == 2 && app->trimFocusEnd.load(),
          "Zoom keeps the most recently selected edge in view");
    cc(SurfaceControl::Wheel, 127);
    cc(SurfaceControl::Fader, 63); // Move End away from the file edge before the one-frame edit.
    cc(SurfaceControl::Wheel, 127);
    cc(SurfaceControl::Fader, 127);
    check(first() + 1 == last(), "the fader can trim down to one frame without crossing End");
    const auto kit = std::atomic_load(&app->playbackSoundKits[0]);
    check(kit && (*kit)[0].start == slot.start.load() && (*kit)[0].end == slot.end.load(),
          "sequenced playback uses the new trim immediately");
    const auto original = std::atomic_load(&slot.sample);
    const auto press = [&](SurfaceButton button) {
        key(button, true);
        key(button, false);
    };
    key(SurfaceButton::Shift, true);
    press(SurfaceButton::TopRight);
    key(SurfaceButton::Shift, false);
    check(app->sampleEditTask.valid() && std::atomic_load(&slot.sample) == original,
          "Crop runs in the background before publishing the new sample");
    app->sampleEditTask.wait();
    app->serviceSampleEdit();
    const auto cropped = std::atomic_load(&slot.sample);
    check(cropped != original && cropped->frames() == 1 && slot.start.load() == 0.f && slot.end.load() == 1.f,
          "Crop writes the exact playable range and resets its markers");
    check(sampleFile.existsAsFile() && juce::File(cropped->path).existsAsFile(),
          "Crop keeps the original WAV alongside the new one");
    key(SurfaceButton::Shift, true);
    press(SurfaceButton::Minus);
    key(SurfaceButton::Shift, false);
    check(std::atomic_load(&slot.sample) == original && first() + 1 == last(),
          "Trim undo restores the previous WAV and its frame markers");

    emit({0x99, surface_pad_notes[0], 127}, 0);
    check(app->held[0].load(), "hold a sample before opening Normalize");
    press(SurfaceButton::TopRight);
    check(app->normalizeTarget.has_value(), "ordinary B3 opens Normalize confirmation");
    emit({0x89, surface_pad_notes[0], 90}, 0);
    check(!app->held[0].load(), "a held pad releases while Normalize is open");
    const auto replacement = root.getChildFile("trim-replacement.wav");
    check(sampleFile.copyFileTo(replacement) && app->assignFile(0, replacement, false), "load replacement sample");
    const auto newSource = std::atomic_load(&slot.sample);
    press(SurfaceButton::TopLeft);
    check(!app->sampleEditTask.valid() && std::atomic_load(&slot.sample) == newSource,
          "stale Normalize confirmation cannot act on a replacement sample");
    press(SurfaceButton::TopRight);
    press(SurfaceButton::TopLeft);
    check(app->sampleEditTask.valid(), "confirm Normalize on the new sample");
    app->sampleEditTask.wait();
    check(app->assignFile(0, sampleFile, false), "load another sample before the result is published");
    const auto latest = std::atomic_load(&slot.sample);
    app->serviceSampleEdit();
    check(std::atomic_load(&slot.sample) == latest,
          "a completed edit cannot overwrite a newer sample assignment");
    const float emptyStart = app->slots[1].start.load();
    app->selectedPad.store(1);
    cc(SurfaceControl::Fader, 127);
    check(app->slots[1].start.load() == emptyStart, "Trim controls leave an empty pad unedited");
}
