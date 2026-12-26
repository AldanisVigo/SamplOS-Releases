// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

int16_t pcm16(float sample) {
    return int16_t(std::lrint(std::clamp(sample, -1.f, 1.f) * 32767.f));
}

uint32_t stereoFrame(float sample) {
    const uint32_t channel = uint32_t(uint16_t(pcm16(sample)));
    return channel | (channel << 16);
}

bool sameColour(Rgb a, Rgb b) {
    return a.r == b.r && a.g == b.g && a.b == b.b;
}

uint32_t littleEndian(std::istream& file, unsigned bytes) {
    uint32_t value = 0;
    for (unsigned i = 0; i < bytes; ++i) {
        const int next = file.get();
        check(next != std::char_traits<char>::eof(), "WAV data is truncated");
        value |= uint32_t(next) << (8 * i);
    }
    return value;
}

void checkWav(const juce::String& path, size_t frames) {
    std::ifstream wav(path.toStdString(), std::ios::binary);
    check(bool(wav), "open the saved chop WAV");
    wav.seekg(40);
    check(littleEndian(wav, 4) == frames * 4, "WAV data length matches the slice");
}
}

int main() {
    juce::ScopedJuceInitialiser_GUI gui;
    juce::TemporaryFile storage;
    check(storage.getFile().createDirectory().wasOk(), "create test storage");
    struct Cleanup {
        juce::File directory;
        ~Cleanup() { directory.deleteRecursively(); }
    } cleanup {storage.getFile()};
    auto app = std::make_unique<OpenSamplApp>(nullptr, storage.getFile());

    const auto sendButton = [&](SurfaceButton key, bool down) {
        const MidiEvent midi{0x90, surface_buttons[unsigned(key)].number, uint8_t(down ? 127 : 0)};
        app->surface({midi, surface_input(midi), -1, false, 0});
    };
    const auto press = [&](SurfaceButton key) {
        sendButton(key, true);
        sendButton(key, false);
    };
    const auto padEvent = [&](int index, bool down) {
        const MidiEvent midi{0x99, surface_pad_notes[size_t(index)], uint8_t(down ? 127 : 0)};
        app->surface({midi, {}, index});
    };
    const auto tapPad = [&](int index) {
        padEvent(index, true);
        padEvent(index, false);
    };
    const auto renderSignal = [&](int32_t value, unsigned blocks = 1) {
        AudioBlock input {}, output {};
        for (unsigned block = 0; block < blocks; ++block) {
            input.fill(value);
            app->render(input, output);
        }
    };
    const auto surfacePadColours = [&]() {
        SurfaceLights lights;
        app->lights(lights, OpenSamplApp::Clock::now());
        std::array<Rgb, 16> colours {};
        lights.update([&](const MidiPacket& packet) {
            if (packet.size == 12 && packet.bytes[4] == 0x65 && packet.bytes[7] < 16) {
                const unsigned pad = packet.bytes[7];
                colours[pad] = {packet.bytes[8], packet.bytes[9], packet.bytes[10]};
            }
            return true;
        }, 128);
        return colours;
    };
    const auto finishTake = [&]() {
        renderSignal(0);
        check(app->captureState.load() == 3, "stop must reach the audio callback");
        {
            std::lock_guard<std::recursive_mutex> guard(app->insertAutomationMutex);
            app->saveRecording();
        }
        app->captureState.store(0);
    };

    const int32_t quarter = 1 << 29, half = 1 << 30, threeQuarters = 3 << 29;
    app->arrangerInputSource.store(OpenSamplApp::ArrangerInputSource::Line);
    app->page.store(0);
    press(SurfaceButton::SampleRecord);
    check(app->rollingCapture.recording() && app->page.load() == 6 && app->captureState.load() == 0,
          "Main SAMPLE RECORD arms the recorder");

    tapPad(0);
    check(app->captureState.load() == 1 && app->rollingCapture.activePad() == 0,
          "first pad starts recording into that pad");
    renderSignal(quarter);
    renderSignal(half);
    auto lights = surfacePadColours();
    check(app->capturedFrames.load() == 2 * audio_frames, "capture spans the rendered blocks");
    check(sameColour(lights[0], {127, 0, 0}) && sameColour(lights[1], {0, 110, 127}) &&
          sameColour(lights[2], {}), "active pad is red and the next pad is cyan");

    tapPad(1);
    check(app->captureState.load() == 1 && app->rollingCapture.activePad() == 1,
          "a second pad switches the live chop without stopping capture");
    renderSignal(quarter / 2);
    lights = surfacePadColours();
    check(sameColour(lights[0], {0, 127, 0}) && sameColour(lights[1], {127, 0, 0}) &&
          sameColour(lights[2], {0, 110, 127}), "chopped pad turns green and the new next pad is cyan");

    tapPad(2);
    renderSignal(threeQuarters);
    lights = surfacePadColours();
    check(sameColour(lights[0], {0, 127, 0}) && sameColour(lights[1], {0, 127, 0}) &&
          sameColour(lights[2], {127, 0, 0}) && sameColour(lights[3], {0, 110, 127}),
          "all previous chops stay green while the third pad records red");

    tapPad(2);
    check(app->captureState.load() == 2, "tapping the recording pad again requests stop");
    finishTake();
    check(app->rollingCapture.stage() == RollingCaptureController::Stage::Select && !app->rollingCapture.recording(),
          "finishing a live chop opens Assign Recording");
    check(app->rollingCapture.slices.size() == 3 && app->rollingCapture.slices[0].pad == 0 &&
          app->rollingCapture.slices[1].pad == 1 && app->rollingCapture.slices[2].pad == 2,
          "each tapped pad keeps its own slice");
    check(app->rollingCapture.slices[0].frames.size() == 2 * audio_frames &&
          app->rollingCapture.slices[1].frames.size() == audio_frames &&
          app->rollingCapture.slices[2].frames.size() == audio_frames, "slices split exactly at pad taps");
    check(app->rollingCapture.slices[0].frames.front() == stereoFrame(0.25f) &&
          app->rollingCapture.slices[0].frames[audio_frames - 1] == stereoFrame(0.25f) &&
          app->rollingCapture.slices[0].frames[audio_frames] == stereoFrame(0.5f) &&
          app->rollingCapture.slices[0].frames.back() == stereoFrame(0.5f),
          "first slice contains both blocks of its pad");
    check(std::all_of(app->rollingCapture.slices[1].frames.begin(), app->rollingCapture.slices[1].frames.end(),
                      [](uint32_t frame) { return frame == stereoFrame(0.125f); }),
          "second slice contains only the second pad's interval");
    check(std::all_of(app->rollingCapture.slices[2].frames.begin(), app->rollingCapture.slices[2].frames.end(),
                      [](uint32_t frame) { return frame == stereoFrame(0.75f); }),
          "third slice contains only the third pad's interval");
    check(app->rollingCapture.destinations[0] && app->rollingCapture.destinations[1] && app->rollingCapture.destinations[2] &&
          !app->rollingCapture.destinations[3], "all chopped pads are preselected in Assign Recording");
    lights = surfacePadColours();
    check(sameColour(lights[0], {0, 100, 65}) && sameColour(lights[1], {0, 100, 65}) &&
          sameColour(lights[2], {0, 100, 65}) && sameColour(lights[3], {}),
          "Assign Recording lights the preselected chop pads");

    tapPad(3);
    check(!app->rollingCapture.destinations[3], "multi-chop review only toggles recorded pads");
    tapPad(1);
    check(!app->rollingCapture.destinations[1], "tapping a selected chop pad deselects it");
    tapPad(1);
    check(app->rollingCapture.destinations[1], "tapping again reselects the chop pad");

    press(SurfaceButton::TopMiddle);
    check(app->rollingCapture.stage() == RollingCaptureController::Stage::Saving,
          "B2 starts saving when destination pads are empty");
    app->rollingCapture.service();
    check(app->rollingCapture.stage() == RollingCaptureController::Stage::Closed, "saving closes the assignment screen");
    const auto& slot0 = app->slots[0];
    const auto& slot1 = app->slots[1];
    const auto& slot2 = app->slots[2];
    check(slot0.sample && slot1.sample && slot2.sample && !app->slots[3].sample,
          "each recorded pad receives its slice");
    check(slot0.sample != slot1.sample && slot1.sample != slot2.sample,
          "live chops are independent samples");
    check(slot0.sample->frames() == 2 * audio_frames && slot1.sample->frames() == audio_frames &&
          slot2.sample->frames() == audio_frames, "saved samples keep their slice lengths");
    check(slot0.sample->path != slot1.sample->path && slot1.sample->path != slot2.sample->path,
          "each chop saves its own WAV");
    checkWav(slot0.sample->path, 2 * audio_frames);
    checkWav(slot1.sample->path, audio_frames);
    checkWav(slot2.sample->path, audio_frames);

    // A later chop into an already-used pad keeps the overwrite confirmation.
    const auto firstPad0 = slot0.sample;
    const auto firstPad1 = slot1.sample;
    press(SurfaceButton::SampleRecord);
    tapPad(0);
    renderSignal(quarter);
    tapPad(1);
    renderSignal(half);
    press(SurfaceButton::Stop);
    finishTake();
    check(app->rollingCapture.stage() == RollingCaptureController::Stage::Select &&
          app->rollingCapture.destinations[0] && app->rollingCapture.destinations[1] &&
          !app->rollingCapture.destinations[2], "a second live chop preselects only its own pads");
    press(SurfaceButton::TopMiddle);
    check(app->rollingCapture.stage() == RollingCaptureController::Stage::Confirm,
          "occupied chop destinations require overwrite confirmation");
    press(SurfaceButton::TopRight);
    check(app->rollingCapture.stage() == RollingCaptureController::Stage::Select,
          "B3 returns to edit the chop pads");
    press(SurfaceButton::TopMiddle);
    press(SurfaceButton::TopMiddle);
    check(app->rollingCapture.stage() == RollingCaptureController::Stage::Saving,
          "B2 confirms the chop overwrite");
    app->rollingCapture.service();
    check(app->rollingCapture.stage() == RollingCaptureController::Stage::Closed &&
          app->slots[0].sample && app->slots[1].sample &&
          app->slots[0].sample != firstPad0 && app->slots[1].sample != firstPad1,
          "confirmed overwrite replaces both chopped pads");
    check(app->slots[0].sample->frames() == audio_frames &&
          app->slots[1].sample->frames() == audio_frames &&
          app->slots[2].sample->frames() == audio_frames,
          "overwritten slices keep their own lengths and leave other pads alone");

    // Revisiting a pad replaces its earlier take with the newer slice.
    app = std::make_unique<OpenSamplApp>(nullptr, storage.getFile());
    app->arrangerInputSource.store(OpenSamplApp::ArrangerInputSource::Line);
    press(SurfaceButton::SampleRecord);
    tapPad(0);
    renderSignal(quarter);
    tapPad(1);
    renderSignal(half);
    tapPad(0);
    renderSignal(threeQuarters);
    tapPad(0);
    finishTake();
    check(app->rollingCapture.slices.size() == 2 && app->rollingCapture.slices[0].pad == 1 &&
          app->rollingCapture.slices[1].pad == 0 &&
          app->rollingCapture.slices[0].frames.size() == audio_frames &&
          app->rollingCapture.slices[1].frames.size() == audio_frames &&
          app->rollingCapture.slices[1].frames.front() == stereoFrame(0.75f) &&
          app->rollingCapture.destinations[0] && app->rollingCapture.destinations[1] &&
          !app->rollingCapture.destinations[2],
          "re-chopping a pad discards its earlier slice and keeps the latest take");
    press(SurfaceButton::TopLeft);
    check(app->rollingCapture.stage() == RollingCaptureController::Stage::Closed &&
          app->rollingCapture.slices.empty(), "B1 cancels the chop review");

    // A single recorded pad still lets Assign Recording copy the take to other pads.
    app = std::make_unique<OpenSamplApp>(nullptr, storage.getFile());
    app->arrangerInputSource.store(OpenSamplApp::ArrangerInputSource::Line);
    press(SurfaceButton::SampleRecord);
    tapPad(4);
    renderSignal(half);
    tapPad(4);
    finishTake();
    check(app->rollingCapture.stage() == RollingCaptureController::Stage::Select &&
          app->rollingCapture.slices.size() == 1 && app->rollingCapture.slices[0].pad == 4,
          "a single-pad take prepares one slice");
    check(app->rollingCapture.destinations[4] && !app->rollingCapture.destinations[5],
          "the recorded pad is preselected");
    tapPad(5);
    check(app->rollingCapture.destinations[5], "a single-slice take can still be copied to another pad");
    tapPad(4);
    check(!app->rollingCapture.destinations[4], "the recorded pad can be deselected");
    tapPad(4);
    press(SurfaceButton::TopMiddle);
    app->rollingCapture.service();
    check(app->slots[4].sample && app->slots[5].sample && app->slots[4].sample == app->slots[5].sample,
          "copied destinations share the single recorded slice");
    check(app->slots[4].sample->frames() == audio_frames, "single-pad slice keeps its duration");

    // Encoder-started takes keep the generic whole-take assignment flow.
    app = std::make_unique<OpenSamplApp>(nullptr, storage.getFile());
    app->arrangerInputSource.store(OpenSamplApp::ArrangerInputSource::Line);
    press(SurfaceButton::SampleRecord);
    press(SurfaceButton::WheelPush);
    check(app->captureState.load() == 1 && app->rollingCapture.activePad() == -1,
          "encoder starts a generic take");
    renderSignal(quarter);
    tapPad(7);
    check(app->captureState.load() == 1 && app->rollingCapture.activePad() == -1,
          "pad taps stay ignored during an encoder-started take");
    press(SurfaceButton::WheelPush);
    check(app->captureState.load() == 2, "encoder requests stop");
    finishTake();
    check(app->rollingCapture.stage() == RollingCaptureController::Stage::Select &&
          app->rollingCapture.slices.size() == 1 && app->rollingCapture.slices[0].pad == -1 &&
          app->rollingCapture.slices[0].frames.size() == audio_frames, "generic take becomes one assignable buffer");
    check(std::none_of(app->rollingCapture.destinations.begin(), app->rollingCapture.destinations.end(),
                       [](bool selected) { return selected; }),
          "encoder-started take awaits destination pad taps");
    tapPad(6);
    check(app->rollingCapture.destinations[6], "any pad can be chosen for a generic take");
    press(SurfaceButton::TopMiddle);
    app->rollingCapture.service();
    check(app->slots[6].sample && app->slots[6].sample->frames() == audio_frames,
          "generic take saves to the selected pad");

    // Built-in mic pad taps trim each slice boundary in the live chop.
    app = std::make_unique<OpenSamplApp>(nullptr, storage.getFile());
    app->arrangerInputSource.store(OpenSamplApp::ArrangerInputSource::Mic);
    press(SurfaceButton::SampleRecord);
    tapPad(0);
    renderSignal(quarter, 40);
    tapPad(1);
    renderSignal(half, 40);
    tapPad(1);
    finishTake();
    const size_t startGuard = audio_rate * 40 / 1000;
    const size_t stopGuard = audio_rate * 30 / 1000;
    const size_t boundary = 40 * audio_frames;
    const size_t expectedFirst = boundary - stopGuard - startGuard;
    const size_t expectedSecond = (2 * boundary - stopGuard) - (boundary + startGuard);
    check(app->rollingCapture.slices.size() == 2 && app->rollingCapture.slices[0].pad == 0 &&
          app->rollingCapture.slices[1].pad == 1, "mic live chop keeps both pad slices");
    check(app->rollingCapture.slices[0].frames.size() == expectedFirst &&
          app->rollingCapture.slices[1].frames.size() == expectedSecond,
          "mic live chop trims pad strikes on both sides of each boundary");
    check(app->rollingCapture.slices[0].frames.front() == 0 && app->rollingCapture.slices[0].frames.back() == 0 &&
          app->rollingCapture.slices[0].frames[expectedFirst / 2] == stereoFrame(0.25f) &&
          app->rollingCapture.slices[1].frames[expectedSecond / 2] == stereoFrame(0.5f),
          "mic slices keep their content between the cleanup edges");

    // Rolling Capture uses the same assignment screen with an unreserved take
    // from the mixed-output history. A later callback must not extend the take.
    app = std::make_unique<OpenSamplApp>(nullptr, storage.getFile());
    renderSignal(0, 2);
    sendButton(SurfaceButton::Shift, true);
    tapPad(10);
    sendButton(SurfaceButton::Shift, false);
    check(app->rollingCapture.stage() == RollingCaptureController::Stage::Preparing,
          "Shift+Pad 11 freezes Rolling Capture history");
    renderSignal(0);
    app->rollingCapture.service();
    check(app->rollingCapture.stage() == RollingCaptureController::Stage::Select &&
          app->rollingCapture.slices.size() == 1 && app->rollingCapture.slices[0].pad == -1 &&
          app->rollingCapture.slices[0].frames.size() == 2 * audio_frames,
          "Rolling Capture freezes the output through the shortcut event");
    tapPad(7);
    tapPad(8);
    press(SurfaceButton::TopMiddle);
    app->rollingCapture.service();
    check(app->rollingCapture.stage() == RollingCaptureController::Stage::Closed &&
          app->slots[7].sample && app->slots[8].sample == app->slots[7].sample &&
          app->slots[7].sample->frames() == 2 * audio_frames &&
          app->slots[7].sample->name.startsWith("Rolling Capture"),
          "Rolling Capture saves once and shares the WAV across selected pads");

    std::cout << "Live multi-pad chopping passed with per-pad slices, lights and WAV assignment\n";
}
