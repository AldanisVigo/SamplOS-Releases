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

bool OpenSamplApp::surfaceFlexer(const SurfaceEvent& event) {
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
            return true;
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
            return true;
        }
        if (shiftHeld.load() && is_button(event.input, SurfaceButton::TopLeft) &&
            !flexerPatternEditor && flexerCopySource == -1) {
            if (!flexerPerformanceRecording && flexerSelectedTake >= 0 &&
                flexerSelectedTake < int(flexerTakes.size()))
                flexerClipDeleteConfirm = true;
            return true;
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
        return true;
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
        if (flexerLaneSelected || shiftHeld.load()) return true;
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
        return true;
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
        return true;
    }
    // SHIFT+B2 opens the per-pad gesture editor. All edits update the DSP
    // atomics directly; no allocations or locks are introduced in render().
    if (flexerOpen.load() && event.input.kind == SurfaceInput::Kind::Button &&
        event.input.pressed && shiftHeld.load() &&
        is_button(event.input, SurfaceButton::TopMiddle)) {
        flexerPatternEditor = !flexerPatternEditor;
        return true;
    }
    if (flexerOpen.load() && flexerPatternEditor) {
        const int slotIndex = flexerBank * 16 + flexerLastTouchedPad;
        auto& slot = flexerPatterns.slot(size_t(slotIndex));
        if (event.input.kind == SurfaceInput::Kind::Button && event.input.pressed &&
            is_button(event.input, SurfaceButton::TopLeft)) {
            flexerEditLane = 1 - flexerEditLane;
            return true;
        }
        if (event.input.kind == SurfaceInput::Kind::Button && event.input.pressed &&
            is_button(event.input, SurfaceButton::TopMiddle)) {
            // Empty user slots become editable upon first interaction.
            if (!slot.populated.load()) {
                for (auto& v : slot.platter) v.store(0.f);
                slot.fader.store(0xffff);
                slot.populated.store(true, std::memory_order_release);
            }
            return true;
        }
        if (event.input.kind == SurfaceInput::Kind::Button && event.input.pressed &&
            is_button(event.input, SurfaceButton::TopRight)) {
            // B3 clears selected fader step; platter point resets to stop.
            if (flexerEditLane == 1)
                slot.fader.fetch_and(~(1u << unsigned(flexerEditStep)));
            else slot.platter[size_t(flexerEditStep)].store(0.f);
            return true;
        }
        if (is_control(event.input, SurfaceControl::Wheel) && !event.syncing) {
            flexerEditStep = (flexerEditStep + event.input.delta % 16 + 16) % 16;
            return true;
        }
        if (is_control(event.input, SurfaceControl::K1) && !event.syncing) {
            flexerEditStep = std::clamp(int(event.input.value) * 16 / 128, 0, 15);
            return true;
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
            return true;
        }
        // Pads still audition the edited pattern using the normal performance path.
    }
    // Unassigned Flexer controls must not edit clips behind the overlay.
    if (flexerOpen.load() &&
        (is_control(event.input, SurfaceControl::K1) ||
         is_control(event.input, SurfaceControl::K2) ||
         is_control(event.input, SurfaceControl::K3) ||
         is_control(event.input, SurfaceControl::Wheel))) return true;
    if (flexerOpen.load() && flexerCopySource == -1 &&
        event.input.kind == SurfaceInput::Kind::Button && event.input.pressed &&
        is_button(event.input, SurfaceButton::TopMiddle)) {
        flexerBypassed.store(!flexerBypassed.load(), std::memory_order_release);
        return true;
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
        return true;
    }
    // FLEXER pattern copy: touch source pad, SHIFT+ERASE, choose bank/pad,
    // confirm B1 or cancel B3. This consumes pad hits during the dialog.
    if (flexerOpen.load() && flexerCopySource != -1) {
        if (event.input.kind == SurfaceInput::Kind::Button && event.input.pressed) {
            if (is_button(event.input, SurfaceButton::PadBank)) {
                if (flexerCopySource == -2)
                    flexerBank = (flexerBank + 1) % 8;
                return true;
            }
            if (is_button(event.input, SurfaceButton::TopRight) ||
                is_button(event.input, SurfaceButton::Erase)) {
                flexerCopySource = -1;
                flexerCopyDestination = -1;
                return true;
            }
            if (flexerCopySource >= 0 && is_button(event.input, SurfaceButton::TopLeft)) {
                flexerPatterns.copy(flexerCopySource, flexerCopyDestination);
                flexerBank = flexerCopyDestination / 16;
                flexerLastTouchedPad = flexerCopyDestination % 16;
                flexerCopySource = -1;
                flexerCopyDestination = -1;
                return true;
            }
        }
        if (event.pad >= 0 && event.pad < 16) {
            if (flexerCopySource == -2 && (event.midi.status & 0xf0) == 0x90 && event.midi.value > 0) {
                flexerCopyDestination = flexerBank * 16 + event.pad;
                flexerCopySource = flexerCopyPendingSource;
            }
            return true;
        }
        if (event.input.kind == SurfaceInput::Kind::Button && !is_button(event.input, SurfaceButton::Shift)) return true;
    }
    if (flexerOpen.load() && event.input.kind == SurfaceInput::Kind::Button &&
        event.input.pressed && is_button(event.input, SurfaceButton::PadBank)) {
        flexerBank = (flexerBank + 1) % 8;
        return true;
    }
    if (flexerOpen.load() && event.input.kind == SurfaceInput::Kind::Button &&
        event.input.pressed && is_button(event.input, SurfaceButton::Erase) && shiftHeld.load()) {
        flexerCopyPendingSource = flexerBank * 16 + flexerLastTouchedPad;
        flexerCopySource = -2;
        flexerCopyDestination = -1;
        return true;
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
        return true;
    }
    if (flexerOpen.load() && event.input.kind == SurfaceInput::Kind::Button && event.input.pressed &&
        is_button(event.input, SurfaceButton::WheelPush)) {
        flexerQuantize.store(!flexerQuantize.load(std::memory_order_relaxed), std::memory_order_release);
        return true;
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
        return true;
    }
    return false;
}
