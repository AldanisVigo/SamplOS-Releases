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
using opensampl_surface::padLinkChoice;
using opensampl_surface::stepArrangerMixerChannel;
using opensampl_surface::initializeAdvancedInsert;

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
                const int selectedType = externalKnobFx.stepInsert(previousType, delta, opensampl_fx::padEffectCount);
                if (opensampl_knob_fx::externalInsertType(selectedType) && selectedType != previousType)
                    opensampl_knob_fx::ExternalFx::resetInsertParameters(eq6Params[size_t(pad)][size_t(slot)]);
                type.store(selectedType);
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
