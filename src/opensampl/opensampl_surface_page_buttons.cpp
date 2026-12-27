// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_surface_controls.h"
#include "opensampl/flexer_patterns.h"
#include "opensampl/arranger_interaction.h"
#include "opensampl/mute_group.h"
#include "opensampl/mixer_fader.h"
#include "opensampl/opensampl_fx_presets.h"
#include "opensampl/pad_colours.h"
#include "opensampl/project_name_presets.h"
#include "opensampl/sample_browser_files.h"
#include "opensampl/sample_trim.h"
#include "opensampl/sequencer_row_labels.h"
#include "opensampl/shared_arranger_fx_parameters.h"
#include "opensampl/shared_fx_catalog.h"
#include "opensampl/shared_fx_parameters.h"
#include "opensampl/shared_fx_selection.h"
#include "opensampl/remote_protocol.h"

using opensampl::padColours;
using opensampl::trimMarkerFrame;
using opensampl::trimMarkerPosition;
using opensampl_browser::browserAudio;
using opensampl_browser::browserWithin;
using opensampl_fx::applyEq6Preset;
using opensampl_fx::factoryPreset;
using opensampl_project::projectPresetCategories;
using opensampl_project::projectPresetCategoryCount;
using opensampl_scales::selectableLevelScales;

namespace routing = opensampl_routing;
using routing::flexerMixerChannel;
using opensampl_flexer::flexerPatterns;

using opensampl_surface::inputSlotCount;
using opensampl_surface::nextArrangerMixerChannel;

