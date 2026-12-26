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

bool OpenSamplApp::surfaceOpeningDialogs(const SurfaceEvent& event) {
    // A modal opened while holding Note Repeat may consume the release.
    if (!event.input.pressed && is_button(event.input, SurfaceButton::NoteRepeat) &&
        noteRepeatHeld.exchange(false)) {
        if (!noteRepeatUsed && Clock::now() - noteRepeatPressedAt < std::chrono::milliseconds(250))
            noteRepeatLatched.store(!noteRepeatLatched.load(std::memory_order_relaxed));
    }
    if (noteRepeatHeld.load(std::memory_order_relaxed) && event.pad >= 0 &&
        (event.midi.status & 0xf0) == 0x90 && event.midi.value) noteRepeatUsed = true;
    if (event.input.pressed && is_button(event.input, SurfaceButton::Stop)) {
        // Monitor bypass survives until deliberate new playback or a pad hit.
        // Clear pending previews before the audio thread acknowledges STOP.
        std::atomic_store(&previewRequested, std::shared_ptr<const PreviewRequest>{});
        std::atomic_store(&previewPublished, std::shared_ptr<const PreviewVoice>{});
        manualChopRunning.store(false);
        chopPreviewPlayhead.store(-1.f, std::memory_order_relaxed);
        stopMonitorRequested.store(true, std::memory_order_relaxed);
        silenceMixFxRequested.store(true, std::memory_order_release);
    }
    if (deviceDialogSurface(event) || smartKitController.surface(event) || timeCorrectSurface(event)) return true;
    if (projectSaveBusy() && !is_button(event.input, SurfaceButton::Shift) &&
        !is_button(event.input, SurfaceButton::Stop) && !is_control(event.input, SurfaceControl::MainVolume) &&
        (event.input.pressed || event.input.kind == SurfaceInput::Kind::Control ||
         ((event.midi.status & 0xf0) == 0x90 && event.midi.value))) return true;
    if (projectReplacementConfirm != ProjectReplacement::None) {
        if (is_button(event.input, SurfaceButton::Shift)) shiftHeld.store(event.input.pressed);
        else if (event.input.pressed && is_button(event.input, SurfaceButton::TopRight))
            projectReplacementConfirm = ProjectReplacement::None;
        else if (event.input.pressed && is_button(event.input, SurfaceButton::TopMiddle))
            performProjectReplacement(std::exchange(projectReplacementConfirm, ProjectReplacement::None));
        else if (event.input.pressed && is_button(event.input, SurfaceButton::TopLeft)) {
            projectAfterSave = std::exchange(projectReplacementConfirm, ProjectReplacement::None);
            if (isWritableProjectFile(projectCurrentFile)) {
                projectOverwriteTarget = projectCurrentFile;
                projectOverwriteRequested.store(true);
                saveRequested.store(true);
            } else beginProjectNameEditing({});
        }
        return true;
    }
    const auto noteStatus = event.midi.status & 0xf0;
    const bool padReleased = event.pad >= 0 &&
        (noteStatus == 0x80 || (noteStatus == 0x90 && !event.midi.value));
    if (normalizeTarget && !padReleased) {
        if (is_button(event.input, SurfaceButton::Shift)) shiftHeld.store(event.input.pressed);
        else if (!event.syncing && event.input.pressed && is_button(event.input, SurfaceButton::TopLeft)) {
            const auto target = std::exchange(normalizeTarget, std::nullopt);
            normalizeSelectedSample(*target);
        } else if (event.input.pressed && (is_button(event.input, SurfaceButton::TopRight) ||
                   is_button(event.input, SurfaceButton::Stop))) normalizeTarget.reset();
        if (!is_control(event.input, SurfaceControl::MainVolume) && !is_button(event.input, SurfaceButton::Stop)) return true;
    }
    if (arrangerTrackDeleteTarget >= 0 && !is_control(event.input, SurfaceControl::MainVolume)) {
        if (is_button(event.input, SurfaceButton::Shift)) shiftHeld.store(event.input.pressed);
        else if (event.input.pressed && is_button(event.input, SurfaceButton::TopLeft)) {
            if (canDeleteArrangerTrack()) {
                const int track = std::exchange(arrangerTrackDeleteTarget, -1);
                moveArrangerTrack(track, arrangerTrackCount - 1, true);
            }
        } else if (event.input.pressed &&
                   (is_button(event.input, SurfaceButton::TopMiddle) ||
                    is_button(event.input, SurfaceButton::TopRight) ||
                    is_button(event.input, SurfaceButton::Erase) ||
                    is_button(event.input, SurfaceButton::Stop))) {
            arrangerTrackDeleteTarget = -1;
        }
        if (!event.input.pressed || !is_button(event.input, SurfaceButton::Stop)) return true;
    }
    if (arrangerInputSourceChoice >= 0 && !is_control(event.input, SurfaceControl::MainVolume) &&
        !is_button(event.input, SurfaceButton::Stop)) {
        if (is_button(event.input, SurfaceButton::Shift)) shiftHeld.store(event.input.pressed);
        else if (!event.syncing && is_control(event.input, SurfaceControl::Wheel))
            arrangerInputSourceChoice = std::clamp(arrangerInputSourceChoice + event.input.delta,
                                                   0, int(arrangerInputChoices.size()) - 1);
        else if (event.input.pressed && is_button(event.input, SurfaceButton::TopLeft))
            arrangerInputSourceChoice = -1;
        else if (event.input.pressed && (is_button(event.input, SurfaceButton::TopRight) ||
                                         is_button(event.input, SurfaceButton::WheelPush)) &&
                 captureState.load(std::memory_order_acquire) == 0)
            arrangerInputSourceRequest.store(
                int(arrangerInputChoices[size_t(std::exchange(arrangerInputSourceChoice, -1))]),
                std::memory_order_release);
        return true;
    }
    if (!event.syncing && shiftHeld.load() && event.input.pressed &&
        is_button(event.input, SurfaceButton::Sample)) {
        openInputSourcePicker();
        return true;
    }
    if (bounceConfirmTrack.load() >= 0 && !is_control(event.input, SurfaceControl::MainVolume)) {
        if (!event.syncing && is_control(event.input, SurfaceControl::Wheel)) {
            bounceConfirmTrack.store(std::clamp(bounceConfirmTrack.load() + event.input.delta, 0, arrangerTrackCount - 1));
        } else if (is_button(event.input, SurfaceButton::Shift)) shiftHeld.store(event.input.pressed);
        else if (event.input.pressed) {
            if (is_button(event.input, SurfaceButton::TopLeft) || is_button(event.input, SurfaceButton::Stop))
                bounceConfirmTrack.store(-1);
            else if (is_button(event.input, SurfaceButton::WheelPush))
                bounceSelection.fetch_xor(uint32_t(1) << bounceConfirmTrack.load());
            else if (is_button(event.input, SurfaceButton::TopMiddle) ||
                     is_button(event.input, SurfaceButton::TopRight)) {
                const uint32_t sources = bounceSelection.load();
                if (!sources) return true;
                bounceConfirmTrack.store(-1);
                mixBounceTracks.store(sources, std::memory_order_relaxed);
                mixExportTrack.store(__builtin_ctz(sources), std::memory_order_relaxed);
                bounceReplaceOriginal.store(is_button(event.input, SurfaceButton::TopRight), std::memory_order_relaxed);
                mixExportCancel.store(false, std::memory_order_relaxed);
                mixExportRequested.store(true, std::memory_order_release);
            }
        }
        return true;
    }
    if (pendingArrangerPlacement) {
        if (is_button(event.input, SurfaceButton::Shift)) {
            shiftHeld.store(event.input.pressed);
            return true;
        }
        if (event.input.pressed && is_button(event.input, SurfaceButton::Stop)) {
            pendingArrangerPlacement.reset();
        } else if (!is_control(event.input, SurfaceControl::MainVolume)) {
            if (!event.input.pressed) return true;
            if (is_button(event.input, SurfaceButton::TopLeft)) {
                pendingArrangerPlacement.reset();
            } else if (is_button(event.input, SurfaceButton::TopRight)) {
                auto clip = std::move(*pendingArrangerPlacement);
                pendingArrangerPlacement.reset();
                finishArrangerPlacement(std::move(clip), true);
            } else if (is_button(event.input, SurfaceButton::TopMiddle)) {
                const auto track = emptyArrangerPlacementTrack(pendingArrangerPlacement->track);
                if (track >= 0) {
                    auto clip = std::move(*pendingArrangerPlacement);
                    pendingArrangerPlacement.reset();
                    clip.track = track;
                    finishArrangerPlacement(std::move(clip), false);
                }
            }
            return true;
        }
    }
    if (gridEditToolSurface(event) || gridHumanizeSurface(event) || classicSongSurface(event) ||
        pianoPadPickerSurface(event)) return true;
    if (manualOpen && manualSurface(event)) return true;
    // The copy gesture owns its destination pads before shifted pad shortcuts.
    // Consume both edges so selecting a destination never plays it.
    if (padCopyActive && event.pad >= 0 && event.pad < 16) {
        const unsigned kind = event.midi.status & 0xf0;
        if (kind == 0x90 && event.midi.value > 0) {
            const int destination = activeBank.load()*16 + event.pad;
            if (destination != padCopySource)
                padCopyDestinations[size_t(destination)] = true;
        }
        return true;
    }
    if (flattenController.surface(event) || sampleEditToolsSurface(event) || chopTuneSurface(event) || padMuteTargetsSurface(event) || rollingCapture.surface(event) || projectNamePadSurface(event) || motherDuckySurface(event) || timingMarkerSurface(event) || drumIconSurface(event)) return true;
    if (rollingCapture.recorderSurface(event) || generateController.surface(event)) return true;
    if (mixExportActive.load(std::memory_order_acquire) || mixExportRequested.load()) {
        if (is_control(event.input, SurfaceControl::MainVolume) && !event.syncing)
            master.store(main_volume_gain(event.input.value));
        if (event.input.pressed && is_button(event.input, SurfaceButton::Stop))
            mixExportCancel.store(true, std::memory_order_release);
        if (is_button(event.input, SurfaceButton::Shift)) shiftHeld.store(event.input.pressed);
        return true;
    }
    if (arrangerRecordWarning.load(std::memory_order_acquire)) {
        if (is_button(event.input, SurfaceButton::Shift)) {
            shiftHeld.store(event.input.pressed);
        } else if (event.input.kind == SurfaceInput::Kind::Button && event.input.pressed) {
            if (is_button(event.input, SurfaceButton::TopRight) ||
                is_button(event.input, SurfaceButton::SampleRecord)) {
                if (startArrangerVocalTake()) arrangerRecordWarning.store(false);
            } else if (is_button(event.input, SurfaceButton::TopMiddle) ||
                       is_button(event.input, SurfaceButton::Stop)) {
                arrangerRecordWarning.store(false);
            } else if (is_button(event.input, SurfaceButton::TopLeft) ||
                       is_button(event.input, SurfaceButton::WheelPush)) {
                arrangerRecordWarning.store(false);
                lyricsEditor.commit();
                lyricsReadMode = true;
                lyricsVocalReady = true;
                lyricsOpen = true;
                notice.store(0);
            }
        }
        return true;
    }
    if (page.load() == 4 && projectLoadConfirm.load()) {
        if (is_button(event.input, SurfaceButton::Shift)) {
            shiftHeld.store(event.input.pressed);
        } else if (event.input.pressed && is_button(event.input, SurfaceButton::TopMiddle)) {
            projectLoadConfirm.store(false);
            if (projectHasUnsavedChanges()) projectReplacementConfirm = ProjectReplacement::Open;
            else performProjectReplacement(ProjectReplacement::Open);
        } else if (event.input.pressed &&
                   (is_button(event.input, SurfaceButton::TopLeft) ||
                    is_button(event.input, SurfaceButton::TopRight))) {
            projectLoadConfirm.store(false);
        }
        return true;
    }
    if (settingsOpen && settingsSurface(event)) return true;
    if (page.load() == 7 && !settingsOpen && !instrumentPage.load() && !projectLoading.load() &&
        !projectOperationVisible.load() && shiftHeld.load() && event.input.pressed &&
        is_button(event.input, SurfaceButton::SampleSelect) && openClipEditor()) return true;
    if (!projectLoading.load() && !projectOperationVisible.load() && knobFxSurface(event)) return true;
    if (!projectLoading.load() && !projectOperationVisible.load() &&
        (lyricsSurface(event) || (!settingsOpen && settingsSurface(event)) ||
         instrumentSurface(event) || stemSurface(event))) return true;
    // Project operation results remain visible until explicitly acknowledged,
    // including after a successful load switches from Projects to Arranger.
    if (projectLoading.load(std::memory_order_acquire) && event.input.pressed) return true;
    if (expansionBrowserSurface(event) || sampleMatchController.surface(event) || browserSearchController.surface(event) || padLayersSurface(event)) return true;
    if (projectOperationVisible.load() && event.input.pressed &&
        is_button(event.input, SurfaceButton::TopLeft)) {
        projectOperationVisible.store(false);
        return true;
    }

    if (page.load() == 7 && shiftHeld.load() && event.input.pressed && !event.syncing &&
        is_button(event.input, SurfaceButton::TopMiddle) && !automationEditorOpen && !flexerOpen.load() &&
        !classicSongOpen.load() && !playlistTrackTypeEditing.load() && !instrumentPage.load() &&
        !noteRepeatActive() && !arrangerRecordWarning.load() && !pendingArrangerPlacement &&
        (arrangerMultiCopyOpen || (!playlistSelected.load() && !selectedInsertAutomationClip &&
                                  !flexerLaneSelected && !knobFxLaneSelected))) {
        if (!canDeleteArrangerTrack() || mixExportActive.load() || mixExportRequested.load()) return true;
        closeArrangerMultiCopy();
        const int start = playlistCursorBar.load();
        openSectionEditor(start, start + 1, start, SectionAction::RippleInsert);
        return true;
    }
    if (arrangerMultiCopySurface(event)) return true;
    if (page.load() == 7 && !flexerOpen.load() && !automationEditorOpen &&
        !playlistTrackTypeEditing.load() && !arrangerRecordWarning.load() &&
        !noteRepeatActive() && !projectOperationVisible.load() && shiftHeld.load() &&
        event.input.pressed && is_button(event.input, SurfaceButton::TopRight)) {
        exportOptionsOpen.store(true);
        return true;
    }
    return false;
}

