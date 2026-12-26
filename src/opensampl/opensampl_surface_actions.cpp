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

void OpenSamplApp::surfaceButtonAction(const SurfaceEvent& event) {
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
            } else if (const auto* clip = playlist.find(playlistSelected.load());
                       clip && clip->track == track && !flexerLaneSelected && !knobFxLaneSelected) {
                auto updated = *clip;
                updated.muted = !updated.muted;
                if (playlist.update(updated.id, updated)) publishPlaylist();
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
            else if (arrangerCutTool) explodeArrangerTrack();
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
