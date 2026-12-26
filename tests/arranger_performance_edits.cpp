// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/remote_protocol.h"
#include <stdexcept>

namespace kfx = opensampl_knob_fx;

int main() {
    const auto check = [](bool condition, const char* message) {
        if (!condition) throw std::runtime_error(message);
    };
    juce::ScopedJuceInitialiser_GUI gui;
    const auto root = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getNonexistentChildFile("samplos-performance-edits", "");
    check(bool(root.createDirectory()), "create test card");
    struct Cleanup {
        juce::File root;
        ~Cleanup() { root.deleteRecursively(); }
    } cleanup{root};
    Session session;
    auto app = std::make_unique<OpenSamplApp>(nullptr, root);
    app->attach(session);
    check(app->arrangerTimelineRows().size() == size_t(OpenSamplApp::timelineTrackCount), "every track remains reachable before grouping");
    app->audioWorkerStop.store(true);
    if (app->audioWorker.joinable()) app->audioWorker.join();
    const auto wav = root.getChildFile("sound.wav");
    const std::vector<float> audio(2048, .1f);
    check(OpenSamplApp::writeFloatWav(wav, audio.data(), audio.size() / 2, 44100), "write fixture sound");
    check(app->assignFile(0, wav, false) && app->assignFile(16, wav, false), "assign two banks");
    auto layers = std::make_shared<OpenSamplApp::PadLayers>();
    layers->layers[1].sample = std::atomic_load(&app->slots[0].sample);
    layers->layers[1].start = .25f;
    std::atomic_store(&app->slots[0].layers, std::shared_ptr<const OpenSamplApp::PadLayers>(layers));
    app->slots[16].gain.store(.5f);
    app->midiEditor.add(0, midi_grid::drum_key_for_pad(0), 0, 16, 100, 0);
    app->midiEditor.add(16, midi_grid::drum_key_for_pad(16), 16, 16, 100, 0);
    app->midiEditor.add(16, midi_grid::drum_key_for_pad(16), 8, 16, 80, 1);
    app->midiEditor.add(32, midi_grid::drum_key_for_pad(32), 24, 16, 90, 1);
    app->midiEditor.add(32, midi_grid::drum_key_for_pad(32), 4, 16, 75, 2);
    app->publishMidi();
    opensampl_playlist::Clip clip;
    clip.source = "1";
    const auto id = app->playlist.add(clip);
    clip.position = 4096;
    clip.length = 6144;
    clip.loop = true;
    clip.loopPhase = 512;
    clip.gain = .75f;
    const auto repeat = app->playlist.add(clip);
    const auto repeatedClip = clip;
    clip = {};
    clip.position = 12288;
    clip.source = "pattern-2";
    const auto variation = app->playlist.add(clip);
    clip.position = 16384;
    clip.source = "3";
    const auto singlePad = app->playlist.add(clip);
    clip.source = "1";
    clip.track = 3;
    const auto otherTrack = app->playlist.add(clip);
    check(id && repeat && variation && singlePad && otherTrack, "place the source clips");
    app->publishPlaylist();
    app->page.store(7);
    app->playlistTrack.store(0);
    app->playlistCursorBar.store(6); // The track is empty at the cursor.
    app->playlistSelected.store(0);

    const auto button = [&](SurfaceButton which, bool down) {
        const MidiEvent midi{uint8_t(down ? 0x90 : 0x80), surface_buttons[size_t(which)].number,
                             uint8_t(down ? 127 : 0)};
        app->surface({midi, surface_input(midi)});
    };
    button(SurfaceButton::Shift, true);
    app->surface({{0x99, surface_pad_notes[12], 127}, {}, 12});
    app->surface({{0x89, surface_pad_notes[12], 0}, {}, 12});
    button(SurfaceButton::Shift, false);
    check(app->arrangerCutTool, "enter Cut mode with SHIFT+Pad13");

    const auto explode = [&] {
        button(SurfaceButton::TopRight, true);
        button(SurfaceButton::TopRight, false);
    };
    std::array<bool, 128> originallyCreated {};
    for (size_t i = 7; i < originallyCreated.size(); ++i)
        originallyCreated[i] = app->sequenceCreated[i].exchange(true);
    explode();
    check(app->cutStatus == "NOT ENOUGH FREE SEQUENCES" && app->playlist.clips().size() == 5 &&
          app->playlist.find(id)->source == "1" && app->midiEditor.notes.size() == 5 &&
          app->arrangerFolderGroups[0].load() == 0, "reject a track split atomically when only four sequence slots are free");
    for (size_t i = 7; i < originallyCreated.size(); ++i)
        app->sequenceCreated[i].store(originallyCreated[i]);

    explode();
    check(app->playlist.clips().size() == 8 && app->playlist.find(otherTrack)->source == "1",
          "split every drum clip on the current track and preserve other tracks");
    check(app->playlistSelected.load() == 0, "leave an empty cursor position unselected");
    const auto partAt = [&](int track, int64_t position) {
        const auto& clips = app->playlist.clips();
        const auto part = std::find_if(clips.begin(), clips.end(), [=](const auto& item) {
            return item.track == track && item.position == position;
        });
        check(part != clips.end(), "find the split part at its original position");
        return *part;
    };
    const auto checkPart = [&](const auto& part, int lane, int velocity) {
        const int sequence = opensampl_playlist::sequenceIndex(part.source);
        check(sequence >= 3, "allocate a sequence independent of the originals");
        size_t matches = 0;
        for (const auto& note : app->midiEditor.notes) {
            if (note.pattern != sequence) continue;
            check(note.lane == lane && note.velocity == velocity, "preserve the source note on the matching pad");
            ++matches;
        }
        check(matches == 1, "keep only this pad's notes in the split sequence");
    };
    const auto padA = partAt(0, 0);
    const int childTrack = app->playlist.find(variation)->track;
    const int thirdTrack = app->playlist.find(singlePad)->track;
    check(childTrack != 0 && thirdTrack != 0 && childTrack != thirdTrack, "each pad gets one track");
    const auto padB = partAt(childTrack, 0);
    checkPart(padA, 0, 100);
    checkPart(padB, 16, 100);
    checkPart(partAt(childTrack, 12288), 16, 80);
    checkPart(partAt(thirdTrack, 12288), 32, 90);
    checkPart(partAt(thirdTrack, 16384), 32, 75);
    const auto loopedPart = partAt(childTrack, 4096);
    check(partAt(0, 4096).source == padA.source && loopedPart.source == padB.source,
          "reuse the split sequences for repeated clips on the same track");
    check(loopedPart.length == repeatedClip.length && loopedPart.loop == repeatedClip.loop &&
          loopedPart.loopPhase == repeatedClip.loopPhase && loopedPart.gain == repeatedClip.gain,
          "preserve the repeated clip's timing and gain on the split parts");
    check(std::count_if(app->midiEditor.notes.begin(), app->midiEditor.notes.end(),
                       [](const auto& note) { return note.pattern < 3; }) == 5,
          "preserve the original sequences");
    const int group = app->arrangerFolderGroups[0].load();
    check(group && app->arrangerFolderGroups[size_t(childTrack)].load() == group &&
          app->arrangerFolderGroups[size_t(thirdTrack)].load() == group, "group exploded tracks into one folder");
    app->playlistTrack.store(childTrack);
    app->playlistCursorBar.store(int(loopedPart.position / app->projectBarTicks()));
    app->selectArrangerClip(loopedPart.id);
    button(SurfaceButton::Erase, true);
    button(SurfaceButton::Erase, false);
    check(!app->playlist.find(loopedPart.id), "erase the selected split clip");
    check(app->playlist.find(variation) && app->playlist.find(repeat), "keep the other clips on both pad tracks");

    check(app->toggleArrangerFolder(), "collapse folder");
    auto rows = app->arrangerTimelineRows();
    check(std::find(rows.begin(), rows.end(), childTrack) == rows.end(), "hide child track when collapsed");
    app->playlistCursorBar.store(0);
    app->playlistPixelsPerBar.store(40);
    app->playlistVisibleTracks.store(4);
    const auto drawArranger = [&] {
        juce::Image frame(juce::Image::RGB, 320, 240, true);
        juce::Graphics graphics(frame);
        app->drawPage(graphics, false);
        return frame;
    };
    const auto withChildren = drawArranger();
    const auto fullPlaylist = app->playlist;
    app->playlist.eraseMatching([&](const auto& item) {
        return item.track == childTrack || item.track == thirdTrack;
    });
    app->publishPlaylist();
    const auto anchorOnly = drawArranger();
    app->playlist = fullPlaylist;
    app->publishPlaylist();

    constexpr int folderMiddle = 106 - opensampl_remote::arrangerTimelineLift + 16;
    const auto differsAt = [&](int x) {
        return withChildren.getPixelAt(x, folderMiddle) != anchorOnly.getPixelAt(x, folderMiddle);
    };
    check(differsAt(43 + 3 * 40 + 15) && differsAt(43 + 4 * 40 + 15),
          "draw full-height folded blocks for overlap and single-child sections past the anchor");
    check(!differsAt(43 + 2 * 40 + 30) && !differsAt(43 + 15),
          "preserve the empty gap and draw the anchor clip over its children");

    app->projectNameDraft = "Folder test";
    check(app->saveProject(), "save exploded project");
    const auto project = app->projectCurrentFile;
    check(app->loadProjectFile(project), "reopen exploded project");
    const auto firstSequence = opensampl_playlist::sequenceIndex(padA.source);
    const auto secondSequence = opensampl_playlist::sequenceIndex(padB.source);
    const auto& firstPad = (*app->sequenceKits[size_t(firstSequence)])[0];
    const auto& secondPad = (*app->sequenceKits[size_t(secondSequence)])[16];
    check(firstPad.sample && firstPad.sample == secondPad.sample && firstPad.layers &&
          firstPad.sample == firstPad.layers->layers[1].sample,
          "reuse decoded audio across loaded sequences and layers");
    check(firstPad.gain == 1.f && secondPad.gain == .5f && firstPad.layers->layers[1].start == .25f,
          "keep pad levels and layer trims independent");
    check(app->arrangerFolderGroups[size_t(childTrack)].load() == group && app->arrangerFolderCollapsed[size_t(group - 1)].load(),
          "restore folder membership and collapse state");
    check(app->toggleArrangerFolder(), "expand restored folder");
    rows = app->arrangerTimelineRows();
    check(std::find(rows.begin(), rows.end(), childTrack) != rows.end(), "show child track again");

    app->page.store(7);
    app->arrangerCutTool = false;
    app->playlistCursorBar.store(2);
    app->knobFxOpen.store(true);
    app->knobFxSettings[0].store(kfx::Setting{kfx::LowPass, kfx::master, 78}.packed());
    const auto press = [&](SurfaceButton button) {
        const MidiEvent midi{0x90, surface_buttons[size_t(button)].number, 127};
        app->knobFxSurface({midi, surface_input(midi)});
    };
    press(SurfaceButton::SeqRecord);
    check(app->arrangerSeekTick.load() == 0 && app->knobFxPending.start == 0 &&
          app->knobFxPending.points.size() == 1 && app->knobFxPending.points[0].amount == 78,
          "start recording at first beat with the initial knob amount");
    app->arrangerSeekTick.store(-1);
    app->midiAbsoluteTick.store(1024);
    const MidiEvent knob{0xb0, surface_controls[size_t(SurfaceControl::K1)].number, 32};
    app->knobFxSurface({knob, surface_input(knob)});
    app->midiAbsoluteTick.store(2048);
    press(SurfaceButton::Stop);
    const auto takes = std::atomic_load(&app->knobFxPlayback);
    check(takes->size() == 1 && (*takes)[0].start == 0 && (*takes)[0].end > 2048,
          "register the entire recorded Knob FX region");
    check(kfx::at(*takes, 0)[0].amount == 78 && kfx::at(*takes, 1024)[0].amount == 32,
          "play back the initial and later filter values at their intended ticks");
}