bool OpenSamplApp::surfaceBrowserAndChopDialogs(const SurfaceEvent& event) {
    // Projects use one dispatcher for B2 and wheel push. The wheel can
    // browse and prompt, while only the explicit B2 confirmation can load.
    if (page.load() == 4 && event.input.pressed &&
        (is_button(event.input, SurfaceButton::TopMiddle) ||
         is_button(event.input, SurfaceButton::WheelPush)) &&
        !projectNaming.load() && !projectDeleteConfirm.load() &&
        !projectOverwriteConfirm.load() && !projectNewConfirm.load()) {
        if (projectOperationVisible.load()) return true;
        if (shiftHeld.load() && is_button(event.input, SurfaceButton::TopMiddle)) {
            confirmProjectReplacement(ProjectReplacement::New);
            return true;
        }
        const auto selected = projectSelectedFile();
        if (selected.isDirectory()) {
            if (!projectEnter()) {
                std::atomic_store(&projectOperationMessage,
                    std::make_shared<const juce::String>("OPEN FAILED: Cannot enter folder"));
                projectOperationVisible.store(true);
            }
        } else if (selected.existsAsFile() && selected.hasFileExtension("osampl;osproj") &&
                   !selected.isSymbolicLink() && browserWithin(selected, sdRoot())) {
            projectLoadTarget = selected;
            confirmProjectReplacement(ProjectReplacement::Open);
        } else {
            std::atomic_store(&projectOperationMessage,
                std::make_shared<const juce::String>("OPEN FAILED: Select a valid project file"));
            projectOperationVisible.store(true);
        }
        return true;
    }

    // Manual Chop clear confirmation owns B1/B3 until dismissed.
    if (manualChopClearConfirm.load()) {
        if (is_button(event.input, SurfaceButton::TopLeft) && event.input.pressed) {
            checkpointManualChop();
            restoreManualChopSnapshot({});
            rememberManualChops(true);
            manualChopClearConfirm.store(false);
        } else if (is_button(event.input, SurfaceButton::TopRight) && event.input.pressed) {
            manualChopClearConfirm.store(false);
        }
        return true;
    }
    if (page.load() == 1 && editTab.load() == 1 && shiftHeld.load() &&
        is_button(event.input, SurfaceButton::Erase)) {
        if (event.input.pressed && !recording.load()) toggleChopZeroSnap();
        return true;
    }
    if (page.load() == 1 && editTab.load() == 1 && shiftHeld.load() &&
        is_button(event.input, SurfaceButton::TopLeft)) {
        if (event.input.pressed) manualChopClearConfirm.store(true);
        return true;
    }
    return false;
}
