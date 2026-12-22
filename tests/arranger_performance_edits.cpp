// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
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
    app->midiEditor.add(0, midi_grid::drum_key_for_pad(0), 0, 16, 100, 0);
    app->midiEditor.add(16, midi_grid::drum_key_for_pad(16), 16, 16, 100, 0);
    app->publishMidi();
    opensampl_playlist::Clip clip;
    clip.source = "1";
    const auto id = app->playlist.add(clip);
    clip.track = 3;
    clip.position = 4096;
    const auto repeat = app->playlist.add(clip);
    check(id && repeat, "place selected clip and another reference to the source");
    app->publishPlaylist();
    app->page.store(7);
    app->playlistTrack.store(0);
    app->playlistSelected.store(id);
    app->arrangerCutTool = true;
    const MidiEvent explode{0x90, surface_buttons[size_t(SurfaceButton::TopRight)].number, 127};
    app->surface({explode, surface_input(explode)});
    check(app->playlist.clips().size() == 3 && app->playlist.find(repeat)->source == "1", "explode only the selected clip");
    const int sourceA = opensampl_playlist::sequenceIndex(app->playlist.find(id)->source);
    const auto child = std::find_if(app->playlist.clips().begin(), app->playlist.clips().end(),
        [&](const auto& item) { return item.id != id && item.id != repeat; });
    check(child != app->playlist.clips().end() && child->track != 0 && child->position == 0,
          "create a child clip on a separate track at the original position");
    const int childTrack = child->track;
    const int sourceB = opensampl_playlist::sequenceIndex(child->source);
    check(sourceA > 0 && sourceB > 0 && sourceA != sourceB, "allocate independent sequences");
    check(std::count_if(app->midiEditor.notes.begin(), app->midiEditor.notes.end(), [](const auto& note) { return note.pattern == 0; }) == 2,
          "preserve notes in original sequence");
    check(std::count_if(app->midiEditor.notes.begin(), app->midiEditor.notes.end(), [sourceA](const auto& note) { return note.pattern == sourceA && note.lane == 0; }) == 1 &&
          std::count_if(app->midiEditor.notes.begin(), app->midiEditor.notes.end(), [sourceB](const auto& note) { return note.pattern == sourceB && note.lane == 16; }) == 1,
          "separate sounds by absolute pad");
    const int group = app->arrangerFolderGroups[0].load();
    check(group && app->arrangerFolderGroups[size_t(childTrack)].load() == group, "group exploded tracks into one folder");
    check(app->toggleArrangerFolder(), "collapse folder");
    auto rows = app->arrangerTimelineRows();
    check(std::find(rows.begin(), rows.end(), childTrack) == rows.end(), "hide child track when collapsed");
    app->projectNameDraft = "Folder test";
    check(app->saveProject(), "save exploded project");
    const auto project = app->projectCurrentFile;
    check(app->loadProjectFile(project), "reopen exploded project");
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
