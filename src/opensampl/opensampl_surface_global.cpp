// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/flexer_patterns.h"
#include "opensampl/harmony_progressions.h"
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

using opensampl_harmony::harmonyGenreCount;
using opensampl_harmony::progressionIndexForId;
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
namespace harmony = opensampl_harmony;
using harmony::selectedProgression;
using routing::flexerMixerChannel;
using opensampl_flexer::flexerPatterns;

bool OpenSamplApp::surfaceGlobalControls(const SurfaceEvent& event) {
    // Bank navigation is global, not dependent on the currently open page.
    // Process the press edge once, before page-specific handlers can consume it.
    if (is_button(event.input, SurfaceButton::PadBank)) {
        if (event.input.pressed && page.load() == 3 && arrangerMixerOpen.load()) {
            activeBank.store((activeBank.load() + 1) % 2);
            return true;
        }
        if (event.input.pressed) {
            const int nextBank = (activeBank.load() + 1) % 8;
            const int nextPad = nextBank * 16 + selectedPad.load() % 16;
            if (page.load() == 3 && !std::atomic_load(&sequenceInstruments[size_t(activePattern.load())]))
                selectPadMixerPad(nextPad);
            else {
                activeBank.store(nextBank);
                selectedPad.store(nextPad);
            }
            if (page.load() == 5 && !browserForAudioTrack.load()) {
                browserDestinationPad.store(selectedPad.load());
                browserAssignmentNotice.store(0);
            }
        }
        return true;
    }
    if (is_button(event.input, SurfaceButton::Shift)) {
        shiftHeld.store(event.input.pressed);
        if (!event.input.pressed && padCopyActive) finishPadCopy();
        if (!event.input.pressed && seqLongPressArmed) seqLongPressArmed = false;
        return true;
    }
    if (is_button(event.input, SurfaceButton::NoteRepeat)) {
        if (event.input.pressed && !event.syncing) {
            noteRepeatPressedAt = Clock::now();
            const bool triplets = shiftHeld.load(std::memory_order_relaxed);
            noteRepeatUsed = triplets;
            if (triplets) {
                noteRepeatDivision.store(repeatTripletRate(noteRepeatDivision.load(std::memory_order_relaxed)),
                                         std::memory_order_relaxed);
                noteRepeatLatched.store(true, std::memory_order_relaxed);
            }
            noteRepeatHeld.store(true);
        }
        return true;
    }
    if (noteRepeatActive() && event.input.kind == SurfaceInput::Kind::Button) {
        if (event.input.pressed) {
            const int choice = is_button(event.input, SurfaceButton::TopLeft) ? 0 :
                               is_button(event.input, SurfaceButton::TopMiddle) ? 1 :
                               is_button(event.input, SurfaceButton::TopRight) ? 2 : -1;
            if (choice >= 0) {
                noteRepeatUsed = true;
                const int rate = noteRepeatDivision.load(std::memory_order_relaxed);
                noteRepeatDivision.store(repeatButtonDivision(choice, shiftHeld.load() ? repeatTripletRate(rate) : rate));
            }
        }
        if (is_button(event.input, SurfaceButton::TopLeft) ||
            is_button(event.input, SurfaceButton::TopMiddle) ||
            is_button(event.input, SurfaceButton::TopRight)) return true;
    }
    if (!event.syncing && is_control(event.input, SurfaceControl::Wheel) &&
        (noteRepeatActive() || (page.load() == 9 && levelsMode.load() == levelsArpMode))) {
        noteRepeatUsed = true;
        stepRepeatRate(event.input.delta);
        return true;
    }
    // Handle both edges before the global pressed-only filter.
    if (is_button(event.input, SurfaceButton::Erase) && (padCopyActive || (page.load()==0 && shiftHeld.load()))) {
        if (event.input.pressed && !padCopyActive && page.load()==0 && shiftHeld.load()) {
            padCopySource = selectedPad.load();
            padCopyDestinations.fill(false);
            padCopyActive = true;
        } else if (!event.input.pressed) finishPadCopy();
        return true;
    }
    if (is_control(event.input, SurfaceControl::MainVolume) && !event.syncing)
        master.store(main_volume_gain(event.input.value));
    if (page.load() == 0 && !event.syncing && is_control(event.input, SurfaceControl::K3)) {
        constexpr int range = midi_grid::max_swing - midi_grid::straight_swing;
        swingPercent.store(midi_grid::straight_swing + (int(event.input.value) * range + 63) / 127);
        return true;
    }
    // 16 Levels: K1 selects root; K2 selects the scale in Pitch, Scales and Arpeggiator.
    // Controls are consumed here so no unrelated page parameter changes.
    if (page.load() == 9 && !event.syncing && is_control(event.input, SurfaceControl::K1)) {
        levelsRoot.store(std::clamp(int(event.input.value) * 12 / 128, 0, 11));
        return true;
    }
    if (page.load() == 9 && !event.syncing && is_control(event.input, SurfaceControl::K2)) {
        const int mode = levelsMode.load();
        if (mode == 0 || mode == 3 || mode == levelsArpMode) {
            auto& scale = mode == 0 ? levelsPitchScale : levelsScale;
            scale.store(selectableLevelScales[size_t(std::clamp(
                int(event.input.value) * int(selectableLevelScales.size()) / 128,
                0, int(selectableLevelScales.size()) - 1))]);
        }
        else if (levelsMode.load() == 5) {
            const int previous = progressionGenre.load();
            const int genre = int(event.input.value) * harmonyGenreCount / 128;
            if (genre != previous) {
                const auto& current = selectedProgression(previous, progressionIndex.load());
                progressionIndex.store(std::max(0, progressionIndexForId(genre, current.id)));
                progressionGenre.store(genre);
            }
        }
        else levelsMinor.store(event.input.value >= 64);
        return true;
    }
    // K3 changes the Scales or Progressions register by whole octaves without changing harmony.
    if (page.load() == 9 && (levelsMode.load() == 0 || levelsMode.load() == 3 || levelsMode.load() == 4 ||
        levelsMode.load() == 5 || levelsMode.load() == levelsArpMode) && !event.syncing && is_control(event.input, SurfaceControl::K3)) {
        levelsOctave.store(std::clamp(int(event.input.value) * 7 / 128 - 3, -3, 3));
        return true;
    }
    if (page.load() == 5 && !event.syncing && is_control(event.input, SurfaceControl::K1)) {
        const bool enabled = event.input.value >= 64;
        const bool previous = browserAutoPreview.exchange(enabled);
        if (previous && !enabled) {
            // Stop the last automatic audition when switching preview off.
            requestFilePreview();
        }
        return true;
    }
    if (page.load() == 4 && !event.syncing && is_control(event.input, SurfaceControl::K1)) {
        const bool enabled = event.input.value >= 64;
        projectPreviewEnabled.store(enabled);
        if (enabled) requestProjectPreview();
        else requestFilePreview();
        return true;
    }
    if ((page.load() == 4 || page.load() == 5) && !event.syncing &&
        is_control(event.input, SurfaceControl::K3)) {
        previewVolume.store(float(std::clamp(int(event.input.value), 0, 127)) / 127.0f);
        return true;
    }
    return false;
}
