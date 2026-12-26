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

bool OpenSamplApp::surfacePads(const SurfaceEvent& event) {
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
        return true;
    }
    // Arranger mixer pads select tracks, never trigger samples. Bank A/B maps
    // the 16 physical pads to tracks 1-16 / 17-32.
    if (page.load() == 3 && arrangerMixerOpen.load() &&
        event.pad >= 0 && event.pad < 16) {
        if ((event.midi.status & 0xf0) == 0x90 && event.midi.value > 0) {
            const int bank = activeBank.load() % 2;
            arrangerMixerChannel.store(bank * 16 + event.pad);
        }
        return true;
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
            return true;
        }
    }
    if (page.load() == 0 && eraseHeld.load() && !shiftHeld.load() &&
        event.pad >= 0 && event.pad < 16) {
        if ((event.midi.status & 0xf0) == 0x90 && event.midi.value > 0) {
            const int target = activeBank.load()*16 + event.pad;
            if (erasePadTargets[size_t(event.pad)]) return true;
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
        return true; // Consume press and release: never trigger/record a note.
    }
    if (page.load() == 4 && event.pad >= 0 && event.pad < 16) {
        if ((event.midi.status & 0xf0) == 0x90 && event.midi.value > 0)
            requestProjectPreview();
        return true;
    }
    if (page.load() == 5 && event.pad >= 0 && event.pad < 16) {
        if ((event.midi.status & 0xf0) != 0x90 || event.midi.value == 0) return true;
        const bool pitchAudition = browserForAudioTrack.load() || shiftHeld.load();
        if (!pitchAudition) {
            const int destination = activeBank.load() * 16 + event.pad;
            browserDestinationPad.store(destination);
            selectedPad.store(destination);
            browserAssignmentNotice.store(0);
            requestPadPreview(destination);
            return true;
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
        return true;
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
            return true;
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
        return true;
    }
    // Automatic modes audition the source slice without changing pad assignments.
    if (event.pad >= 0 && event.pad < 16) {
        const auto slice = size_t(event.pad);
        const auto kind = event.midi.status & 0xf0;
        if ((kind == 0x80 || (kind == 0x90 && !event.midi.value)) &&
            std::exchange(automaticChopPadConsumed[slice], false)) return true;
        if (page.load() == 1 && editTab.load() == 1 && !manualChopMode.load() &&
            !shiftHeld.load() && kind == 0x90 && event.midi.value) {
            automaticChopPadConsumed[slice] = true;
            const auto pad = unsigned(std::clamp(selectedPad.load(), 0, 127));
            auto& slot = slots[pad];
            const auto source = std::atomic_load(&slot.sample);
            std::array<size_t, 17> edges {};
            if (!source || slice >= size_t(automaticChopFrames(pad, *source,
                thresholdChopMode ? &thresholdBoundaries : nullptr, edges))) return true;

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
                requestChopPreview(pad, source, first, last, pitch, reverse);
            return true;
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
                    requestChopPreview(source, manualSourceSample, first, last, pitch + fine / 100.0, reverse, false, gain);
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
        return true;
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
            return true;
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
                        classicSongBank.store(0);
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
            return true;
        }
        if ((kind == 0x80 || (kind == 0x90 && event.midi.value == 0)) &&
            shiftedPadConsumed[physical].exchange(false)) return true;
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
        return true;
    }
    return false;
}