bool OpenSamplApp::surfacePageButtons(const SurfaceEvent& event) {
    if (page.load()==3 && arrangerMixerOpen.load()) {
        // Dedicated Arranger mixer navigation. Never fall through to Pad Mixer actions.
        if (is_button(event.input,SurfaceButton::TopLeft)) {
            if (shiftHeld.load()) {
                if (arrangerMixerChannel.load() != flexerMixerChannel) {
                    arrangerFxDetailOpen.store(false);
                    arrangerInputInsertsOpen.store(!arrangerInputInsertsOpen.load());
                }
            }
            else if (arrangerInputInsertsOpen.load()) { if (arrangerFxDetailOpen.load()) arrangerFxDetailOpen.store(false); else arrangerInputInsertsOpen.store(false); }
            else {
                const int channel = arrangerMixerChannel.load();
                if (channel >= arrangerTrackCount && channel < timelineTrackCount) playlistTrack.store(channel);
                arrangerMixerOpen.store(false); page.store(7);
            }
            return true;
        }
        if (is_button(event.input,SurfaceButton::Mute) || is_button(event.input,SurfaceButton::Seq)) {
            const int channel = arrangerMixerChannel.load();
            if (channel >= arrangerTrackCount && channel < timelineTrackCount) playlistTrack.store(channel);
            arrangerInputInsertsOpen.store(false); arrangerMixerOpen.store(false); page.store(7); return true;
        }
        if (is_button(event.input,SurfaceButton::PadFx)) {
            // SHIFT+INSERTS (or INSERTS) opens the selected channel's insert view.
            if (arrangerMixerChannel.load() != flexerMixerChannel) {
                arrangerFxDetailOpen.store(false);
                arrangerInputInsertsOpen.store(!arrangerInputInsertsOpen.load());
            }
            return true;
        }
        if (arrangerInputInsertsOpen.load()) {
            if (is_button(event.input, SurfaceButton::WheelPush)) {
                arrangerFxDetailOpen.store(!arrangerFxDetailOpen.load());
                arrangerFxParameter.store(0);
            }
            return true;
        }
        if (is_button(event.input,SurfaceButton::TopMiddle)) {
            const int ch=arrangerMixerChannel.load();
            if(ch<32)setMixerAutomation(ch, Mute, !arrangerMuted[size_t(ch)].load(), true);
            else if(ch==32)setMixerAutomation(ch, Mute, !arrangerInputMute.load(), true);
            return true;
        }
        if (is_button(event.input,SurfaceButton::TopRight)) {
            const int ch=arrangerMixerChannel.load();
            if(ch<32)setMixerAutomation(ch, Solo, !arrangerSolo[size_t(ch)].load(), true);
            else if(ch==32) {
                if (shiftHeld.load()) arrangerRecordWet.store(!arrangerRecordWet.load());
                else arrangerInputMonitor.store(!arrangerInputMonitor.load());
            }
            return true;
        }
        if (is_button(event.input,SurfaceButton::WheelPush)) {
            if (shiftHeld.load() && arrangerMixerChannel.load()==32) {
                const size_t fx=size_t(std::clamp(arrangerInputFxSlot.load(), 0, inputSlotCount - 1));
                arrangerInputFxBypass[fx].store(!arrangerInputFxBypass[fx].load());
            } else arrangerMixerChannel.store(nextArrangerMixerChannel(arrangerMixerChannel.load()));
            return true;
        }
    }
    // SONG: SHIFT+wheel push opens typed track setup; wheel chooses, push saves.
    // Editor-side designation only; audio callback integration remains pending.
    if (page.load()==7 && is_button(event.input, SurfaceButton::WheelPush)) {
        if (arrangerLoopEditing.load()) {
            arrangerLoopSelectEnd = !arrangerLoopSelectEnd;
            return true;
        }
        if (playlistTrackTypeEditing.exchange(false)) {
            const int track = playlistTrack.load();
            if (track >= arrangerTrackCount) return true;
            const int nextType = playlistTypeChoice.load();
            bool compatible = true;
            for (const auto& clip : playlist.clips()) {
                if (clip.track != track) continue;
                if ((clip.kind == opensampl_playlist::Kind::Pattern && !allowsPattern(nextType)) ||
                    (clip.kind == opensampl_playlist::Kind::Audio && !allowsAudio(nextType))) {
                    compatible = false;
                    break;
                }
            }
            if (compatible) {
                playlistTrackTypes[size_t(track)].store(nextType);
                playlistSelected.store(0);
                publishTypedArrangement();
            }
            return true;
        }
        if (!shiftHeld.load() && arrangerCutTool) {
            cutArrangerAtCursor();
            return true;
        }
        if (shiftHeld.load()) {
            if (playlistTrack.load() >= arrangerTrackCount) return true;
            if (arrangerAudioSelection && !playlistMoving.load()) {
                const auto ids = audioClipsInCursorBar();
                const auto selected = playlistSelected.load();
                if (std::find(ids.begin(), ids.end(), selected) != ids.end()) {
                    const auto* clip = playlist.find(selected);
                    playlistFineOffset.store(int(clip->position % projectBarTicks()));
                    playlistLoopEditing.store(false);
                    playlistMoving.store(true);
                    return true;
                }
            }
            playlistTypeChoice.store(arrangerTrackType(playlistTrack.load()));
            playlistTrackTypeEditing.store(true);
            return true;
        }
    }
    if (page.load() == 7 && playlistTrackTypeEditing.load()) {
        if (is_button(event.input, SurfaceButton::Stop)) playlistTrackTypeEditing.store(false);
        else if (is_button(event.input, SurfaceButton::TopLeft) || is_button(event.input, SurfaceButton::TopRight)) {
            const int from = playlistTrack.load();
            const int to = from + (is_button(event.input, SurfaceButton::TopLeft) ? -1 : 1);
            if (!moveArrangerTrack(from, to)) notice.store(2);
        }
        return true;
    }
    // Project name editing owns these keys before global SHIFT shortcuts.
    if (page.load() == 4 && projectNaming.load()) {
        if (projectNameClearConfirm.load()) {
            if (is_button(event.input, SurfaceButton::TopMiddle) || is_button(event.input, SurfaceButton::WheelPush)) {
                projectNameEditor.reset(); projectNameClearConfirm.store(false);
            } else if (is_button(event.input, SurfaceButton::TopLeft) || is_button(event.input, SurfaceButton::TopRight)) {
                projectNameClearConfirm.store(false);
            }
            return true;
        }
        if (projectNamePresetsOpen.load()) {
            if (is_button(event.input, SurfaceButton::TopLeft)) { projectNamePresetsOpen.store(false); return true; }
            if (is_button(event.input, SurfaceButton::Minus)) { projectPresetChooseCategory.store(true); return true; }
            if (is_button(event.input, SurfaceButton::Plus)) { projectPresetChooseCategory.store(false); return true; }
            if (is_button(event.input, SurfaceButton::WheelPush)) {
                if (projectPresetChooseCategory.load()) projectPresetChooseCategory.store(false);
                else {
                    const auto& cat = projectPresetCategories[size_t(projectPresetCategory.load())];
                    projectNameEditor.reset(cat.names[size_t(projectPresetIndex.load())]);
                    projectNamePresetsOpen.store(false);
                }
            }
            return true;
        }
        if (shiftHeld.load() && is_button(event.input, SurfaceButton::TopMiddle)) { projectNameClearConfirm.store(true); return true; }
        if (shiftHeld.load() && is_button(event.input, SurfaceButton::TopRight)) {
            projectNamePresetsOpen.store(true); projectPresetChooseCategory.store(true);
            projectPresetCategory.store(0); projectPresetIndex.store(0); return true;
        }
        if (is_button(event.input, SurfaceButton::Plus)) { projectNameEditor.move(1); return true; }
        if (is_button(event.input, SurfaceButton::Minus)) { projectNameEditor.move(-1); return true; }
        if (is_button(event.input, SurfaceButton::Erase)) { projectNameEditor.erase(); return true; }
    }
    // Chop mode has its own undo/redo history; never undo MIDI notes here.
    if (page.load() == 1 && editTab.load() == 1 && manualChopMode.load() &&
        shiftHeld.load() && (is_button(event.input, SurfaceButton::Minus) ||
                             is_button(event.input, SurfaceButton::Plus))) {
        undoManualChop(is_button(event.input, SurfaceButton::Plus));
        return true;
    }
    // SHIFT +/- remain global undo/redo even when the sequencer grid is open.
    if (shiftHeld.load() && is_button(event.input, SurfaceButton::Minus)) {
        pendingTakeUndo.store(-1); return true;
    }
    if (shiftHeld.load() && is_button(event.input, SurfaceButton::Plus)) {
        pendingTakeUndo.store(1); return true;
    }
    // In the insert list the wheel selects slots, so +/- select pad channels.
    // Keep the same shortcut on the Pad Mixer for easy channel navigation.
    if (page.load() == 3 && !arrangerMixerOpen.load() && !insertDetail.load() &&
        !std::atomic_load(&sequenceInstruments[size_t(activePattern.load())]) &&
        (is_button(event.input, SurfaceButton::Minus) || is_button(event.input, SurfaceButton::Plus))) {
        const int delta = is_button(event.input, SurfaceButton::Plus) ? 1 : -1;
        selectPadMixerPad((selectedPad.load() + delta + 128) % 128);
        return true;
    }
    // Progressions B1: switch strum direction without changing fader amount.
    if (page.load() == 9 && levelsMode.load() == 5 && !shiftHeld.load() &&
        is_button(event.input, SurfaceButton::TopLeft)) {
        progressionStrumDown.store(!progressionStrumDown.load());
        return true;
    }
    // 16 Levels Progressions: +/- step through the chosen genre.
    // Do not let these buttons reach sequencer nudge or other page handlers.
    if (page.load() == 9 && levelsMode.load() == 5 && !shiftHeld.load() &&
        (is_button(event.input, SurfaceButton::Minus) || is_button(event.input, SurfaceButton::Plus))) {
        const int delta = is_button(event.input, SurfaceButton::Plus) ? 1 : -1;
        browseProgressions(delta);
        return true;
    }
    // FLEXER uses the physical +/- buttons to select recorded takes.
    // This must run before the ordinary Arranger +/- clip-nudge handler.
    if (page.load() == 7 && flexerLaneSelected && !shiftHeld.load() &&
        event.input.kind == SurfaceInput::Kind::Button && event.input.pressed &&
        (is_button(event.input, SurfaceButton::Minus) ||
         is_button(event.input, SurfaceButton::Plus))) {
        if (flexerTakes.empty()) {
            flexerSelectedTake = -1;
        } else {
            const int last = int(flexerTakes.size()) - 1;
            const int current = std::clamp(flexerSelectedTake, 0, last);
            const int direction = is_button(event.input, SurfaceButton::Plus) ? 1 : -1;
            flexerSelectedTake = std::clamp(current + direction, 0, last);
            playlistCursorBar.store(std::clamp(int(flexerTakes[size_t(flexerSelectedTake)].start / projectBarTicks()), 0, 255));
        }
        return true;
    }
    // Playlist +/- uses the selected MIDI grid division (1/4 through 1/64).
    // Grid ticks are 256/bar; playlist ticks are 4096/bar, hence x16.
    // Recording quantization ON/OFF does not change the editing nudge step.
    // SHIFT +/- remains global undo/redo.
    if (page.load()==7 && !shiftHeld.load() &&
        (is_button(event.input, SurfaceButton::Minus) || is_button(event.input, SurfaceButton::Plus))) {
        int64_t step = 256; // default: 1/16 note
        {
            std::lock_guard<std::mutex> lock(editMutex);
            if (midiEditor.quantizeTicks != 0)
                step = midi_grid::gridStep(midi_grid::recordGrid(midiEditor.quantizeTicks));
        }
        const int barTicks = projectBarTicks();
        const int64_t lastTick = 256LL * barTicks - 1;
        const bool right = is_button(event.input, SurfaceButton::Plus);
        int64_t delta = right ? step : -step;
        const auto follow = [&](int64_t tick) {
            playlistCursorBar.store(int(tick / barTicks));
            playlistFineOffset.store(int(tick % barTicks));
        };
        if (arrangerMultiCopyOpen) {
            if (arrangerMultiCopyClips.empty()) {
                arrangerMultiCopyStatus = "PUSH TO SELECT CLIPS";
                return true;
            }
            // Limit the shared movement at the first clip to reach an edge.
            for (const auto id : arrangerMultiCopyClips) {
                if (const auto* clip = playlist.find(id))
                    delta = right ? std::min(delta, std::max<int64_t>(0, lastTick - clip->position))
                                  : std::max(delta, -clip->position);
            }
            if (!delta) return true;
            for (const auto id : arrangerMultiCopyClips) {
                if (const auto* clip = playlist.find(id))
                    playlist.move(id, clip->position + delta, clip->track);
            }
            if (const auto* focus = playlist.find(arrangerMultiCopyFocus);
                focus && focus->track == playlistTrack.load() &&
                std::find(arrangerMultiCopyClips.begin(), arrangerMultiCopyClips.end(), focus->id) != arrangerMultiCopyClips.end())
                follow(std::min(focus->position, lastTick));
            arrangerMultiCopyStatus.clear();
            publishPlaylist();
            return true;
        }
        // If nothing was explicitly selected, use the clip under the cursor.
        // Previously +/- silently did nothing unless wheel-push had selected
        // a clip first, even when the clip was visibly under the playhead.
        uint64_t id = playlistSelected.load();
        if (!playlist.find(id)) {
            const int64_t cursorTick = int64_t(playlistCursorBar.load()) * projectBarTicks();
            for (const auto& clip : playlist.clips()) {
                if (clip.track == playlistTrack.load() &&
                    clip.position <= cursorTick && cursorTick < clip.position + clip.length)
                    id = clip.id;
            }
            selectArrangerClip(id);
        }
        if (const auto* c = playlist.find(id)) {
            const int64_t target = std::clamp<int64_t>(c->position + delta, 0, lastTick);
            if (playlist.move(id, target, c->track)) {
                follow(target);
                publishPlaylist();
            }
        }
        return true;
    }
    if (page.load()==2 && shiftHeld.load() && is_button(event.input, SurfaceButton::TopLeft)) {
        // SHIFT+B1 toggles the grid presentation only; notes and selection stay intact.
        // NOTE REPEAT+B1 is intercepted above and retains its rate-selection behavior.
        gridSelecting.store(false);
        gridMode.store(gridMode.load() == 0 ? 1 : 0);
        return true;
    }
    if (page.load()==2) {
        // Physical grid editor: wheel navigates; SHIFT+K1 chooses a tool.
        // Wheel push selects the note at cursor. SHIFT+wheel push adds to selection.
        // B1 applies the selected operation; NOTE REPEAT controls pad repeats.
        if (is_button(event.input, SurfaceButton::TopLeft) ||
            is_button(event.input, SurfaceButton::Minus) ||
            is_button(event.input, SurfaceButton::Plus)) {
            std::lock_guard<std::mutex> lock(editMutex);
            prunePianoPadSelection();
            auto& e=midiEditor;
            const int tick=gridCursor.load();
            const int pattern=activePattern.load();
            const int lane=activeBank.load()*16+gridLanePage.load()*8+gridRow.load();
            const int pitch=gridPitchTop.load()-gridRow.load();
            if (is_button(event.input, SurfaceButton::Minus) || is_button(event.input, SurfaceButton::Plus)) {
                const int direction = is_button(event.input, SurfaceButton::Minus) ? -1 : 1;
                if (gridTool.load() == gridMoveTool) moveGridSelectionBySteps(direction);
                else moveGridSelection(direction * gridZoom.load() * 16);
                return true;
            } else {
                switch(gridTool.load()) {
                    case 0: e.copy(); break;
                    case 1: pasteGridNotes(tick, pattern); break;
                    case 2: e.strum(4); break;
                    case 3: e.strum(4,true); break;
                    case 4: e.flip(midi_grid::Flip::X); break;
                    case 5: e.flip(midi_grid::Flip::Y); break;
                    case 6: e.flip(midi_grid::Flip::XY); break;
                    case 7: e.chop(64); break;
                    case 8: e.chop(32); break;
                    case 9: e.chop(16); break;
                    case 10: e.randomize(unsigned(tick+pattern*257+e.nextId*65537),2,8,4); break;
                    case 11: e.eraseSelected(); break;
                    case 12:
                        for (auto& note : e.notes)
                            if (note.pattern == pattern && gridShowsPad(note.lane) && note.start < tick + 16 &&
                                note.start + note.length > tick && (gridMode.load() ? note.pitch == pitch : note.lane == lane))
                                note.selected = true;
                        break;
                    case gridSelectAllTool:
                        e.selectAllInPattern(pattern);
                        prunePianoPadSelection();
                        break;
                    case gridLengthTool:
                    case gridMoveTool: e.clearSelection(); return true;
                    case gridRangeTool:
                    case gridVelocityTool:
                    case gridLegatoTool:
                    case gridPanTool:
                        if (!editTakeActive()) openGridEditTool(gridTool.load(), pattern);
                        return true;
                    case gridHumanizeTool:
                        if (!editTakeActive()) gridHumanizePattern = pattern;
                        return true;
                    case gridCutTool:
                        if (!editTakeActive())
                            cutGridNote(pattern, gridMode.load() ? pianoDrawPad() : lane, pitch,
                                playing.load() && !playlistMode.load() ? midiTick.load() : tick * 16);
                        break;
                    case gridDrawTool:
                        if (gridMode.load() && !editTakeActive()) drawGridNote(pattern, pianoDrawPad(), pitch, tick);
                        break;
                }
            }
            e.playhead=tick;
            publishMidi();
            return true;
        }
    }
    if (page.load() == 7 && is_button(event.input, SurfaceButton::SampleSelect)) {
        openBrowser(true);
        return true;
    }
    if (shiftHeld.load()) {
        if (is_button(event.input, SurfaceButton::TapTempo)) { metronomeEnabled.store(!metronomeEnabled.load()); return true; }
        if (is_button(event.input, SurfaceButton::SampleSelect)) return true;
        if (is_button(event.input, SurfaceButton::Minus)) { pendingTakeUndo.store(-1); return true; }
        if (is_button(event.input, SurfaceButton::Plus)) { pendingTakeUndo.store(1); return true; }
        // Only route shortcuts to screens already implemented in this prototype.
        // This is not yet a full SampQOL mixer/step-sequencer implementation.
    }
    if (is_button(event.input, SurfaceButton::TapTempo)) {
        registerTempoTap(Clock::now());
        return true;
    }
    if (page.load() == 5 && browserForAudioTrack.load() && shiftHeld.load() &&
        is_button(event.input, SurfaceButton::Seq)) {
        browserForAudioTrack.store(false); page.store(7); return true;
    }
    if (page.load() == 7 && shiftHeld.load() &&
        is_button(event.input, SurfaceButton::Seq)) {
        if (allowsPattern(arrangerTrackType(playlistTrack.load()))) {
            if (const auto* clip = playlist.find(playlistSelected.load()); clip && clip->track == playlistTrack.load())
                selectArrangerClip(clip->id);
            openPianoRoll();
        }
        return true;
    }
    return false;
}
