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

namespace {
constexpr int inputSlotCount = int(opensampl_input_fx::inputSlots);

int padLinkChoice(int pad, int target) {
    return target < 0 ? 0 : target + (target < pad ? 1 : 0);
}

int stepArrangerMixerChannel(int channel, int delta) {
    return routing::channelAt(std::clamp(routing::position(channel) + delta, 0, routing::lastMixerChannel));
}

int nextArrangerMixerChannel(int channel) {
    return routing::channelAt((routing::position(channel) + 1) % (routing::lastMixerChannel + 1));
}

void selectArrangerInsert(std::atomic<int>& type, std::atomic<bool>& bypass,
                          std::atomic<float>& mix, int next) {
    if (type.load() != next && next == int(opensampl_input_fx::Type::Eq6))
        mix.store(1.f);
    bypass.store(next == 0);
    type.store(next);
}

void initializeAdvancedInsert(int previous, int next, std::atomic<float>& amount,
                              std::atomic<float>& mix, std::atomic<float>* controls) {
    if (previous == next || !opensampl_fx::isAdvancedArrangerEffect(next)) return;
    const auto defaults = opensampl_fx::defaultAdvancedControls(next);
    for (size_t i = 0; i < defaults.size(); ++i) controls[i].store(defaults[i]);
    amount.store(next == opensampl_fx::arrangerTapeEffect ? opensampl_fx::tapeDefaultDrive :
                 opensampl_fx::isAdvancedDelay(next) ? .475f : .5f);
    const bool modulation = next >= opensampl_fx::arrangerFlangerEffect && next <= opensampl_fx::arrangerPhaserEffect;
    mix.store(opensampl_fx::isAdvancedDelay(next) ? .22f :
              (next == opensampl_fx::arrangerDoublerEffect || next == opensampl_fx::arrangerHarmonizerEffect || next == opensampl_fx::arrangerConvolutionEffect) ? .35f : modulation ? .5f : 1.f);
}
} // namespace

