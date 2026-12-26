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

bool OpenSamplApp::surfaceSequenceSelector(const SurfaceEvent& event) {
    // SHIFT+SEQ opens the selector immediately; the physical pad numbering
    // runs from bottom-left (1) to top-right (16).
    if (is_button(event.input, SurfaceButton::Seq) && event.input.pressed && shiftHeld.load()) {
        if (!sequenceSelector.load()) {
            sequenceEraseArmed = false;
            sequenceDeleteTarget = -1;
            seqReturnPage = page.load();
            sequenceSelectorBank.store(activePattern.load() / 16);
            sequenceSelector.store(true);
        }
        return true;
    }
    const bool levelsBack = page.load() == 9 && is_button(event.input, SurfaceButton::TopLeft) &&
        (levelsMode.load() != 5 || shiftHeld.load());
    if (levelsBack || is_button(event.input, SurfaceButton::SixteenLevels)) {
        if (!event.input.pressed) return true;
        const bool shifted = !levelsBack && shiftHeld.load();
        const bool alreadyOpen = page.load() == 9;
        if (!alreadyOpen) {
            levelsReturnPage = page.load();
            levelsReturnInstrumentPage = instrumentPage.exchange(0);
            // Main plays the selected pad live even when it monitors an Arranger
            // timeline. Its 16 Levels takes belong to the selected sequence.
            const bool arrangerSource = levelsReturnPage != 0 && usesArrangerPlayback(levelsReturnPage);
            levelsFromArranger.store(arrangerSource);
            playlistMode.store(arrangerSource, std::memory_order_release);
            levelsSourcePad.store(selectedPad.load());
            page.store(9);
        }
        if (shifted || alreadyOpen) {
            levelsHeldPattern.store(-1);
            levelsHeldRatchet.store(-1);
            for (auto& heldPad : levelsPadHeld) heldPad.store(false, std::memory_order_release);
        }
        if (shifted) {
            levelsMode.store((levelsMode.load() + 1) % levelsModeCount);
        } else if (alreadyOpen) {
            page.store(levelsReturnPage);
            instrumentPage.store(levelsReturnInstrumentPage);
        }
        return true;
    }
    if (sequenceSelector.load()) {
        if (sequenceDeleteTarget >= 0 && !is_button(event.input, SurfaceButton::Stop)) {
            if (is_button(event.input, SurfaceButton::Shift)) shiftHeld.store(event.input.pressed);
            if (event.input.pressed && is_button(event.input, SurfaceButton::TopLeft)) {
                if (!editTakeActive()) deleteSequence(std::exchange(sequenceDeleteTarget, -1));
            } else if (event.input.pressed && (is_button(event.input, SurfaceButton::TopMiddle) ||
                                              is_button(event.input, SurfaceButton::TopRight))) {
                sequenceDeleteTarget = -1;
            }
            return true;
        }
        // Page navigation must exit the modal without selecting a sequence.
        // In particular, SHIFT+Pad12 is the global Arranger shortcut, not
        // sequence pad 12 while the selector is visible.
        if (event.input.pressed && is_button(event.input, SurfaceButton::Sample)) {
            sequenceSelector.store(false);
            sequenceCopySource.store(-1);
            sequenceCopyConfirm.store(-1);
            arrangerMixerOpen.store(false);
            page.store(0);
            return true;
        }
        if (event.input.pressed && is_button(event.input, SurfaceButton::Seq)) {
            sequenceSelector.store(false);
            sequenceCopySource.store(-1);
            sequenceCopyConfirm.store(-1);
            arrangerMixerOpen.store(false);
            openPianoRoll();
            return true;
        }
        if (event.pad == 11 && (event.midi.status & 0xf0) == 0x90 &&
            event.midi.value > 0 && shiftHeld.load()) {
            shiftedPadConsumed[11].store(true);
            sequenceSelector.store(false);
            sequenceCopySource.store(-1);
            sequenceCopyConfirm.store(-1);
            arrangerMixerOpen.store(false);
            page.store(7);
            return true;
        }
        if (event.pad == 11 && ((event.midi.status & 0xf0) == 0x80 ||
            ((event.midi.status & 0xf0) == 0x90 && event.midi.value == 0)) &&
            shiftedPadConsumed[11].exchange(false)) return true;
        if (is_button(event.input, SurfaceButton::Shift)) {
            shiftHeld.store(event.input.pressed);
            return true;
        }
        if (is_button(event.input, SurfaceButton::Erase)) {
            if (event.input.pressed) {
                const bool copy = shiftHeld.load();
                sequenceEraseArmed = !copy && !sequenceEraseArmed;
                sequenceCopySource.store(copy ? -2 : -1);
                sequenceCopyConfirm.store(-1);
            }
            return true;
        }
        if (sequenceCopyConfirm.load() >= 0) {
            if (event.input.kind == SurfaceInput::Kind::Button && event.input.pressed) {
                if (is_button(event.input, SurfaceButton::TopLeft)) {
                    duplicateSequence(sequenceCopySource.load(), sequenceCopyConfirm.load());
                    sequenceCopySource.store(-1);
                    sequenceCopyConfirm.store(-1);
                    sequenceSelector.store(false);
                    page.store(2);
                } else if (is_button(event.input, SurfaceButton::TopRight) ||
                           is_button(event.input, SurfaceButton::TopMiddle))
                    sequenceCopyConfirm.store(-1);
            }
            return true;
        }
        if (is_button(event.input, SurfaceButton::PadBank)) {
            if (event.input.pressed)
                sequenceSelectorBank.store((sequenceSelectorBank.load() + 1) % 8);
            return true;
        }
        if (is_control(event.input, SurfaceControl::Wheel) && !event.syncing) {
            sequenceSelectorBank.store((sequenceSelectorBank.load() + event.input.delta % 8 + 8) % 8);
            return true;
        }
        if (event.pad >= 0 && event.pad < 16) {
            if ((event.midi.status & 0xf0) == 0x90 && event.midi.value > 0) {
                const int target = sequenceSelectorBank.load() * 16 + event.pad;
                if (sequenceEraseArmed) {
                    if (sequenceCreated[size_t(target)].load()) {
                        sequenceEraseArmed = false;
                        sequenceDeleteTarget = target;
                    }
                    return true;
                }
                const int source = sequenceCopySource.load();
                if (source == -2) {
                    if (sequenceCreated[size_t(target)].load()) sequenceCopySource.store(target);
                } else if (source >= 0 && source != target) {
                    if (sequenceCreated[size_t(target)].load()) sequenceCopyConfirm.store(target);
                    else {
                        duplicateSequence(source, target);
                        sequenceCopySource.store(-1);
                        sequenceSelector.store(false);
                        page.store(2);
                    }
                } else if (source == -1) {
                    // Leave the old editor before selecting the new kit. The
                    // next real pad hit chooses what CHOP should open.
                    sequenceSelector.store(false);
                    page.store(2);
                    chooseSequence(target);
                    manualArrangerRecordSequence = target;
                    shiftedPadConsumed[size_t(event.pad)].store(true);
                }
            }
            return true;
        }
        if (event.input.kind == SurfaceInput::Kind::Button && event.input.pressed &&
            (is_button(event.input, SurfaceButton::TopRight) ||
             is_button(event.input, SurfaceButton::TopMiddle) ||
             is_button(event.input, SurfaceButton::TopLeft))) {
            if (sequenceEraseArmed) sequenceEraseArmed = false;
            else if (sequenceCopySource.load() != -1) sequenceCopySource.store(-1);
            else { sequenceSelector.store(false); page.store(seqReturnPage); }
        }
        return true;
    }
    return false;
}
