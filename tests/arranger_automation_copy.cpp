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

    const auto knob = [&](SurfaceControl control, uint8_t value, bool syncing = false) {
        const MidiEvent event{0xb0, surface_controls[size_t(control)].number, value};
        SurfaceEvent input{event, surface_input(event)};
        input.syncing = syncing;
        app->surface(input);
    };
    clip = {};
    clip.source = "1";
    clip.position = 12 * bar;
    clip.length = clip.sourceLength = bar;
    const auto patternId = app->playlist.add(clip);
    clip.kind = opensampl_playlist::Kind::Audio;
    clip.source = "audio.wav";
    clip.track = 1;
    clip.length = 2 * bar;
    clip.sourceLength = 4 * bar;
    clip.playbackRate = 2.;
    clip.muted = true;
    const auto audioId = app->playlist.add(clip);
    check(patternId && audioId, "create a pattern and a rate-stretched audio clip");
    app->publishPlaylist();
    app->playlistTrack.store(0);
    app->playlistCursorBar.store(12);
    app->playlistSelected.store(patternId);
    app->arrangerStretchTool = true;
    app->clearEditHistory();

    button(SurfaceButton::Shift, true);
    press(SurfaceButton::PadBank);
    button(SurfaceButton::Shift, false);
    check(app->arrangerMultiCopyOpen, "enter Multi Select from the surface");
    press(SurfaceButton::Mute);
    press(SurfaceButton::Erase);
    press(SurfaceButton::Plus);
    knob(SurfaceControl::K1, 127);
    check(!app->arrangerMuted[0].load() && app->playlist.find(patternId) &&
          app->playlist.find(patternId)->fadeIn == 0 && app->playlist.find(patternId)->position == 12 * bar,
          "an empty selection leaves the clip under the cursor and its track alone");
    press(SurfaceButton::WheelPush);
    button(SurfaceButton::Shift, true);
    turn(1);
    button(SurfaceButton::Shift, false);
    press(SurfaceButton::WheelPush);
    check(app->arrangerMultiCopyClips == std::vector<uint64_t>{patternId, audioId},
          "select clips across tracks with wheel push");

    knob(SurfaceControl::K1, 127, true);
    check(app->playlist.find(patternId)->fadeIn == 0 && app->playlist.find(audioId)->fadeIn == 0,
          "ignore hardware position sync");
    knob(SurfaceControl::K1, 127);
    button(SurfaceButton::Shift, true);
    knob(SurfaceControl::K1, 127);
    button(SurfaceButton::Shift, false);
    check(app->playlist.find(patternId)->fadeIn == bar / 2 && app->playlist.find(patternId)->fadeOut == bar / 2 &&
          app->playlist.find(audioId)->fadeIn == bar && app->playlist.find(audioId)->fadeOut == bar,
          "apply both fades in proportion to each selected clip length");
    check(app->playlist.find(parent)->fadeIn == 0 && app->playlist.find(parent)->fadeOut == 0,
          "leave an unselected clip on the same track alone");

    knob(SurfaceControl::K3, 64);
    const auto patternLength = app->playlist.find(patternId)->length;
    const auto audioLength = app->playlist.find(audioId)->length;
    check(patternLength < bar && audioLength < 2 * bar && app->playlist.find(audioId)->playbackRate == 2.,
          "trim both right edges with each clip's source bounds and keep the audio playback rate");
    button(SurfaceButton::Shift, true);
    knob(SurfaceControl::K3, 64);
    button(SurfaceButton::Shift, false);
    const auto* pattern = app->playlist.find(patternId);
    const auto* audio = app->playlist.find(audioId);
    check(pattern->position > 12 * bar && audio->position > 12 * bar &&
          pattern->position + pattern->length == 12 * bar + patternLength &&
          audio->position + audio->length == 12 * bar + audioLength &&
          pattern->sourceOffset == pattern->position - 12 * bar &&
          audio->sourceOffset == (audio->position - 12 * bar) * 2,
          "trim both left edges while keeping their right edges fixed and advancing both sources");

    press(SurfaceButton::Mute);
    check(app->playlist.find(patternId)->muted && app->playlist.find(audioId)->muted &&
          !app->playlist.find(parent)->muted && !app->arrangerMuted[1].load(),
          "mute the mixed selection together without muting its tracks");
    button(SurfaceButton::Shift, true);
    press(SurfaceButton::Minus);
    button(SurfaceButton::Shift, false);
    check(!app->playlist.find(patternId)->muted && app->playlist.find(audioId)->muted &&
          app->arrangerMultiCopyClips.size() == 2, "one undo restores the mixed mute state and keeps the group");
    button(SurfaceButton::Shift, true);
    press(SurfaceButton::Plus);
    button(SurfaceButton::Shift, false);
    press(SurfaceButton::Mute);
    check(!app->playlist.find(patternId)->muted && !app->playlist.find(audioId)->muted,
          "redo mute, then unmute the entire group");

    app->midiEditor.quantizeTicks = 32; // 1/8 note, or 512 playlist ticks.
    const auto patternStart = app->playlist.find(patternId)->position;
    const auto audioStart = app->playlist.find(audioId)->position;
    const auto parentStart = app->playlist.find(parent)->position;
    press(SurfaceButton::Plus);
    check(app->playlist.find(patternId)->position == patternStart + 512 &&
          app->playlist.find(audioId)->position == audioStart + 512 &&
          app->playlist.find(patternId)->track == 0 && app->playlist.find(audioId)->track == 1 &&
          app->playlist.find(parent)->position == parentStart,
          "nudge only the group right by the normal editing step");
    press(SurfaceButton::Minus);
    check(app->playlist.find(patternId)->position == patternStart &&
          app->playlist.find(audioId)->position == audioStart, "nudge the whole group left by the same step");

    check(app->playlist.move(patternId, 64, 0) && app->playlist.move(audioId, bar + 64, 1),
          "place the selection by the left edge");
    app->publishPlaylist();
    press(SurfaceButton::Minus);
    press(SurfaceButton::Minus);
    check(app->playlist.find(patternId)->position == 0 && app->playlist.find(audioId)->position == bar,
          "stop the whole group at the left edge while preserving spacing");
    const auto lastTick = 256 * bar - 1;
    check(app->playlist.move(patternId, lastTick - bar - 64, 0) &&
          app->playlist.move(audioId, lastTick - 64, 1), "place the selection by the right edge");
    app->publishPlaylist();
    press(SurfaceButton::Plus);
    press(SurfaceButton::Plus);
    check(app->playlist.find(patternId)->position == lastTick - bar &&
          app->playlist.find(audioId)->position == lastTick,
          "stop the whole group at the same right limit as a single clip");

    const auto automationCount = app->insertAutomationClips.size();
    press(SurfaceButton::Erase);
    check(!app->playlist.find(patternId) && !app->playlist.find(audioId) &&
          app->playlist.find(parent) && app->insertAutomationClips.size() == automationCount &&
          app->arrangerMultiCopyOpen && app->arrangerMultiCopyClips.empty(),
          "erase the selected clips in place and leave other clips and automation alone");
    button(SurfaceButton::Shift, true);
    press(SurfaceButton::Minus);
    button(SurfaceButton::Shift, false);
    check(app->playlist.find(patternId) && app->playlist.find(audioId),
          "one undo restores both erased clips");
    button(SurfaceButton::Shift, true);
    press(SurfaceButton::Plus);
    button(SurfaceButton::Shift, false);
    check(!app->playlist.find(patternId) && !app->playlist.find(audioId),
          "one redo erases both clips again");
    press(SurfaceButton::TopLeft);
    check(!app->arrangerMultiCopyOpen && app->arrangerMultiCopyClips.empty(), "leave Multi Select with B1");
}