void OpenSamplApp::surfaceImpl(const SurfaceEvent& event) {
    std::lock_guard<std::recursive_mutex> automationGuard(insertAutomationMutex);
    if (recoveryPrompt.load()) {
        if (event.input.pressed && is_button(event.input, SurfaceButton::TopLeft))
            recoveryAction = RecoveryAction::Recover;
        else if (event.input.pressed && is_button(event.input, SurfaceButton::TopRight))
            recoveryAction = RecoveryAction::Discard;
        return;
    }
    if (arrangerAutomationCopySurface(event)) return;
    if (exportOptionsOpen.load()) {
        if (is_button(event.input, SurfaceButton::Shift)) shiftHeld.store(event.input.pressed);
        if (!event.input.pressed) return;
        const bool mix = is_button(event.input, SurfaceButton::TopLeft);
        const bool tracks = is_button(event.input, SurfaceButton::TopMiddle);
        if (mix || tracks) {
            alignedExport.store(tracks, std::memory_order_relaxed);
            mixExportCancel.store(false, std::memory_order_relaxed);
            mixExportRequested.store(true, std::memory_order_release);
            exportOptionsOpen.store(false);
        } else if (is_button(event.input, SurfaceButton::TopRight) || is_button(event.input, SurfaceButton::Stop)) {
            exportOptionsOpen.store(false);
        }
        return;
    }
    const bool trimStartKnob = is_control(event.input, SurfaceControl::K1);
    const bool trimKnob = trimStartKnob || is_control(event.input, SurfaceControl::K2);
    const int trimValue = int(event.input.value);
    const int previousTrimValue = trimKnob ?
        std::exchange(trimKnobPosition[trimStartKnob ? 0 : 1], trimValue) : -1;
    const int previousChopK3 = is_control(event.input, SurfaceControl::K3) ?
        std::exchange(chopK3Last, trimValue) : -1;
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
    if (deviceDialogSurface(event) || smartKitController.surface(event) || timeCorrectSurface(event)) return;
    if (projectSaveBusy() && !is_button(event.input, SurfaceButton::Shift) &&
        !is_button(event.input, SurfaceButton::Stop) && !is_control(event.input, SurfaceControl::MainVolume) &&
        (event.input.pressed || event.input.kind == SurfaceInput::Kind::Control ||
         ((event.midi.status & 0xf0) == 0x90 && event.midi.value))) return;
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
        return;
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
        if (!is_control(event.input, SurfaceControl::MainVolume) && !is_button(event.input, SurfaceButton::Stop)) return;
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
        if (!event.input.pressed || !is_button(event.input, SurfaceButton::Stop)) return;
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
        return;
    }
    if (!event.syncing && shiftHeld.load() && event.input.pressed &&
        is_button(event.input, SurfaceButton::Sample)) {
        openInputSourcePicker();
        return;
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
                if (!sources) return;
                bounceConfirmTrack.store(-1);
                mixBounceTracks.store(sources, std::memory_order_relaxed);
                mixExportTrack.store(__builtin_ctz(sources), std::memory_order_relaxed);
                bounceReplaceOriginal.store(is_button(event.input, SurfaceButton::TopRight), std::memory_order_relaxed);
                mixExportCancel.store(false, std::memory_order_relaxed);
                mixExportRequested.store(true, std::memory_order_release);
            }
        }
        return;
    }
    if (pendingArrangerPlacement) {
        if (is_button(event.input, SurfaceButton::Shift)) {
            shiftHeld.store(event.input.pressed);
            return;
        }
        if (event.input.pressed && is_button(event.input, SurfaceButton::Stop)) {
            pendingArrangerPlacement.reset();
        } else if (!is_control(event.input, SurfaceControl::MainVolume)) {
            if (!event.input.pressed) return;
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
            return;
        }
    }
    if (gridEditToolSurface(event) || gridHumanizeSurface(event) || classicSongSurface(event) ||
        pianoPadPickerSurface(event)) return;
    if (manualOpen && manualSurface(event)) return;
    // The copy gesture owns its destination pads before shifted pad shortcuts.
    // Consume both edges so selecting a destination never plays it.
    if (padCopyActive && event.pad >= 0 && event.pad < 16) {
        const unsigned kind = event.midi.status & 0xf0;
        if (kind == 0x90 && event.midi.value > 0) {
            const int destination = activeBank.load()*16 + event.pad;
            if (destination != padCopySource)
                padCopyDestinations[size_t(destination)] = true;
        }
        return;
    }
    if (flattenController.surface(event) || sampleEditToolsSurface(event) || chopTuneSurface(event) || padMuteTargetsSurface(event) || rollingCapture.surface(event) || projectNamePadSurface(event) || motherDuckySurface(event) || timingMarkerSurface(event) || drumIconSurface(event)) return;
    if (rollingCapture.recorderSurface(event) || generateController.surface(event)) return;
    if (mixExportActive.load(std::memory_order_acquire) || mixExportRequested.load()) {
        if (is_control(event.input, SurfaceControl::MainVolume) && !event.syncing)
            master.store(main_volume_gain(event.input.value));
        if (event.input.pressed && is_button(event.input, SurfaceButton::Stop))
            mixExportCancel.store(true, std::memory_order_release);
        if (is_button(event.input, SurfaceButton::Shift)) shiftHeld.store(event.input.pressed);
        return;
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
        return;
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
        return;
    }
    if (settingsOpen && settingsSurface(event)) return;
    if (page.load() == 7 && !settingsOpen && !instrumentPage.load() && !projectLoading.load() &&
        !projectOperationVisible.load() && shiftHeld.load() && event.input.pressed &&
        is_button(event.input, SurfaceButton::SampleSelect) && openClipEditor()) return;
    if (!projectLoading.load() && !projectOperationVisible.load() && knobFxSurface(event)) return;
    if (!projectLoading.load() && !projectOperationVisible.load() &&
        (lyricsSurface(event) || (!settingsOpen && settingsSurface(event)) ||
         instrumentSurface(event) || stemSurface(event))) return;
    // Project operation results remain visible until explicitly acknowledged,
    // including after a successful load switches from Projects to Arranger.
    if (projectLoading.load(std::memory_order_acquire) && event.input.pressed) return;
    if (expansionBrowserSurface(event) || sampleMatchController.surface(event) || browserSearchController.surface(event) || padLayersSurface(event)) return;
    if (projectOperationVisible.load() && event.input.pressed &&
        is_button(event.input, SurfaceButton::TopLeft)) {
        projectOperationVisible.store(false);
        return;
    }

    if (page.load() == 7 && shiftHeld.load() && event.input.pressed && !event.syncing &&
        is_button(event.input, SurfaceButton::TopMiddle) && !automationEditorOpen && !flexerOpen.load() &&
        !classicSongOpen.load() && !playlistTrackTypeEditing.load() && !instrumentPage.load() &&
        !noteRepeatActive() && !arrangerRecordWarning.load() && !pendingArrangerPlacement &&
        (arrangerMultiCopyOpen || (!playlistSelected.load() && !selectedInsertAutomationClip &&
                                  !flexerLaneSelected && !knobFxLaneSelected))) {
        if (!canDeleteArrangerTrack() || mixExportActive.load() || mixExportRequested.load()) return;
        closeArrangerMultiCopy();
        const int start = playlistCursorBar.load();
        openSectionEditor(start, start + 1, start, SectionAction::RippleInsert);
        return;
    }
    if (arrangerMultiCopySurface(event)) return;
    if (page.load() == 7 && !flexerOpen.load() && !automationEditorOpen &&
        !playlistTrackTypeEditing.load() && !arrangerRecordWarning.load() &&
        !noteRepeatActive() && !projectOperationVisible.load() && shiftHeld.load() &&
        event.input.pressed && is_button(event.input, SurfaceButton::TopRight)) {
        exportOptionsOpen.store(true);
        return;
    }

    // STOP must silence FLEXER immediately, even when its page intercepts
    // transport input. The ordinary transport dispatcher below still performs
    // its existing reset/voice-stop work.
    if (event.input.kind == SurfaceInput::Kind::Button && event.input.pressed &&
        is_button(event.input, SurfaceButton::Stop)) {
        if (typedArrangementEnabled.load(std::memory_order_acquire))
            arrangementBridge.submit({opensampl_arrangement::TransportCommandType::Stop});
        silenceMixFxRequested.store(true, std::memory_order_release);
        flexerPad.store(-1, std::memory_order_release);
        flexerQueuedPad.store(-1, std::memory_order_release);
        flexerQueuedTick.store(-1, std::memory_order_release);
        flexerLastPlaybackTick = -1;
        flexerActiveLivePad = -1;
        flexerVisualPhase.store(0, std::memory_order_release);
    }
    // Mini-timeline clip controls have priority while FLEXER is open.
    // Never let +/- nudge clips or SHIFT+B1 exit the performance screen.
    if (flexerOpen.load(std::memory_order_acquire) &&
        event.input.kind == SurfaceInput::Kind::Button && event.input.pressed) {
        if (flexerClipDeleteConfirm &&
            !is_button(event.input, SurfaceButton::Shift) &&
            !is_button(event.input, SurfaceButton::Stop) &&
            !is_button(event.input, SurfaceButton::Play)) {
            if (is_button(event.input, SurfaceButton::TopLeft) && !shiftHeld.load()) {
                if (flexerSelectedTake >= 0 && flexerSelectedTake < int(flexerTakes.size())) {
                    const auto selected = flexerTakes[size_t(flexerSelectedTake)];
                    flexerTakes.erase(flexerTakes.begin() + flexerSelectedTake);
                    // Keep automation events shared by overlapping clips.
                    flexerEvents.erase(std::remove_if(flexerEvents.begin(), flexerEvents.end(),
                        [this, selected](const FlexerEvent& e) {
                            if (e.tick < selected.start || e.tick >= selected.end) return false;
                            return std::none_of(flexerTakes.begin(), flexerTakes.end(),
                                [&e](const FlexerTake& take) {
                                    return e.tick >= take.start && e.tick < take.end;
                                });
                        }), flexerEvents.end());
                    flexerSelectedTake = flexerTakes.empty() ? -1 :
                        std::min(flexerSelectedTake, int(flexerTakes.size()) - 1);
                    if (flexerSelectedTake >= 0)
                        playlistCursorBar.store(std::clamp(
                            int(flexerTakes[size_t(flexerSelectedTake)].start / projectBarTicks()), 0, 255));
                    flexerLastPlaybackTick = -1;
                    if (flexerActiveLivePad < 0)
                        flexerPad.store(-1, std::memory_order_release);
                }
            }
            if (is_button(event.input, SurfaceButton::TopLeft) ||
                is_button(event.input, SurfaceButton::TopMiddle) ||
                is_button(event.input, SurfaceButton::TopRight))
                flexerClipDeleteConfirm = false;
            return;
        }
        if (!shiftHeld.load() && !flexerPatternEditor && flexerCopySource == -1 &&
            (is_button(event.input, SurfaceButton::Minus) ||
             is_button(event.input, SurfaceButton::Plus))) {
            if (flexerTakes.empty()) flexerSelectedTake = -1;
            else {
                const int last = int(flexerTakes.size()) - 1;
                const int direction = is_button(event.input, SurfaceButton::Plus) ? 1 : -1;
                flexerSelectedTake = std::clamp(
                    flexerSelectedTake < 0 ? (direction > 0 ? 0 : last) : flexerSelectedTake + direction,
                    0, last);
                playlistCursorBar.store(std::clamp(
                    int(flexerTakes[size_t(flexerSelectedTake)].start / projectBarTicks()), 0, 255));
            }
            return;
        }
        if (shiftHeld.load() && is_button(event.input, SurfaceButton::TopLeft) &&
            !flexerPatternEditor && flexerCopySource == -1) {
            if (!flexerPerformanceRecording && flexerSelectedTake >= 0 &&
                flexerSelectedTake < int(flexerTakes.size()))
                flexerClipDeleteConfirm = true;
            return;
        }
    }
    // Select the dedicated master lane with SHIFT+wheel down past the last track.
    // SHIFT+wheel up returns to the final ordinary track. The normal bar cursor
    // continues to position the selection horizontally on either lane.
    // FLEXER deletion is isolated from ordinary Arranger clips and insert automation.
    // Position the Arranger cursor over a purple take, then ERASE to remove it.
    // SHIFT+ERASE requests confirmation before clearing the entire performance lane.
    if (flexerDeleteAllConfirm && event.input.kind == SurfaceInput::Kind::Button && event.input.pressed) {
        if (is_button(event.input, SurfaceButton::TopLeft)) {
            flexerEvents.clear();
            flexerTakes.clear();
            flexerSelectedTake = -1;
            flexerLastPlaybackTick = -1;
            flexerPad.store(-1, std::memory_order_release);
            flexerQueuedPad.store(-1, std::memory_order_release);
            flexerDeleteAllConfirm = false;
        } else if (is_button(event.input, SurfaceButton::TopMiddle) ||
                   is_button(event.input, SurfaceButton::TopRight) ||
                   is_button(event.input, SurfaceButton::Erase)) {
            flexerDeleteAllConfirm = false;
        }
        return;
    }
    if (page.load() == 7 && !flexerOpen.load() && !flexerPerformanceRecording &&
        event.input.kind == SurfaceInput::Kind::Button && event.input.pressed &&
        is_button(event.input, SurfaceButton::Erase)) {
        if (shiftHeld.load()) {
            if (flexerLaneSelected) {
                if (!flexerTakes.empty() || !flexerEvents.empty()) flexerDeleteAllConfirm = true;
            } else if (!knobFxLaneSelected && playlistTrack.load() < arrangerTrackCount &&
                       !playlistTrackTypeEditing.load() && !automationEditorOpen) {
                arrangerTrackDeleteTarget = playlistTrack.load();
            }
        } else if (flexerLaneSelected) {
            if (flexerSelectedTake >= 0 && flexerSelectedTake < int(flexerTakes.size())) {
                const auto selected = flexerTakes[size_t(flexerSelectedTake)];
                flexerTakes.erase(flexerTakes.begin() + flexerSelectedTake);
                // Preserve events that also belong to a remaining overlapping take.
                flexerEvents.erase(std::remove_if(flexerEvents.begin(), flexerEvents.end(),
                    [this, selected](const FlexerEvent& e) {
                        if (e.tick < selected.start || e.tick >= selected.end) return false;
                        return std::none_of(flexerTakes.begin(), flexerTakes.end(),
                            [&e](const FlexerTake& t) { return e.tick >= t.start && e.tick < t.end; });
                    }), flexerEvents.end());
                flexerSelectedTake = flexerTakes.empty() ? -1 :
                    std::min(flexerSelectedTake, int(flexerTakes.size()) - 1);
                if (flexerSelectedTake >= 0)
                    playlistCursorBar.store(std::clamp(int(flexerTakes[size_t(flexerSelectedTake)].start / projectBarTicks()), 0, 255));
                flexerLastPlaybackTick = -1;
                flexerPad.store(-1, std::memory_order_release);
                flexerQueuedPad.store(-1, std::memory_order_release);
            }
        } else {
            // On an ordinary track, leave ERASE to the existing Arranger handler.
            // Do not intercept or delete a FLEXER take accidentally.
        }
        if (flexerLaneSelected || shiftHeld.load()) return;
    }
    // SEQ RECORD inside Flexer arms a dedicated performance lane, without
    // creating a MIDI clip or arming insert-parameter automation.
    if (flexerOpen.load() && event.input.kind == SurfaceInput::Kind::Button &&
        event.input.pressed && is_button(event.input, SurfaceButton::SeqRecord)) {
        const bool start = !flexerPerformanceRecording;
        flexerPerformanceRecording = start;
        recording.store(start, std::memory_order_release);
        insertAutomationArmed = false;
        if (start) {
            // Arm the session; each pad hold creates its own separate Arranger take.
            const int64_t tick = midiAbsoluteTick.load(std::memory_order_acquire);
            flexerRecordingStartTick = tick;
            flexerRecordingStartEvent = flexerEvents.size();
            flexerActiveRecordingPad = -1;
            flexerLastRecordTick = tick;
            flexerPerformanceTakeStarted = true;
            flexerLastPlaybackTick = -1;
            if (!playing.load(std::memory_order_acquire))
                playing.store(true, std::memory_order_release);
        } else {
            const int64_t tick = midiAbsoluteTick.load(std::memory_order_acquire);
            if (flexerActiveRecordingPad >= 0 && !flexerTakes.empty())
                flexerTakes.back().end = std::max(flexerTakes.back().start + 1, tick);
            flexerActiveRecordingPad = -1;
            flexerRecordingStartTick = -1;
            flexerLastRecordTick = -1;
            flexerPad.store(-1, std::memory_order_release);
            flexerQueuedPad.store(-1, std::memory_order_release);
        }
        return;
    }
    // Flexer owns the physical fader while its performance page is open.
    // This is an absolute master wet/dry amount (0 = dry, 127 = full Flexer).
    if (flexerOpen.load() && !event.syncing &&
        is_control(event.input, SurfaceControl::Fader)) {
        const float amount = float(std::clamp(int(event.input.value), 0, 127)) / 127.f;
        flexerWet.store(amount, std::memory_order_release);
        if (flexerPerformanceRecording && playing.load(std::memory_order_acquire)) {
            const int64_t tick = midiAbsoluteTick.load(std::memory_order_acquire);
            if (flexerEvents.size() < 65536) {
                flexerEvents.push_back({tick, -2, amount});
                flexerPerformanceTakeStarted = true;
            }
        }
        return;
    }
    // SHIFT+B2 opens the per-pad gesture editor. All edits update the DSP
    // atomics directly; no allocations or locks are introduced in render().
    if (flexerOpen.load() && event.input.kind == SurfaceInput::Kind::Button &&
        event.input.pressed && shiftHeld.load() &&
        is_button(event.input, SurfaceButton::TopMiddle)) {
        flexerPatternEditor = !flexerPatternEditor;
        return;
    }
    if (flexerOpen.load() && flexerPatternEditor) {
        const int slotIndex = flexerBank * 16 + flexerLastTouchedPad;
        auto& slot = flexerPatterns.slot(size_t(slotIndex));
        if (event.input.kind == SurfaceInput::Kind::Button && event.input.pressed &&
            is_button(event.input, SurfaceButton::TopLeft)) {
            flexerEditLane = 1 - flexerEditLane;
            return;
        }
        if (event.input.kind == SurfaceInput::Kind::Button && event.input.pressed &&
            is_button(event.input, SurfaceButton::TopMiddle)) {
            // Empty user slots become editable upon first interaction.
            if (!slot.populated.load()) {
                for (auto& v : slot.platter) v.store(0.f);
                slot.fader.store(0xffff);
                slot.populated.store(true, std::memory_order_release);
            }
            return;
        }
        if (event.input.kind == SurfaceInput::Kind::Button && event.input.pressed &&
            is_button(event.input, SurfaceButton::TopRight)) {
            // B3 clears selected fader step; platter point resets to stop.
            if (flexerEditLane == 1)
                slot.fader.fetch_and(~(1u << unsigned(flexerEditStep)));
            else slot.platter[size_t(flexerEditStep)].store(0.f);
            return;
        }
        if (is_control(event.input, SurfaceControl::Wheel) && !event.syncing) {
            flexerEditStep = (flexerEditStep + event.input.delta % 16 + 16) % 16;
            return;
        }
        if (is_control(event.input, SurfaceControl::K1) && !event.syncing) {
            flexerEditStep = std::clamp(int(event.input.value) * 16 / 128, 0, 15);
            return;
        }
        if (is_control(event.input, SurfaceControl::K2) && !event.syncing) {
            if (!slot.populated.load()) {
                for (auto& v : slot.platter) v.store(0.f);
                slot.fader.store(0xffff);
                slot.populated.store(true, std::memory_order_release);
            }
            if (flexerEditLane == 0)
                slot.platter[size_t(flexerEditStep)].store((float(event.input.value) / 127.f * 2.f - 1.f) * 2.2f);
            else if (event.input.value >= 64)
                slot.fader.fetch_or(1u << unsigned(flexerEditStep));
            else
                slot.fader.fetch_and(~(1u << unsigned(flexerEditStep)));
            return;
        }
        // Pads still audition the edited pattern using the normal performance path.
    }
    // Unassigned Flexer controls must not edit clips behind the overlay.
    if (flexerOpen.load() &&
        (is_control(event.input, SurfaceControl::K1) ||
         is_control(event.input, SurfaceControl::K2) ||
         is_control(event.input, SurfaceControl::K3) ||
         is_control(event.input, SurfaceControl::Wheel))) return;
    if (flexerOpen.load() && flexerCopySource == -1 &&
        event.input.kind == SurfaceInput::Kind::Button && event.input.pressed &&
        is_button(event.input, SurfaceButton::TopMiddle)) {
        flexerBypassed.store(!flexerBypassed.load(), std::memory_order_release);
        return;
    }
    // B3 switches MASTER / SAMPLE. SAMPLE uses the WAV already loaded on the
    // currently selected drum pad, so file decoding stays off the audio thread.
    // The copy confirmation dialog below owns B3 when it is active.
    if (flexerOpen.load() && flexerCopySource == -1 &&
        event.input.kind == SurfaceInput::Kind::Button && event.input.pressed &&
        is_button(event.input, SurfaceButton::TopRight)) {
        if (flexerSampleMode.load(std::memory_order_acquire)) {
            flexerSampleMode.store(false, std::memory_order_release);
        } else {
            const int source = std::clamp(selectedPad.load(std::memory_order_acquire), 0, 127);
            auto sample = std::atomic_load(&slots[size_t(source)].sample);
            if (sample && sample->frames() >= 4) {
                std::atomic_store(&flexerScratchSample, sample);
                flexerScratchSourcePad = source;
                flexerSampleMode.store(true, std::memory_order_release);
            }
        }
        return;
    }
    // FLEXER pattern copy: touch source pad, SHIFT+ERASE, choose bank/pad,
    // confirm B1 or cancel B3. This consumes pad hits during the dialog.
    if (flexerOpen.load() && flexerCopySource != -1) {
        if (event.input.kind == SurfaceInput::Kind::Button && event.input.pressed) {
            if (is_button(event.input, SurfaceButton::PadBank)) {
                if (flexerCopySource == -2)
                    flexerBank = (flexerBank + 1) % 8;
                return;
            }
            if (is_button(event.input, SurfaceButton::TopRight) ||
                is_button(event.input, SurfaceButton::Erase)) {
                flexerCopySource = -1;
                flexerCopyDestination = -1;
                return;
            }
            if (flexerCopySource >= 0 && is_button(event.input, SurfaceButton::TopLeft)) {
                flexerPatterns.copy(flexerCopySource, flexerCopyDestination);
                flexerBank = flexerCopyDestination / 16;
                flexerLastTouchedPad = flexerCopyDestination % 16;
                flexerCopySource = -1;
                flexerCopyDestination = -1;
                return;
            }
        }
        if (event.pad >= 0 && event.pad < 16) {
            if (flexerCopySource == -2 && (event.midi.status & 0xf0) == 0x90 && event.midi.value > 0) {
                flexerCopyDestination = flexerBank * 16 + event.pad;
                flexerCopySource = flexerCopyPendingSource;
            }
            return;
        }
        if (event.input.kind == SurfaceInput::Kind::Button && !is_button(event.input, SurfaceButton::Shift)) return;
    }
    if (flexerOpen.load() && event.input.kind == SurfaceInput::Kind::Button &&
        event.input.pressed && is_button(event.input, SurfaceButton::PadBank)) {
        flexerBank = (flexerBank + 1) % 8;
        return;
    }
    if (flexerOpen.load() && event.input.kind == SurfaceInput::Kind::Button &&
        event.input.pressed && is_button(event.input, SurfaceButton::Erase) && shiftHeld.load()) {
        flexerCopyPendingSource = flexerBank * 16 + flexerLastTouchedPad;
        flexerCopySource = -2;
        flexerCopyDestination = -1;
        return;
    }
    if (flexerOpen.load() && event.pad >= 0 && event.pad < 16) {
        const int kind = event.midi.status & 0xf0;
        if (kind == 0x90 && event.midi.value > 0) {
            flexerLastTouchedPad = event.pad;
            flexerActiveLivePad = flexerBank * 16 + event.pad;
            if (flexerPerformanceRecording && flexerActiveRecordingPad != event.pad) {
                const int64_t tick = midiAbsoluteTick.load(std::memory_order_acquire);
                if (flexerActiveRecordingPad >= 0 && !flexerTakes.empty())
                    flexerTakes.back().end = std::max(flexerTakes.back().start + 1, tick);
                flexerTakes.push_back({tick, tick + 1});
                flexerSelectedTake = int(flexerTakes.size()) - 1;
                flexerActiveRecordingPad = event.pad;
            }
            if (flexerQuantize.load(std::memory_order_relaxed) && playing.load(std::memory_order_relaxed)) {
                const int64_t now = midiAbsoluteTick.load(std::memory_order_acquire);
                // OpenSampl uses 1024 transport ticks per quarter note.
                const int64_t nextBeat = (now / 1024 + 1) * 1024;
                flexerQueuedPad.store(flexerBank * 16 + event.pad, std::memory_order_release);
                flexerQueuedTick.store(nextBeat, std::memory_order_release);
                if (flexerPerformanceRecording && flexerEvents.size() < 65536) {
                    flexerEvents.push_back({nextBeat, flexerBank * 16 + event.pad, flexerWet.load(std::memory_order_acquire)});
                    flexerPerformanceTakeStarted = true;
                }
            } else {
                flexerQueuedPad.store(-1, std::memory_order_release);
                flexerPad.store(flexerBank * 16 + event.pad, std::memory_order_release);
                if (flexerPerformanceRecording && flexerEvents.size() < 65536) {
                    flexerEvents.push_back({midiAbsoluteTick.load(std::memory_order_acquire), flexerBank * 16 + event.pad, flexerWet.load(std::memory_order_acquire)});
                    flexerPerformanceTakeStarted = true;
                }
            }
        } else if (kind == 0x80 || (kind == 0x90 && event.midi.value == 0)) {
            if (flexerActiveLivePad >= 0 && flexerActiveLivePad % 16 == event.pad) {
                const int releasedPad = flexerActiveLivePad;
                flexerActiveLivePad = -1;
                flexerLastPlaybackTick = -1;
                if (flexerQueuedPad.load(std::memory_order_acquire) == releasedPad) {
                    const int64_t queuedAt = flexerQueuedTick.load(std::memory_order_acquire);
                    flexerQueuedPad.store(-1, std::memory_order_release);
                    flexerQueuedTick.store(-1, std::memory_order_release);
                    // A short tap released before the quantized beat never plays.
                    if (flexerPerformanceRecording)
                        flexerEvents.erase(std::remove_if(flexerEvents.begin(), flexerEvents.end(),
                            [releasedPad, queuedAt](const FlexerEvent& e) {
                                return e.pad == releasedPad && e.tick == queuedAt;
                            }), flexerEvents.end());
                }
                if (flexerPad.load(std::memory_order_acquire) == releasedPad)
                    flexerPad.store(-1, std::memory_order_release);
            }
            if (flexerPerformanceRecording && flexerActiveRecordingPad == event.pad) {
                const int64_t tick = midiAbsoluteTick.load(std::memory_order_acquire);
                if (!flexerTakes.empty())
                    flexerTakes.back().end = std::max(flexerTakes.back().start + 1, tick);
                flexerActiveRecordingPad = -1;
            }
            if (flexerPerformanceRecording && flexerEvents.size() < 65536) {
                flexerEvents.push_back({midiAbsoluteTick.load(std::memory_order_acquire), -1, -1.f});
                flexerPerformanceTakeStarted = true;
            }
        }
        return;
    }
    if (flexerOpen.load() && event.input.kind == SurfaceInput::Kind::Button && event.input.pressed &&
        is_button(event.input, SurfaceButton::WheelPush)) {
        flexerQuantize.store(!flexerQuantize.load(std::memory_order_relaxed), std::memory_order_release);
        return;
    }
    if (flexerOpen.load() && event.input.kind == SurfaceInput::Kind::Button && event.input.pressed &&
        is_button(event.input, SurfaceButton::TopLeft)) {
        flexerOpen.store(false);
        flexerActiveLivePad = -1;
        flexerQueuedPad.store(-1, std::memory_order_release);
        flexerQueuedTick.store(-1, std::memory_order_release);
        flexerLastPlaybackTick = -1;
        flexerPad.store(-1);
        if (flexerPerformanceRecording) {
            flexerPerformanceRecording = false;
            recording.store(false, std::memory_order_release);
            if (flexerActiveRecordingPad >= 0 && !flexerTakes.empty())
                flexerTakes.back().end = std::max<int64_t>(flexerTakes.back().start + 1,
                    midiAbsoluteTick.load(std::memory_order_acquire));
            flexerActiveRecordingPad = -1;
            flexerRecordingStartTick = -1;
        }
        return;
    }
    // Projects use one dispatcher for B2 and wheel push. The wheel can
    // browse and prompt, while only the explicit B2 confirmation can load.
    if (page.load() == 4 && event.input.pressed &&
        (is_button(event.input, SurfaceButton::TopMiddle) ||
         is_button(event.input, SurfaceButton::WheelPush)) &&
        !projectNaming.load() && !projectDeleteConfirm.load() &&
        !projectOverwriteConfirm.load() && !projectNewConfirm.load()) {
        if (projectOperationVisible.load()) return;
        if (shiftHeld.load() && is_button(event.input, SurfaceButton::TopMiddle)) {
            confirmProjectReplacement(ProjectReplacement::New);
            return;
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
        return;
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
        return;
    }
    if (page.load() == 1 && editTab.load() == 1 && shiftHeld.load() &&
        is_button(event.input, SurfaceButton::Erase)) {
        if (event.input.pressed && !recording.load()) toggleChopZeroSnap();
        return;
    }
    if (page.load() == 1 && editTab.load() == 1 && shiftHeld.load() &&
        is_button(event.input, SurfaceButton::TopLeft)) {
        if (event.input.pressed) manualChopClearConfirm.store(true);
        return;
    }
    if (page.load() == 3 && !sequenceSelector.load() && clearPadConfirm.load() < 0 &&
        !mixerPresetsController.naming() && !mixerPresetsController.confirming()) {
        const bool main = !shiftHeld.load() && event.input.pressed &&
            is_button(event.input, SurfaceButton::Sample);
        const bool arranger = shiftHeld.load() && event.pad == 11 &&
            (event.midi.status & 0xf0) == 0x90 && event.midi.value != 0;
        if (main || arranger) {
            if (arranger) shiftedPadConsumed[11].store(true);
            arrangerInsertMoving = false;
            arrangerInsertMessage.clear();
            arrangerRoutingOpen = false;
            mixerPresetsController.close();
            arrangerInputInsertsOpen.store(false);
            arrangerFxDetailOpen.store(false);
            arrangerMixerOpen.store(false);
            mixerInserts.store(false);
            insertDetail.store(false);
            page.store(main ? 0 : 7);
            return;
        }
    }
    if (instrumentMixerSurface(event) || mixerPresetsController.surface(event)) return;
    if (arrangerRoutingSurface(event)) return;
    if (arrangerInsertClipboardSurface(event)) return;
    if (isInsertReorderGesture(event)) {
        moveMixerInsert(is_button(event.input, SurfaceButton::Minus) ? -1 : 1);
        return;
    }
    if (page.load() == 3 && !event.syncing && !arrangerRecordWarning.load() &&
        !sequenceSelector.load() && clearPadConfirm.load() < 0) {
        using ExternalFx = opensampl_knob_fx::ExternalFx;
        if (arrangerMixerOpen.load() && mixerInsertEditorOpen() && arrangerFxDetailOpen.load()) {
            const int selected = mixerInsertEditorChannel();
            if ((selected >= 0 && selected < arrangerTrackCount) || selected == 33) {
                const auto channel = mixerInsertEditorIndex(selected);
                const auto slot = size_t(std::clamp(arrangerChannelFxSlot.load(), 0, inputSlotCount - 1));
                const int type = arrangerChannelFxType[channel][slot].load();
                if (opensampl_knob_fx::externalInsertType(type)) {
                    const auto rack = selected == 33 ? ExternalFx::rackCount : channel;
                    const bool shift = shiftHeld.load();
                    if (externalKnobFx.handlePerformance(type, rack, slot, event, shift) ||
                        externalKnobFx.handleEditorControl(type, rack, slot, event.input, shift)) return;
                }
            }
        } else if (!arrangerMixerOpen.load() && !instrumentInsertsVisible() &&
                   mixerInserts.load() && insertDetail.load()) {
            const auto pad = size_t(std::clamp(selectedPad.load(), 0, 127));
            const auto slot = size_t(std::clamp(insertSlot.load(), 0, padInsertSlots - 1));
            const int type = insertType[pad][slot].load();
            if (opensampl_knob_fx::externalInsertType(type)) {
                const auto rack = ExternalFx::firstPad + pad;
                const bool shift = shiftHeld.load();
                if (externalKnobFx.handlePerformance(type, rack, slot, event, shift) ||
                    externalKnobFx.handleEditorControl(type, rack, slot, event.input, shift)) return;
            }
        }
    }
    // Arranger mixer navigation must run before global page/mixer dispatch.
    // Otherwise absolute-control handling and other modal shortcuts swallow it.
    if (page.load() == 3 && (arrangerMixerOpen.load() || instrumentInsertsVisible()) &&
        !arrangerRecordWarning.load() && !sequenceSelector.load() &&
        clearPadConfirm.load() < 0) {
        const bool insertList = mixerInsertEditorOpen() && !arrangerFxDetailOpen.load();
        if (mixerInsertEditorOpen() && arrangerFxDetailOpen.load() && shiftHeld.load() &&
            is_button(event.input, SurfaceButton::TapTempo)) {
            const int channel = mixerInsertEditorChannel();
            const bool input = channel == 32;
            const int slot = std::clamp((input ? arrangerInputFxSlot : arrangerChannelFxSlot).load(),
                0, inputSlotCount - 1);
            const int type = (input ? arrangerInputFxType[slot] :
                arrangerChannelFxType[mixerInsertEditorIndex(channel)][slot]).load();
            if (type == opensampl_fx::arrangerPitchEffect) {
                if (event.input.pressed) startPitchKeyAnalysis(channel, slot);
                return;
            }
        }
        if (!insertList) arrangerInsertMoving = false;
        if (insertList && is_button(event.input, SurfaceButton::TopMiddle) && !shiftHeld.load()) {
            if (event.input.pressed) {
                arrangerInsertMoving = !arrangerInsertMoving && !playing.load() && !editTakeActive();
                arrangerInsertMessage = arrangerInsertMoving ? "TURN ENCODER TO MOVE" : "";
            }
            return;
        }
        if (insertList && arrangerInsertMoving) {
            if (event.input.pressed && (is_button(event.input, SurfaceButton::TopLeft) ||
                                        is_button(event.input, SurfaceButton::WheelPush))) {
                arrangerInsertMoving = false;
                arrangerInsertMessage.clear();
                return;
            }
            if (!event.syncing && is_control(event.input, SurfaceControl::Wheel)) {
                moveMixerInsert(event.input.delta < 0 ? -1 : 1);
                return;
            }
        }
        // Transport must work from the arranger mixer and its insert pages.
        // This modal handler otherwise consumes navigation before the global
        // transport dispatcher can see it.
        if (arrangerMixerOpen.load() && is_button(event.input, SurfaceButton::Play)) {
            if (event.input.pressed) {
                playing.store(false);
                currentStep.store(0);
                songPosition.store(0);
                // SHIFT+PLAY on the Arranger starts at the current cursor column.
                // When already playing, preserve the exact transport playhead.
                const int64_t startTick = shiftHeld.load()
                    ? (playing.load() ? midiAbsoluteTick.load() : int64_t(playlistCursorBar.load()) * projectBarTicks())
                    : 0;
                midiAbsoluteTick.store(startTick);
                midiTick.store(int(startTick % projectBarTicks()));
                currentStep.store(int((startTick / 256) % 16));
                playing.store(true);
            }
            return;
        }
        if (arrangerMixerOpen.load() && is_button(event.input, SurfaceButton::Stop)) {
            if (event.input.pressed) {
                if (arrangerCapture.load()) requestCaptureStop();
                extendMixerAutomationTake(midiAbsoluteTick.load());
                playing.store(false);
                recording.store(false);
                insertAutomationArmed = false;
                mixerAutomationTake = false;
                { std::lock_guard<std::mutex> lock(editMutex); midiEditor.endRecordingTake(); }
                currentStep.store(0);
                songPosition.store(0);
                midiAbsoluteTick.store(0);
                midiTick.store(0);
                stopGeneration.fetch_add(1, std::memory_order_release);
            }
            return;
        }
        if (arrangerMixerOpen.load() && is_button(event.input, SurfaceButton::SeqRecord)) {
            if (event.input.pressed) {
                const bool starting = !recording.load();
                // The Arranger Mixer records mixer and insert gestures only.
                if (!starting) extendMixerAutomationTake(midiAbsoluteTick.load());
                mixerAutomationTake = starting;
                recording.store(starting);
                // Arm insert automation for the whole arranger recording take.
                // The performer may navigate into an FX editor after pressing REC.
                insertAutomationArmed = starting;
                if (starting) { selectedInsertAutomationClip = 0; automationTakeFirstClipId = nextInsertAutomationClipId; }
                // Recording from the mixer must drive the same transport as REC
                // on the main Arranger; otherwise no automation ticks advance.
                if (starting && !playing.load()) {
                    const int64_t startTick = int64_t(playlistCursorBar.load()) * projectBarTicks() + playlistFineOffset.load();
                    midiAbsoluteTick.store(startTick);
                    midiTick.store(int(startTick % projectBarTicks()));
                    playing.store(true);
                }
            }
            return;
        }
        if (is_control(event.input, SurfaceControl::Wheel)) {
            if (!event.syncing && event.input.delta != 0) {
                const int ch = mixerInsertEditorChannel();
                if (mixerInsertEditorOpen()) {
                    const size_t channel = mixerInsertEditorIndex(ch);
                    auto& slotState = ch == 32 ? arrangerInputFxSlot : arrangerChannelFxSlot;
                    const int countSlots = inputSlotCount;
                    const size_t slot = size_t(std::clamp(slotState.load(), 0, countSlots - 1));
                    if (arrangerFxDetailOpen.load()) {
                        const int type = ch == 32 ? arrangerInputFxType[slot].load() : arrangerChannelFxType[channel][slot].load();
                        const int count = opensampl_fx::arrangerParameterCount(type);
                        const int selected = std::clamp(arrangerFxParameter.load(), 0, count-1);
                        if (type == int(opensampl_input_fx::Type::Eq6) && shiftHeld.load()) {
                            auto& parameter = arrangerEq6Params[ch == 32 ? 33 : channel][slot][size_t(selected)];
                            float value;
                            if (selected >= 18) {
                                const int curve = std::clamp(int(parameter.load() * 3.f), 0, 2);
                                value = (float(std::clamp(curve + event.input.delta, 0, 2)) + 0.5f) / 3.f;
                            } else {
                                value = std::clamp(parameter.load() + float(event.input.delta) / 127.f, 0.f, 1.f);
                            }
                            parameter.store(value);
                            captureInsertAutomation(ch, int(slot), selected, value);
                        } else {
                            arrangerFxParameter.store(type == int(opensampl_input_fx::Type::Eq6) ?
                                opensampl_fx::stepEq6Parameter(selected, event.input.delta) :
                                (selected + event.input.delta % count + count) % count);
                        }
                    } else if (shiftHeld.load()) {
                        auto& type = ch == 32 ? arrangerInputFxType[slot] : arrangerChannelFxType[channel][slot];
                        auto& bypass = ch == 32 ? arrangerInputFxBypass[slot] : arrangerChannelFxBypass[channel][slot];
                        auto& mix = ch == 32 ? arrangerInputFxMix[slot] : arrangerChannelFxMix[channel][slot];
                        const int previous = type.load();
                        const int next = (ch < arrangerTrackCount || ch == 33) ? externalKnobFx.stepInsert(previous, event.input.delta) :
                            opensampl_fx::cycleArrangerEffect(previous, event.input.delta);
                        if (opensampl_knob_fx::externalInsertType(next) && previous != next) mix.store(1.f);
                        auto& amount = ch == 32 ? arrangerInputFxAmount[slot] : arrangerChannelFxAmount[channel][slot];
                        initializeAdvancedInsert(previous, next, amount, mix,
                            arrangerAdvancedParams[ch == 32 ? 33 : channel][slot].data());
                        if (routing::isBus(ch) && ch >= routing::firstMixerBus + routing::subs && previous != next) mix.store(1.f);
                        selectArrangerInsert(type, bypass, mix, next);
                    } else slotState.store((slotState.load() + event.input.delta % countSlots + countSlots) % countSlots);
                } else {
                    arrangerMixerChannel.store(stepArrangerMixerChannel(ch, event.input.delta));
                }
            }
            return;
        }
        // Handle encoder confirmation in the arranger mixer modal itself.
        // Do not rely on the later generic mixer dispatch, which may be
        // bypassed by modal routing on the hardware event path.
        if (is_button(event.input, SurfaceButton::WheelPush)) {
            if (event.input.pressed) {
                if (mixerInsertEditorOpen()) {
                    const int channel = std::clamp(mixerInsertEditorChannel(), 0, instrumentFxChannel);
                    const int slot = channel == 32 ? arrangerInputFxSlot.load()
                                                   : arrangerChannelFxSlot.load();
                    const size_t index = size_t(std::clamp(slot, 0, inputSlotCount - 1));
                    const int type = channel == 32 ? arrangerInputFxType[index].load()
                        : arrangerChannelFxType[mixerInsertEditorIndex(channel)][index].load();
                    if (type != 0 && channel == 32 && arrangerFxDetailOpen.load() && shiftHeld.load()) {
                        auto& bypass = arrangerInputFxBypass[index];
                        bypass.store(!bypass.load());
                    } else if (type != 0) {
                        arrangerFxDetailOpen.store(!arrangerFxDetailOpen.load());
                        arrangerFxParameter.store(0);
                    }
                } else if (shiftHeld.load() && mixerInsertEditorChannel() == 32) {
                    const size_t slot = size_t(std::clamp(arrangerInputFxSlot.load(), 0, inputSlotCount - 1));
                    arrangerInputFxBypass[slot].store(!arrangerInputFxBypass[slot].load());
                } else {
                    arrangerMixerChannel.store(nextArrangerMixerChannel(mixerInsertEditorChannel()));
                }
            }
            return;
        }
        if (!mixerInsertEditorOpen() && shiftHeld.load() &&
            is_button(event.input, SurfaceButton::TopMiddle)) {
            const int track = mixerInsertEditorChannel();
            if (event.input.pressed && track >= 0 && track < arrangerTrackCount) {
                bounceSelection.store(uint32_t(1) << track);
                bounceConfirmTrack.store(track);
            } else if (event.input.pressed && track == 32) {
                openInputSourcePicker();
            }
            return;
        }
        // IN monitoring is available from the mixer and both insert views.
        // Use the same buttons for channel mute/solo on the regular mixer.
        const int mixerChannel = mixerInsertEditorChannel();
        const bool inputChannel = mixerChannel == 32;
        if (mixerChannel != flexerMixerChannel && mixerInsertEditorOpen() &&
            arrangerFxDetailOpen.load() && is_button(event.input, SurfaceButton::TopMiddle)) {
            const size_t channel = (inputChannel ? size_t(33) : mixerInsertEditorIndex(mixerChannel));
            const auto& selection = inputChannel ? arrangerInputFxSlot : arrangerChannelFxSlot;
            const size_t slot = size_t(std::clamp(selection.load(), 0, inputSlotCount - 1));
            const int type = inputChannel ? arrangerInputFxType[slot].load() :
                arrangerChannelFxType[channel][slot].load();
            if (opensampl_knob_fx::externalInsertType(type) && shiftHeld.load()) return;
            if (shiftHeld.load() && type != 0 && type != opensampl_fx::arrangerTapeEffect) {
                if (event.input.pressed) applyArrangerPreset(mixerChannel, int(slot), type);
                return;
            }
            if (type == opensampl_fx::arrangerPitchEffect && !shiftHeld.load()) {
                if (event.input.pressed) startPitchKeyAnalysis(mixerChannel, int(slot));
                return;
            }
            if (inputChannel && type == opensampl_fx::arrangerTapeEffect && !shiftHeld.load()) {
                if (event.input.pressed)
                    arrangerInputFxBypass[slot].store(!arrangerInputFxBypass[slot].load());
                return;
            }
            if (opensampl_fx::isAdvancedDelay(type) && !shiftHeld.load()) {
                if (event.input.pressed) {
                    auto& sync = arrangerAdvancedParams[channel][slot][1];
                    const float value = sync.load() >= .5f ? 0.f : 1.f;
                    sync.store(value);
                    captureInsertAutomation(mixerChannel, int(slot), 3, value);
                }
                return;
            }
        }
        if (!inputChannel && mixerChannel != flexerMixerChannel && mixerInsertEditorOpen() &&
            arrangerFxDetailOpen.load() && is_button(event.input, SurfaceButton::TopRight)) {
            const auto channel = mixerInsertEditorIndex(mixerChannel);
            const auto slot = size_t(std::clamp(arrangerChannelFxSlot.load(), 0, inputSlotCount - 1));
            if (arrangerChannelFxType[channel][slot].load() != 0) {
                if (event.input.pressed)
                    arrangerChannelFxBypass[channel][slot].store(!arrangerChannelFxBypass[channel][slot].load());
                return;
            }
        }
        if ((inputChannel || !mixerInsertEditorOpen()) &&
            (is_button(event.input, SurfaceButton::TopMiddle) ||
             is_button(event.input, SurfaceButton::TopRight))) {
            if (event.input.pressed) {
                const bool middle = is_button(event.input, SurfaceButton::TopMiddle);
                if (inputChannel) {
                    if (middle) setMixerAutomation(32, Mute, !arrangerInputMute.load(), true);
                    else if (shiftHeld.load()) arrangerRecordWet.store(!arrangerRecordWet.load());
                    else arrangerInputMonitor.store(!arrangerInputMonitor.load());
                } else if (routing::isBus(mixerChannel)) {
                    const size_t bus = size_t(mixerChannel - routing::firstMixerBus);
                    auto& state = middle ? arrangerBusMute[bus] : arrangerBusSolo[bus];
                    state.store(!state.load());
                } else if (mixerChannel < arrangerTrackCount) {
                    auto& state = middle ? arrangerMuted[size_t(mixerChannel)] : arrangerSolo[size_t(mixerChannel)];
                    setMixerAutomation(mixerChannel, middle ? Mute : Solo, !state.load(), true);
                }
            }
            return;
        }
        if (is_button(event.input, SurfaceButton::TopLeft)) {
            if (event.input.pressed) {
                // Back is always contextual: FX detail -> Arranger Inserts ->
                // Arranger Mixer -> Arranger. Never enter the Pad Mixer.
                // Check inserts before SHIFT so held SHIFT cannot accidentally
                // toggle into a different mixer while navigating backwards.
                if (mixerInsertEditorOpen()) {
                    if (arrangerFxDetailOpen.load()) arrangerFxDetailOpen.store(false);
                    else { arrangerInputInsertsOpen.store(false); arrangerFxDetailOpen.store(false); }
                    page.store(3);
                } else if (shiftHeld.load()) {
                    if (mixerChannel != flexerMixerChannel) {
                        arrangerFxDetailOpen.store(false);
                        arrangerInputInsertsOpen.store(true);
                    }
                } else {
                    if (mixerChannel >= arrangerTrackCount && mixerChannel < timelineTrackCount)
                        playlistTrack.store(mixerChannel);
                    arrangerMixerOpen.store(false);
                    page.store(7);
                }
            }
            return;
        }
        if (is_button(event.input, SurfaceButton::PadFx)) {
            if (event.input.pressed && mixerChannel != flexerMixerChannel) { arrangerFxDetailOpen.store(false); arrangerInputInsertsOpen.store(!mixerInsertEditorOpen()); }
            return;
        }
        if (arrangerMixerOpen.load() && is_button(event.input, SurfaceButton::Mute) && !shiftHeld.load()) {
            if (event.input.pressed && mixerChannel < arrangerTrackCount) {
                setMixerAutomation(mixerChannel, Mute, !arrangerMuted[size_t(mixerChannel)].load(), true);
            }
            return;
        }
        if (arrangerMixerOpen.load() && (is_button(event.input, SurfaceButton::Mute) ||
            is_button(event.input, SurfaceButton::Seq))) {
            if (event.input.pressed) {
                arrangerInputInsertsOpen.store(false);
                arrangerMixerOpen.store(false);
                page.store(7);
            }
            return;
        }
    }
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
        return;
    }
    const bool levelsBack = page.load() == 9 && is_button(event.input, SurfaceButton::TopLeft) &&
        (levelsMode.load() != 5 || shiftHeld.load());
    if (levelsBack || is_button(event.input, SurfaceButton::SixteenLevels)) {
        if (!event.input.pressed) return;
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
        return;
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
            return;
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
            return;
        }
        if (event.input.pressed && is_button(event.input, SurfaceButton::Seq)) {
            sequenceSelector.store(false);
            sequenceCopySource.store(-1);
            sequenceCopyConfirm.store(-1);
            arrangerMixerOpen.store(false);
            openPianoRoll();
            return;
        }
        if (event.pad == 11 && (event.midi.status & 0xf0) == 0x90 &&
            event.midi.value > 0 && shiftHeld.load()) {
            shiftedPadConsumed[11].store(true);
            sequenceSelector.store(false);
            sequenceCopySource.store(-1);
            sequenceCopyConfirm.store(-1);
            arrangerMixerOpen.store(false);
            page.store(7);
            return;
        }
        if (event.pad == 11 && ((event.midi.status & 0xf0) == 0x80 ||
            ((event.midi.status & 0xf0) == 0x90 && event.midi.value == 0)) &&
            shiftedPadConsumed[11].exchange(false)) return;
        if (is_button(event.input, SurfaceButton::Shift)) {
            shiftHeld.store(event.input.pressed);
            return;
        }
        if (is_button(event.input, SurfaceButton::Erase)) {
            if (event.input.pressed) {
                const bool copy = shiftHeld.load();
                sequenceEraseArmed = !copy && !sequenceEraseArmed;
                sequenceCopySource.store(copy ? -2 : -1);
                sequenceCopyConfirm.store(-1);
            }
            return;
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
            return;
        }
        if (is_button(event.input, SurfaceButton::PadBank)) {
            if (event.input.pressed)
                sequenceSelectorBank.store((sequenceSelectorBank.load() + 1) % 8);
            return;
        }
        if (is_control(event.input, SurfaceControl::Wheel) && !event.syncing) {
            sequenceSelectorBank.store((sequenceSelectorBank.load() + event.input.delta % 8 + 8) % 8);
            return;
        }
        if (event.pad >= 0 && event.pad < 16) {
            if ((event.midi.status & 0xf0) == 0x90 && event.midi.value > 0) {
                const int target = sequenceSelectorBank.load() * 16 + event.pad;
                if (sequenceEraseArmed) {
                    if (sequenceCreated[size_t(target)].load()) {
                        sequenceEraseArmed = false;
                        sequenceDeleteTarget = target;
                    }
                    return;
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
            return;
        }
        if (event.input.kind == SurfaceInput::Kind::Button && event.input.pressed &&
            (is_button(event.input, SurfaceButton::TopRight) ||
             is_button(event.input, SurfaceButton::TopMiddle) ||
             is_button(event.input, SurfaceButton::TopLeft))) {
            if (sequenceEraseArmed) sequenceEraseArmed = false;
            else if (sequenceCopySource.load() != -1) sequenceCopySource.store(-1);
            else { sequenceSelector.store(false); page.store(seqReturnPage); }
        }
        return;
    }
    if (page.load() == 1 && editTab.load() == 2 && !event.syncing &&
        is_control(event.input, SurfaceControl::K3)) {
        const unsigned pad = unsigned(selectedPad.load());
        const bool glide = shiftHeld.load();
        auto& setting = glide ? slots[pad].portamentoMs : slots[pad].padColour;
        const int value = glide ? int(std::lround(maxPortamentoMs * double(event.input.value) / 127))
                                : int(event.input.value) * int(padColours.size()) / 128;
        if (setting.exchange(value) != value) {
            const int sequence = activePattern.load();
            auto& kit = sequenceKits[size_t(sequence)];
            if (!kit) captureSoundKitPad(sequence, pad, false);
            if (glide) (*kit)[pad].portamentoMs = value;
            else (*kit)[pad].padColour = value;
            publishSequenceSoundKit(sequence);
        }
        return;
    }
    if (page.load() == 1 && editTab.load() == 2 && !event.syncing &&
        (is_control(event.input, SurfaceControl::K1) || is_control(event.input, SurfaceControl::K2))) {
        setPadFade(unsigned(selectedPad.load()), is_control(event.input, SurfaceControl::K1),
                   float(event.input.value) / 127.f);
        return;
    }
    // Sample Edit uses the same division of labour as the mixer: the wheel
    // selects a parameter, and the physical fader sets its absolute value.
    // Never change the selected parameter when the fader moves.
    if (page.load() == 1 && is_control(event.input, SurfaceControl::Fader) && !event.syncing) {
        const int pad = std::clamp(editTab.load() == 1 && manualChopMode.load()
            ? manualChopSource.load() : selectedPad.load(), 0, 127);
        auto& sl = tuningChops() ? chopTuneSlots[size_t(chopTuneSelected)] : slots[size_t(pad)];
        const int tab = editTab.load(), c = editControl.load();
        // Fine edits use movement within the current field, including EQ band
        // selection, the layer editor and per-slice tuning.
        const int context = sampleEditControlContext();
        const int faderValue = std::clamp(int(event.input.value), 0, 127);
        const int faderDelta = context == sampleEditFaderContext ? faderValue - sampleEditFaderPosition : 0;
        sampleEditFaderContext = context;
        sampleEditFaderPosition = faderValue;
        const float t = float(faderValue) / 127.0f;
        const bool fineFader = shiftHeld.load();
        const int fineStep = (faderDelta > 0) - (faderDelta < 0);
        // In fine mode a full sweep covers a tenth of a continuous range.
        // Discrete fields move by one choice at a time.
        const auto range = [t](float low, float high) { return low + (high-low)*t; };
        const auto adjusted = [&](float current, float low, float high) {
            return fineFader ? std::clamp(current + float(faderDelta) * (high-low) / 1270.0f, low, high)
                             : range(low, high);
        };
        const auto adjustedStep = [&](int current, int low, int high) {
            return fineFader ? std::clamp(current + fineStep, low, high)
                             : int(std::lround(range(float(low), float(high))));
        };
        const auto switched = [&](bool current) {
            return fineFader ? (faderDelta > 0 ? true : faderDelta < 0 ? false : current) : t >= 0.5f;
        };
        if (tab == 10 || tab == 11) {
            const bool bits = tab == 10;
            int& value = bits ? sampleBitDepth : sampleChannelMode;
            const int next = adjustedStep(value, bits ? 4 : 0, bits ? 16 : 2);
            if (next != value) clearSampleEditFeedback(bits ? SampleEditAction::BitDepth : SampleEditAction::Channels);
            value = next;
            return;
        }
        if (tab == 12) {
            if (c < 3) {
                auto& value = c == 0 ? sl.articulation : c == 1 ? sl.articulationRate : sl.articulationHits;
                const int next = adjustedStep(value.load(), c == 2 ? 2 : 0, c == 0 ? 3 : c == 1 ? 5 : 8);
                if (value.exchange(next) != next) publishPadPerformance(unsigned(pad));
            }
            return;
        }
        if (tab == 1 && manualChopMode.load() && (c == 0 || c == 1)) {
            // In manual Chop, START/END edit the selected slice, not the
            // source pad's trim (which does not affect manual slice markers).
            const int count = std::clamp(manualSliceCount.load(), 0, 16);
            if (count > 0) {
                const int marker = std::clamp(sl.chopMarker.load(), 0, count - 1);
                const bool startEdge = c == 0;
                const float low = startEdge
                    ? (marker == 0 ? manualSourceStart : manualSliceStarts[size_t(marker-1)].load() + 0.0001f)
                    : manualSliceStarts[size_t(marker)].load() + 0.0001f;
                const float high = startEdge
                    ? manualSliceEnds[size_t(marker)].load() - 0.0001f
                    : (marker + 1 < count ? manualSliceEnds[size_t(marker+1)].load() - 0.0001f : manualSourceEnd);
                if (low <= high) {
                    const float current = (startEdge ? manualSliceStarts : manualSliceEnds)[size_t(marker)].load();
                    const float requested = adjusted(current, low, high);
                    const bool sharedEdge = startEdge ? marker > 0 : marker + 1 < count;
                    const float direction = fineFader ? requested - current : 0.f;
                    const float next = sharedEdge && chopZeroSnap && requested != current
                        ? snapChopMarker(manualSourceSample.get(), requested, low, high, 0.f, 1.f, direction)
                        : requested;
                    setManualChopEdge(marker, startEdge, next, count, true);
                }
            }
        } else if (tab == 0) {
            if (c == 0 || c == 1) {
                adjustTrimMarker(unsigned(pad), c == 0, fineFader ? faderDelta : faderValue,
                                 fineFader ? TrimAdjustment::FrameStep : TrimAdjustment::Fader);
                return;
            }
            if (c == 2) sl.zoom.store(adjusted(sl.zoom.load(), 1.f, 16.f));
        } else if (tab == 1) {
            if (c == 0) sl.start.store(adjusted(sl.start.load(), 0.0f, std::max(0.0f, sl.end.load()-0.001f)));
            else if (c == 1) sl.end.store(adjusted(sl.end.load(), std::min(1.0f, sl.start.load()+0.001f), 1.0f));
            else if (c == 2 && thresholdChopMode) {
                thresholdSensitivity = fineFader
                    ? std::clamp(thresholdSensitivity + (faderDelta > 0 ? 1 : faderDelta < 0 ? -1 : 0), 0, 100)
                    : int(std::lround(t * 100.f));
            } else if (c == 2 && tab == 1 && !manualChopMode.load()) {
                const int count = fineFader ? sl.chopCount.load() + (faderDelta > 0) - (faderDelta < 0)
                                            : 2 + int(std::lround(t * 14.f));
                setChopRegionCount(unsigned(pad), count);
            } else if (c == 3 && tab == 1) {
                const auto source = std::atomic_load(&sl.sample);
                std::array<size_t, 17> edges {};
                const int count = manualChopMode.load() ? manualSliceCount.load() : !source ? 0 :
                    automaticChopFrames(unsigned(pad), *source, thresholdChopMode ? &thresholdBoundaries : nullptr, edges);
                if (count > 0) {
                    const int next = fineFader ? sl.chopMarker.load() + (faderDelta > 0) - (faderDelta < 0)
                                               : int(std::lround(t * float(count - 1)));
                    sl.chopMarker.store(std::clamp(next, 0, count - 1));
                    chopMarkerSelected.store(true);
                    chopFollowMarker.store(true);
                }
            }
        } else if (tab == 2) {
            if (c == 0) {
                const bool mode = switched(sl.gated.load());
                if (sl.gated.exchange(mode) != mode)
                    captureSoundKitPad(activePattern.load(std::memory_order_relaxed), unsigned(pad));
            } else if (c == 1) {
                const int group = fineFader
                    ? sl.muteGroup.load() + (faderDelta > 0 ? 1 : faderDelta < 0 ? -1 : 0)
                    : int(std::lround(t * opensampl_mute_group::maxGroup));
                const int nextGroup = std::clamp(group, 0, opensampl_mute_group::maxGroup);
                if (nextGroup != sl.muteGroup.exchange(nextGroup)) {
                    captureSoundKitPad(activePattern.load(std::memory_order_relaxed), unsigned(pad));
                    typedDrumParametersDirty.store(true, std::memory_order_release);
                }
            } else if (c == 2) {
                const int current = padLinkChoice(pad, sl.linkedPad.load());
                setLinkedPad(unsigned(pad), fineFader ? current + (faderDelta > 0) - (faderDelta < 0)
                                                     : int(event.input.value));
            } else {
                const bool mode = switched(sl.mono.load());
                if (mode != sl.mono.exchange(mode)) {
                    captureSoundKitPad(activePattern.load(), unsigned(pad));
                    typedDrumParametersDirty.store(true, std::memory_order_release);
                }
            }
        } else if (tab == 3) {
            if (c == 0) {
                const int pitch = adjustedStep(sl.pitch.load(), -24, 24);
                if (sl.pitch.exchange(pitch) == pitch) return;
            } else if (c == 1) {
                const bool reverse = switched(sl.reverse.load());
                if (sl.reverse.exchange(reverse) == reverse) return;
            } else if (c == 2) {
                const float fine = adjusted(sl.fineTune.load(), -100.f, 100.f);
                if (sl.fineTune.exchange(fine) == fine) return;
            } else return;
            if (c != 1 && tuningChops()) prepareChopTunePreview(sl);
        } else if (tab == 4) {
            const auto envelopeSeconds = [&](std::atomic<float>& parameter) {
                const bool keygroup = bool(std::atomic_load(&sl.keygroup));
                const float minimum = keygroup && c == 1 ? 0.f : .001f;
                const float maximum = keygroup ? 10.f : 3.f;
                parameter.store(adjusted(parameter.load(), minimum, maximum));
            };
            if (c == 0) envelopeSeconds(sl.attack);
            else if (c == 1) envelopeSeconds(sl.decay);
            else if (c == 2) sl.sustain.store(adjusted(sl.sustain.load(), 0.0f, 1.0f));
            else if (c == 3) envelopeSeconds(sl.release);
        } else if (tab == 5) {
            const auto values = sampleEq6Parameters(unsigned(pad));
            setSampleEq6(unsigned(pad), sampleEq6Parameter, adjusted(values[size_t(sampleEq6Parameter)], 0.f, 1.f));
        } else if (tab == 6) {
            if (sampleLfoTiming) {
                if (c == 0) {
                    const int division = sl.modDivision.load();
                    sl.modDivision.store(switched(division != 0) ?
                        (division ? division : opensampl_sample_lfo::defaultDivision) : 0);
                } else sl.modFree.store(switched(sl.modFree.load()));
            } else if (c == 0 && sl.modDivision.load()) {
                const int count = opensampl_sample_lfo::divisionCount;
                sl.modDivision.store(fineFader ?
                    std::clamp(sl.modDivision.load() + (faderDelta > 0) - (faderDelta < 0), 1, count)
                    : 1 + faderValue * count / 128);
            } else if (c == 0) sl.modRate.store(adjusted(sl.modRate.load(), 0.1f, 20.0f));
            else if (c == 1) sl.modDepth.store(adjusted(sl.modDepth.load(), 0.0f, 12.0f));
            else {
                auto& field = c == 2 ? sl.modShape : sl.modTarget;
                const int maxValue = c == 2 ? 2 : 3;
                field.store(fineFader ? std::clamp(field.load() + (faderDelta > 0) - (faderDelta < 0), 0, maxValue)
                                      : faderValue * (maxValue + 1) / 128);
            }
        } else if (tab == 7) {
            if (sampleStretchMode == SampleStretchMode::Varispeed) {
                if (c == 0) sl.stretch.store(adjusted(sl.stretch.load(), .25f, 4.f));
            } else if (sampleStretchMode == SampleStretchMode::TempoKey) {
                const int low = c == 0 ? 0 : c <= 2 ? -1 : -2;
                const int high = c < 2 ? 271 : 11;
                const int value = fineFader ? sl.stretchValues[size_t(c)] + (faderDelta > 0) - (faderDelta < 0)
                                           : int(std::lround(range(float(low), float(high))));
                setSampleStretchValue(unsigned(pad), c, value);
            }
        }
        else if (tab == 8 && c == 0) sl.loop.store(switched(sl.loop.load()));
        if (tuningChops()) {
            if (c == 0 || c == 1 || c == 2) publishRecordedChopTune(sl, c);
        } else publishSampleEditFields(unsigned(pad), tab, c);
        return;
    }
    if (page.load() == 1 && editTab.load() == 7 && sampleStretchMode == SampleStretchMode::Encoder &&
        trimStartKnob && !event.syncing) {
        if (!sampleEditTask.valid() && previousTrimValue >= 0 && trimValue != previousTrimValue) {
            sampleStretchPercent = std::clamp(sampleStretchPercent + trimValue - previousTrimValue, 25, 400);
            clearSampleEditFeedback(SampleEditAction::Stretch);
        }
        return;
    }
    if (page.load() == 1 && editTab.load() == 0 && !event.syncing &&
        (trimStartKnob || is_control(event.input, SurfaceControl::K3))) {
        const int previous = trimStartKnob ? previousTrimValue : previousChopK3;
        editControl.store(trimStartKnob ? 0 : 1);
        if (previous >= 0)
            adjustTrimMarker(unsigned(std::clamp(selectedPad.load(), 0, 127)), trimStartKnob,
                             trimValue - previous, shiftHeld.load() ? TrimAdjustment::FrameStep
                                                                  : TrimAdjustment::ZoomStep);
        return;
    }
    // Sample editor controls are outside sequence-selector routing so they
    // remain active in the normal Chop window.
    if (page.load() == 1 && editTab.load() <= 1 && !event.syncing &&
        is_control(event.input, SurfaceControl::K2)) {
        const bool chop = editTab.load() == 1;
        const int value = std::clamp(int(event.input.value), 0, 127);
        if (chop && thresholdChopMode && !shiftHeld.load()) {
            thresholdSensitivity = (value * 100 + 63) / 127;
        } else {
            const bool manual = chop && manualChopMode.load();
            auto& slot = slots[size_t(std::clamp(manual ? manualChopSource.load() : selectedPad.load(), 0, 127))];
            if (chop) chopFollowMarker.store(true);
            const float fraction = float(value) / 127.f;
            slot.zoom.store(1.f + 15.f * fraction * fraction);
        }
        return;
    }
    if (page.load() == 1 && editTab.load() == 1 && !event.syncing &&
        (is_control(event.input, SurfaceControl::K1) ||
         is_control(event.input, SurfaceControl::K3))) {
        const bool manual = manualChopMode.load();
        const int pad = std::clamp(manual ? manualChopSource.load() : selectedPad.load(), 0, 127);
        auto& sl = slots[size_t(pad)];
        const int value = std::clamp(int(event.input.value), 0, 127);
        const bool leftEdge = is_control(event.input, SurfaceControl::K1);
        chopFocusRight.store(!leftEdge);
        chopFollowMarker.store(true);
        const int last = leftEdge ? previousTrimValue : previousChopK3;
        const int movement = last < 0 ? 0 : value - last;
        if (thresholdChopMode) {
            const auto source = std::atomic_load(&sl.sample);
            const float start = sl.start.load(), end = sl.end.load(), span = end - start;
            const int edge = sl.chopMarker.load() + (leftEdge ? 0 : 1);
            if (shiftHeld.load() && movement && source && source->frames() && span > 0.f &&
                thresholdPreviewReady(unsigned(pad), source.get(), start, end) && chopMarkerSelected.load() &&
                edge > 0 && size_t(edge + 1) < thresholdBoundaries.size()) {
                const float frame = 1.f / (float(source->frames()) * span);
                const float low = thresholdBoundaries[size_t(edge - 1)] + frame;
                const float high = thresholdBoundaries[size_t(edge + 1)] - frame;
                if (low <= high) thresholdBoundaries[size_t(edge)] = editChopMarker(
                    source.get(), thresholdBoundaries[size_t(edge)] + movement * frame, low, high,
                    thresholdStart, thresholdEnd, float(movement));
            }
            return;
        }

        const int count = manual ? manualSliceCount.load() : std::clamp(sl.chopCount.load(), 2, 16);
        if (count == 0) return;
        if (movement) {
            const int marker = std::clamp(sl.chopMarker.load(), 0, count - 1);
            const auto source = std::atomic_load(&sl.sample);
            const float span = manual ? 1.f : sl.end.load() - sl.start.load();
            const float normalStep = 0.001f / std::max(1.0f, sl.zoom.load());
            const float step = shiftHeld.load() && source && source->frames() && span > 0.f ?
                1.f / (float(source->frames()) * span) : normalStep;
            const float delta = float(movement) * step;
            if (manual) {
                const bool startEdge = leftEdge;
                const float current = startEdge ? manualSliceStarts[size_t(marker)].load() : manualSliceEnds[size_t(marker)].load();
                const float low = startEdge ? (marker == 0 ? manualSourceStart : manualSliceStarts[size_t(marker-1)].load() + 0.0001f)
                                            : manualSliceStarts[size_t(marker)].load() + 0.0001f;
                const float high = startEdge ? manualSliceEnds[size_t(marker)].load() - 0.0001f
                                             : (marker + 1 < count ? manualSliceEnds[size_t(marker+1)].load() - 0.0001f : manualSourceEnd);
                if (low <= high) {
                    const bool sharedEdge = startEdge ? marker > 0 : marker + 1 < count;
                    const float next = editChopMarker(sharedEdge ? manualSourceSample.get() : nullptr,
                                                      current + delta, low, high, 0.f, 1.f, delta);
                    setManualChopEdge(marker, startEdge, next, count, true);
                }
            } else if (count >= 2) {
                const int boundary = marker + (leftEdge ? 0 : 1);
                if (boundary == 0 || boundary == count) return;
                const float before = sl.chopPositions[size_t(boundary-1)].load();
                const float after = sl.chopPositions[size_t(boundary+1)].load();
                if (before + 0.0001f <= after - 0.0001f) {
                    auto& position = sl.chopPositions[size_t(boundary)];
                    position.store(editChopMarker(source.get(), position.load() + delta,
                                                  before + 0.0001f, after - 0.0001f,
                                                  sl.start.load(), sl.end.load(), delta));
                    publishSampleEditFields(unsigned(selectedPad.load()), 1, 3);
                }
            }
        }
        chopMarkerSelected.store(true);
        return;
    }
        // The confirmation dialog is modal. Swallow pad events (including releases)
    // and only accept B1=YES or B2=CANCEL; never trigger or record notes.
    if (clearPadConfirm.load() >= 0) {
        if (event.input.kind == SurfaceInput::Kind::Button && event.input.pressed) {
            if (is_button(event.input, SurfaceButton::TopLeft)) {
                const int target = clearPadConfirm.exchange(-1);
                if (target >= 0 && target < 128) {
                    std::atomic_store(&slots[size_t(target)].sample, std::shared_ptr<const Sample>{});
                    std::atomic_store(&slots[size_t(target)].keygroup, std::shared_ptr<const KeygroupProgram>{});
                    std::atomic_store(&slots[size_t(target)].layers, std::shared_ptr<const PadLayers>{});
                    held[size_t(target)].store(false, std::memory_order_release);
                    trigger[size_t(target)].store(0, std::memory_order_release);
                    clearPadStop.store(target, std::memory_order_release);
                    captureSoundKitPad(activePattern.load(std::memory_order_relaxed), unsigned(target));
                    publishTypedDrumKit();
                }
            } else if (is_button(event.input, SurfaceButton::TopMiddle)) clearPadConfirm.store(-1);
        }
        if (is_button(event.input, SurfaceButton::Erase)) {
            eraseHeld.store(event.input.pressed);
            if (!event.input.pressed) for (auto& pad : erasePadHeld) pad.store(false);
        }
        return;
    }
    // Arranger mixer pads select tracks, never trigger samples. Bank A/B maps
    // the 16 physical pads to tracks 1-16 / 17-32.
    if (page.load() == 3 && arrangerMixerOpen.load() &&
        event.pad >= 0 && event.pad < 16) {
        if ((event.midi.status & 0xf0) == 0x90 && event.midi.value > 0) {
            const int bank = activeBank.load() % 2;
            arrangerMixerChannel.store(bank * 16 + event.pad);
        }
        return;
    }
    // MAIN: ERASE + pad is context-sensitive. While the transport runs it
    // erases that pad's notes as their onsets pass the audio playhead;
    // while stopped it offers non-destructive sample-assignment clearing.
    if (is_button(event.input, SurfaceButton::Erase)) {
        if (!event.input.pressed) serviceHeldPadErase();
        eraseHeld.store(event.input.pressed);
        if (!event.input.pressed) {
            for (auto& pad : erasePadHeld) pad.store(false);
            eraseLastTick = -1;
        }
    }
    // Release the physical pad even if ERASE was released first.
    if (event.pad >= 0 && event.pad < 16 &&
        ((event.midi.status & 0xf0) == 0x80 ||
         ((event.midi.status & 0xf0) == 0x90 && event.midi.value == 0))) {
        const int target = std::exchange(erasePadTargets[size_t(event.pad)], 0) - 1;
        if (target >= 0) {
            serviceHeldPadErase();
            erasePadHeld[size_t(target)].store(false);
            return;
        }
    }
    if (page.load() == 0 && eraseHeld.load() && !shiftHeld.load() &&
        event.pad >= 0 && event.pad < 16) {
        if ((event.midi.status & 0xf0) == 0x90 && event.midi.value > 0) {
            const int target = activeBank.load()*16 + event.pad;
            if (erasePadTargets[size_t(event.pad)]) return;
            erasePadTargets[size_t(event.pad)] = target + 1;
            if (playing.load(std::memory_order_acquire)) {
                serviceHeldPadErase();
                if (eraseLastTick < 0) {
                    eraseLastTick = midiAbsoluteTick.load(std::memory_order_acquire);
                    eraseLastSequence = audibleSequence();
                }
                erasePadHeld[size_t(target)].store(true, std::memory_order_release);
            } else if (std::atomic_load(&slots[size_t(target)].sample)) {
                clearPadConfirm.store(target);
            }
        }
        return; // Consume press and release: never trigger/record a note.
    }
    if (page.load() == 4 && event.pad >= 0 && event.pad < 16) {
        if ((event.midi.status & 0xf0) == 0x90 && event.midi.value > 0)
            requestProjectPreview();
        return;
    }
    if (page.load() == 5 && event.pad >= 0 && event.pad < 16) {
        if ((event.midi.status & 0xf0) != 0x90 || event.midi.value == 0) return;
        const bool pitchAudition = browserForAudioTrack.load() || shiftHeld.load();
        if (!pitchAudition) {
            const int destination = activeBank.load() * 16 + event.pad;
            browserDestinationPad.store(destination);
            selectedPad.store(destination);
            browserAssignmentNotice.store(0);
            requestPadPreview(destination);
            return;
        }
        {
            const auto files = std::atomic_load(&browserFiles);
            const int index = browserIndex.load();
            if (index >= 0 && size_t(index) < files->size()) {
                const auto file = (*files)[size_t(index)];
                if ((browserSelectedAudio() || (!browserForAudioTrack.load() && isKeygroupProgram(file))) &&
                    browserWithin(file, browserRoot) && !file.isSymbolicLink()) {
                    // Chromatic browser keyboard: pad 8 is the original pitch.
                    requestFilePreview(file, std::exp2(double(event.pad - 7) / 12.0));
                }
            }
        }
        return;
    }
    if (page.load() == 9 && event.pad >= 0 && event.pad < 16) {
        const int kind = event.midi.status & 0xf0;
        if ((kind == 0x80 || (kind == 0x90 && event.midi.value == 0))) {
            const auto physical = size_t(event.pad);
            const auto source = size_t(physicalPadBank[physical].load()) * 16 + physical;
            held[source].store(false, std::memory_order_release);
            levelsPadHeld[size_t(event.pad)].store(false, std::memory_order_release);
            if (levelsHeldPattern.load() == event.pad) levelsHeldPattern.store(-1);
            if (levelsHeldRatchet.load() == event.pad) levelsHeldRatchet.store(-1, std::memory_order_release);
            return;
        }
        if (kind == 0x90 && event.midi.value > 0 && !shiftHeld.load()) {
            const int mode = levelsMode.load(std::memory_order_relaxed);
            levelsPadVelocity[size_t(event.pad)].store(int(event.midi.value), std::memory_order_relaxed);
            const unsigned press = levelsPadPress[size_t(event.pad)].fetch_add(1, std::memory_order_relaxed) + 1;
            levelsPadHeld[size_t(event.pad)].store(true, std::memory_order_release);
            levelsHeldPattern.store(mode == 6 ? event.pad : -1);
            levelsRatchetVelocity.store(int(event.midi.value), std::memory_order_relaxed);
            levelsHeldRatchet.store(mode == 2 ? event.pad : -1, std::memory_order_release);
            levelPadEvents.fetch_add(1, std::memory_order_relaxed);
            levelsLastPad.store(event.pad);
            const unsigned write = levelGestureWrite.load(std::memory_order_relaxed);
            const bool repeats = mode == levelsArpMode || (mode >= 3 && mode <= 5 && activeNoteRepeatDivision() > 0);
            if (!repeats &&
                write - levelGestureRead.load(std::memory_order_acquire) < levelGestureCapacity) {
                levelGestures[write % levelGestureCapacity] = {mode, event.pad, int(event.midi.value),
                    progressionStrum.load(std::memory_order_relaxed), press};
                levelGestureWrite.store(write + 1, std::memory_order_release);
            } else if (!repeats) {
                levelGestureOverflow.fetch_add(1, std::memory_order_relaxed);
            }
        }
        return;
    }
    // Automatic modes audition the source slice without changing pad assignments.
    if (event.pad >= 0 && event.pad < 16) {
        const auto slice = size_t(event.pad);
        const auto kind = event.midi.status & 0xf0;
        if ((kind == 0x80 || (kind == 0x90 && !event.midi.value)) &&
            std::exchange(automaticChopPadConsumed[slice], false)) return;
        if (page.load() == 1 && editTab.load() == 1 && !manualChopMode.load() &&
            !shiftHeld.load() && kind == 0x90 && event.midi.value) {
            automaticChopPadConsumed[slice] = true;
            const auto pad = unsigned(std::clamp(selectedPad.load(), 0, 127));
            auto& slot = slots[pad];
            const auto source = std::atomic_load(&slot.sample);
            std::array<size_t, 17> edges {};
            if (!source || slice >= size_t(automaticChopFrames(pad, *source,
                thresholdChopMode ? &thresholdBoundaries : nullptr, edges))) return;

            const auto first = edges[slice], last = edges[slice + 1];
            slot.chopMarker.store(int(slice));
            chopFocusRight.store(false);
            chopFollowMarker.store(true);
            chopMarkerSelected.store(true);
            const auto* tune = stagedChopTune(pad, unsigned(slice), thresholdChopMode ? 2 : 1);
            const auto& settings = tune ? *tune : slot;
            const double pitch = settings.pitch.load() + settings.fineTune.load() / 100.0;
            const bool reverse = settings.reverse.load();
            if (!auditionRecordedChop(pad, source, first, last, pitch, reverse, event.midi.value))
                requestChopPreview(source, first, last, pitch, reverse);
            return;
        }
    }
    // Manual chop: assigned pads audition fixed slices; unused pads capture the
    // next boundary. Never insert into/re-sort an already assigned pad's slice.
    if (page.load() == 1 && editTab.load() == 1 && manualChopMode.load() &&
        event.pad >= 0 && event.pad < 16 && !shiftHeld.load()) {
        const int physical = event.pad;
        if ((event.midi.status & 0xf0) == 0x90 && event.midi.value > 0) {
            const int assigned = manualSliceCount.load();
            if (physical < assigned && manualSourceSample) {
                // Re-selecting the last captured pad resumes live chopping.
                // Earlier pads remain audition-only; they cannot insert slices.
                const bool resumeCapture = !recording.load() && physical == assigned - 1 && assigned < 16;
                if (resumeCapture) manualLastBoundary = manualSliceStarts[size_t(physical)].load();
                slots[size_t(std::clamp(manualChopSource.load(), 0, 127))].chopMarker.store(physical);
                chopFocusRight.store(false);
                chopFollowMarker.store(true);
                chopMarkerSelected.store(true);
                manualChopRunning.store(resumeCapture);
                manualAuditionPad.store(-1, std::memory_order_relaxed);
                manualAuditionSerial.fetch_add(1, std::memory_order_release);
                const auto& kit = sequenceKits[size_t(activePattern.load())];
                const auto source = unsigned(std::clamp(manualChopSource.load(), 0, 127));
                const auto* sourceSlot = kit ? &(*kit)[source] : nullptr;
                const auto* tune = stagedChopTune(source, unsigned(physical), 0);
                const int pitch = tune ? tune->pitch.load() : sourceSlot ? sourceSlot->pitch : 0;
                const float fine = tune ? tune->fineTune.load() : sourceSlot ? sourceSlot->fineTune : 0.f;
                const bool reverse = tune ? tune->reverse.load() : sourceSlot && sourceSlot->reverse;
                const auto frames = manualSourceSample->frames();
                const auto first = opensampl_sample_analysis::chopFrame(manualSliceStarts[size_t(physical)].load(), frames);
                const auto last = opensampl_sample_analysis::chopFrame(manualSliceEnds[size_t(physical)].load(), frames);
                if (!auditionRecordedChop(source, manualSourceSample, first, last, pitch + fine / 100.0, reverse,
                                          event.midi.value)) {
                    const float gain = resumeCapture && !fullLevelEnabled.load() ? event.midi.value / 127.f : 1.f;
                    requestChopPreview(manualSourceSample, first, last, pitch + fine / 100.0, reverse, false, gain);
                }
            } else if (!recording.load() && physical == assigned && manualSourceSample) {
                const int source = manualChopSource.load();
                if (!manualChopRunning.load() && assigned == 0 && physical == 0 && source >= 0 && source < 128) {
                    // First pad establishes the first marker at the sample start.
                    manualSliceStarts[0].store(manualSourceStart);
                    manualSliceEnds[0].store(manualSourceEnd);
                    manualLastBoundary = manualSourceStart;
                    checkpointManualChop();
                    manualSliceCount.store(1);
                    slots[size_t(source)].chopCount.store(1);
                    slots[size_t(source)].chopMarker.store(0);
                    chopFocusRight.store(false);
                    chopFollowMarker.store(true);
                    chopMarkerSelected.store(true);
                    manualChopRunning.store(true);
                    auto& src = slots[size_t(source)];
                    std::atomic_store(&src.sample, manualSourceSample);
                    src.start.store(manualSourceStart); src.end.store(manualSourceEnd);
                    padVelocity[size_t(source)].store(unsigned(event.midi.value));
                    held[size_t(source)].store(true, std::memory_order_release);
                    triggerPitch[size_t(source)].store(60);
                    manualAuditionPad.store(source, std::memory_order_relaxed);
                    manualAuditionSerial.fetch_add(1, std::memory_order_release);
                    const unsigned previous = trigger[size_t(source)].load();
                    trigger[size_t(source)].store((((previous >> 8) + 1u) << 8 | unsigned(event.midi.value)),
                                                  std::memory_order_release);
                } else if (manualChopRunning.load() && assigned > 0 && assigned < 16 && source >= 0 && source < 128) {
                    float position = chopPlaybackPosition();
                    const float minLength = std::max(0.0001f, 1.0f / float(std::max<size_t>(1, manualSourceSample->frames())));
                    const float low = manualLastBoundary + minLength;
                    const float high = manualSourceEnd - minLength;
                    if (position > low && position < manualSourceEnd && (!chopZeroSnap || position <= high)) {
                        if (chopZeroSnap)
                            position = snapChopMarker(manualSourceSample.get(), position, low, high);
                        // Close the previous slice and open the next at the playhead.
                        checkpointManualChop();
                        manualSliceEnds[size_t(assigned-1)].store(position);
                        manualSliceStarts[size_t(assigned)].store(position);
                        manualSliceEnds[size_t(assigned)].store(manualSourceEnd);
                        manualLastBoundary = position;
                        manualSliceCount.store(assigned + 1);
                        auto& sl = slots[size_t(source)];
                        sl.chopCount.store(assigned + 1);
                        sl.chopMarker.store(assigned);
                        chopFocusRight.store(false);
                        chopFollowMarker.store(true);
                        chopMarkerSelected.store(true);
                    }
                }
            }
        }
        return;
    }
    if (event.pad >= 0 && event.pad < 16) {
        const unsigned physical = unsigned(event.pad);
        const unsigned kind = event.midi.status & 0xf0;
        // Shifted pad labels are hardware functions, not navigation shortcuts.
        // Do not trigger a sample when SHIFT is held; unimplemented shortcuts are inert.
        if (kind == 0x90 && event.midi.value && page.load() == 3 && !mixerInserts.load() && mixerTab.load() == 2 &&
            !std::atomic_load(&sequenceInstruments[size_t(activePattern.load())])) {
            shiftedPadConsumed[physical].store(true);
            const unsigned target = unsigned(activeBank.load()) * 16u + physical;
            if (shiftHeld.load()) solo[target].store(!solo[target].load());
            else {
                slots[target].muted.store(!slots[target].muted.load());
                captureSoundKitPad(activePattern.load(), target);
                typedDrumParametersDirty.store(true, std::memory_order_release);
            }
            selectPadMixerPad(int(target));
            return;
        }
        if (kind == 0x90 && event.midi.value && shiftHeld.load()) {
            shiftedPadConsumed[physical].store(true);
            if (physical == 3) countInEnabled.store(!countInEnabled.load()); // SHIFT+Pad 4: COUNT-IN
            switch (physical) {
                case 0: fullLevelEnabled.store(!fullLevelEnabled.load()); break; // SHIFT+Pad1
                case 1: // SHIFT+Pad2: cut the active sequence at its midpoint
                case 2: { // SHIFT+Pad3: append a second copy of the active sequence
                    const int pattern = activePattern.load();
                    auto& bars = sequenceBars[size_t(pattern)];
                    const int oldBars = std::clamp(bars.load(), 1, 256);
                    const int oldEnd = oldBars * (sequenceBarTicks(pattern) / 16);
                    const int newBars = physical == 1 ? std::max(1, (oldBars + 1) / 2)
                                                       : std::min(16, oldBars * 2);
                    const int newEnd = newBars * midi_grid::ticks_per_bar;
                    {
                        std::lock_guard<std::mutex> lock(editMutex);
                        midiEditor.checkpoint();
                        auto& notes = midiEditor.notes;
                        if (physical == 1) {
                            notes.erase(std::remove_if(notes.begin(), notes.end(), [&](const midi_grid::Note& n) {
                                return n.pattern == pattern && n.start >= newEnd;
                            }), notes.end());
                            for (auto& n : notes) if (n.pattern == pattern) {
                                n.length = std::min(n.length, std::max(1, newEnd - n.start));
                                if (n.durationMicro > 0)
                                    n.durationMicro = std::min(n.durationMicro, std::max(1, (newEnd - n.start) * 16 - n.fine));
                            }
                        } else if (newBars > oldBars) {
                            std::vector<midi_grid::Note> copies;
                            for (const auto& n : notes) if (n.pattern == pattern && n.start + oldEnd < newEnd) {
                                auto copy = n;
                                copy.id = midiEditor.nextId++;
                                copy.start += oldEnd;
                                copy.selected = false;
                                copies.push_back(copy);
                            }
                            notes.insert(notes.end(), copies.begin(), copies.end());
                        }
                        publishMidi();
                    }
                    // Mirror the transformation for legacy step patterns, too.
                    if (physical == 1) {
                        historySteps[size_t(pattern)].reset();
                        for (auto& padSteps : patterns[size_t(pattern)])
                            for (int step = std::min(16, newBars * 16); step < 16; ++step)
                                padSteps[size_t(step)].store(0);
                    }
                    bars.store(newBars);
                    gridCursor.store(std::min(gridCursor.load(), newEnd - 1));
                    break;
                }
                case 5: // SHIFT+Pad6: stretch note positions and durations to half speed
                case 6: { // SHIFT+Pad7: squeeze note positions and durations to double speed
                    const int pattern = activePattern.load();
                    auto& bars = sequenceBars[size_t(pattern)];
                    const int oldBars = std::clamp(bars.load(), 1, 256);
                    const int newBars = physical == 5 ? std::min(16, oldBars * 2)
                                                       : std::max(1, (oldBars + 1) / 2);
                    const int maxMicro = newBars * sequenceBarTicks(pattern);
                    {
                        std::lock_guard<std::mutex> lock(editMutex);
                        midiEditor.checkpoint();
                        for (auto& n : midiEditor.notes) if (n.pattern == pattern) {
                            const int64_t oldStart = int64_t(n.start) * 16 + n.fine;
                            const int64_t oldDuration = n.durationMicro > 0 ? n.durationMicro : n.length * 16;
                            const int64_t start = physical == 5 ? oldStart * 2 : oldStart / 2;
                            const int64_t duration = physical == 5 ? oldDuration * 2 : std::max<int64_t>(1, oldDuration / 2);
                            const int boundedStart = int(std::clamp<int64_t>(start, 0, maxMicro - 1));
                            n.start = boundedStart / 16;
                            n.fine = boundedStart % 16;
                            n.durationMicro = int(std::clamp<int64_t>(duration, 1, maxMicro - boundedStart));
                            n.length = std::max(1, (n.durationMicro + 15) / 16);
                        }
                        publishMidi();
                    }
                    bars.store(newBars);
                    gridCursor.store(std::min(gridCursor.load(), newBars * (sequenceBarTicks(pattern) / 16) - 1));
                    break;
                }
                case 9: recordQuantizeEnabled.store(!recordQuantizeEnabled.load()); break; // SHIFT+Pad10
                case 11: // SHIFT+SONG
                    if (page.load() == 7 && !editTakeActive()) {
                        stopClassicSong();
                        classicSongView = SongView::List;
                        classicSongField = 0;
                        classicSongStatus.clear();
                        classicSongOpen.store(true);
                    } else page.store(7);
                    break;
                case 12:
                    if (page.load() == 0) trimSelectedSample();
                    else if (page.load() == 7) {
                        arrangerCutTool = !arrangerCutTool;
                        cutStatus = juce::String();
                        playlistLoopEditing.store(false);
                        playlistMoving.store(false);
                        arrangerLoopEditing.store(false);
                    } else if (page.load() == 2) {
                        gridSelecting.store(false);
                        gridTool.store(gridTool.load() == gridCutTool ?
                            (gridMode.load() ? gridDrawTool : 0) : gridCutTool);
                    } else { page.store(1); editTab.store(0); editControl.store(0); }
                    break;
                case 13: {
                    std::lock_guard<std::mutex> lock(editMutex);
                    if (page.load() == 2) prunePianoPadSelection();
                    const int pattern = activePattern.load();
                    if (page.load() == 2 && !editTakeActive() && std::any_of(midiEditor.notes.begin(),
                        midiEditor.notes.end(), [pattern](const auto& note) {
                            return note.pattern == pattern && note.selected;
                        })) {
                        timeCorrectGrid = midiEditor.quantizeTicks != 0 ? midiEditor.quantizeTicks : lastRecordGridTicks;
                        timeCorrectPattern = pattern;
                    } else setRecordGridTicks(midiEditor.quantizeTicks ? 0 : lastRecordGridTicks);
                    break;
                }
                case 14:
                    if (page.load() == 7) arrangerStretchTool = !arrangerStretchTool;
                    else { page.store(1); editTab.store(7); editControl.store(0); }
                    break;
                case 15: if (page.load() != 4) projectReturnPage = page.load();
                    scanProjects(); page.store(4);
                    if (projectPreviewEnabled.load()) requestProjectPreview();
                    break; // PROJECTS
                default: break;
            }
            return;
        }
        if ((kind == 0x80 || (kind == 0x90 && event.midi.value == 0)) &&
            shiftedPadConsumed[physical].exchange(false)) return;
        if (kind == 0x90 && event.midi.value) {
            physicalPadBank[physical].store(activeBank.load());
            const unsigned pad = physical + unsigned(activeBank.load()) * 16u;
            if (page.load() == 3 && !std::atomic_load(&sequenceInstruments[size_t(activePattern.load())]))
                selectPadMixerPad(int(pad));
            else selectedPad.store(int(pad));
            // In either sequencer grid, tapping a physical pad selects every
            // existing note for that pad in the active sequence. Selection is
            // editing state only: retain the usual pad audition/record path.
            if (page.load() == 2 && !sequenceSelector.load()) {
                std::lock_guard<std::mutex> lock(editMutex);
                const int pattern = activePattern.load();
                if (gridShowsPad(int(pad))) {
                    for (auto& note : midiEditor.notes)
                        note.selected = note.pattern == pattern && note.lane == int(pad);
                    if (gridMode.load() && pianoVisiblePads.any()) pianoTargetPad = int(pad);
                    gridSelecting.store(false);
                    publishMidi();
                }
            }
            padVelocity[pad].store(unsigned(event.midi.value), std::memory_order_relaxed);
            held[pad].store(true, std::memory_order_release);
            const bool usesInstrument = bool(std::atomic_load(&sequenceInstruments[size_t(activePattern.load())]));
            const int notePitch = usesInstrument ? instrumentPadPitch(pad) : midi_grid::drum_key_for_pad(int(pad));
            triggerPitch[pad].store(usesInstrument ? -notePitch - 1 : 60, std::memory_order_relaxed);
            const unsigned previous = trigger[pad].load(std::memory_order_relaxed);
            const unsigned strike = ((previous >> 8) + 1u) << 8 | unsigned(event.midi.value);
            if (recording.load(std::memory_order_relaxed) && playing.load(std::memory_order_relaxed) &&
                playlistMode.load(std::memory_order_relaxed))
                midiTakePadTrigger[pad].store(strike, std::memory_order_relaxed);
            trigger[pad].store(strike, std::memory_order_release);
            recordedRepeatDivision[pad] = activeNoteRepeatDivision();
            if (recording.load() && playing.load() &&
                (sequenceRecordReady.load(std::memory_order_acquire) ||
                 countInGraceWindow.load(std::memory_order_acquire) ||
                 !countInEnabled.load(std::memory_order_relaxed)) &&
                recordedRepeatDivision[pad] == 0) {
                recordPadNote(pad, notePitch, unsigned(event.midi.value));
            }
        } else if (kind == 0x80 || kind == 0x90) {
            const unsigned pad = physical + unsigned(physicalPadBank[physical].load()) * 16u;
            held[pad].store(false, std::memory_order_release);
            if (recordedNoteId[pad] != 0) {
                std::lock_guard<std::mutex> lock(editMutex);
                const int id = recordedNoteId[pad];
                recordedNoteId[pad] = 0;
                const uint64_t now = midiRenderTick.load(std::memory_order_relaxed);
                const int elapsedMicro = int(std::clamp<uint64_t>(
                    now - recordedStartTick[pad], 1, std::max(1, recordedDurationLimit[pad])));
                // A held note may span many bars; the previous 1024-tick cap
                // silently truncated it after four bars.
                int length = std::clamp((elapsedMicro + 8) / 16, 1, midi_grid::max_record_microticks / 16);
                for (auto& note : midiEditor.notes) if (note.id == id) {
                    midiEditor.checkpoint(); // preserve length edit in undo history
                    note.length = length;
                    // Preserve exact held-note duration, including unquantized
                    // releases. A coarse grid length alone loses microtiming.
                    note.durationMicro = elapsedMicro;
                    if (recordedNoteClip[pad]) {
                        const int64_t noteEnd = int64_t(note.start) * 16 + note.fine + note.durationMicro;
                        extendArrangerMidiClip(recordedNoteClip[pad], note.pattern, noteEnd,
                            midiAbsoluteTick.load(std::memory_order_relaxed));
                    }
                    break;
                }
                publishMidi();
            }
        }
        return;
    }
    // Bank navigation is global, not dependent on the currently open page.
    // Process the press edge once, before page-specific handlers can consume it.
    if (is_button(event.input, SurfaceButton::PadBank)) {
        if (event.input.pressed && page.load() == 3 && arrangerMixerOpen.load()) {
            activeBank.store((activeBank.load() + 1) % 2);
            return;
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
        return;
    }
    if (is_button(event.input, SurfaceButton::Shift)) {
        shiftHeld.store(event.input.pressed);
        if (!event.input.pressed && padCopyActive) finishPadCopy();
        if (!event.input.pressed && seqLongPressArmed) seqLongPressArmed = false;
        return;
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
        return;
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
            is_button(event.input, SurfaceButton::TopRight)) return;
    }
    if (!event.syncing && is_control(event.input, SurfaceControl::Wheel) &&
        (noteRepeatActive() || (page.load() == 9 && levelsMode.load() == levelsArpMode))) {
        noteRepeatUsed = true;
        stepRepeatRate(event.input.delta);
        return;
    }
    // Handle both edges before the global pressed-only filter.
    if (is_button(event.input, SurfaceButton::Erase) && (padCopyActive || (page.load()==0 && shiftHeld.load()))) {
        if (event.input.pressed && !padCopyActive && page.load()==0 && shiftHeld.load()) {
            padCopySource = selectedPad.load();
            padCopyDestinations.fill(false);
            padCopyActive = true;
        } else if (!event.input.pressed) finishPadCopy();
        return;
    }
    if (is_control(event.input, SurfaceControl::MainVolume) && !event.syncing)
        master.store(main_volume_gain(event.input.value));
    if (page.load() == 0 && !event.syncing && is_control(event.input, SurfaceControl::K3)) {
        constexpr int range = midi_grid::max_swing - midi_grid::straight_swing;
        swingPercent.store(midi_grid::straight_swing + (int(event.input.value) * range + 63) / 127);
        return;
    }
    // 16 Levels: K1 selects root; K2 selects the scale in Pitch, Scales and Arpeggiator.
    // Controls are consumed here so no unrelated page parameter changes.
    if (page.load() == 9 && !event.syncing && is_control(event.input, SurfaceControl::K1)) {
        levelsRoot.store(std::clamp(int(event.input.value) * 12 / 128, 0, 11));
        return;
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
        return;
    }
    // K3 changes the Scales or Progressions register by whole octaves without changing harmony.
    if (page.load() == 9 && (levelsMode.load() == 0 || levelsMode.load() == 3 || levelsMode.load() == 4 ||
        levelsMode.load() == 5 || levelsMode.load() == levelsArpMode) && !event.syncing && is_control(event.input, SurfaceControl::K3)) {
        levelsOctave.store(std::clamp(int(event.input.value) * 7 / 128 - 3, -3, 3));
        return;
    }
    if (page.load() == 5 && !event.syncing && is_control(event.input, SurfaceControl::K1)) {
        const bool enabled = event.input.value >= 64;
        const bool previous = browserAutoPreview.exchange(enabled);
        if (previous && !enabled) {
            // Stop the last automatic audition when switching preview off.
            requestFilePreview();
        }
        return;
    }
    if (page.load() == 4 && !event.syncing && is_control(event.input, SurfaceControl::K1)) {
        const bool enabled = event.input.value >= 64;
        projectPreviewEnabled.store(enabled);
        if (enabled) requestProjectPreview();
        else requestFilePreview();
        return;
    }
    if ((page.load() == 4 || page.load() == 5) && !event.syncing &&
        is_control(event.input, SurfaceControl::K3)) {
        previewVolume.store(float(std::clamp(int(event.input.value), 0, 127)) / 127.0f);
        return;
    }
    // Full-screen automation editor owns its controls before Arranger handlers.
    if (page.load() == 7 && automationEditorOpen) {
        auto clip = std::find_if(insertAutomationClips.begin(), insertAutomationClips.end(),
            [&](const InsertAutomationClip& c) { return c.id == selectedInsertAutomationClip; });
        if (clip == insertAutomationClips.end()) { automationEditorOpen = false; return; }
        auto matches = [&](const InsertAutomationPoint& p) {
            return p.channel == clip->channel && p.slot == clip->slot &&
                p.parameter == clip->parameter && p.tick >= clip->start && p.tick < clip->end;
        };
        std::vector<int64_t> ticks;
        for (const auto& p : insertAutomationPoints) if (matches(p)) ticks.push_back(p.tick);
        std::sort(ticks.begin(), ticks.end());
        ticks.erase(std::unique(ticks.begin(), ticks.end()), ticks.end());
        auto focus = std::find(ticks.begin(), ticks.end(), selectedAutomationPointTick);
        if (focus == ticks.end() && !ticks.empty()) selectedAutomationPointTick = ticks.front();
        if (event.input.kind == SurfaceInput::Kind::Button && !event.input.pressed) return;
        // Replace-record is exclusive to the full-screen automation editor.
        // The Arranger Mixer EQ/Compressor editor retains its original
        // SeqRecord path, which arms insert automation and lights the REC LED.
        if (is_button(event.input, SurfaceButton::SeqRecord)) {
            const bool starting = !automationEditorReplaceRecording;
            automationEditorReplaceRecording = starting;
            recording.store(starting, std::memory_order_release);
            insertAutomationArmed = false; // Never create another automation clip or MIDI take.
            automationEditorLastWriteTick = -1;
            automationEditorFader = -1;
            if (starting && !playing.load(std::memory_order_acquire)) {
                playlistMode.store(true);
                midiAbsoluteTick.store(clip->start);
                midiTick.store(int(clip->start % projectBarTicks()));
                playing.store(true, std::memory_order_release);
            }
            return;
        }
        // Transport remains accessible inside the full-screen automation editor.
        // Resume from the current song position rather than restarting the take.
        if (is_button(event.input, SurfaceButton::Play)) {
            if (playing.load(std::memory_order_acquire)) {
                playing.store(false, std::memory_order_release);
            } else {
                playing.store(true, std::memory_order_release);
            }
            return;
        }
        if (is_button(event.input, SurfaceButton::Stop)) {
            playing.store(false, std::memory_order_release);
            recording.store(false, std::memory_order_release);
            insertAutomationArmed = false;
            automationEditorReplaceRecording = false;
            automationEditorLastWriteTick = -1;
            stopGeneration.fetch_add(1, std::memory_order_release);
            return;
        }
        if (is_button(event.input, SurfaceButton::TopLeft) || is_button(event.input, SurfaceButton::Seq)) {
            automationEditorOpen = false;
            automationEditorReplaceRecording = false;
            recording.store(false, std::memory_order_release);
            return;
        }
        if (is_button(event.input, SurfaceButton::TopRight) && shiftHeld.load()) {
            insertAutomationPoints.erase(std::remove_if(insertAutomationPoints.begin(), insertAutomationPoints.end(),
                [&](const InsertAutomationPoint& p) { return matches(p) && p.tick == selectedAutomationPointTick; }),
                insertAutomationPoints.end());
            selectedAutomationPointTick = -1; return;
        }
        // Encoder is unbounded: one detent per point, not 127 absolute MIDI positions.
        if (is_control(event.input, SurfaceControl::Wheel) && !event.syncing && !ticks.empty()) {
            const auto it = std::find(ticks.begin(), ticks.end(), selectedAutomationPointTick);
            const int index = it == ticks.end() ? 0 : int(it - ticks.begin());
            selectedAutomationPointTick = ticks[size_t(std::clamp(index + event.input.delta, 0, int(ticks.size())-1))];
            return;
        }
        if (is_button(event.input, SurfaceButton::WheelPush)) {
            // Add a point halfway between selected point and the next point.
            const auto it = std::find(ticks.begin(), ticks.end(), selectedAutomationPointTick);
            if (it != ticks.end() && std::next(it) != ticks.end()) {
                const int64_t next = *std::next(it), middle = *it + (next - *it)/2;
                if (middle > *it) {
                    const auto source = std::find_if(insertAutomationPoints.begin(), insertAutomationPoints.end(),
                        [&](const InsertAutomationPoint& p) { return matches(p) && p.tick == *it; });
                    if (source != insertAutomationPoints.end()) {
                        auto point = *source; point.tick = middle;
                        insertAutomationPoints.push_back(point); selectedAutomationPointTick = middle;
                    }
                }
            }
            return;
        }
        if (!event.syncing && event.input.kind == SurfaceInput::Kind::Control) {
            const int value = std::clamp(int(event.input.value), 0, 127);
            if (is_control(event.input, SurfaceControl::K3)) {
                const int d = automationEditorK3 < 0 ? 0 : value-automationEditorK3;
                automationEditorK3=value;
                automationEditorZoom=std::clamp(automationEditorZoom+d,0,7); return;
            }
            if (is_control(event.input, SurfaceControl::K2)) {
                const int d = automationEditorK2 < 0 ? 0 : value-automationEditorK2;
                automationEditorK2=value;
                if (!ticks.empty() && d) {
                    const auto it = std::find(ticks.begin(), ticks.end(), selectedAutomationPointTick);
                    const int index = it == ticks.end() ? 0 : int(it-ticks.begin());
                    selectedAutomationPointTick=ticks[size_t(std::clamp(index+d,0,int(ticks.size())-1))];
                }
                return;
            }
            if (is_control(event.input, SurfaceControl::K1)) {
                const int d = automationEditorK1 < 0 ? 0 : value-automationEditorK1;
                automationEditorK1=value;
                if (d) {
                    const int64_t step = shiftHeld.load() ? 1 : 16;
                    for (auto& point : insertAutomationPoints) if (matches(point) && point.tick == selectedAutomationPointTick) {
                        const int64_t next = std::clamp<int64_t>(point.tick+int64_t(d)*step,clip->start,clip->end-1);
                        if (std::none_of(insertAutomationPoints.begin(),insertAutomationPoints.end(),
                            [&](const InsertAutomationPoint& other) { return &other != &point && matches(other) && other.tick == next; })) {
                            point.tick=next; selectedAutomationPointTick=next;
                        }
                        break;
                    }
                }
                return;
            }
            if (is_control(event.input, SurfaceControl::Fader)) {
                const int d = automationEditorFader < 0 ? 0 : value-automationEditorFader;
                automationEditorFader=value;
                if (automationEditorReplaceRecording) {
                    writeAutomationEditorReplacePoint(midiAbsoluteTick.load(std::memory_order_acquire),
                        float(value) / 127.f);
                    return;
                }
                for (auto& point : insertAutomationPoints) if (matches(point) && point.tick == selectedAutomationPointTick) {
                    // SHIFT+slider: fine relative adjustment, 0.1% per MIDI step.
                    point.value=shiftHeld.load() ? std::clamp(point.value+float(d)*0.001f,0.f,1.f)
                                                 : float(value)/127.f;
                    break;
                }
                return;
            }
        }
        return;
    }
    // Selected automation clip editor: K2 steps through points; SHIFT+K2
    // deletes the focused point. This takes precedence over track-color/follow.
    if (page.load() == 7 && selectedInsertAutomationClip && !event.syncing &&
        is_control(event.input, SurfaceControl::K2)) {
        const int value = std::clamp(int(event.input.value), 0, 127);
        const int delta = automationK2Last < 0 ? 0 : value - automationK2Last;
        automationK2Last = value;
        auto clip = std::find_if(insertAutomationClips.begin(), insertAutomationClips.end(),
            [&](const InsertAutomationClip& c) { return c.id == selectedInsertAutomationClip; });
        if (clip == insertAutomationClips.end()) return;
        std::vector<int64_t> ticks;
        for (const auto& p : insertAutomationPoints)
            if (p.channel == clip->channel && p.slot == clip->slot &&
                p.parameter == clip->parameter && p.tick >= clip->start && p.tick < clip->end)
                ticks.push_back(p.tick);
        std::sort(ticks.begin(), ticks.end());
        ticks.erase(std::unique(ticks.begin(), ticks.end()), ticks.end());
        if (ticks.empty()) { selectedAutomationPointTick = -1; return; }
        auto pos = std::find(ticks.begin(), ticks.end(), selectedAutomationPointTick);
        const int index = pos == ticks.end() ? 0 : int(pos - ticks.begin());
        selectedAutomationPointTick = ticks[size_t(std::clamp(index + (delta > 0 ? 1 : delta < 0 ? -1 : 0), 0, int(ticks.size()) - 1))];
        if (shiftHeld.load() && delta) {
            insertAutomationPoints.erase(std::remove_if(insertAutomationPoints.begin(), insertAutomationPoints.end(),
                [&](const InsertAutomationPoint& p) { return p.channel == clip->channel &&
                    p.slot == clip->slot && p.parameter == clip->parameter &&
                    p.tick == selectedAutomationPointTick; }), insertAutomationPoints.end());
            selectedAutomationPointTick = -1;
        }
        return;
    }
    // K3 trims the right edge; SHIFT+K3 trims the left edge. Points outside
    // the region remain stored but are not played until the edge is restored.
    if (page.load() == 7 && selectedInsertAutomationClip && !event.syncing &&
        is_control(event.input, SurfaceControl::K3)) {
        const int value = std::clamp(int(event.input.value), 0, 127);
        const int delta = automationK3Last < 0 ? 0 : value - automationK3Last;
        automationK3Last = value;
        auto clip = std::find_if(insertAutomationClips.begin(), insertAutomationClips.end(),
            [&](const InsertAutomationClip& c) { return c.id == selectedInsertAutomationClip; });
        if (clip != insertAutomationClips.end() && delta) {
            constexpr int64_t step = 64;
            if (shiftHeld.load()) clip->start = std::clamp<int64_t>(clip->start + int64_t(delta)*step, 0, clip->end - 1);
            else clip->end = std::max<int64_t>(clip->start + 1, clip->end + int64_t(delta)*step);
        }
        return;
    }
    // SHIFT+K2 cycles the selected Arranger track color without changing follow mode.
    if (page.load() == 7 && !event.syncing && shiftHeld.load() &&
        is_control(event.input, SurfaceControl::K2)) {
        const int value = std::clamp(int(event.input.value), 0, 127);
        if (arrangerFollowK2Last >= 0 && value != arrangerFollowK2Last) {
            const int track = playlistTrack.load();
            if (track >= arrangerTrackCount) return;
            const int previous = playlistTrackColors[size_t(track)].load();
            playlistTrackColors[size_t(track)].store((previous + (value > arrangerFollowK2Last ? 1 : 11)) % 12);
        }
        arrangerFollowK2Last = value;
        return;
    }
    // Clockwise enables follow. Counterclockwise disables it.
    // K2 reports absolute positions, so repeated values have no effect.
    if (page.load() == 7 && !event.syncing &&
        is_control(event.input, SurfaceControl::K2)) {
        const int value = std::clamp(int(event.input.value), 0, 127);
        if (arrangerFollowK2Last >= 0 && value != arrangerFollowK2Last) {
            const bool enabled = value > arrangerFollowK2Last;
            if (enabled == arrangerFollowPlayhead.load()) {
                arrangerFollowK2Last = value;
                return;
            }
            arrangerFollowPlayhead.store(enabled);
            // Freeze the visible bar on disable, rather than jumping to the
            // edit cursor's previous position.
            if (!enabled && playing.load(std::memory_order_relaxed))
                playlistCursorBar.store(std::max(0, int(midiAbsoluteTick.load(std::memory_order_relaxed) / projectBarTicks())));
        }
        arrangerFollowK2Last = value;
        return;
    }
    // A selected automation region uses K1 for horizontal movement. Its points
    // move with the region so audible playback follows the visible timeline.
    if (page.load() == 7 && selectedInsertAutomationClip && !event.syncing &&
        is_control(event.input, SurfaceControl::K1)) {
        const int value = std::clamp(int(event.input.value), 0, 127);
        const int delta = automationK1Last < 0 ? 0 : value - automationK1Last;
        automationK1Last = value;
        auto it = std::find_if(insertAutomationClips.begin(), insertAutomationClips.end(),
            [&](const InsertAutomationClip& c) { return c.id == selectedInsertAutomationClip; });
        if (it != insertAutomationClips.end() && delta) {
            constexpr int64_t step = 64;
            const int64_t offset = std::max<int64_t>(-it->start, int64_t(delta) * step);
            it->start += offset;
            it->end += offset;
            for (auto& point : insertAutomationPoints)
                if (point.channel == it->channel && point.slot == it->slot &&
                    point.parameter == it->parameter &&
                    point.tick >= it->start - offset && point.tick < it->end - offset)
                    point.tick += offset;
        }
        return;
    }
    // Playlist clip controls: K1 fade, K3 right trim, SHIFT+K3 left trim.
    // Trim at 1/64-note resolution (64 ticks); never change pad/mixer gains.
    if (page.load() == 7 && !event.syncing &&
        (is_control(event.input, SurfaceControl::K1) ||
         is_control(event.input, SurfaceControl::K3))) {
        const auto selected = playlistSelected.load();
        if (const auto* existing = playlist.find(selected)) {
            auto c = *existing;
            const int64_t value = std::clamp<int64_t>(event.input.value, 0, 127);
            constexpr int64_t trimStep = 64; // 1/64 note at 4096 ticks/bar
            if (is_control(event.input, SurfaceControl::K1) && shiftHeld.load())
                c.fadeOut = value * c.length / 254;
            else if (is_control(event.input, SurfaceControl::K1))
                c.fadeIn = value * c.length / 254;
            else if (c.kind == opensampl_playlist::Kind::Audio && arrangerStretchTool) {
                using namespace opensampl_playlist;
                const double sourceDuration = double(c.length) * c.playbackRate;
                const bool anchorRight = shiftHeld.load();
                const int64_t shortest = std::max<int64_t>(1, int64_t(std::ceil(sourceDuration / maxAudioRate - 1e-9)));
                const int64_t longest = int64_t(std::floor(sourceDuration / minAudioRate + 1e-9));
                const int64_t limit = anchorRight ? std::min(longest, c.position + c.length) : longest;
                if (limit < shortest) return;
                const double ratio = std::exp2(double(value - 64) / 32.0);
                const auto length = std::clamp<int64_t>(std::llround(sourceDuration * ratio), shortest, limit);
                if (!stretchAudioClip(c, length, anchorRight)) return;
            } else if (c.kind == opensampl_playlist::Kind::Audio &&
                       (c.playbackRate != 1.0 || c.sourceFraction != 0.0)) {
                if (shiftHeld.load()) {
                    const auto before = c.loop ? c.length : int64_t(std::floor(
                        (double(c.sourceOffset) + c.sourceFraction) / c.playbackRate));
                    const auto earliest = std::max(-c.position, -before);
                    const auto delta = earliest + value * (c.length - 1 - earliest) / 127;
                    if (playlist.trimLeft(selected, delta)) publishPlaylist();
                } else {
                    const auto maxLength = c.loop ? std::max<int64_t>(c.length, 16 * projectBarTicks())
                        : int64_t(std::floor((double(c.sourceLength - c.sourceOffset) - c.sourceFraction) / c.playbackRate + 1e-6));
                    if (maxLength > 0 && playlist.resizeRight(selected, 1 + value * (maxLength - 1) / 127))
                        publishPlaylist();
                }
                return;
            } else if (shiftHeld.load()) {
                // The right edge remains fixed; moving the left edge also
                // advances the source offset so copies retain the trimmed part.
                const int64_t right = c.position + c.length;
                const int64_t sourceEnd = c.sourceOffset + c.length;
                const int64_t maxOffset = std::max<int64_t>(0, sourceEnd - trimStep);
                const int64_t steps = maxOffset / trimStep;
                const int64_t newOffset = (value * steps / 127) * trimStep;
                const int64_t newLength = sourceEnd - newOffset;
                const int64_t newPosition = right - newLength;
                if (newPosition >= 0 && newOffset < c.sourceLength && newLength > 0 &&
                    (c.loop || newOffset + newLength <= c.sourceLength)) {
                    c.position = newPosition;
                    c.sourceOffset = newOffset;
                    c.length = newLength;
                }
            } else {
                const int64_t maxLength = c.loop ? std::max<int64_t>(c.sourceLength, 16 * projectBarTicks())
                                                 : c.sourceLength - c.sourceOffset;
                const int64_t steps = std::max<int64_t>(1, maxLength / trimStep);
                c.length = std::min<int64_t>(maxLength,
                    (1 + value * (steps - 1) / 127) * trimStep);
            }
            c.fadeIn = std::min(c.fadeIn, c.length);
            c.fadeOut = std::min(c.fadeOut, c.length - c.fadeIn);
            if (playlist.update(selected, c)) publishPlaylist();
        }
        return;
    }
    // Mixer fader: absolute 0..127. In an FX detail editor it adjusts the
    // encoder-selected parameter; on the mixer it controls channel volume.
    // Scope this before the existing K1/K2/K3 handlers so the fader cannot
    // accidentally change insert type, pan, or another screen's zoom.
    if (page.load() == 3 && !event.syncing &&
        is_control(event.input, SurfaceControl::Fader)) {
        const float position = float(std::clamp(int(event.input.value), 0, 127)) / 127.f;
        if (arrangerMixerOpen.load() || instrumentInsertsVisible()) {
            const int channel = mixerInsertEditorChannel();
            if (channel == flexerMixerChannel) {
                arrangerFlexerMix.store(position);
                return;
            }
            if (mixerInsertEditorOpen() && arrangerFxDetailOpen.load()) {
                const bool input = channel == 32;
                const size_t ch = mixerInsertEditorIndex(channel);
                const size_t fx = size_t(std::clamp((input ? arrangerInputFxSlot : arrangerChannelFxSlot).load(), 0, inputSlotCount - 1));
                const int type = input ? arrangerInputFxType[fx].load() : arrangerChannelFxType[ch][fx].load();
                const int index = std::clamp(arrangerFxParameter.load(), 0,
                    opensampl_fx::arrangerParameterCount(type) - 1);
                std::atomic<float>* target = nullptr;
                if (type == 9 && index < 20)
                    target = &arrangerEq6Params[input ? 33 : ch][fx][size_t(index)];
                else if (index == 0) target = input ? &arrangerInputFxAmount[fx] : &arrangerChannelFxAmount[ch][fx];
                else if (index == 1) target = input ? &arrangerInputFxMix[fx] : &arrangerChannelFxMix[ch][fx];
                else if (opensampl_fx::isAdvancedArrangerEffect(type))
                    target = &arrangerAdvancedParams[input ? 33 : ch][fx][size_t(index - 2)];
                else if (type == 2 && index - 2 < 5)
                    target = &arrangerCompressorParams[input ? 33 : ch][fx][size_t(index - 2)];
                else if (type == opensampl_fx::arrangerPitchEffect && index < 6)
                    target = &arrangerPitchParams[input ? 33 : ch][fx][size_t(index - 2)];
                else if ((type == 5 || type == 6 || type == 7) && index - 2 < 3)
                    target = &arrangerTimeFxParams[input ? 33 : ch][fx][size_t(index - 2)];
                if (target) {
                    if (type == opensampl_fx::arrangerPitchEffect) {
                        const float previous = target->load();
                        const float value = opensampl_pitch::panelControl(index, position, previous);
                        if (value != previous) {
                            target->store(value);
                            captureInsertAutomation(channel, int(fx), index, value);
                        }
                    } else {
                        target->store(position);
                        captureInsertAutomation(channel, int(fx), index, position);
                    }
                }
            } else if (!mixerInsertEditorOpen()) {
                const float gain = opensampl_fader::gain(position);
                if (routing::isBus(channel)) arrangerBusGain[size_t(channel - routing::firstMixerBus)].store(gain);
                else setMixerAutomation(channel, Volume, gain * .5f, true);
            }
        } else if (mixerInserts.load() && insertDetail.load()) {
            const size_t pad = size_t(std::clamp(selectedPad.load(), 0, 127));
            const size_t slot = size_t(std::clamp(insertSlot.load(), 0, padInsertSlots - 1));
            const int type = insertType[pad][slot].load();
            const int index = opensampl_knob_fx::externalInsertType(type) ? 1 :
                std::clamp(insertParameter.load(), 0, opensampl_fx::padParameterCount(type) - 1);
            setPadInsertParameter(unsigned(pad), unsigned(slot), index, position, false);
        } else if (!mixerInserts.load()) {
            const size_t pad = size_t(std::clamp(selectedPad.load(), 0, 127));
            slots[pad].gain.store(opensampl_fader::gain(position));
            captureSoundKitPad(activePattern.load(), unsigned(pad));
            typedDrumParametersDirty.store(true, std::memory_order_release);
        }
        return;
    }
    if (page.load() == 3 && !arrangerMixerOpen.load() && !instrumentInsertsVisible() && mixerInserts.load() && insertDetail.load() &&
        !event.syncing && (is_control(event.input, SurfaceControl::K1) || is_control(event.input, SurfaceControl::K2))) {
        const auto pad = unsigned(std::clamp(selectedPad.load(), 0, 127));
        const auto slot = unsigned(std::clamp(insertSlot.load(), 0, padInsertSlots - 1));
        const float value = float(event.input.value) / 127.f;
        const bool first = is_control(event.input, SurfaceControl::K1);
        if (opensampl_knob_fx::externalInsertType(insertType[pad][slot].load())) {
            if (!first) setPadInsertParameter(pad, slot, 1, value, false);
            return;
        }
        if (insertType[pad][slot].load() == 15) {
            if (!first && shiftHeld.load()) {
                if (insertMix[pad][slot].exchange(value) != value) capturePadInserts(pad);
                return;
            }
            const int selected = insertParameter.load();
            const int band = selected >= 18 ? (selected == 18 ? 0 : 5) : selected / 3;
            setPadInsertParameter(pad, slot, band * 3 + (first ? 0 : 1), value, false);
        } else setPadInsertParameter(pad, slot, first ? 0 : 1, value, false);
        return;
    }
    // Insert detail K3 selects one of four factory presets for the current
    // effect. A preset changes only the selected pad/slot, not other inserts.
    if (page.load()==3 && !arrangerMixerOpen.load() && !instrumentInsertsVisible() && mixerInserts.load() && insertDetail.load() &&
        !event.syncing && is_control(event.input, SurfaceControl::K3)) {
        const size_t pad=size_t(std::clamp(selectedPad.load(),0,127));
        const size_t slot=size_t(std::clamp(insertSlot.load(),0,padInsertSlots-1));
        const int raw = insertType[pad][slot].load();
        if (opensampl_knob_fx::externalInsertType(raw)) return;
        if (opensampl_fx::extendedPadEffect(raw)) {
            const int selected = std::clamp(insertParameter.load(), 0, opensampl_fx::padParameterCount(raw) - 1);
            setPadInsertParameter(unsigned(pad), unsigned(slot), selected, float(event.input.value) / 127.f, false);
            return;
        }
        const int type=std::clamp(raw,0,17);
        const int preset=std::clamp(int(event.input.value)*(type==15 ? 8 : 4)/128,0,type==15 ? 7 : 3);
        if (insertPresetIndex[pad][slot].load()!=preset) {
            const auto& p=factoryPreset(type,std::min(preset,3));
            insertAmount[pad][slot].store(p.amount);
            insertMix[pad][slot].store(p.mix);
            for (int i=0;i<6;++i) insertExtra[pad][slot][size_t(i)].store(p.extra[i]);
            if (type==15) applyEq6Preset(eq6Params[pad][slot], preset);
            insertPresetIndex[pad][slot].store(preset);
            capturePadInserts(unsigned(pad));
        }
        return;
    }
    // Dedicated insert editors own their knobs before the slot type selector.
    if (page.load() == 3 && (arrangerMixerOpen.load() || instrumentInsertsVisible()) && mixerInsertEditorOpen() &&
        arrangerFxDetailOpen.load() && !event.syncing) {
        const int selected = std::clamp(mixerInsertEditorChannel(), 0, instrumentFxChannel);
        const bool input = selected == 32;
        const size_t channel = mixerInsertEditorIndex(selected);
        const size_t fx = size_t(std::clamp((input ? arrangerInputFxSlot : arrangerChannelFxSlot).load(), 0, inputSlotCount - 1));
        const int type = input ? arrangerInputFxType[fx].load() : arrangerChannelFxType[channel][fx].load();
        if ((selected < arrangerTrackCount || selected == 33) && opensampl_knob_fx::externalInsertType(type)) {
            if (is_control(event.input, SurfaceControl::K2))
                arrangerChannelFxMix[channel][fx].store(event.input.value / 127.f);
            if (is_control(event.input, SurfaceControl::K1) || is_control(event.input, SurfaceControl::K2) ||
                is_control(event.input, SurfaceControl::K3)) return;
        }
        if (type == opensampl_fx::arrangerTapeEffect && shiftHeld.load() && is_control(event.input, SurfaceControl::K3)) {
            const int index = int(event.input.value) * 4 / 128;
            const int target = (selected * inputSlotCount + int(fx)) * opensampl_fx::arrangerEffectCount + type;
            if (target != arrangerPresetTarget || index != arrangerPresetIndex) {
                arrangerPresetTarget = target;
                arrangerPresetIndex = (index + 3) % 4;
                applyArrangerPreset(selected, int(fx), type);
            }
            return;
        }
        const bool basicPanel = type == 1 || (type >= 3 && type <= 8);
        if (basicPanel && !shiftHeld.load()) {
            const int knob = is_control(event.input, SurfaceControl::K1) ? 0 :
                is_control(event.input, SurfaceControl::K2) ? 1 :
                is_control(event.input, SurfaceControl::K3) ? 2 : -1;
            if (knob >= 0) {
                const int parameter = arrangerFxParameter.load() / 3 * 3 + knob;
                if (parameter >= opensampl_fx::arrangerParameterCount(type)) return;
                const float position = float(event.input.value) / 127.f;
                auto& target = parameter == 0 ? (input ? arrangerInputFxAmount[fx] : arrangerChannelFxAmount[channel][fx]) :
                    parameter == 1 ? (input ? arrangerInputFxMix[fx] : arrangerChannelFxMix[channel][fx]) :
                    arrangerTimeFxParams[input ? 33 : channel][fx][size_t(parameter - 2)];
                target.store(position);
                arrangerFxParameter.store(parameter);
                captureInsertAutomation(selected, int(fx), parameter, position);
                return;
            }
        }
        if (type == int(opensampl_input_fx::Type::Eq6)) {
            const bool shifted = shiftHeld.load();
            const float value = float(std::clamp(int(event.input.value), 0, 127)) / 127.f;
            const int active = std::clamp(arrangerFxParameter.load(), 0, 19);
            const int band = active == 18 ? 0 : active == 19 ? 5 : active / 3;
            int parameter = -1;
            if (is_control(event.input, SurfaceControl::K1)) parameter = band * 3;
            else if (is_control(event.input, SurfaceControl::K2)) {
                if (shifted) {
                    (input ? arrangerInputFxMix[fx] : arrangerChannelFxMix[channel][fx]).store(value);
                    return;
                }
                parameter = band * 3 + 1;
            } else if (is_control(event.input, SurfaceControl::K3)) {
                if (shifted && band != 0 && band != 5) return;
                parameter = shifted ? (band == 0 ? 18 : 19) : band * 3 + 2;
            }
            if (parameter >= 0) {
                arrangerEq6Params[input ? 33 : channel][fx][size_t(parameter)].store(value);
                arrangerFxParameter.store(parameter);
                captureInsertAutomation(selected, int(fx), parameter, value);
                return;
            }
        } else if (opensampl_fx::isAdvancedArrangerEffect(type)) {
            int knob = -1;
            if (is_control(event.input, SurfaceControl::K1)) knob = 0;
            else if (is_control(event.input, SurfaceControl::K2)) knob = 1;
            else if (is_control(event.input, SurfaceControl::K3)) knob = 2;
            const int count = opensampl_fx::arrangerParameterCount(type);
            const int first = std::clamp(arrangerFxParameter.load(), 0, count - 1) / 3 * 3;
            if (knob >= 0) {
                const int parameter = first + knob;
                if (parameter >= count) return;
                const float value = float(std::clamp(int(event.input.value), 0, 127)) / 127.f;
                if (parameter == 0) (input ? arrangerInputFxAmount[fx] : arrangerChannelFxAmount[channel][fx]).store(value);
                else if (parameter == 1) (input ? arrangerInputFxMix[fx] : arrangerChannelFxMix[channel][fx]).store(value);
                else arrangerAdvancedParams[input ? 33 : channel][fx][size_t(parameter - 2)].store(value);
                arrangerFxParameter.store(parameter);
                captureInsertAutomation(selected, int(fx), parameter, value);
                return;
            }
        } else if (type == opensampl_fx::arrangerPitchEffect) {
            const int knob = is_control(event.input, SurfaceControl::K1) ? 0 :
                is_control(event.input, SurfaceControl::K2) ? 1 :
                is_control(event.input, SurfaceControl::K3) ? 2 : -1;
            if (knob >= 0) {
                const int parameter = opensampl_pitch::panelParameters[size_t(knob + (shiftHeld.load() ? 3 : 0))];
                auto& target = parameter == 0 ? (input ? arrangerInputFxAmount[fx] : arrangerChannelFxAmount[channel][fx]) :
                    parameter == 1 ? (input ? arrangerInputFxMix[fx] : arrangerChannelFxMix[channel][fx]) :
                    arrangerPitchParams[input ? 33 : channel][fx][size_t(parameter - 2)];
                const float previous = target.load();
                const float position = float(std::clamp(int(event.input.value), 0, 127)) / 127.f;
                const float value = opensampl_pitch::panelControl(parameter, position, previous);
                if (value != previous) {
                    target.store(value);
                    arrangerFxParameter.store(parameter);
                    captureInsertAutomation(selected, int(fx), parameter, value);
                }
                return;
            }
        }
    }
    // Hardware K1/K2 are absolute MIDI CC 0..127, not relative wheel deltas.
    // Apply them to the currently selected pad only while the mixer is open.
    if (page.load() == 3 && (arrangerMixerOpen.load() || instrumentInsertsVisible()) && !event.syncing) {
        const int channel=mixerInsertEditorChannel();
        if (channel == flexerMixerChannel) {
            if (is_control(event.input, SurfaceControl::K1))
                arrangerFlexerMix.store(float(std::clamp(int(event.input.value), 0, 127)) / 127.f);
        } else if (mixerInsertEditorOpen() && channel!=32) {
            const size_t ch=mixerInsertEditorIndex(channel), fx=size_t(std::clamp(arrangerChannelFxSlot.load(),0,inputSlotCount-1));
            if (is_control(event.input,SurfaceControl::K3)) {
                if (shiftHeld.load()) arrangerChannelFxAmount[ch][fx].store(float(event.input.value)/127.f);
                else {
                    const int type = opensampl_fx::normalizeArrangerEffect(int(event.input.value) * opensampl_fx::arrangerEffectCount / 128);
                    initializeAdvancedInsert(arrangerChannelFxType[ch][fx].load(), type, arrangerChannelFxAmount[ch][fx],
                        arrangerChannelFxMix[ch][fx], arrangerAdvancedParams[ch][fx].data());
                    if (routing::isBus(channel) && channel >= routing::firstMixerBus + routing::subs &&
                        arrangerChannelFxType[ch][fx].load() != type) arrangerChannelFxMix[ch][fx].store(1.f);
                    selectArrangerInsert(arrangerChannelFxType[ch][fx], arrangerChannelFxBypass[ch][fx], arrangerChannelFxMix[ch][fx], type);
                }
            }
            if (is_control(event.input,SurfaceControl::K2) && shiftHeld.load())
                arrangerChannelFxMix[ch][fx].store(float(event.input.value)/127.f);
        } else if (routing::isBus(channel)) {
            const size_t bus = size_t(channel - routing::firstMixerBus);
            if (is_control(event.input, SurfaceControl::K1)) arrangerBusGain[bus].store(opensampl_fader::gain(float(event.input.value) / 127.f));
            if (is_control(event.input, SurfaceControl::K2)) arrangerBusPan[bus].store((float(event.input.value) - 63.5f) / 63.5f);
        } else if (channel>=0 && channel<arrangerTrackCount) {
            if (is_control(event.input,SurfaceControl::K1)) setMixerAutomation(channel, Volume, opensampl_fader::gain(float(event.input.value) / 127.f) * .5f, true);
            if (is_control(event.input,SurfaceControl::K2)) setMixerAutomation(channel, Pan, float(event.input.value)/127.f, true);
        } else if (channel==32) {
            if (!mixerInsertEditorOpen() && is_control(event.input, SurfaceControl::K3)) {
                if (captureState.load(std::memory_order_acquire) == 0) {
                    const int position = std::clamp(int(event.input.value), 0, 127);
                    const size_t choice = 1 + size_t(position) * (arrangerInputChoices.size() - 1) / 128;
                    arrangerInputSourceRequest.store(int(arrangerInputChoices[choice]), std::memory_order_release);
                }
                return;
            }
            if (is_control(event.input,SurfaceControl::K1)) setMixerAutomation(channel, Volume, opensampl_fader::gain(float(event.input.value) / 127.f) * .5f, true);
            if (is_control(event.input,SurfaceControl::K2)) {
                if (shiftHeld.load()) {
                    const size_t fx=size_t(std::clamp(arrangerInputFxSlot.load(), 0, inputSlotCount - 1));
                    arrangerInputFxMix[fx].store(float(event.input.value)/127.f);
                } else {
                    setMixerAutomation(channel, Pan, float(event.input.value)/127.f, true);
                }
            }
            if (is_control(event.input,SurfaceControl::K3)) {
                const size_t fx=size_t(std::clamp(arrangerInputFxSlot.load(), 0, inputSlotCount - 1));
                if (shiftHeld.load()) arrangerInputFxAmount[fx].store(float(event.input.value)/127.f);
                else {
                    const int type = opensampl_fx::normalizeArrangerEffect(int(event.input.value) * opensampl_fx::arrangerEffectCount / 128);
                    initializeAdvancedInsert(arrangerInputFxType[fx].load(), type, arrangerInputFxAmount[fx],
                        arrangerInputFxMix[fx], arrangerAdvancedParams[33][fx].data());
                    selectArrangerInsert(arrangerInputFxType[fx], arrangerInputFxBypass[fx], arrangerInputFxMix[fx], type);
                }
            }
        } else if (channel==33 && is_control(event.input,SurfaceControl::K1)) {
            setMixerAutomation(channel, Volume, opensampl_fader::gain(float(event.input.value) / 127.f) * .5f, true);
        }
        return;
    }
    if (page.load() == 3 && !event.syncing && !arrangerMixerOpen.load() && !instrumentInsertsVisible()) {
        const size_t selected = size_t(std::clamp(selectedPad.load(), 0, 127));
        if (!mixerInserts.load() && is_control(event.input, SurfaceControl::K1))
            { slots[selected].gain.store(opensampl_fader::gain(float(event.input.value) / 127.f));
            captureSoundKitPad(activePattern.load(), unsigned(selected));
            typedDrumParametersDirty.store(true, std::memory_order_release); }
        else if (!mixerInserts.load() && is_control(event.input, SurfaceControl::K2))
            { slots[selected].pan.store(std::clamp((float(event.input.value) - 63.5f) / 63.5f, -1.0f, 1.0f));
            // The sequencer plays immutable per-sequence pad snapshots.
            // Update the active sequence too, otherwise its old pan overrides
            // the live Pad Mixer control on the next note trigger.
            captureSoundKitPad(activePattern.load(std::memory_order_relaxed), unsigned(selected));
            typedDrumParametersDirty.store(true, std::memory_order_release); }
    }
    // Main trim uses absolute positions, or relative sample frames with SHIFT.
    if (page.load() == 0 && !event.syncing && trimKnob) {
        const unsigned pad = unsigned(std::clamp(selectedPad.load(), 0, 127));
        auto& trimSlot = slots[pad];
        const auto sample = std::atomic_load(&trimSlot.sample);
        if (!sample || sample->frames() < 2) return;
        auto& marker = trimStartKnob ? trimSlot.start : trimSlot.end;
        float position;
        if (shiftHeld.load()) {
            if (previousTrimValue < 0 || previousTrimValue == trimValue) return;
            const int frames = int(sample->frames());
            const int first = trimMarkerFrame(std::clamp(trimSlot.start.load(), 0.f, 1.f), frames, true);
            const int last = std::clamp(trimMarkerFrame(trimSlot.end.load(), frames, false), first + 1, frames);
            const int delta = trimValue - previousTrimValue;
            const int frame = trimStartKnob ? std::clamp(first + delta, 0, last - 1) :
                std::clamp(last + delta, first + 1, frames);
            if (frame == (trimStartKnob ? first : last)) return;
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
        return;
    }
    if (page.load() == 0 && !event.syncing && is_control(event.input, SurfaceControl::Fader)) {
        const auto pad = unsigned(std::clamp(selectedPad.load(), 0, 127));
        const int sequence = activePattern.load();
        auto& slot = slots[pad];
        if (std::atomic_load(&sequenceInstruments[size_t(sequence)])) {
            setInstrumentOutput(size_t(sequence), opensampl_fader::gain(float(event.input.value) / 127.f, 1.f));
            return;
        }
        if (!std::atomic_load(&slot.sample)) return;
        const float gain = opensampl_fader::gain(float(event.input.value) / 127.f);
        if (gain != slot.gain.load()) {
            slot.gain.store(gain);
            captureSoundKitPad(sequence, pad);
            typedDrumParametersDirty.store(true, std::memory_order_release);
        }
        return;
    }
    // Progressions: physical fader sets chord strum spread. It is intentionally
    // scoped to this mode; other screens retain their existing fader behavior.
    if (page.load() == 9 && levelsMode.load() == 5 &&
        is_control(event.input, SurfaceControl::Fader) && !event.syncing) {
        progressionStrum.store(std::clamp(int(event.input.value), 0, 127), std::memory_order_relaxed);
        return;
    }
    // With an automation clip selected, the fader edits the focused point's
    // value instead of changing the Arranger zoom. No recording is required.
    if (page.load() == 7 && selectedInsertAutomationClip && !event.syncing &&
        is_control(event.input, SurfaceControl::Fader)) {
        const auto clip = std::find_if(insertAutomationClips.begin(), insertAutomationClips.end(),
            [&](const InsertAutomationClip& c) { return c.id == selectedInsertAutomationClip; });
        if (clip == insertAutomationClips.end()) return;
        for (auto& p : insertAutomationPoints)
            if (p.channel == clip->channel && p.slot == clip->slot &&
                p.parameter == clip->parameter && p.tick == selectedAutomationPointTick &&
                p.tick >= clip->start && p.tick < clip->end)
                p.value = float(std::clamp(int(event.input.value), 0, 127)) / 127.f;
        return;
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
        return;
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
            return;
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
        if (hasSelectedNotes) return;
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
        return;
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
        return;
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
        return;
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
        return;
    }
    if (page.load()==2 && is_button(event.input, SurfaceButton::WheelPush)) {
        if (!shiftHeld.load() && (gridTool.load() == gridCutTool ||
                                  (gridTool.load() == gridDrawTool && gridMode.load()))) {
            if (!event.input.pressed || editTakeActive()) return;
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
            return;
        }
        if (!event.input.pressed) {
            gridSelecting.store(false);
            return;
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
            return;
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
        return;
    }
    if (event.input.kind != SurfaceInput::Kind::Button || !event.input.pressed) return;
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
            return;
        }
        if (is_button(event.input,SurfaceButton::Mute) || is_button(event.input,SurfaceButton::Seq)) {
            const int channel = arrangerMixerChannel.load();
            if (channel >= arrangerTrackCount && channel < timelineTrackCount) playlistTrack.store(channel);
            arrangerInputInsertsOpen.store(false); arrangerMixerOpen.store(false); page.store(7); return;
        }
        if (is_button(event.input,SurfaceButton::PadFx)) {
            // SHIFT+INSERTS (or INSERTS) opens the selected channel's insert view.
            if (arrangerMixerChannel.load() != flexerMixerChannel) {
                arrangerFxDetailOpen.store(false);
                arrangerInputInsertsOpen.store(!arrangerInputInsertsOpen.load());
            }
            return;
        }
        if (arrangerInputInsertsOpen.load()) {
            if (is_button(event.input, SurfaceButton::WheelPush)) {
                arrangerFxDetailOpen.store(!arrangerFxDetailOpen.load());
                arrangerFxParameter.store(0);
            }
            return;
        }
        if (is_button(event.input,SurfaceButton::TopMiddle)) {
            const int ch=arrangerMixerChannel.load();
            if(ch<32)setMixerAutomation(ch, Mute, !arrangerMuted[size_t(ch)].load(), true);
            else if(ch==32)setMixerAutomation(ch, Mute, !arrangerInputMute.load(), true);
            return;
        }
        if (is_button(event.input,SurfaceButton::TopRight)) {
            const int ch=arrangerMixerChannel.load();
            if(ch<32)setMixerAutomation(ch, Solo, !arrangerSolo[size_t(ch)].load(), true);
            else if(ch==32) {
                if (shiftHeld.load()) arrangerRecordWet.store(!arrangerRecordWet.load());
                else arrangerInputMonitor.store(!arrangerInputMonitor.load());
            }
            return;
        }
        if (is_button(event.input,SurfaceButton::WheelPush)) {
            if (shiftHeld.load() && arrangerMixerChannel.load()==32) {
                const size_t fx=size_t(std::clamp(arrangerInputFxSlot.load(), 0, inputSlotCount - 1));
                arrangerInputFxBypass[fx].store(!arrangerInputFxBypass[fx].load());
            } else arrangerMixerChannel.store(nextArrangerMixerChannel(arrangerMixerChannel.load()));
            return;
        }
    }
    // SONG: SHIFT+wheel push opens typed track setup; wheel chooses, push saves.
    // Editor-side designation only; audio callback integration remains pending.
    if (page.load()==7 && is_button(event.input, SurfaceButton::WheelPush)) {
        if (arrangerLoopEditing.load()) {
            arrangerLoopSelectEnd = !arrangerLoopSelectEnd;
            return;
        }
        if (playlistTrackTypeEditing.exchange(false)) {
            const int track = playlistTrack.load();
            if (track >= arrangerTrackCount) return;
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
            return;
        }
        if (!shiftHeld.load() && arrangerCutTool) {
            cutArrangerAtCursor();
            return;
        }
        if (shiftHeld.load()) {
            if (playlistTrack.load() >= arrangerTrackCount) return;
            if (arrangerAudioSelection && !playlistMoving.load()) {
                const auto ids = audioClipsInCursorBar();
                const auto selected = playlistSelected.load();
                if (std::find(ids.begin(), ids.end(), selected) != ids.end()) {
                    const auto* clip = playlist.find(selected);
                    playlistFineOffset.store(int(clip->position % projectBarTicks()));
                    playlistLoopEditing.store(false);
                    playlistMoving.store(true);
                    return;
                }
            }
            playlistTypeChoice.store(arrangerTrackType(playlistTrack.load()));
            playlistTrackTypeEditing.store(true);
            return;
        }
    }
    if (page.load() == 7 && playlistTrackTypeEditing.load()) {
        if (is_button(event.input, SurfaceButton::Stop)) playlistTrackTypeEditing.store(false);
        else if (is_button(event.input, SurfaceButton::TopLeft) || is_button(event.input, SurfaceButton::TopRight)) {
            const int from = playlistTrack.load();
            const int to = from + (is_button(event.input, SurfaceButton::TopLeft) ? -1 : 1);
            if (!moveArrangerTrack(from, to)) notice.store(2);
        }
        return;
    }
    // Project name editing owns these keys before global SHIFT shortcuts.
    if (page.load() == 4 && projectNaming.load()) {
        if (projectNameClearConfirm.load()) {
            if (is_button(event.input, SurfaceButton::TopMiddle) || is_button(event.input, SurfaceButton::WheelPush)) {
                projectNameEditor.reset(); projectNameClearConfirm.store(false);
            } else if (is_button(event.input, SurfaceButton::TopLeft) || is_button(event.input, SurfaceButton::TopRight)) {
                projectNameClearConfirm.store(false);
            }
            return;
        }
        if (projectNamePresetsOpen.load()) {
            if (is_button(event.input, SurfaceButton::TopLeft)) { projectNamePresetsOpen.store(false); return; }
            if (is_button(event.input, SurfaceButton::Minus)) { projectPresetChooseCategory.store(true); return; }
            if (is_button(event.input, SurfaceButton::Plus)) { projectPresetChooseCategory.store(false); return; }
            if (is_button(event.input, SurfaceButton::WheelPush)) {
                if (projectPresetChooseCategory.load()) projectPresetChooseCategory.store(false);
                else {
                    const auto& cat = projectPresetCategories[size_t(projectPresetCategory.load())];
                    projectNameEditor.reset(cat.names[size_t(projectPresetIndex.load())]);
                    projectNamePresetsOpen.store(false);
                }
            }
            return;
        }
        if (shiftHeld.load() && is_button(event.input, SurfaceButton::TopMiddle)) { projectNameClearConfirm.store(true); return; }
        if (shiftHeld.load() && is_button(event.input, SurfaceButton::TopRight)) {
            projectNamePresetsOpen.store(true); projectPresetChooseCategory.store(true);
            projectPresetCategory.store(0); projectPresetIndex.store(0); return;
        }
        if (is_button(event.input, SurfaceButton::Plus)) { projectNameEditor.move(1); return; }
        if (is_button(event.input, SurfaceButton::Minus)) { projectNameEditor.move(-1); return; }
        if (is_button(event.input, SurfaceButton::Erase)) { projectNameEditor.erase(); return; }
    }
    // Chop mode has its own undo/redo history; never undo MIDI notes here.
    if (page.load() == 1 && editTab.load() == 1 && manualChopMode.load() &&
        shiftHeld.load() && (is_button(event.input, SurfaceButton::Minus) ||
                             is_button(event.input, SurfaceButton::Plus))) {
        undoManualChop(is_button(event.input, SurfaceButton::Plus));
        return;
    }
    // SHIFT +/- remain global undo/redo even when the sequencer grid is open.
    if (shiftHeld.load() && is_button(event.input, SurfaceButton::Minus)) {
        pendingTakeUndo.store(-1); return;
    }
    if (shiftHeld.load() && is_button(event.input, SurfaceButton::Plus)) {
        pendingTakeUndo.store(1); return;
    }
    // In the insert list the wheel selects slots, so +/- select pad channels.
    // Keep the same shortcut on the Pad Mixer for easy channel navigation.
    if (page.load() == 3 && !arrangerMixerOpen.load() && !insertDetail.load() &&
        !std::atomic_load(&sequenceInstruments[size_t(activePattern.load())]) &&
        (is_button(event.input, SurfaceButton::Minus) || is_button(event.input, SurfaceButton::Plus))) {
        const int delta = is_button(event.input, SurfaceButton::Plus) ? 1 : -1;
        selectPadMixerPad((selectedPad.load() + delta + 128) % 128);
        return;
    }
    // Progressions B1: switch strum direction without changing fader amount.
    if (page.load() == 9 && levelsMode.load() == 5 && !shiftHeld.load() &&
        is_button(event.input, SurfaceButton::TopLeft)) {
        progressionStrumDown.store(!progressionStrumDown.load());
        return;
    }
    // 16 Levels Progressions: +/- step through the chosen genre.
    // Do not let these buttons reach sequencer nudge or other page handlers.
    if (page.load() == 9 && levelsMode.load() == 5 && !shiftHeld.load() &&
        (is_button(event.input, SurfaceButton::Minus) || is_button(event.input, SurfaceButton::Plus))) {
        const int delta = is_button(event.input, SurfaceButton::Plus) ? 1 : -1;
        browseProgressions(delta);
        return;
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
        return;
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
            const int64_t delta = is_button(event.input, SurfaceButton::Plus) ? step : -step;
            const int64_t target = std::clamp<int64_t>(c->position + delta, 0, 256LL * projectBarTicks() - 1);
            if (playlist.move(id, target, c->track)) {
                playlistCursorBar.store(int(target / projectBarTicks()));
                playlistFineOffset.store(int(target % projectBarTicks()));
                publishPlaylist();
            }
        }
        return;
    }
    if (page.load()==2 && shiftHeld.load() && is_button(event.input, SurfaceButton::TopLeft)) {
        // SHIFT+B1 toggles the grid presentation only; notes and selection stay intact.
        // NOTE REPEAT+B1 is intercepted above and retains its rate-selection behavior.
        gridSelecting.store(false);
        gridMode.store(gridMode.load() == 0 ? 1 : 0);
        return;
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
                return;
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
                    case gridMoveTool: e.clearSelection(); return;
                    case gridRangeTool:
                    case gridVelocityTool:
                    case gridLegatoTool:
                    case gridPanTool:
                        if (!editTakeActive()) openGridEditTool(gridTool.load(), pattern);
                        return;
                    case gridHumanizeTool:
                        if (!editTakeActive()) gridHumanizePattern = pattern;
                        return;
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
            return;
        }
    }
    if (page.load() == 7 && is_button(event.input, SurfaceButton::SampleSelect)) {
        openBrowser(true);
        return;
    }
    if (shiftHeld.load()) {
        if (is_button(event.input, SurfaceButton::TapTempo)) { metronomeEnabled.store(!metronomeEnabled.load()); return; }
        if (is_button(event.input, SurfaceButton::SampleSelect)) return;
        if (is_button(event.input, SurfaceButton::Minus)) { pendingTakeUndo.store(-1); return; }
        if (is_button(event.input, SurfaceButton::Plus)) { pendingTakeUndo.store(1); return; }
        // Only route shortcuts to screens already implemented in this prototype.
        // This is not yet a full SampQOL mixer/step-sequencer implementation.
    }
    if (is_button(event.input, SurfaceButton::TapTempo)) {
        registerTempoTap(Clock::now());
        return;
    }
    if (page.load() == 5 && browserForAudioTrack.load() && shiftHeld.load() &&
        is_button(event.input, SurfaceButton::Seq)) {
        browserForAudioTrack.store(false); page.store(7); return;
    }
    if (page.load() == 7 && shiftHeld.load() &&
        is_button(event.input, SurfaceButton::Seq)) {
        if (allowsPattern(arrangerTrackType(playlistTrack.load()))) {
            if (const auto* clip = playlist.find(playlistSelected.load()); clip && clip->track == playlistTrack.load())
                selectArrangerClip(clip->id);
            openPianoRoll();
        }
        return;
    }
    if (is_button(event.input, SurfaceButton::Sample)) {
        const int previousPage = page.load();
        if (previousPage == 1) {
            leaveManualChopAudition();
        }
        arrangerMixerOpen.store(false);
        page.store(0);
    }
    else if (is_button(event.input, SurfaceButton::Chop)) {
        if (shiftHeld.load()) {
            sampleEditToolsReturnPage = page.load();
            arrangerMixerOpen.store(false);
            page.store(1);
            sampleEditToolsOpen.store(true);
            return;
        }
        const int sequence = activePattern.load();
        const unsigned pad = unsigned(std::clamp(selectedPad.load(), 0, 127));
        if (page.load() == 1 && editTab.load() == 1 && chopWorkspaceSequence == sequence &&
            manualChopSource.load() == int(pad)) return;
        int targetTab = 1;
        const auto assigned = assignedChopSamples.find({sequence, pad});
        if (assigned != assignedChopSamples.end()) {
            const auto slice = assigned->second.lock();
            if (slice && slice == std::atomic_load(&slots[pad].sample)) targetTab = 0;
        }
        openSampleEditTool(targetTab);
        return;
    }
    else if (is_button(event.input, SurfaceButton::Seq)) {
        if (event.input.pressed && page.load() == 1) leaveManualChopAudition();
        arrangerMixerOpen.store(false);
        if (shiftHeld.load()) page.store(7);
        else openPianoRoll();
    }
    else if (is_button(event.input, SurfaceButton::Mute)) {
        if (page.load() == 7) {
            const int track = playlistTrack.load();
            if (shiftHeld.load()) {
                arrangerMixerOpen.store(true);
                arrangerInputInsertsOpen.store(false);
                arrangerMixerChannel.store(track);
                page.store(3);
            } else if (track < arrangerTrackCount)
                setMixerAutomation(track, Mute, !arrangerMuted[size_t(track)].load(), true);
            else if (track == 32)
                setMixerAutomation(track, Mute, !arrangerInputMute.load(), true);
        } else {
            arrangerMixerOpen.store(false);
            page.store(3);
            selectPadMixerPad(selectedPad.load());
            if (std::atomic_load(&sequenceInstruments[size_t(activePattern.load())])) {
                mixerTab.store(1);
            } else mixerTab.store(2);
            mixerInserts.store(false);
            insertDetail.store(false);
        }
    }
    else if (is_button(event.input, SurfaceButton::SampleSelect)) openBrowser();
    else if (is_button(event.input, SurfaceButton::SampleRecord)) {
        if (page.load() == 7) {
            if (arrangerCapture.load()) {
                requestCaptureStop();
                arrangerVocalStartTick.store(-1, std::memory_order_release);
                playing.store(false);
                stopGeneration.fetch_add(1, std::memory_order_release);
            } else if (captureState.load() == 0) {
                if (playing.load() || (lyricsOpen && lyricsVocalReady)) startArrangerVocalTake();
                else {
                    arrangerRecordError.store(nullptr);
                    arrangerRecordWarning.store(true);
                }
            }
        } else if (captureState.load() == 0) {
            const int sequence = activePattern.load();
            rollingCapture.armRecorder(page.load() == 0 &&
                !std::atomic_load(&sequenceInstruments[size_t(sequence)]), activeBank.load(), sequence);
            page.store(6);
        }
    }
    else if (is_button(event.input, SurfaceButton::Loop)) {
        if (page.load() == 7) {
            if (shiftHeld.load()) {
                arrangerLoopEditing.store(!arrangerLoopEditing.load());
                if (arrangerLoopEditing.load()) arrangerLoopSelectEnd = false;
            }
            else arrangerLoopEnabled.store(!arrangerLoopEnabled.load());
        } else if (shiftHeld.load() && (page.load() == 0 || page.load() == 1)) {
            const auto pad = unsigned(std::clamp(selectedPad.load(), 0, 127));
            auto& slot = slots[pad];
            if (std::atomic_load(&slot.sample)) {
                slot.reverse.store(!slot.reverse.load());
                publishSampleEditFields(pad, 3, 1);
            }
        } else { page.store(1); editTab.store(8); editControl.store(0); }
    }
    else if (is_button(event.input, SurfaceButton::PadFx)) {
        if (page.load() == 7 && shiftHeld.load()) {
            flexerOpen.store(true);
            flexerLastPlaybackTick = -1;
            if (flexerSelectedTake >= 0 && flexerSelectedTake < int(flexerTakes.size()))
                playlistCursorBar.store(std::clamp(
                    int(flexerTakes[size_t(flexerSelectedTake)].start / projectBarTicks()), 0, 255));
        }
        else {
            selectPadMixerPad(selectedPad.load());
            page.store(3); mixerTab.store(1); mixerInserts.store(true); insertDetail.store(false);
        }
    }
    else if (is_button(event.input, SurfaceButton::Play)) {
        if (page.load() == 2 && shiftHeld.load()) {
            sequenceArrangerMonitor.store(!sequenceArrangerMonitor.load(), std::memory_order_release);
            playlistMode.store(false, std::memory_order_release);
            return;
        }
        if (arrangerCapture.load() || midiClockEnabled.load()) return;
        if (page.load() == 7 && lyricsOpen) {
            if (!playing.load()) {
                playlistMode.store(true);
                arrangerSeekTick.store(int64_t(playlistCursorBar.load()) * projectBarTicks() + playlistFineOffset.load(),
                                       std::memory_order_release);
                playing.store(true, std::memory_order_release);
            }
            return;
        }
        // On the Arranger, SHIFT+PLAY starts from the selected cursor column
        // (or the live playhead if transport is already running).
        const bool editArrangerInsert = page.load() == 3 && arrangerMixerOpen.load() &&
            mixerInsertEditorOpen() && arrangerFxDetailOpen.load();
        const int64_t startTick = (page.load() == 7 || editArrangerInsert) && shiftHeld.load()
            ? (playing.load() ? midiAbsoluteTick.load() : int64_t(playlistCursorBar.load()) * projectBarTicks() +
                playlistFineOffset.load())
            : (usesArrangerPlayback(page.load()) || sequenceArrangerMonitoring()) && arrangerLoopEnabled.load()
                ? int64_t(arrangerLoopStartBar.load()) * projectBarTicks()
                : sequenceArrangerMonitoring() ? int64_t(playlistCursorBar.load()) * projectBarTicks() +
                    playlistFineOffset.load() : 0;
        playing.store(false);
        playlistMode.store(usesArrangerPlayback(page.load()), std::memory_order_release);
        currentStep.store(int((startTick / 256) % 16));
        songPosition.store(0);
        midiAbsoluteTick.store(startTick);
        midiTick.store(int(startTick % (sequenceArrangerMonitoring() ? sequenceLengthTicks(activePattern.load()) : projectBarTicks())));
        playing.store(true);
    }
    else if (is_button(event.input, SurfaceButton::Stop)) {
        midiClockRunning.store(false, std::memory_order_release);
        stopSequencerTransport();
    }
    else if (is_button(event.input, SurfaceButton::SeqRecord)) {
        const bool starting = !recording.load();
        const bool arrangerSource = usesArrangerPlayback(page.load());
        const bool routedTake = starting && arrangerSource && hasArmedMidiInputs();
        if (!starting) {
            extendMixerAutomationTake(midiAbsoluteTick.load());
            routedInputTake.store(0, std::memory_order_release);
        }
        mixerAutomationTake = starting && !routedTake && page.load() == 7 && playlistTrack.load() >= arrangerTrackCount;
        if (starting) {
            routedInputTake.store(0, std::memory_order_release);
            levelsRecordClipId.store(0);
            pendingMidiTakeSeek.store(-1);
            for (auto& strike : midiTakePadTrigger) strike.store(0, std::memory_order_relaxed);
        }
        if (routedTake) {
            if (!playing.load()) {
                const int64_t at = arrangerRecordStartTick(int64_t(playlistCursorBar.load()) * projectBarTicks() +
                    playlistFineOffset.load());
                midiAbsoluteTick.store(at);
                midiTick.store(int(at % projectBarTicks()));
            }
            captureSoundKit(activePattern.load());
            playlistMode.store(true, std::memory_order_release);
            if (++nextRoutedInputTake == 0) ++nextRoutedInputTake;
            routedInputTake.store(nextRoutedInputTake, std::memory_order_release);
        } else if (starting && arrangerSource && !mixerAutomationTake) {
            if (xlandLoad.valid() && xlandLoadSequence == activePattern.load()) return;
            prepareArrangerMidiTake();
            if (!levelsRecordClipId.load()) return;
        }
        { std::lock_guard<std::mutex> lock(editMutex);
          if (starting) midiEditor.beginRecordingTake();
          else midiEditor.endRecordingTake(); }
        recording.store(starting);
        // The main Arranger record path must arm inserts just like the mixer
        // modal. Otherwise opening the FX editor after REC silently drops
        // every slider automation gesture.
        if (arrangerSource) {
            insertAutomationArmed = starting && !routedTake;
            if (starting) {
                selectedInsertAutomationClip = 0;
                automationTakeFirstClipId = nextInsertAutomationClipId;
                if (!playing.load() && !midiClockEnabled.load()) playing.store(true);
            }
        } else if (!starting) {
            insertAutomationArmed = false;
        }
    }
    else if (is_button(event.input, SurfaceButton::WheelPush)) {
        if (shiftHeld.load() && !(page.load()==4 && projectNaming.load())) { page.store(3); mixerTab.store(1); mixerInserts.store(false); insertDetail.store(false); selectPadMixerPad(selectedPad.load()); return; }
        if (page.load() == 4) {
            if (projectOverwriteConfirm.load() || projectDeleteConfirm.load() || projectLoadConfirm.load() || projectNewConfirm.load()) { /* Modal owns the buttons. */ }
            else if (projectNaming.load()) projectNameEditor.commit();

        }
        else if (page.load() == 5) browserOpenOrLoad();
        else if (page.load() == 6) {
            const int state = captureState.load(std::memory_order_acquire);
            if (state == 1) requestCaptureStop();
            else if (state == 0) { capturedFrames.store(0); captureState.store(1, std::memory_order_release); }
        }
        else if (page.load() == 3) {
            if (arrangerMixerOpen.load()) return;
            if (mixerInserts.load()) { insertDetail.store(!insertDetail.load()); insertParameter.store(0); }
            else mixerControl.store((mixerControl.load() + 1) % 5);
        }
        else if (page.load() == 1) {
            if (editTab.load() == 1) chopMarkerSelected.store(!chopMarkerSelected.load());
            else if (editTab.load() == 7) {
                if (!sampleEditTask.valid()) {
                    sampleStretchMode = sampleStretchMode == SampleStretchMode::Encoder ?
                        SampleStretchMode::TempoKey : SampleStretchMode::Encoder;
                    editControl.store(0);
                    clearSampleEditFeedback(SampleEditAction::Stretch);
                }
            }
            else if (editTab.load() == 5) sampleEq6Parameter = opensampl_fx::stepEq6Parameter(sampleEq6Parameter, 1);
            else editControl.store((editControl.load() + 1) % sampleEditFieldCount(editTab.load()));
        }
        else if (page.load() == 7) {
            if (playlistMoving.exchange(false)) {
                // Finish the drag without changing the clip selection.
                return;
            }
            if (!selectedInsertAutomationClip && !shiftHeld.load()) {
                const auto ids = audioClipsInCursorBar();
                const auto prior = std::find(ids.begin(), ids.end(), playlistSelected.load());
                if (!ids.empty() && (!arrangerAudioSelection || prior == ids.end())) {
                    arrangerAudioSelection = true;
                    selectArrangerClip(ids.front());
                    return;
                }
                if (arrangerAudioSelection && prior != ids.end()) {
                    arrangerAudioSelection = false;
                    selectArrangerClip(0);
                    playlistFineOffset.store(0);
                    // Keep automation reachable on tracks with overlapping regions.
                    const int64_t start = int64_t(playlistCursorBar.load()) * projectBarTicks();
                    for (const auto& region : insertAutomationClips) {
                        if (region.channel == playlistTrack.load() &&
                            region.start < start + projectBarTicks() && region.end > start) {
                            selectedInsertAutomationClip = region.id;
                            break;
                        }
                    }
                    return;
                }
            }
            arrangerAudioSelection = false;
            // Explicitly select the clip under the timeline cursor on the
            // active track. Prefer the last inserted clip for overlaps.
            const int64_t barStart = int64_t(playlistCursorBar.load()) * projectBarTicks();
            const int64_t barEnd = barStart + projectBarTicks();
            uint64_t hit = 0;
            // The hardware cursor represents a whole bar, not a precise tick.
            // Select a clip overlapping that visible bar, including clips
            // nudged off the grid. Prefer the clip starting closest to the
            // cursor, then the latest overlapping clip for ties.
            const auto& clips = playlist.clips();
            hit = opensampl_arranger::clipAtBar(clips.begin(), clips.end(), playlistTrack.load(),
                barStart, projectBarTicks(), [](const auto& item) { return item->id; });
            // A second press on an already selected automation region opens its
            // full-screen editor; the first press still selects the region.
            if (selectedInsertAutomationClip && std::any_of(insertAutomationClips.begin(), insertAutomationClips.end(),
                [&](const InsertAutomationClip& c) { return c.id == selectedInsertAutomationClip &&
                    c.channel == playlistTrack.load() && c.start < barEnd && c.end > barStart; })) {
                automationEditorOpen = true;
                automationEditorK1 = automationEditorK2 = automationEditorK3 = automationEditorFader = -1;
                selectedAutomationPointTick = -1;
                return;
            }
            // Wheel push cycles independently through automation child clips
            // and the parent MIDI/audio clip at this bar. Never prefer the
            // parent unconditionally: it often spans the entire automation take.
            // The first press selects automation, subsequent presses advance
            // through parameter lanes, then return to the parent clip.
            std::vector<uint64_t> automationHits;
            for (const auto& region : insertAutomationClips)
                if (region.channel == playlistTrack.load() &&
                    region.start < barEnd && region.end > barStart)
                    automationHits.push_back(region.id);
            std::sort(automationHits.begin(), automationHits.end());
            const auto current = std::find(automationHits.begin(), automationHits.end(),
                                           selectedInsertAutomationClip);
            const bool parentSelected = hit && playlistSelected.load() == hit &&
                                        selectedInsertAutomationClip == 0;
            if (!automationHits.empty() && !parentSelected) {
                if (current == automationHits.end())
                    selectedInsertAutomationClip = automationHits.front();
                else if (std::next(current) != automationHits.end())
                    selectedInsertAutomationClip = *std::next(current);
                else {
                    selectedInsertAutomationClip = 0; // Cycle to parent.
                    // Keep the parent selection if present.
                }
            } else if (!automationHits.empty() && parentSelected) {
                selectedInsertAutomationClip = automationHits.front();
            } else selectedInsertAutomationClip = 0;
            if (selectedInsertAutomationClip) hit = 0;
            automationK1Last = automationK2Last = automationK3Last = -1;
            selectedAutomationPointTick = -1;
            selectArrangerClip(hit);
            if (const auto* c = playlist.find(hit))
                playlistFineOffset.store(int(c->position % projectBarTicks()));
            else playlistFineOffset.store(0);
        }
        else parameter.store((parameter.load() + 1) % ((page.load() == 1 || page.load() == 2 || page.load() == 3) ? 3 : 2));
    }
    else if (is_button(event.input, SurfaceButton::TopRight) && page.load() == 0) openBrowser();
    else if (is_button(event.input, SurfaceButton::TopRight) && page.load() == 5) browserOpenOrLoad();
    else if (is_button(event.input, SurfaceButton::TopLeft) && page.load() == 5) browserBack();
    else if (is_button(event.input, SurfaceButton::TopMiddle) && page.load() == 5) {
        if (browserForAudioTrack.load()) browserOpenOrLoad();
        else if (!browserEnter()) {
            const auto files = std::atomic_load(&browserFiles);
            const auto row = size_t(browserIndex.load());
            if (row < files->size() && isKeygroupProgram((*files)[row])) requestFilePreview((*files)[row]);
        }
    }
    else if (is_button(event.input, SurfaceButton::TopLeft) && page.load() == 1) {
        if (editTab.load() >= 10) { sampleEditToolsReturnPage = 0; sampleEditToolsOpen.store(true); }
        else {
            const int tab = (editTab.load() + 9) % 10;
            if (tab == 1) openSampleEditTool(tab);
            else editTab.store(tab);
        }
    }
    else if (is_button(event.input, SurfaceButton::TopMiddle) && page.load() == 1) {
        if (editTab.load() == 7 && shiftHeld.load()) {
            if (sampleEditTask.valid()) return;
            clearSampleEditFeedback(SampleEditAction::Stretch);
            sampleStretchMode = sampleStretchMode == SampleStretchMode::TempoKey ? SampleStretchMode::Encoder :
                sampleStretchMode == SampleStretchMode::Encoder ? SampleStretchMode::Varispeed : SampleStretchMode::TempoKey;
            editControl.store(0);
            return;
        }
        if (editTab.load() == 1 && shiftHeld.load()) {
            if (event.syncing || sampleEditTask.valid()) return;
            chopRequested.reset();
            manualEdgeGesture = -1;
            std::atomic_store(&previewRequested, std::shared_ptr<const PreviewRequest>{});
            std::atomic_store(&previewPublished, std::shared_ptr<const PreviewVoice>{});
            chopPreviewPlayhead.store(-1.f, std::memory_order_relaxed);
            chopMarkerSelected.store(false);
            if (manualChopMode.load()) {
                leaveManualChopAudition();
                thresholdChopMode = false;
            } else if (!thresholdChopMode) {
                thresholdChopMode = true;
                editControl.store(2);
            } else {
                thresholdChopMode = false;
                manualChopMode.store(true);
                manualChopRunning.store(false);
                captureSoundKit(activePattern.load());
                chopMarkerSelected.store(false);
                manualChopUndo.clear(); manualChopRedo.clear();
                const int source = std::clamp(selectedPad.load(), 0, 127);
                manualChopSource.store(source);
                auto& sl = slots[size_t(source)];
                manualSourceSample = std::atomic_load(&sl.sample);
                manualSourceStart = sl.start.load();
                manualSourceEnd = sl.end.load();
                manualLastBoundary = manualSourceStart;
                manualChopTunings = {};
                manualEdgeGesture = -1;
                manualSliceCount.store(0);
                sl.chopMarker.store(0);
                if (!restoreSavedManualChops(activePattern.load(), unsigned(source)))
                    restoreRecordedChopMarkers(activePattern.load(), source);
            }
            chopWorkspaceMode = manualChopMode.load() ? 0 : thresholdChopMode ? 2 : 1;
            if (manualChopMode.load()) refreshChopTune(unsigned(manualChopSource.load()), true);
        } else if (editTab.load() < 10) {
            const int tab = (editTab.load() + 1) % 10;
            if (tab == 1) openSampleEditTool(tab);
            else editTab.store(tab);
        }
    }
    else if (is_button(event.input, SurfaceButton::TopRight) && page.load() == 1 &&
             (editTab.load() == 10 || editTab.load() == 11)) {
        if (!event.syncing) applySampleOfflineEdit(editTab.load() == 10);
    }
    else if (is_button(event.input, SurfaceButton::TopRight) && page.load() == 1 && editTab.load() == 6) {
        sampleLfoTiming = !sampleLfoTiming;
        editControl.store(0);
    }
    else if (is_button(event.input, SurfaceButton::TopRight) && page.load() == 1 && editTab.load() == 2) {
        padMuteTargetsOpen = true;
        padMuteTargetBank = activeBank.load();
    }
    else if (is_button(event.input, SurfaceButton::TopRight) && page.load() == 1 && editTab.load() == 7 && sampleStretchMode != SampleStretchMode::Varispeed) {
        if (event.syncing) return;
        const auto pad = unsigned(std::clamp(selectedPad.load(), 0, 127));
        if (shiftHeld.load()) {
            clearSampleEditFeedback(SampleEditAction::Stretch);
            startTuneAnalysis(pad);
        } else if (sampleStretchMode == SampleStretchMode::TempoKey) startSampleStretch(pad);
        else startSampleStretch(pad, sampleStretchPercent / 100.0);
    }
    else if (is_button(event.input, SurfaceButton::TopRight) && page.load() == 1 && editTab.load() == 0) {
        if (event.syncing) return;
        if (shiftHeld.load()) trimSelectedSample();
        else requestSampleNormalize();
    }
    else if (is_button(event.input, SurfaceButton::TopRight) && page.load() == 1 && editTab.load() == 1) {
        if (event.syncing || sampleEditTask.valid() || recording.load()) return;
        if (shiftHeld.load()) {
            if (manualChopMode.load() || thresholdChopMode || !chopMarkerSelected.load()) return;
            auto& sl = slots[size_t(selectedPad.load())];
            const int count = sl.chopCount.load();
            const int marker = sl.chopMarker.load() + int(chopFocusRight.load());
            if (marker > 0 && marker < count && count > 2) {
                for (int i=marker; i<count; ++i)
                    sl.chopPositions[size_t(i)].store(sl.chopPositions[size_t(i+1)].load());
                sl.chopCount.store(count-1);
                sl.chopMarker.store(marker - 1);
                publishSampleEditFields(unsigned(selectedPad.load()), 1, 3);
                if (chopTuneMode == 1) clearChopTune();
            }
        } else {
            const int pad = manualChopMode.load() ? manualChopSource.load() : selectedPad.load();
            if (pad >= 0 && pad < int(slots.size()))
                chopRequested = ChopAssignmentRequest{activePattern.load(), pad, chopWorkspaceMode,
                    manualChopMode.load() ? manualSourceSample : std::atomic_load(&slots[size_t(pad)].sample)};
        }
    }
    else if (is_button(event.input, SurfaceButton::TopRight) && page.load() == 1 && editTab.load() == 3) {
        if (event.syncing) return;
        const auto pad = unsigned(std::clamp(selectedPad.load(), 0, 127));
        if (shiftHeld.load()) {
            clearSampleEditFeedback(SampleEditAction::Pitch);
            startTuneAnalysis(pad);
        } else if (tuningChops()) openSampleEditTool(1);
        else applySamplePitchEdit(pad);
    }
    else if (page.load() == 7 && flexerLaneSelected &&
             (is_button(event.input, SurfaceButton::TopLeft) ||
              is_button(event.input, SurfaceButton::TopMiddle) ||
              is_button(event.input, SurfaceButton::TopRight) ||
              is_button(event.input, SurfaceButton::Erase))) {
        // Never allow the ordinary Arranger B1 insert-pattern command to run
        // while the FLEXER lane is selected. SHIFT+B1 deletes the take under
        // selected take; B1 alone is intentionally a no-op on this lane.
        if ((is_button(event.input, SurfaceButton::TopLeft) && shiftHeld.load()) ||
            (is_button(event.input, SurfaceButton::Erase) && !shiftHeld.load())) {
            if (flexerSelectedTake >= 0 && flexerSelectedTake < int(flexerTakes.size())) {
                const auto selected = flexerTakes[size_t(flexerSelectedTake)];
                flexerTakes.erase(flexerTakes.begin() + flexerSelectedTake);
                flexerEvents.erase(std::remove_if(flexerEvents.begin(), flexerEvents.end(),
                    [this, selected](const FlexerEvent& e) {
                        if (e.tick < selected.start || e.tick >= selected.end) return false;
                        return std::none_of(flexerTakes.begin(), flexerTakes.end(),
                            [&e](const FlexerTake& t) { return e.tick >= t.start && e.tick < t.end; });
                    }), flexerEvents.end());
                flexerSelectedTake = flexerTakes.empty() ? -1 :
                    std::min(flexerSelectedTake, int(flexerTakes.size()) - 1);
                if (flexerSelectedTake >= 0)
                    playlistCursorBar.store(std::clamp(int(flexerTakes[size_t(flexerSelectedTake)].start / projectBarTicks()), 0, 255));
                flexerLastPlaybackTick = -1;
                flexerPad.store(-1, std::memory_order_release);
                flexerQueuedPad.store(-1, std::memory_order_release);
            }
        }
    }
    else if (page.load() == 7 && (is_button(event.input, SurfaceButton::TopLeft) ||
             is_button(event.input, SurfaceButton::TopMiddle) || is_button(event.input, SurfaceButton::TopRight) ||
             is_button(event.input, SurfaceButton::Erase))) {
        const int64_t at = int64_t(playlistCursorBar.load()) * projectBarTicks();
        const uint64_t selected = playlistSelected.load();
        const bool erase = is_button(event.input, SurfaceButton::Erase);
        if (arrangerAudioSelection && !shiftHeld.load() && !playlistMoving.load() &&
            !playlistLoopEditing.load() && !selectedInsertAutomationClip &&
            (is_button(event.input, SurfaceButton::TopLeft) || is_button(event.input, SurfaceButton::TopMiddle))) {
            const auto ids = audioClipsInCursorBar();
            const auto current = std::find(ids.begin(), ids.end(), selected);
            if (current != ids.end()) {
                const auto direction = is_button(event.input, SurfaceButton::TopLeft) ? -1 : 1;
                const auto index = std::clamp(std::distance(ids.begin(), current) + direction,
                                              std::ptrdiff_t(0), std::ptrdiff_t(ids.size() - 1));
                selectArrangerClip(ids[size_t(index)]);
                return;
            }
            arrangerAudioSelection = false;
        }
        if (erase || is_button(event.input, SurfaceButton::TopLeft)) {
            const bool deleting = erase ? !shiftHeld.load() : shiftHeld.load();
            if (deleting && !selected && selectedInsertAutomationClip) {
                const auto id = selectedInsertAutomationClip;
                auto it = std::find_if(insertAutomationClips.begin(), insertAutomationClips.end(),
                    [id](const InsertAutomationClip& c) { return c.id == id; });
                if (it != insertAutomationClips.end()) {
                    const auto c = *it;
                    insertAutomationPoints.erase(std::remove_if(insertAutomationPoints.begin(), insertAutomationPoints.end(),
                        [&](const InsertAutomationPoint& p) {
                            return p.channel == c.channel && p.slot == c.slot &&
                                p.parameter == c.parameter && p.tick >= c.start && p.tick < c.end;
                        }), insertAutomationPoints.end());
                    insertAutomationClips.erase(it);
                    selectedInsertAutomationClip = 0;
                }
            } else if (deleting && selected) {
                if (playlist.erase(selected)) { playlistMoving.store(false); playlistSelected.store(0); publishPlaylist(); }
            } else if (!erase && !shiftHeld.load() && allowsPattern(arrangerTrackType(playlistTrack.load()))) {
                opensampl_playlist::Clip c;
                c.kind = opensampl_playlist::Kind::Pattern;
                c.source = std::to_string(activePattern.load() + 1);
                c.track = playlistTrack.load();
                c.position = at + playlistFineOffset.load();
                c.sourceLength = sequenceLengthTicks(activePattern.load());
                c.length = c.sourceLength; c.loopLength = c.sourceLength;
                const auto& clips = playlist.clips();
                if (std::any_of(clips.begin(), clips.end(), [&](const auto& existing) {
                        return opensampl_playlist::overlaps(existing, c);
                    })) {
                    pendingArrangerPlacement = std::move(c);
                } else {
                    finishArrangerPlacement(std::move(c), false);
                }
            }
        } else if (is_button(event.input, SurfaceButton::TopMiddle)) {
            if (arrangerCutTool && !shiftHeld.load() && toggleArrangerFolder()) return;
            if (selectedInsertAutomationClip && shiftHeld.load()) {
                const auto current = std::find_if(insertAutomationClips.begin(), insertAutomationClips.end(),
                    [&](const auto& clip) { return clip.id == selectedInsertAutomationClip; });
                if (current == insertAutomationClips.end()) return;
                const auto match = [&](const auto& clip) {
                    const auto bar = int64_t(playlistCursorBar.load()) * projectBarTicks();
                    return clip.channel == playlistTrack.load() && clip.start < bar + projectBarTicks() &&
                        clip.end > bar;
                };
                auto next = std::find_if(std::next(current), insertAutomationClips.end(), match);
                if (next == insertAutomationClips.end()) next = std::find_if(insertAutomationClips.begin(), current, match);
                if (next != insertAutomationClips.end()) selectedInsertAutomationClip = next->id;
                selectedAutomationPointTick = -1;
                return;
            }
            if (selected && shiftHeld.load()) {
                // SHIFT+B2 arms the encoder for per-clip loop on/off editing.
                // Clockwise enables looping; counterclockwise disables it.
                playlistMoving.store(false);
                playlistLoopEditing.store(!playlistLoopEditing.load());
            } else if (selected) {
                playlistLoopEditing.store(false);
                // B2 grabs/releases the clip. During a grab, encoder movement
                // continuously moves the clip with the cursor.
                const bool moving = !playlistMoving.load();
                playlistMoving.store(moving);
                if (moving) {
                    if (const auto* c = playlist.find(selected))
                        playlistFineOffset.store(int(c->position % projectBarTicks()));
                    // A dragged clip cannot change its media type by crossing
                    // into an incompatible track.
                    const auto* sourceClip = playlist.find(selected);
                    const int destinationType = arrangerTrackType(playlistTrack.load());
                    if (sourceClip &&
                        ((sourceClip->kind == opensampl_playlist::Kind::Pattern && allowsPattern(destinationType)) ||
                         (sourceClip->kind == opensampl_playlist::Kind::Audio && allowsAudio(destinationType))) &&
                        playlist.move(selected, at + playlistFineOffset.load(), playlistTrack.load()))
                        publishPlaylist();
                }
            }
        } else {
            if (shiftHeld.load()) playlistMode.store(true); // Arranger playback is automatic; no manual mode toggle.
            else if (arrangerCutTool) explodeArrangerClip();
            else if (selected) requestArrangerCopy({selected}, at, false);
        }
    }
    else if (is_button(event.input, SurfaceButton::TopLeft) && page.load() == 3) {
        if (shiftHeld.load()) { mixerInserts.store(!mixerInserts.load()); insertDetail.store(false); }
        else if (mixerInserts.load() && insertDetail.load()) insertDetail.store(false);
        else if (mixerInserts.load()) { mixerInserts.store(false); mixerTab.store(1); }
        else mixerTab.store(0);
    }
    else if (is_button(event.input, SurfaceButton::TopMiddle) && page.load() == 3) {
        // B2 toggles mute on the selected pad, matching the Arranger Mixer.
        if (!mixerInserts.load()) {
            const size_t pad = size_t(std::clamp(selectedPad.load(), 0, 127));
            slots[pad].muted.store(!slots[pad].muted.load());
            captureSoundKitPad(activePattern.load(), unsigned(pad));
            typedDrumParametersDirty.store(true, std::memory_order_release);
        }
    }
    else if (is_button(event.input, SurfaceButton::TopRight) && page.load() == 3) {
        if (mixerInserts.load()) {
            const int pad = selectedPad.load(), slot = insertSlot.load();
            auto& enabled = insertEnabled[size_t(pad)][size_t(slot)];
            enabled.store(!enabled.load());
            capturePadInserts(unsigned(pad));
        } else {
            // B3 toggles solo on the selected pad, matching the Arranger Mixer.
            const size_t pad = size_t(std::clamp(selectedPad.load(), 0, 127));
            solo[pad].store(!solo[pad].load());
        }
    }
    else if (is_button(event.input, SurfaceButton::TopLeft) && page.load()==2) {} // B1 APPLY handled above
    else if (is_button(event.input, SurfaceButton::TopMiddle) && page.load()==2) {
        if (shiftHeld.load() && gridMode.load()) {
            std::lock_guard<std::mutex> lock(editMutex);
            prunePianoPadSelection();
            auto& e = midiEditor;
            const int pattern = activePattern.load();
            const bool any = std::any_of(e.notes.begin(), e.notes.end(), [pattern](const midi_grid::Note& n) {
                return n.selected && n.pattern == pattern && n.pitch <= 115;
            });
            if (any) {
                e.checkpoint();
                const size_t count = e.notes.size();
                std::vector<midi_grid::Note> duplicates;
                duplicates.reserve(count);
                for (size_t i = 0; i < count; ++i) {
                    auto& original = e.notes[i];
                    if (!original.selected || original.pattern != pattern || original.pitch > 115) continue;
                    auto duplicate = original;
                    duplicate.id = e.nextId++;
                    duplicate.pitch += 12;
                    duplicate.selected = true;
                    original.selected = false;
                    duplicates.push_back(duplicate);
                }
                e.notes.insert(e.notes.end(), duplicates.begin(), duplicates.end());
                publishMidi();
            }
        } else if (shiftHeld.load()) gridLanePage.store(1-gridLanePage.load());
        else { const int z=gridZoom.load(); gridZoom.store(z==64?32:z==32?16:z==16?8:z==8?4:z==4?2:z==2?1:64); }
    }
    else if (is_button(event.input, SurfaceButton::TopRight) && page.load()==2) {
        if (shiftHeld.load()) {
            recordQuantizeEnabled.store(!recordQuantizeEnabled.load());
        } else {
            const auto& divisions = midi_grid::recordDivisions;
            std::lock_guard<std::mutex> lock(editMutex);
            const auto current = std::find(divisions.begin(), divisions.end(), midiEditor.quantizeTicks);
            const auto next = current != divisions.end() ? std::next(current) : divisions.end();
            setRecordGridTicks(next == divisions.end() ? divisions.front() : *next);
        }
    }
    else if (page.load() == 4 && is_button(event.input, SurfaceButton::TopLeft)) {
        if (projectDeleteConfirm.exchange(false) || projectNewConfirm.exchange(false) ||
            projectOverwriteConfirm.exchange(false)) return;
        if (projectNaming.exchange(false)) {
            projectAfterSave = ProjectReplacement::None;
            return;
        }
        if (shiftHeld.load()) {
            projectCollectRequested.store(true);
            return;
        }
        requestFilePreview();
        page.store(projectReturnPage);
    }
    else if (page.load() == 4 && is_button(event.input, SurfaceButton::TopMiddle)) {
        if (projectNewConfirm.exchange(false)) {
            if (projectHasUnsavedChanges()) projectReplacementConfirm = ProjectReplacement::New;
            else performProjectReplacement(ProjectReplacement::New);
        }
        else if (projectDeleteConfirm.exchange(false)) projectDeleteRequested.store(true);
    }
    else if (page.load() == 4 && is_button(event.input, SurfaceButton::TopRight)) {
        if (projectOperationVisible.load() || projectNewConfirm.load() || projectDeleteConfirm.load()) return;
        if (projectOverwriteConfirm.exchange(false)) {
            projectOverwriteRequested.store(true);
            saveRequested.store(true);
        } else if (projectNaming.load()) {
            const auto name = juce::String::fromUTF8(projectNameEditor.text.c_str()).trim();
            if (name.isEmpty()) return;
            projectNaming.store(false);
            projectNameDraft = name;
            // The name editor is entered for a new project or explicit Save As.
            // Never overwrite the original when saving a new name.
            projectOverwriteRequested.store(false);
            saveRequested.store(true);
        } else if (shiftHeld.load()) {
            // SHIFT+B3 = Save As. Start with the current filename, but keep the
            // existing project file untouched and save under a new filename.
            beginProjectNameEditing(projectCurrentFile.existsAsFile()
                ? projectCurrentFile.getFileNameWithoutExtension() : juce::String());
        } else {
            // A highlighted project takes precedence. With a folder highlighted,
            // B3 still saves the open project when it has an existing file.
            const auto selected = projectSelectedFile();
            const auto target = isWritableProjectFile(selected) ? selected : projectCurrentFile;
            if (isWritableProjectFile(target)) {
                projectOverwriteTarget = target;
                projectOverwriteConfirm.store(true);
            } else {
                beginProjectNameEditing({});
            }
        }
    }
    else if (page.load() == 0 && is_button(event.input, SurfaceButton::TopMiddle)) {
        projectReturnPage = 0;
        scanProjects();
        page.store(4);
        if (projectPreviewEnabled.load()) requestProjectPreview();
    }
    // Projects: the physical ERASE button deletes only the highlighted project.
    // Require confirmation before deleting the highlighted project.
    else if (page.load() == 4 && is_button(event.input, SurfaceButton::Erase)) {
        if (!projectNaming.load() && !projectDeleteConfirm.load() &&
            !projectLoadConfirm.load() && !projectOverwriteConfirm.load() &&
            !projectNewConfirm.load()) {
            const auto selected = projectSelectedFile();
            if (selected.existsAsFile() && selected.hasFileExtension("osampl;osproj") &&
                !selected.isSymbolicLink() &&
                browserWithin(selected, sdRoot())) {
                projectDeleteTarget = selected;
                projectDeleteConfirm.store(true);
            }
        }
    }
    else if (is_button(event.input, SurfaceButton::Erase) && page.load() == 2) {
        if (shiftHeld.load()) {
            std::lock_guard<std::mutex> lock(editMutex);
            gridSelecting.store(false);
            gridK1Remainder = 0;
            midiEditor.clearSelection();
        } else if (!editTakeActive()) {
            std::lock_guard<std::mutex> lock(editMutex);
            prunePianoPadSelection();
            if (midiEditor.eraseSelected(activePattern.load())) {
                gridDrawNoteId = 0;
                publishMidi();
            }
        }
    }
}

