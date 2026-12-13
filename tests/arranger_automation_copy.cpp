// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include <stdexcept>

int main() {
    const auto check = [](bool condition, const char* message) {
        if (!condition) throw std::runtime_error(message);
    };
    juce::ScopedJuceInitialiser_GUI gui;
    auto app = std::make_unique<OpenSamplApp>();
    const auto button = [&](SurfaceButton key, bool down) {
        const MidiEvent event{0x90, surface_buttons[size_t(key)].number, uint8_t(down ? 127 : 0)};
        app->surface({event, surface_input(event)});
    };
    const auto press = [&](SurfaceButton key) { button(key, true); button(key, false); };
    const auto turn = [&](int amount) {
        const MidiEvent event{0xb0, surface_controls[size_t(SurfaceControl::Wheel)].number, uint8_t(amount & 127)};
        app->surface({event, surface_input(event)});
    };
    constexpr auto mixer = OpenSamplApp::mixerAutomationSlot;
    const auto bar = app->projectBarTicks();
    opensampl_playlist::Clip clip;
    clip.source = "1";
    clip.position = bar;
    clip.length = clip.sourceLength = bar;
    const auto parent = app->playlist.add(clip);
    clip.track = 1;
    const auto other = app->playlist.add(clip);
    check(parent && other, "create parent and independent clip");
    app->insertAutomationClips = {
        {1, 0, 3 * bar, 0, mixer, app->Volume},
        {2, bar, 2 * bar, 0, mixer, app->Pan},
        {3, bar, 2 * bar, 1, mixer, app->Volume},
    };
    app->insertAutomationPoints = {
        {0, 0, mixer, app->Volume, 0.f},
        {bar + bar / 2, 0, mixer, app->Volume, .5f},
        {3 * bar - 1, 0, mixer, app->Volume, 1.f},
        {bar, 0, mixer, app->Pan, .5f},
        {bar, 1, mixer, app->Volume, .3f},
    };
    app->nextInsertAutomationClipId = 4;
    app->publishPlaylist();
    app->page.store(7);
    app->playlistSelected.store(parent);
    app->selectedInsertAutomationClip = 1;
    app->playlistCursorBar.store(4);
    press(SurfaceButton::TopRight);
    check(app->arrangerAutomationCopy && app->arrangerAutomationCopy->lanes.size() == 2 &&
          app->playlist.clips().size() == 2, "B3 should offer only overlapping child lanes and wait for confirmation");
    press(SurfaceButton::TopLeft);
    check(!app->arrangerAutomationCopy && app->playlist.clips().size() == 2, "cancel should leave source intact");

    press(SurfaceButton::TopRight);
    turn(1);
    press(SurfaceButton::WheelPush);
    turn(-1);
    press(SurfaceButton::WheelPush);
    turn(1);
    press(SurfaceButton::WheelPush);
    press(SurfaceButton::TopRight);
    check(app->playlist.clips().size() == 3 && app->insertAutomationClips.size() == 4,
          "copy only the checked Volume lane and the main clip");
    const auto& copied = app->insertAutomationClips.back();
    check(copied.id == 4 && copied.parameter == app->Volume && copied.start == 4 * bar &&
          copied.end == 5 * bar, "copy the source clip's portion of the automation");
    check(app->insertAutomationPoints.size() == 8 &&
          app->insertAutomationPoints[5].tick == 4 * bar &&
          std::abs(app->insertAutomationPoints[5].value - 1.f / 3.f) < .001f &&
          app->insertAutomationPoints[6].tick == 4 * bar + bar / 2 &&
          app->insertAutomationPoints[7].tick == 5 * bar - 1, "preserve shifted points and curve boundaries");

    app->playlistSelected.store(parent);
    press(SurfaceButton::TopRight);
    press(SurfaceButton::WheelPush);
    press(SurfaceButton::TopRight);
    check(app->arrangerAutomationCopy && app->arrangerAutomationCopy->error.isNotEmpty() &&
          app->playlist.clips().size() == 3 && app->insertAutomationClips.size() == 4,
          "occupied automation must leave the whole copy unapplied");
    press(SurfaceButton::TopLeft);

    button(SurfaceButton::Shift, true);
    press(SurfaceButton::Minus);
    button(SurfaceButton::Shift, false);
    check(app->playlist.clips().size() == 2 && app->insertAutomationClips.size() == 3,
          "one undo must remove both the clip and its automation");

    app->playlistCursorBar.store(4);
    app->arrangerMultiCopyOpen = true;
    app->arrangerMultiCopyClips = {parent, other};
    press(SurfaceButton::TopRight);
    check(app->arrangerAutomationCopy && app->arrangerAutomationCopy->lanes.size() == 3,
          "Multi Copy should include the available lanes from both selected parents");
    press(SurfaceButton::TopMiddle);
    press(SurfaceButton::TopRight);
    check(app->playlist.clips().size() == 4 && app->insertAutomationClips.size() == 6,
          "B2 then B3 must copy both clips with all three lanes");

    app->closeArrangerMultiCopy();
    app->playlistSelected.store(parent);
    app->playlistCursorBar.store(7);
    press(SurfaceButton::TopRight);
    press(SurfaceButton::TopRight);
    check(app->playlist.clips().size() == 5 && app->insertAutomationClips.size() == 6,
          "confirming with every lane unchecked must still copy the media clip");
}
