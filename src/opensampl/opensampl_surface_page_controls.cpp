// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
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

bool OpenSamplApp::surfacePageControls(const SurfaceEvent& event, bool trimStartKnob, bool trimKnob, int trimValue, int previousTrimValue) {
    // Main trim uses absolute positions, or relative sample frames with SHIFT.
    if (page.load() == 0 && !event.syncing && trimKnob) {
        const unsigned pad = unsigned(std::clamp(selectedPad.load(), 0, 127));
        auto& trimSlot = slots[pad];
        const auto sample = std::atomic_load(&trimSlot.sample);
        if (!sample || sample->frames() < 2) return true;
        auto& marker = trimStartKnob ? trimSlot.start : trimSlot.end;
        float position;
        if (shiftHeld.load()) {
            if (previousTrimValue < 0 || previousTrimValue == trimValue) return true;
            const int frames = int(sample->frames());
            const int first = trimMarkerFrame(std::clamp(trimSlot.start.load(), 0.f, 1.f), frames, true);
            const int last = std::clamp(trimMarkerFrame(trimSlot.end.load(), frames, false), first + 1, frames);
            const int delta = trimValue - previousTrimValue;
            const int frame = trimStartKnob ? std::clamp(first + delta, 0, last - 1) :
                std::clamp(last + delta, first + 1, frames);
            if (frame == (trimStartKnob ? first : last)) return true;
            position = trimMarkerPosition(frame, frames, trimStartKnob);
        } else {
            const float coarse = float(trimValue) / 127.f;
            position = trimStartKnob ? std::clamp(coarse, 0.f, std::max(0.f, trimSlot.end.load() - .001f)) :
                std::clamp(coarse, std::min(1.f, trimSlot.start.load() + .001f), 1.f);
        }
        if (position != marker.load()) {
            marker.store(position);
            captureSoundKitPad(activePattern.load(), pad);
            typedDrumParametersDirty.store(true, std::memory_order_release);
        }
        return true;
    }
    if (page.load() == 0 && !event.syncing && is_control(event.input, SurfaceControl::Fader)) {
        const auto pad = unsigned(std::clamp(selectedPad.load(), 0, 127));
        const int sequence = activePattern.load();
        auto& slot = slots[pad];
        if (std::atomic_load(&sequenceInstruments[size_t(sequence)])) {
            setInstrumentOutput(size_t(sequence), opensampl_fader::gain(float(event.input.value) / 127.f, 1.f));
            return true;
        }
        if (!std::atomic_load(&slot.sample)) return true;
        const float gain = opensampl_fader::gain(float(event.input.value) / 127.f);
        if (gain != slot.gain.load()) {
            slot.gain.store(gain);
            captureSoundKitPad(sequence, pad);
            typedDrumParametersDirty.store(true, std::memory_order_release);
        }
        return true;
    }
    // Progressions: physical fader sets chord strum spread. It is intentionally
    // scoped to this mode; other screens retain their existing fader behavior.
    if (page.load() == 9 && levelsMode.load() == 5 &&
        is_control(event.input, SurfaceControl::Fader) && !event.syncing) {
        progressionStrum.store(std::clamp(int(event.input.value), 0, 127), std::memory_order_relaxed);
        return true;
    }
    // With an automation clip selected, the fader edits the focused point's
    // value instead of changing the Arranger zoom. No recording is required.
    if (page.load() == 7 && selectedInsertAutomationClip && !event.syncing &&
        is_control(event.input, SurfaceControl::Fader)) {
        const auto clip = std::find_if(insertAutomationClips.begin(), insertAutomationClips.end(),
            [&](const InsertAutomationClip& c) { return c.id == selectedInsertAutomationClip; });
        if (clip == insertAutomationClips.end()) return true;
        for (auto& p : insertAutomationPoints)
            if (p.channel == clip->channel && p.slot == clip->slot &&
                p.parameter == clip->parameter && p.tick == selectedAutomationPointTick &&
                p.tick >= clip->start && p.tick < clip->end)
                p.value = float(std::clamp(int(event.input.value), 0, 127)) / 127.f;
        return true;
    }
    // Arranger: fader changes the number of visible track lanes. Keep the
    // selected track anchored; never let the fader alter clips or playback.
    if (page.load() == 7 && is_control(event.input, SurfaceControl::Fader) && !event.syncing) {
        const int value = std::clamp(int(event.input.value), 0, 127);
        if (shiftHeld.load(std::memory_order_relaxed)) {
            // SHIFT + fader controls horizontal timeline magnification only.
            // Do not change the vertical lane count or any clip data.
            playlistPixelsPerBar.store(opensampl_controller::arrangerPixelsForFader(value));
        } else {
            playlistVisibleTracks.store(opensampl_controller::arrangerLanesForFader(value));
        }
        return true;
    }
    // The physical fader (absolute MIDI CC 0..127) sets vertical zoom on
    // the sequencer only. Keep the focused pitch/lane anchored when changing it.
    if (page.load() == 2 && is_control(event.input, SurfaceControl::Fader) && !event.syncing) {
        const int value = std::clamp(int(event.input.value), 0, 127);
        if (shiftHeld.load(std::memory_order_relaxed)) {
            // SHIFT + fader changes horizontal time magnification in both
            // Drum Grid and Piano Roll; preserve row zoom and MIDI contents.
            static constexpr int tickWidths[] = {1, 2, 4, 8, 16, 32, 64};
            gridZoom.store(tickWidths[std::min(6, value * 7 / 128)]);
            return true;
        }
        // A selected note owns the fader in either grid mode. Apply relative
        // changes so multi-selected notes keep their velocity differences.
        // The first fader event only establishes a physical reference.
        static int velocityFaderPrevious = -1;
        static bool velocityFaderActive = false;
        bool hasSelectedNotes = false;
        {
            std::lock_guard<std::mutex> lock(editMutex);
            prunePianoPadSelection();
            const int pattern = activePattern.load();
            hasSelectedNotes = std::any_of(midiEditor.notes.begin(), midiEditor.notes.end(),
                [pattern](const midi_grid::Note& n) { return n.selected && n.pattern == pattern; });
            if (hasSelectedNotes) {
                const int delta = velocityFaderActive && velocityFaderPrevious >= 0
                    ? value - velocityFaderPrevious : 0;
                if (delta != 0) {
                    midiEditor.checkpoint();
                    for (auto& n : midiEditor.notes)
                        if (n.selected && n.pattern == pattern)
                            n.velocity = std::clamp(n.velocity + delta, 1, 127);
                    publishMidi();
                }
            }
        }
        velocityFaderPrevious = value;
        velocityFaderActive = hasSelectedNotes;
        if (hasSelectedNotes) return true;
        const int rows = value < 43 ? 16 : value < 85 ? 8 : 4;
        if (rows != gridVisibleRows.load()) {
            if (gridMode.load()) {
                const int focusedPitch = gridPitchTop.load() - gridRow.load();
                gridPitchTop.store(std::clamp(focusedPitch + rows / 2, rows - 1, 127));
                gridRow.store(gridPitchTop.load() - focusedPitch);
            } else {
                const int focusedLane = gridLanePage.load() * 8 + gridRow.load();
                const int pageStart = rows == 16 ? 0 : (focusedLane / 8) * 8;
                gridLanePage.store(pageStart / 8);
                gridRow.store(std::clamp(focusedLane - pageStart, 0, rows - 1));
            }
            gridVisibleRows.store(rows);
        }
        return true;
    }
    // K2 changes tempo; K3 changes the current pattern's bar count.
    // Both knobs report absolute CC, so only use movement after the first event.
    if (page.load() == 2 && !event.syncing &&
        (is_control(event.input, SurfaceControl::K2) || is_control(event.input, SurfaceControl::K3))) {
        const bool isTempo = is_control(event.input, SurfaceControl::K2);
        int& previous = isTempo ? seqK2Last : seqK3Last;
        const int value = std::clamp(int(event.input.value), 0, 127);
        const int delta = previous < 0 ? 0 : value - previous;
        previous = value;
        if (delta) {
            if (isTempo) {
                // In Piano Roll, K2 transposes the selected notes vertically.
                // With no selection, K2 retains its original tempo function.
                bool transposed = false;
                if (gridMode.load()) {
                    std::lock_guard<std::mutex> lock(editMutex);
                    prunePianoPadSelection();
                    const int pattern = activePattern.load();
                    const bool selected = std::any_of(midiEditor.notes.begin(), midiEditor.notes.end(),
                        [pattern](const midi_grid::Note& n) { return n.selected && n.pattern == pattern; });
                    if (selected) {
                        midiEditor.checkpoint();
                        for (auto& note : midiEditor.notes)
                            if (note.selected && note.pattern == pattern)
                                note.pitch = std::clamp(note.pitch + delta, 0, 127);
                        publishMidi();
                        transposed = true;
                    }
                }
                if (!transposed) {
                    const int sequence = activePattern.load();
                    sequenceTempo[size_t(sequence)].store(std::clamp(tempoForSequence(sequence) + float(delta), 30.f, 300.f));
                }
            } else {
                seqK3Remainder += delta;
                const int barDelta = seqK3Remainder / 8;
                seqK3Remainder %= 8;
                if (barDelta) {
                    auto& bars = sequenceBars[size_t(activePattern.load())];
                    bars.store(std::clamp(bars.load() + barDelta, 1, 256));
                    gridCursor.store(std::min(gridCursor.load(), sequenceLengthTicks(activePattern.load()) / 16 - 1));
                }
            }
        }
        return true;
    }
    if (page.load() != 2) { seqK2Last = -1; seqK3Last = -1; seqK3Remainder = 0; }
    // K1 is an absolute 0..127 controller. Across its full travel, move
    // selected notes by two visible grid cells, while retaining 1/1024-note
    // microtiming resolution. Accumulate fractional substeps so fine zoom
    // levels do not jump or discard small knob movements.
    if (page.load() == 2 && is_control(event.input, SurfaceControl::K1) && !event.syncing) {
        const int value = std::clamp(int(event.input.value), 0, 127);
        const int delta = gridK1Last < 0 ? 0 : value - gridK1Last;
        gridK1Last = value;
        if (shiftHeld.load()) {
            gridSelecting.store(false);
            gridTool.store(value * gridToolCount / 128);
            gridK1Remainder = 0;
        } else if (delta != 0 || gridTool.load() == gridPanTool) {
            std::lock_guard<std::mutex> lock(editMutex);
            prunePianoPadSelection();
            const int pattern = activePattern.load();
            const bool selected = std::any_of(midiEditor.notes.begin(), midiEditor.notes.end(),
                [pattern](const midi_grid::Note& n) { return n.selected && n.pattern == pattern; });
            if (selected && gridTool.load() == gridPanTool) {
                const int pan = (value - 64) * 100 / (value < 64 ? 64 : 63);
                if (midiEditor.panSelected(pattern, pan)) publishMidi();
            } else if (selected) {
                const int numerator = gridK1Remainder + delta * gridZoom.load() * 32;
                const int substeps = numerator / 127;
                gridK1Remainder = numerator % 127;
                moveGridSelection(substeps);
            } else {
                gridK1Remainder = 0;
            }
        }
        return true;
    }
    if (page.load() != 2 && is_control(event.input, SurfaceControl::K1)) {
        gridK1Last = -1;
    }
    if (is_control(event.input, SurfaceControl::Wheel) && !event.syncing) {
        if (sequenceSelector.load()) sequenceSelectorBank.store((sequenceSelectorBank.load() + event.input.delta % 8 + 8) % 8);
        else if (page.load() == 9 && (levelsMode.load() == 0 || levelsMode.load() == 3)) {
            auto& scale = levelsMode.load() == 0 ? levelsPitchScale : levelsScale;
            const int delta = event.input.delta;
            if (shiftHeld.load()) {
                levelsRoot.store((levelsRoot.load() + delta % 12 + 12) % 12);
            } else if (delta != 0) {
                const auto current = std::find(selectableLevelScales.begin(), selectableLevelScales.end(),
                                               scale.load());
                const int index = current == selectableLevelScales.end() ?
                    (delta > 0 ? -1 : int(selectableLevelScales.size())) :
                    int(current - selectableLevelScales.begin());
                scale.store(selectableLevelScales[size_t(std::clamp(
                    index + delta, 0, int(selectableLevelScales.size()) - 1))]);
            }
        }
        else if (page.load() == 9 && levelsMode.load() == 5)
            browseProgressions(event.input.delta * (shiftHeld.load() ? 16 : 1));
        else changeParameter(event.input.delta);
    }
    // Encoder push is a held gesture, not just a one-shot button. Its release
    // must be processed before the general pressed-only button filter.
    if (page.load() == 1 && editTab.load() == 1 && manualChopMode.load() &&
        is_button(event.input, SurfaceButton::WheelPush)) {
        if (event.input.pressed) {
            chopWheelHeld = true;
            chopWheelPanned = shiftHeld.load();
        } else if (std::exchange(chopWheelHeld, false) && !chopWheelPanned) {
            chopMarkerSelected.store(!chopMarkerSelected.load());
        }
        return true;
    }
    if (page.load()==2 && is_button(event.input, SurfaceButton::WheelPush)) {
        if (!shiftHeld.load() && (gridTool.load() == gridCutTool ||
                                  (gridTool.load() == gridDrawTool && gridMode.load()))) {
            if (!event.input.pressed || editTakeActive()) return true;
            gridSelecting.store(false);
            const int pattern = activePattern.load();
            const int tick = gridCursor.load();
            const int pitch = gridMode.load() ? gridPitchTop.load() - gridRow.load() :
                midi_grid::drum_key_for_pad(activeBank.load()*16 + gridLanePage.load()*8 + gridRow.load());
            std::lock_guard<std::mutex> lock(editMutex);
            const int lane = gridMode.load() ? pianoDrawPad() :
                activeBank.load()*16 + gridLanePage.load()*8 + gridRow.load();
            if (gridTool.load() == gridCutTool) {
                const int at = playing.load() && !playlistMode.load() ? midiTick.load() : tick * 16;
                cutGridNote(pattern, lane, pitch, at);
            } else gridDrawNoteId = drawGridNote(pattern, lane, pitch, tick);
            publishMidi();
            return true;
        }
        if (!event.input.pressed) {
            gridSelecting.store(false);
            return true;
        }
        const bool piano = gridMode.load();
        const bool additive = shiftHeld.load();
        const int pattern = activePattern.load();
        const int tick = gridCursor.load();
        const int zoom = gridZoom.load();
        const int row = piano ? gridPitchTop.load() - gridRow.load() : gridLanePage.load() * 8 + gridRow.load();
        const int lane = activeBank.load() * 16 + row;
        std::lock_guard<std::mutex> lock(editMutex);
        prunePianoPadSelection();
        auto& notes = midiEditor.notes;
        const auto hitsCursor = [&](const midi_grid::Note& note) {
            if (note.pattern != pattern || !gridShowsPad(note.lane) ||
                (piano ? note.pitch != row : note.lane != lane)) return false;
            const int onset = note.start * 16 + note.fine;
            const int duration = note.durationMicro > 0 ? note.durationMicro : std::max(1, note.length) * 16;
            return onset < (tick + zoom) * 16 && (piano ? onset + duration > tick * 16 : onset >= tick * 16);
        };
        auto hit = notes.rend();
        if (piano && pianoVisiblePads.any()) {
            hit = std::find_if(notes.rbegin(), notes.rend(), [&](const auto& note) {
                return note.lane == pianoTargetPad && hitsCursor(note);
            });
        }
        if (hit == notes.rend()) hit = std::find_if(notes.rbegin(), notes.rend(), hitsCursor);
        if (hit == notes.rend() && !piano && !additive && gridTool.load() != gridMoveTool &&
            gridTool.load() != gridLengthTool) {
            if (!editTakeActive()) {
                midiEditor.add(lane, midi_grid::drum_key_for_pad(lane), tick, zoom, 100, pattern);
                publishMidi();
            }
            return true;
        }

        // Snapshot selection before a possible drag, so shrinking an additive
        // box can remove its temporary hits without dropping earlier picks.
        gridSelectionBeforeDrag.clear();
        if (additive) {
            for (const auto& note : notes)
                if (note.pattern == pattern && note.selected) gridSelectionBeforeDrag.push_back(note.id);
            std::sort(gridSelectionBeforeDrag.begin(), gridSelectionBeforeDrag.end());
        }
        const bool wasSelected = hit != notes.rend() && hit->selected;
        if (!additive && !wasSelected) midiEditor.clearSelection();
        if (hit != notes.rend()) hit->selected = !wasSelected;
        gridK1Remainder = 0;
        gridSelectAnchorTick.store(tick);
        gridSelectAnchorRow.store(row);
        gridSelecting.store(true);
        return true;
    }
    return false;
}