void OpenSamplApp::changeParameter(int delta) {
    const auto files = std::atomic_load(&browserFiles);
    if (!delta) return;
    const int pad = selectedPad.load();
    const int pg = page.load();
    const int param = parameter.load();
    if (pg == 0) {
        // The main encoder scrubs the sequence, not the sample bank. Audio
        // capture is a hard interlock: never seek while the recorder is active.
        if (captureState.load(std::memory_order_acquire) != 0) return;
        const int pattern = std::clamp(activePattern.load(), 0, 127);
        const int steps = sequenceLengthTicks(pattern) / 256;
        const int next = std::clamp(currentStep.load() + delta, 0, steps - 1);
        currentStep.store(next, std::memory_order_release);
        midiTick.store(next * 256, std::memory_order_release);
        // Preserve the sequence-local position for playback and the UI.
        // This is deliberately not a song/playlist seek.
        midiAbsoluteTick.store(next * 256, std::memory_order_release);
    } else if (pg == 1) {
        if (editTab.load() == 1 && manualChopMode.load()) {
            auto& sl = slots[size_t(std::clamp(manualChopSource.load(), 0, 127))];
            if (chopWheelHeld) chopWheelPanned = true;
            if (shiftHeld.load()) {
                // Zoom around the selected slice marker, not the sample midpoint.
                const int marker = sl.chopMarker.load();
                if (chopMarkerSelected.load() && marker >= 0 && marker < manualSliceCount.load())
                    chopFollowMarker.store(true);
                sl.zoom.store(std::clamp(sl.zoom.load() + float(delta) * 0.25f, 1.0f, 16.0f));
            } else if (chopWheelHeld) {
                if (sl.zoom.load() <= 1.0f) return;
                // Push and turn to pan. A plain turn always selects a field.
                const float span = 1.0f / sl.zoom.load();
                const float centre = chopViewStart(unsigned(std::clamp(manualChopSource.load(), 0, 127)), span) + span * .5f;
                chopViewportCentre.store(std::clamp(centre + float(delta) * span * .08f,
                                                    span * .5f, 1.f - span * .5f));
                chopFollowMarker.store(false);
            } else {
                editControl.store((editControl.load() + delta % 4 + 4) % 4);
            }
            return;
        }
        if (editTab.load() == 1 && shiftHeld.load() && !chopMarkerSelected.load()) {
            auto& sl = slots[size_t(pad)];
            sl.zoom.store(std::clamp(sl.zoom.load() + float(delta) * 0.25f, 1.0f, 16.0f));
            return;
        }
        if (editTab.load() == 5) {
            if (shiftHeld.load()) {
                const auto values = sampleEq6Parameters(unsigned(pad));
                setSampleEq6(unsigned(pad), sampleEq6Parameter, values[size_t(sampleEq6Parameter)] + delta * .01f);
            } else sampleEq6Parameter = opensampl_fx::stepEq6Parameter(sampleEq6Parameter, delta);
            return;
        }
        if (editTab.load() == 10 || editTab.load() == 11) {
            const bool bits = editTab.load() == 10;
            int& value = bits ? sampleBitDepth : sampleChannelMode;
            const int next = std::clamp(value + delta, bits ? 4 : 0, bits ? 16 : 2);
            if (next != value) clearSampleEditFeedback(bits ? SampleEditAction::BitDepth : SampleEditAction::Channels);
            value = next;
            return;
        }
        if (editTab.load() == 7 && sampleStretchMode == SampleStretchMode::Encoder) {
            if (sampleEditTask.valid()) return;
            const int step = shiftHeld.load() ? 1 : 5;
            sampleStretchPercent = std::clamp(sampleStretchPercent + delta * step, 25, 400);
            clearSampleEditFeedback(SampleEditAction::Stretch);
            return;
        }
        if (!shiftHeld.load()) {
            const int fields = sampleEditFieldCount(editTab.load());
            editControl.store((std::clamp(editControl.load(), 0, fields - 1) + delta % fields + fields) % fields);
            return;
        }
        auto& sl = tuningChops() ? chopTuneSlots[size_t(chopTuneSelected)] : slots[size_t(pad)];
        const int tab = editTab.load(), c = editControl.load();
        if (tab == 12) {
            auto& value = c == 0 ? sl.articulation : c == 1 ? sl.articulationRate : sl.articulationHits;
            if (c < 3) {
                value.store(std::clamp(value.load() + delta, c == 2 ? 2 : 0, c == 0 ? 3 : c == 1 ? 5 : 8));
                publishPadPerformance(unsigned(pad));
            }
            return;
        }
        auto adjust = [delta](std::atomic<float>& v,float step,float lo,float hi) {
            v.store(std::clamp(v.load()+delta*step,lo,hi));
        };
        if (tab == 0) {
            if (c == 0 || c == 1) {
                adjustTrimMarker(unsigned(pad), c == 0, delta, TrimAdjustment::FrameStep);
                return;
            }
            if (c == 2) adjust(sl.zoom, .25f, 1.f, 16.f);
        } else if (tab == 1) {
            if (c == 0 || c == 1) {
                auto& v = c == 0 ? sl.start : sl.end;
                const float lo = c==0?0.0f:std::min(1.0f,sl.start.load()+0.001f);
                const float hi = c==0?std::max(0.0f,sl.end.load()-0.001f):1.0f;
                if(lo<=hi) adjust(v,0.0025f,lo,hi);
            } else if (c == 2 && thresholdChopMode) {
                thresholdSensitivity = std::clamp(thresholdSensitivity + delta, 0, 100);
            } else if (tab == 1 && c == 2 && !manualChopMode.load()) {
                setChopRegionCount(unsigned(pad), sl.chopCount.load() + delta);
            } else if (tab == 1 && !thresholdChopMode && c == 3 && chopMarkerSelected.load() && sl.chopCount.load() > 1) {
                const int count = sl.chopCount.load();
                const int marker = sl.chopMarker.load() + int(chopFocusRight.load());
                if (marker <= 0 || marker >= count) return;
                const float prev = sl.chopPositions[size_t(marker-1)].load();
                const float next = sl.chopPositions[size_t(marker+1)].load();
                auto& pos = sl.chopPositions[size_t(marker)];
                const auto source = std::atomic_load(&sl.sample);
                if (prev + 0.001f <= next - 0.001f)
                    pos.store(editChopMarker(source.get(), pos.load() + delta * 0.0025f,
                                             prev + 0.001f, next - 0.001f,
                                             sl.start.load(), sl.end.load(), float(delta)));
            }
        } else if (tab == 2) {
            if (c == 0) {
                const bool mode = delta > 0;
                // Sequencer voices read immutable per-sequence snapshots. Publish
                // the edited pad mode immediately, not only on sequence switch/save.
                if (sl.gated.exchange(mode) != mode)
                    captureSoundKitPad(activePattern.load(std::memory_order_relaxed), unsigned(pad));
            } else if (c == 1) {
                const int group = std::clamp(sl.muteGroup.load() + delta, 0, opensampl_mute_group::maxGroup);
                if (sl.muteGroup.exchange(group) != group) {
                    captureSoundKitPad(activePattern.load(std::memory_order_relaxed), unsigned(pad));
                    typedDrumParametersDirty.store(true, std::memory_order_release);
                }
            } else if (c == 2) {
                setLinkedPad(unsigned(pad), padLinkChoice(pad, sl.linkedPad.load()) + delta);
            } else {
                const bool mono = delta > 0;
                if (sl.mono.exchange(mono) != mono) {
                    captureSoundKitPad(activePattern.load(), unsigned(pad));
                    typedDrumParametersDirty.store(true, std::memory_order_release);
                }
            }
        }
        else if (tab == 3) { if (c == 1) sl.reverse.store(delta > 0);
            else if (tuningChops()) {
                if (c == 0) sl.pitch.store(std::clamp(sl.pitch.load() + delta, -24, 24));
                else if (c == 2) adjust(sl.fineTune, 1.f, -100.f, 100.f);
                prepareChopTunePreview(sl);
            } else if (c == 0) sl.pitch.store(std::clamp(sl.pitch.load() + delta, -24, 24));
            else if (c == 2) adjust(sl.fineTune, 1.f, -100.f, 100.f);
        }
        else if (tab == 4) {
            auto* v = c==0?&sl.attack:c==1?&sl.decay:c==2?&sl.sustain:&sl.release;
            const bool keygroup = bool(std::atomic_load(&sl.keygroup));
            adjust(*v, c == 2 ? .02f : .01f, c == 2 || (keygroup && c == 1) ? 0.f : .001f,
                   c == 2 ? 1.f : keygroup ? 10.f : 3.f);
        } else if (tab == 6) {
            if (sampleLfoTiming) {
                if (c == 0) {
                    if (delta < 0) sl.modDivision.store(0);
                    else if (!sl.modDivision.load()) sl.modDivision.store(opensampl_sample_lfo::defaultDivision);
                }
                else sl.modFree.store(delta > 0);
            } else if (c == 0 && sl.modDivision.load()) {
                sl.modDivision.store(std::clamp(sl.modDivision.load() + delta, 1, opensampl_sample_lfo::divisionCount));
            } else if (c == 0) adjust(sl.modRate, .1f, .1f, 20.f);
            else if (c == 1) adjust(sl.modDepth, .1f, 0.f, 12.f);
            else {
                auto& field = c == 2 ? sl.modShape : sl.modTarget;
                field.store(std::clamp(field.load() + delta, 0, c == 2 ? 2 : 3));
            }
        } else if (tab == 7) {
            if (sampleStretchMode == SampleStretchMode::Varispeed) {
                if (c == 0) adjust(sl.stretch, .025f, .25f, 4.f);
            } else if (sampleStretchMode == SampleStretchMode::TempoKey) setSampleStretchValue(unsigned(pad), c, sl.stretchValues[size_t(c)] + delta);
        }
        else if (tab == 8) { if(c==0) sl.loop.store(delta>0); }
        if (tuningChops()) {
            if (c == 0 || c == 1 || c == 2) publishRecordedChopTune(sl, c);
        } else publishSampleEditFields(unsigned(pad), tab, c);
    } else if (pg == 2) {
        if (gridDrawNoteId) { resizeDrawnNote(delta); return; }
        const bool piano = gridMode.load();
        const bool selecting = gridSelecting.load();
        const bool shift = shiftHeld.load();
        const int pattern = activePattern.load();
        const int zoom = gridZoom.load();
        const int tool = gridTool.load();
        if (!selecting && (tool == gridMoveTool || (!shift && tool == gridPanTool) ||
                           (shift && tool == gridLengthTool))) {
            std::lock_guard<std::mutex> lock(editMutex);
            prunePianoPadSelection();
            if (std::any_of(midiEditor.notes.begin(), midiEditor.notes.end(),
                    [pattern](const midi_grid::Note& note) { return note.selected && note.pattern == pattern; })) {
                if (tool == gridMoveTool) moveGridSelectionBySteps(delta, shift);
                else if (tool == gridPanTool) {
                    if (midiEditor.panSelected(pattern, delta, true)) publishMidi();
                } else {
                    midiEditor.resizeSelectedFine(delta * zoom * 16, pattern);
                    publishMidi();
                }
                return;
            }
        }
        if (!shift) {
            gridCursor.store(std::clamp(gridCursor.load() + delta * zoom, 0,
                                        sequenceLengthTicks(pattern) / 16 - 1));
        } else if (piano) {
            const int pitch = std::clamp(gridPitchTop.load() - gridRow.load() + delta, 0, 127);
            const int rows = gridVisibleRows.load();
            gridPitchTop.store(std::clamp(pitch + rows / 2, rows - 1, 127));
            gridRow.store(gridPitchTop.load() - pitch);
        } else {
            const int lane = std::clamp(gridLanePage.load() * 8 + gridRow.load() + delta, 0, 15);
            gridLanePage.store(lane / 8);
            gridRow.store(lane % 8);
        }
        if (selecting && delta) {
            const int tick = gridCursor.load(), anchorTick = gridSelectAnchorTick.load();
            const int row = piano ? gridPitchTop.load() - gridRow.load() : gridLanePage.load() * 8 + gridRow.load();
            const int anchorRow = gridSelectAnchorRow.load();
            const int start = std::min(tick, anchorTick) * 16;
            const int end = (std::max(tick, anchorTick) + zoom) * 16;
            const int bankStart = activeBank.load() * 16;
            std::lock_guard<std::mutex> lock(editMutex);
            for (auto& note : midiEditor.notes) {
                if (note.pattern != pattern) continue;
                if (!gridShowsPad(note.lane)) {
                    note.selected = false;
                    continue;
                }
                const int noteRow = piano ? note.pitch : note.lane - bankStart;
                const int onset = note.start * 16 + note.fine;
                const int duration = note.durationMicro > 0 ? note.durationMicro : std::max(1, note.length) * 16;
                const bool timeHit = onset < end && (piano ? onset + duration > start : onset >= start);
                const bool inBox = timeHit && noteRow >= std::min(row, anchorRow) && noteRow <= std::max(row, anchorRow);
                note.selected = inBox || std::binary_search(gridSelectionBeforeDrag.begin(),
                                                            gridSelectionBeforeDrag.end(), note.id);
            }
        }
    } else if (pg == 4) {
        if (projectNameClearConfirm.load()) return;
        if (projectNamePresetsOpen.load()) {
            if (projectPresetChooseCategory.load()) {
                projectPresetCategory.store((projectPresetCategory.load() + delta % projectPresetCategoryCount + projectPresetCategoryCount) % projectPresetCategoryCount);
                projectPresetIndex.store(0);
            } else {
                const auto& cat = projectPresetCategories[size_t(projectPresetCategory.load())];
                projectPresetIndex.store((projectPresetIndex.load() + delta % cat.count + cat.count) % cat.count);
            }
        } else if (projectNaming.load()) {
            projectNameEditor.move(delta);
        } else {
            const auto projects = std::atomic_load(&projectFiles);
            if (!projects->empty()) {
                projectIndex.store((projectIndex.load() + (delta % int(projects->size())) + int(projects->size())) % int(projects->size()));
                if (projectPreviewEnabled.load()) requestProjectPreview();
            }
        }
    } else if (pg == 5) {
        if (!files->empty()) {
            const int oldIndex = browserIndex.load();
            const int nextIndex = (oldIndex + (delta % int(files->size())) + int(files->size())) % int(files->size());
            browserIndex.store(nextIndex);
            // Automatic audition only when enabled. Direct pad audition is independent.
            if (nextIndex != oldIndex && browserAutoPreview.load(std::memory_order_relaxed) &&
                browserDirectory != juce::File()) {
                const auto& file = (*files)[size_t(nextIndex)];
                if ((browserAudio(file) || isKeygroupProgram(file)) && !file.isSymbolicLink() && browserWithin(file, browserRoot)) {
                    requestFilePreview(file);
                } else {
                    // A directory or other non-audio entry must not keep playing the last sound.
                    requestFilePreview();
                }
            }
        }
    } else if (pg == 7) {
        if (playlistLoopEditing.load()) {
            const uint64_t selected = playlistSelected.load();
            if (const auto* existing = playlist.find(selected)) {
                auto clip = *existing;
                const bool enable = delta > 0;
                if (clip.loop != enable) {
                    clip.loop = enable;
                    if (enable) clip.loopLength = std::max<int64_t>(64, clip.sourceLength);
                    if (!enable) {
                        clip.sourceOffset = std::min(clip.sourceOffset + clip.loopPhase, clip.sourceLength - 1);
                        clip.loopPhase = 0;
                        const double remaining = double(clip.sourceLength - clip.sourceOffset) - clip.sourceFraction;
                        const auto available = int64_t(std::floor(remaining / clip.playbackRate + 1e-6));
                        clip.length = std::min(clip.length, std::max<int64_t>(1, available));
                    }
                    clip.fadeIn = std::min(clip.fadeIn, clip.length);
                    clip.fadeOut = std::min(clip.fadeOut, clip.length - clip.fadeIn);
                    if (playlist.update(selected, clip)) publishPlaylist();
                }
            } else playlistLoopEditing.store(false);
            return;
        }
        if (arrangerLoopEditing.load()) {
            if (arrangerLoopSelectEnd)
                arrangerLoopBars.store(std::clamp(arrangerLoopBars.load() + delta, arrangerLoopStartBar.load() + 1, 256));
            else
                arrangerLoopStartBar.store(std::clamp(arrangerLoopStartBar.load() + delta, 0, arrangerLoopBars.load() - 1));
        }
        else if (playlistTrackTypeEditing.load()) playlistTypeChoice.store(std::clamp(playlistTypeChoice.load() + delta, 0, 3));
        else if (shiftHeld.load()) {
            // All 32 regular tracks remain selectable. FLEXER is track 33,
            // never a replacement for the last populated drum track.
            const bool hasFlexerLane = !flexerTakes.empty() ||
                !flexerEvents.empty() || flexerPerformanceRecording || flexerLaneSelected;
            const int trackStep = delta > 0 ? 1 : (delta < 0 ? -1 : 0);
            const bool hasKnobLane = !std::atomic_load(&knobFxPlayback)->empty();
            if (flexerLaneSelected) {
                if (trackStep < 0) {
                    flexerLaneSelected = false;
                    flexerSelectedTake = -1;
                    if (hasKnobLane) {
                        knobFxLaneSelected = true;
                        selectKnobFxTake(knobFxTake);
                    }
                }
            } else if (knobFxLaneSelected) {
                if (trackStep < 0) knobFxLaneSelected = false;
                else if (trackStep > 0 && hasFlexerLane) {
                    knobFxLaneSelected = false;
                    flexerLaneSelected = true;
                    flexerSelectedTake = flexerTakes.empty() ? -1 : 0;
                    if (flexerSelectedTake >= 0)
                        playlistCursorBar.store(std::clamp(int(flexerTakes[0].start / projectBarTicks()), 0, 255));
                }
            } else if (trackStep > 0 && hasKnobLane && !playlistMoving.load() &&
                       playlistTrack.load() == timelineTrackCount - 1) {
                knobFxLaneSelected = true;
                selectKnobFxTake(knobFxTake);
            } else if (trackStep > 0 && hasFlexerLane &&
                       playlistTrack.load() == timelineTrackCount - 1) {
                flexerLaneSelected = true;
                // Select the first recorded take immediately on entering FLEXER.
                flexerSelectedTake = flexerTakes.empty() ? -1 : 0;
                if (flexerSelectedTake >= 0)
                    playlistCursorBar.store(std::clamp(int(flexerTakes[0].start / projectBarTicks()), 0, 255));
            } else {
                const int limit = playlistMoving.load() ? arrangerTrackCount : timelineTrackCount;
                const int previous = playlistTrack.load();
                auto rows = arrangerTimelineRows();
                if (limit == arrangerTrackCount) rows.resize(rows.size() - 2);
                const int index = arrangerTimelineRowIndex(rows, previous);
                const int next = rows[size_t(std::clamp(index + trackStep, 0, int(rows.size()) - 1))];
                playlistTrack.store(next);
                if (previous != next && !playlistMoving.load()) {
                    playlistSelected.store(0);
                    selectedInsertAutomationClip = 0;
                }
            }
        }
        else if (knobFxLaneSelected) selectKnobFxTake(knobFxTake + (delta > 0 ? 1 : -1));
        else if (arrangerCutTool) {
            const int tick = std::clamp(playlistCursorBar.load() * projectBarTicks() + playlistFineOffset.load() +
                                        delta * 64, 0, 256 * projectBarTicks() - 1);
            playlistCursorBar.store(tick / projectBarTicks());
            playlistFineOffset.store(tick % projectBarTicks());
            cutStatus = juce::String();
        }
        else if (flexerLaneSelected) {
            // + / - browse recorded FLEXER clips; never select an empty bar.
            if (!flexerTakes.empty() && delta != 0) {
                const int last = int(flexerTakes.size()) - 1;
                const int current = std::clamp(flexerSelectedTake, 0, last);
                flexerSelectedTake = std::clamp(current + (delta > 0 ? 1 : -1), 0, last);
                playlistCursorBar.store(std::clamp(int(flexerTakes[size_t(flexerSelectedTake)].start / projectBarTicks()), 0, 255));
            }
        } else playlistCursorBar.store(opensampl_arranger::cursorBarAfterTurn(playlistCursorBar.load(), delta));
        // While a clip is being moved, it follows the cursor immediately.
        // B2 confirms placement; wheel push also drops the clip.
        if (playlistMoving.load() && !playlistTrackTypeEditing.load()) {
            const uint64_t id = playlistSelected.load();
            const auto* movingClip = playlist.find(id);
            const int destinationType = arrangerTrackType(playlistTrack.load());
            if (movingClip &&
                ((movingClip->kind == opensampl_playlist::Kind::Pattern && allowsPattern(destinationType)) ||
                 (movingClip->kind == opensampl_playlist::Kind::Audio && allowsAudio(destinationType))) &&
                playlist.move(id, int64_t(playlistCursorBar.load()) * projectBarTicks() + playlistFineOffset.load(), playlistTrack.load()))
                publishPlaylist();
        }
    } else if (pg == 8) {
        auto& value = param == 0 ? drive : cutoff;
        value.store(std::clamp(value.load() + delta * 0.025f, 0.0f, 1.0f));
    } else if (pg == 3) {
        if (arrangerMixerOpen.load()) {
            const int channel=arrangerMixerChannel.load();
            if (arrangerInputInsertsOpen.load() && channel==32) arrangerInputFxSlot.store(std::clamp(arrangerInputFxSlot.load()+delta, 0, inputSlotCount - 1));
            else if (arrangerInputInsertsOpen.load()) { /* no track insert DSP yet */ }
            else if (shiftHeld.load() && channel==32) arrangerInputFxSlot.store(std::clamp(arrangerInputFxSlot.load()+delta, 0, inputSlotCount - 1));
            else if (shiftHeld.load() && channel<32) arrangerPan[size_t(channel)].store(std::clamp(arrangerPan[size_t(channel)].load()+delta*.05f,-1.f,1.f));
            else arrangerMixerChannel.store(stepArrangerMixerChannel(channel, delta));
        } else if (mixerInserts.load()) {
            const int slot = insertSlot.load();
            if (insertDetail.load()) {
                const int type = insertType[size_t(pad)][size_t(slot)].load();
                if (opensampl_knob_fx::externalInsertType(type)) {
                    if (shiftHeld.load()) setPadInsertParameter(unsigned(pad), unsigned(slot), 1, float(delta) * .01f, true);
                    return;
                }
                const int count = opensampl_fx::padParameterCount(type);
                if (shiftHeld.load())
                    setPadInsertParameter(unsigned(pad), unsigned(slot),
                                          std::clamp(insertParameter.load(), 0, count - 1), float(delta) * .01f, true);
                else {
                    const int selected = insertParameter.load();
                    insertParameter.store(type == 15 ? opensampl_fx::stepEq6Parameter(selected, delta) :
                        (selected + delta % count + count) % count);
                }
            } else if (shiftHeld.load()) {
                auto& type = insertType[size_t(pad)][size_t(slot)];
                const int previousType = type.load();
                type.store(externalKnobFx.stepInsert(previousType, delta, opensampl_fx::padEffectCount));
                const int selectedType = type.load();
                insertPresetIndex[size_t(pad)][size_t(slot)].store(-1);
                if (opensampl_fx::extendedPadEffect(selectedType)) {
                    const int effect = opensampl_fx::padArrangerEffect(selectedType);
                    auto& amount = insertAmount[size_t(pad)][size_t(slot)];
                    auto& mix = insertMix[size_t(pad)][size_t(slot)];
                    auto& params = eq6Params[size_t(pad)][size_t(slot)];
                    initializeAdvancedInsert(opensampl_fx::padArrangerEffect(previousType), effect, amount, mix, params.data());
                    if (effect == opensampl_fx::arrangerPitchEffect) {
                        amount.store(.75f); mix.store(1.f);
                        for (size_t i = 0; i < opensampl_pitch::defaultControls.size(); ++i)
                            params[i].store(opensampl_pitch::defaultControls[i]);
                    }
                    insertEnabled[size_t(pad)][size_t(slot)].store(true);
                    capturePadInserts(unsigned(pad));
                    return;
                }
                // A new insert must not inherit a previous slot's dry mix.
                const auto& defaults = factoryPreset(selectedType, 0);
                insertMix[size_t(pad)][size_t(slot)].store(selectedType == 11 || opensampl_knob_fx::externalInsertType(selectedType) ? 1.f : defaults.mix);
                insertAmount[size_t(pad)][size_t(slot)].store(selectedType == 11 ? .5f : defaults.amount);
                for (size_t i = 0; i < 6; ++i)
                    insertExtra[size_t(pad)][size_t(slot)][i].store(defaults.extra[i]);
                if (selectedType == 15) applyEq6Preset(eq6Params[size_t(pad)][size_t(slot)], 0);
                if (selectedType >= 12 && selectedType <= 14 &&
                    !std::atomic_load(&insertTimeState[size_t(pad)][size_t(slot)])) {
                    auto state = std::make_shared<FxTimeState>();
                    std::atomic_store(&insertTimeState[size_t(pad)][size_t(slot)], state);
                }
                insertEnabled[size_t(pad)][size_t(slot)].store(selectedType != 0);
                capturePadInserts(unsigned(pad));
            } else insertSlot.store((slot + delta % padInsertSlots + padInsertSlots) % padInsertSlots);
        } else {
            // Navigate the entire kit, including bank boundaries.
            // K1/K2 remain the dedicated gain/pan controls.
            selectPadMixerPad((pad + delta % 128 + 128) % 128);
        }
    }
    if (pg == 1)
        typedDrumParametersDirty.store(true, std::memory_order_release);
}
