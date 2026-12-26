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

using opensampl_surface::padLinkChoice;

bool OpenSamplApp::surfaceSampleEditor(const SurfaceEvent& event, bool trimStartKnob, int trimValue, int previousTrimValue, int previousChopK3) {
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
        return true;
    }
    if (page.load() == 1 && editTab.load() == 2 && !event.syncing &&
        (is_control(event.input, SurfaceControl::K1) || is_control(event.input, SurfaceControl::K2))) {
        setPadFade(unsigned(selectedPad.load()), is_control(event.input, SurfaceControl::K1),
                   float(event.input.value) / 127.f);
        return true;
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
            return true;
        }
        if (tab == 12) {
            if (c < 3) {
                auto& value = c == 0 ? sl.articulation : c == 1 ? sl.articulationRate : sl.articulationHits;
                const int next = adjustedStep(value.load(), c == 2 ? 2 : 0, c == 0 ? 3 : c == 1 ? 5 : 8);
                if (value.exchange(next) != next) publishPadPerformance(unsigned(pad));
            }
            return true;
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
                return true;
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
                if (sl.pitch.exchange(pitch) == pitch) return true;
            } else if (c == 1) {
                const bool reverse = switched(sl.reverse.load());
                if (sl.reverse.exchange(reverse) == reverse) return true;
            } else if (c == 2) {
                const float fine = adjusted(sl.fineTune.load(), -100.f, 100.f);
                if (sl.fineTune.exchange(fine) == fine) return true;
            } else return true;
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
        return true;
    }
    if (page.load() == 1 && editTab.load() == 7 && sampleStretchMode == SampleStretchMode::Encoder &&
        trimStartKnob && !event.syncing) {
        if (!sampleEditTask.valid() && previousTrimValue >= 0 && trimValue != previousTrimValue) {
            sampleStretchPercent = std::clamp(sampleStretchPercent + trimValue - previousTrimValue, 25, 400);
            clearSampleEditFeedback(SampleEditAction::Stretch);
        }
        return true;
    }
    if (page.load() == 1 && editTab.load() == 0 && !event.syncing &&
        (trimStartKnob || is_control(event.input, SurfaceControl::K3))) {
        const int previous = trimStartKnob ? previousTrimValue : previousChopK3;
        editControl.store(trimStartKnob ? 0 : 1);
        if (previous >= 0)
            adjustTrimMarker(unsigned(std::clamp(selectedPad.load(), 0, 127)), trimStartKnob,
                             trimValue - previous, shiftHeld.load() ? TrimAdjustment::FrameStep
                                                                  : TrimAdjustment::ZoomStep);
        return true;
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
        return true;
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
            return true;
        }

        const int count = manual ? manualSliceCount.load() : std::clamp(sl.chopCount.load(), 2, 16);
        if (count == 0) return true;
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
                if (boundary == 0 || boundary == count) return true;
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
        return true;
    }
    return false;
}
