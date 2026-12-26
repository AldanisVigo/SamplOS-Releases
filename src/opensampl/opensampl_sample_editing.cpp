// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/popup_style.h"
#include "opensampl/display_type.h"
#include "opensampl/sample_trim.h"
#include "opensampl/mute_group.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>

using opensampl::trimMarkerPosition;
using opensampl::trimMarkerRange;

void OpenSamplApp::refreshThresholdPreview(unsigned pad) {
    const auto& slot = slots[pad];
    const auto sample = std::atomic_load(&slot.sample);
    const float start = slot.start.load(), end = slot.end.load();
    const int sequence = activePattern.load();
    if (sample != thresholdSource || start != thresholdStart || end != thresholdEnd) {
        thresholdSource = sample;
        thresholdStart = start;
        thresholdEnd = end;
        thresholdOnsets = {};
        previewSensitivity = -1;
        if (sample && sample->frames() && end > start) {
            const auto [begin, finish] = trimMarkerRange(start, end, int(sample->frames()));
            thresholdOnsets = opensampl_sample_analysis::findOnsets(sample->stereo, size_t(begin), size_t(finish), sample->rate);
        }
    }
    if (previewSensitivity != thresholdSensitivity || thresholdPreviewPad != int(pad) ||
        thresholdPreviewSequence != sequence) {
        thresholdPreviewPad = int(pad);
        thresholdPreviewSequence = sequence;
        previewSensitivity = thresholdSensitivity;
        const auto [begin, finish] = sample && sample->frames() && end > start
            ? trimMarkerRange(start, end, int(sample->frames())) : std::pair{0, 0};
        thresholdBoundaries = opensampl_sample_analysis::thresholdSlices(thresholdOnsets, size_t(finish - begin), thresholdSensitivity);
        if (chopZeroSnap) snapThresholdMarkers();
        const int lastSlice = std::max(0, int(thresholdBoundaries.size()) - 2);
        auto& marker = slots[pad].chopMarker;
        marker.store(std::clamp(marker.load(), 0, lastSlice));
        displayInputChanged.store(true, std::memory_order_release);
    }
}

bool OpenSamplApp::thresholdPreviewReady(unsigned pad, const Sample* sample, float start, float end) const {
    return sample && sample == thresholdSource.get() && start == thresholdStart && end == thresholdEnd &&
        previewSensitivity == thresholdSensitivity && thresholdPreviewPad == int(pad) &&
        thresholdPreviewSequence == activePattern.load();
}

void OpenSamplApp::serviceChopAssignment() {
    const auto request = std::exchange(chopRequested, std::nullopt);
    if (page.load() != 1 || editTab.load() != 1 || sampleEditToolsOpen.load()) return;
    const bool manual = manualChopMode.load();
    const int pad = manual ? manualChopSource.load() : selectedPad.load();
    if (pad < 0 || pad >= int(slots.size())) return;
    const int mode = manual ? 0 : thresholdChopMode ? 2 : 1;
    if (mode == 2) refreshThresholdPreview(unsigned(pad));
    if (!request || recording.load() || request->sequence != activePattern.load() ||
        request->pad != pad || request->mode != mode) return;
    const auto sample = request->sample.lock();
    if (!sample || sample != (manual ? manualSourceSample : std::atomic_load(&slots[size_t(pad)].sample))) return;

    EditHistoryScope history(*this);
    if (manual) {
        notice.store(assignManualChopsToNewSequence() ? 4 : 2);
    } else if (chopSample(unsigned(pad), mode == 2 ? &thresholdBoundaries : nullptr)) {
        activeBank.store(pad / 16);
        selectedPad.store((pad / 16) * 16);
        clearChopTune();
        page.store(0);
        notice.store(4);
    } else notice.store(2);
}

juce::File OpenSamplApp::sampleStorageRoot() const { return sdRoot(); }

void OpenSamplApp::startTuneAnalysis(unsigned pad) {
    if (tuneAnalysis.valid()) return;
    const auto& slot = tuningChops() ? chopTuneSlots[size_t(chopTuneSelected)] : slots[pad];
    const auto sample = std::atomic_load(&slot.sample);
    if (!sample) return;
    analyzedSample = sample;
    analyzedStart = slot.start.load();
    analyzedEnd = slot.end.load();
    if (!sample->frames()) return;
    const auto [first, last] = trimMarkerRange(analyzedStart, analyzedEnd, int(sample->frames()));
    const size_t begin = size_t(first), end = size_t(last);
    try {
        tuneAnalysis = std::async(std::launch::async, [sample, begin, end] {
            const bool factoryBreak = sample->path.startsWith("/content/Samples/") &&
                begin == 0 && end == sample->frames();
            const int sourceBpm = factoryBreak ? opensampl_sample_analysis::factoryBreakBpm(
                sample->name.toStdString(), double(sample->frames()) / sample->rate) : 0;
            return opensampl_sample_analysis::analyze(sample->stereo, begin, end, sample->rate, sourceBpm);
        });
    } catch (const std::exception&) {
        analyzedTune = {};
    }
}

void OpenSamplApp::adjustTrimMarker(unsigned pad, bool start, int amount, TrimAdjustment adjustment) {
    auto& slot = slots[pad];
    const auto sample = std::atomic_load(&slot.sample);
    if (!sample || sample->frames() < 2 || (amount == 0 && adjustment != TrimAdjustment::Fader)) return;
    const int frames = int(sample->frames());
    const auto [first, last] = trimMarkerRange(slot.start.load(), slot.end.load(), frames);
    const int low = start ? 0 : first + 1;
    const int high = start ? last - 1 : frames;
    const int current = start ? first : last;
    int requested;
    if (adjustment == TrimAdjustment::Fader) {
        requested = low + int(std::lround(double(high - low) * amount / 127.));
    } else {
        const int step = adjustment == TrimAdjustment::FrameStep ? 1 :
            std::max(1, int(std::lround(frames / (127. * slot.zoom.load()))));
        requested = current + amount * step;
    }
    const int next = std::clamp(requested, low, high);
    if (current == next) return;
    const float position = trimMarkerPosition(next, frames, start);
    // Keep normalized start/end strictly ordered for existing project readers.
    if (start) slot.start.store(std::min(position, std::nextafter(slot.end.load(), 0.f)));
    else slot.end.store(std::max(position, std::nextafter(slot.start.load(), 1.f)));
    publishSampleEditFields(pad, 0, start ? 0 : 1);
}

const opensampl_sample_edit::Waveform& OpenSamplApp::sampleEditWaveform(
    const std::shared_ptr<const Sample>& sample, opensampl_sample_edit::WaveformView view) {
    using namespace opensampl_sample_edit;
    if (sampleEditWaveJob.valid() &&
        sampleEditWaveJob.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        sampleEditWaveIndexSource = sampleEditWaveJobSource;
        try { sampleEditWaveIndex = sampleEditWaveJob.get(); }
        catch (const std::exception&) { sampleEditWaveIndex.clear(); }
        sampleEditWaveSource.reset();
    }
    const bool indexed = sampleEditWaveIndexSource.lock() == sample;
    if (!indexed && !sampleEditWaveJob.valid() && sample->frames() > waveformColumns * 16u) {
        sampleEditWaveJobSource = sample;
        try {
            sampleEditWaveJob = std::async(std::launch::async, [sample] {
                return indexWaveformPeaks(sample->stereo);
            });
        } catch (const std::exception&) {
            sampleEditWaveIndexSource = sample;
            sampleEditWaveIndex.clear();
        }
    }
    if (sampleEditWaveSource.lock() != sample || sampleEditWaveView.start != view.start ||
        sampleEditWaveView.end != view.end) {
        static const std::vector<float> noIndex;
        sampleEditWavePeaks = measureWaveform(sample->stereo, view, indexed ? sampleEditWaveIndex : noIndex);
        sampleEditWaveSource = sample;
        sampleEditWaveView = view;
    }
    return sampleEditWavePeaks;
}

int OpenSamplApp::automaticChopFrames(unsigned pad, const Sample& sample,
                                     const std::vector<float>* boundaries,
                                     std::array<size_t, 17>& edges) const {
    const auto& slot = slots[pad];
    const float start = slot.start.load(), end = slot.end.load();
    if (sample.frames() == 0 || start < 0.f || end > 1.f || !(end > start)) return 0;
    if (boundaries && (boundaries->size() < 2 || boundaries->size() > edges.size() ||
        !thresholdPreviewReady(pad, &sample, start, end))) return 0;

    const int total = int(sample.frames());
    const int count = boundaries ? int(boundaries->size()) - 1 : std::clamp(slot.chopCount.load(), 2, 16);
    const auto [first, finish] = trimMarkerRange(start, end, total);
    if (finish - first < count) return 0;
    edges[0] = size_t(first);
    edges[size_t(count)] = size_t(finish);
    for (int i = 1; i < count; ++i) {
        const float fraction = boundaries ? (*boundaries)[size_t(i)] : slot.chopPositions[size_t(i)].load();
        if (!(fraction > 0.f && fraction < 1.f)) return 0;
        const size_t boundary = size_t(first) + opensampl_sample_analysis::chopFrame(fraction, size_t(finish - first));
        if (boundary <= edges[size_t(i - 1)] || boundary >= size_t(finish)) return 0;
        edges[size_t(i)] = boundary;
    }
    // Every assigned pad needs a range that the pad trim format can store.
    for (int i = 0; i < count; ++i) {
        const float begin = i == 0 ? start : trimMarkerPosition(int(edges[size_t(i)]), total, true);
        const float last = i + 1 == count ? end : trimMarkerPosition(int(edges[size_t(i + 1)]), total, false);
        if (!(begin < last)) return 0;
    }
    return count;
}

bool OpenSamplApp::chopSample(unsigned pad, const std::vector<float>* boundaries) {
    if (pad >= 128) return false;
    const auto sample = std::atomic_load(&slots[pad].sample);
    if (!sample) return false;
    std::array<size_t, 17> frames {};
    const int sliceCount = automaticChopFrames(pad, *sample, boundaries, frames);
    if (sliceCount < 2) return false;
    const unsigned count = unsigned(sliceCount);
    const float first = slots[pad].start.load(), last = slots[pad].end.load();
    std::array<std::shared_ptr<const Sample>, 16> pitchedSlices;
    std::array<bool, 16> reversed {};
    for (unsigned i = 0; i < count; ++i) {
        const auto* tune = stagedChopTune(pad, i, boundaries ? 2 : 1);
        const auto& settings = tune ? *tune : slots[pad];
        reversed[i] = settings.reverse.load();
        const double pitch = settings.pitch.load() + settings.fineTune.load() / 100.0;
        if (pitch != 0.) {
            pitchedSlices[i] = renderChopPitch(*sample, frames[i], frames[i + 1], pitch, true);
            if (!pitchedSlices[i]) return false;
        }
    }
    const unsigned firstPad = (pad / 16) * 16;
    std::array<int, opensampl_mute_group::maxGroup + 1> groupUse {};
    for (unsigned i = 0; i < slots.size(); ++i) {
        if (i >= firstPad && i < firstPad + count) continue;
        const int group = slots[i].muteGroup.load();
        if (group > 0 && group <= opensampl_mute_group::maxGroup) ++groupUse[size_t(group)];
    }
    const int chopGroup = int(std::min_element(groupUse.begin() + 1, groupUse.end()) - groupUse.begin());
    for (unsigned i = 0; i < count; ++i) {
        auto& slot = slots[firstPad + i];
        std::atomic_store(&slot.sample, pitchedSlices[i] ? pitchedSlices[i] : sample);
        std::atomic_store(&slot.layers, std::shared_ptr<const PadLayers>{});
        std::atomic_store(&slot.keygroup, std::shared_ptr<const KeygroupProgram>{});
        const float begin = i == 0 ? first : trimMarkerPosition(int(frames[i]), int(sample->frames()), true);
        const float end = i + 1 == count ? last : trimMarkerPosition(int(frames[i + 1]), int(sample->frames()), false);
        slot.start.store(pitchedSlices[i] ? 0.f : begin);
        slot.end.store(pitchedSlices[i] ? 1.f : end);
        slot.gated.store(false);
        slot.mono.store(true);
        slot.muted.store(false);
        slot.muteGroup.store(chopGroup); slot.linkedPad.store(-1); slot.stretchValues = defaultStretchValues;
        slot.fadeIn.store(0.f); slot.fadeOut.store(0.f);
        slot.articulation.store(0); slot.articulationRate.store(3); slot.articulationHits.store(3);
        for (auto& mask : slot.muteTargets) mask.store(0);
        std::atomic_store(&sampleEq6Profiles[size_t(&slot - slots.data())], std::shared_ptr<const opensampl_input_fx::PadEq6>{});
        // Slice pads should be playable immediately, even when a destination pad
        // previously had a loop or pitch/speed setting from another sample.
        slot.loop.store(false);
        slot.reverse.store(reversed[i]);
        slot.pitch.store(0);
        slot.fineTune.store(0.f);
        slot.stretch.store(1.0f);
        resetPadLfo(slot);
    }
    const int sequence = activePattern.load(std::memory_order_relaxed);
    for (unsigned i = 0; i < count; ++i) {
        const unsigned destination = firstPad + i;
        assignedChopSamples[{sequence, destination}] = std::atomic_load(&slots[destination].sample);
        captureSoundKitPad(sequence, destination);
    }
    publishTypedDrumKit();
    return true;
}
float OpenSamplApp::chopPlaybackPosition() const {
    const float preview = chopPreviewPlayhead.load(std::memory_order_relaxed);
    if (preview >= 0.f) return preview;
    const int auditionPad = manualAuditionPad.load(std::memory_order_relaxed);
    if (manualChopMode.load() && manualChopRunning.load() && auditionPad >= 0 && auditionPad < 128)
        return padPlayhead[size_t(auditionPad)].load(std::memory_order_relaxed);
    return -1.f;
}

float OpenSamplApp::chopViewStart(unsigned pad, float span) const {
    const auto& slot = slots[pad];
    const float start = slot.start.load(), end = slot.end.load();
    const bool manual = manualChopMode.load(), right = chopFocusRight.load();
    const int marker = slot.chopMarker.load();
    const int boundary = marker + (right ? 1 : 0);
    float left = (manual ? chopViewportCentre.load() : (start + end) * .5f) - span * .5f;
    if (chopMarkerSelected.load() && chopFollowMarker.load()) {
        float at = -1.f;
        if (manual && marker >= 0 && marker < manualSliceCount.load()) {
            at = (right ? manualSliceEnds : manualSliceStarts)[size_t(marker)].load();
        } else if (thresholdChopMode && thresholdPreviewReady(pad, std::atomic_load(&slot.sample).get(), start, end) &&
                   boundary >= 0 &&
                   size_t(boundary) < thresholdBoundaries.size()) {
            at = start + (end - start) * thresholdBoundaries[size_t(boundary)];
        } else if (!manual && !thresholdChopMode && boundary >= 0 && boundary <= slot.chopCount.load()) {
            at = start + (end - start) * slot.chopPositions[size_t(boundary)].load();
        }
        if (at >= 0.f) left = at - span * (right ? .94f : .06f);
    }
    return std::clamp(left, 0.f, 1.f - span);
}

int OpenSamplApp::sampleEditFieldCount(int tab) const {
    switch (tab) {
        case 0:
        case 3:
        case 12: return 3;
        case 6: return sampleLfoTiming ? 2 : 4;
        case 7: return sampleStretchMode == SampleStretchMode::Varispeed ? 1 : 4;
        case 8: return 1;
        default: return 4;
    }
}

int OpenSamplApp::sampleEditControlContext() const {
    const int tab = editTab.load();
    const bool manual = tab == 1 && manualChopMode.load();
    const int pad = std::clamp(manual ? manualChopSource.load() : selectedPad.load(), 0, 127);
    int field = editControl.load();
    if (tab == 2 && padLayersOpen) field = 4 + padLayerRow;
    if (tab == 5) field = sampleEq6Parameter;
    if (tab == 6 && sampleLfoTiming) field += 4;
    if (tab == 7) field += 4 * int(sampleStretchMode);
    if (tuningChops()) field += 4 * (chopTuneSelected + 1);
    // Reserve separate ranges for the sequence, pad, tab and its subpages.
    return ((activePattern.load() * 128 + pad) * 16 + tab) * 128 + field;
}
OpenSamplApp::ManualChopSnapshot OpenSamplApp::captureManualChopSnapshot() const {
    ManualChopSnapshot result;
    result.count = manualSliceCount.load();
    result.tunings = manualChopTunings;
    for (int i = 0; i < 16; ++i) {
        result.starts[size_t(i)] = manualSliceStarts[size_t(i)].load();
        result.ends[size_t(i)] = manualSliceEnds[size_t(i)].load();
    }
    return result;
}

void OpenSamplApp::restoreManualChopSnapshot(const ManualChopSnapshot& snapshot) {
    const int count = std::clamp(snapshot.count, 0, 16);
    for (int i = 0; i < 16; ++i) {
        manualSliceStarts[size_t(i)].store(snapshot.starts[size_t(i)]);
        manualSliceEnds[size_t(i)].store(snapshot.ends[size_t(i)]);
    }
    manualChopTunings = snapshot.tunings;
    manualEdgeGesture = -1;
    manualSliceCount.store(count);
    manualLastBoundary = count ? snapshot.starts[size_t(count - 1)] : manualSourceStart;
    manualChopRunning.store(false);
    manualAuditionPad.store(-1);
    manualAuditionSerial.fetch_add(1, std::memory_order_release);
    const int source = manualChopSource.load();
    if (source >= 0 && source < 128) {
        auto& slot = slots[size_t(source)];
        slot.chopCount.store(count);
        slot.chopMarker.store(count ? count - 1 : 0);
        if (manualSourceSample) {
            std::atomic_store(&slot.sample, manualSourceSample);
            slot.start.store(manualSourceStart);
            slot.end.store(manualSourceEnd);
        }
    }
    chopMarkerSelected.store(count != 0);
    std::atomic_store(&previewRequested, std::shared_ptr<const PreviewRequest>{});
    std::atomic_store(&previewPublished, std::shared_ptr<const PreviewVoice>{});
    if (source >= 0 && source < 128) refreshChopTune(unsigned(source), true);
}

void OpenSamplApp::checkpointManualChop() {
    if (manualChopUndo.size() >= 64) manualChopUndo.erase(manualChopUndo.begin());
    manualChopUndo.push_back(captureManualChopSnapshot());
    manualChopRedo.clear();
}

void OpenSamplApp::undoManualChop(bool redo) {
    auto& from = redo ? manualChopRedo : manualChopUndo;
    auto& to = redo ? manualChopUndo : manualChopRedo;
    if (from.empty()) return;
    if (to.size() >= 64) to.erase(to.begin());
    to.push_back(captureManualChopSnapshot());
    const auto snapshot = from.back();
    from.pop_back();
    restoreManualChopSnapshot(snapshot);
}

void OpenSamplApp::rememberManualChops(bool keepEmpty) {
    const int pad = manualChopSource.load();
    if (chopWorkspaceSequence < 0 || pad < 0 || !manualSourceSample) return;
    const auto key = std::make_pair(chopWorkspaceSequence, unsigned(pad));
    const auto previous = savedManualChops.find(key);
    const bool previouslySaved = previous != savedManualChops.end() &&
        previous->second.sample.lock() == manualSourceSample;
    if (manualSliceCount.load() || keepEmpty || previouslySaved)
        savedManualChops[key] = {manualSourceSample, captureManualChopSnapshot(), manualSourceStart, manualSourceEnd};
}

bool OpenSamplApp::restoreSavedManualChops(int sequence, unsigned pad) {
    const auto found = savedManualChops.find({sequence, pad});
    if (!manualSourceSample || found == savedManualChops.end() ||
        found->second.sample.lock() != manualSourceSample) return false;
    const auto& saved = found->second;
    manualSourceStart = saved.sourceStart;
    manualSourceEnd = saved.sourceEnd;
    for (int i = 0; i < saved.markers.count; ++i) {
        manualSliceStarts[size_t(i)].store(saved.markers.starts[size_t(i)]);
        manualSliceEnds[size_t(i)].store(saved.markers.ends[size_t(i)]);
    }
    manualLastBoundary = saved.markers.count ? saved.markers.starts[size_t(saved.markers.count - 1)] : manualSourceStart;
    manualChopTunings = saved.markers.tunings;
    manualSliceCount.store(saved.markers.count);
    return true;
}

void OpenSamplApp::restoreRecordedChopMarkers(int sequence, int source) {
    const auto snapshot = std::atomic_load(&midiPlayback);
    if (!snapshot || !manualSourceSample) return;

    // A recording stores complete slice ranges in the MIDI notes. Recover
    // those ranges rather than filling gaps between slices that were played.
    std::map<float, float> ranges;
    for (const auto& note : snapshot->notes)
        if (note.pattern == sequence && note.lane == source && note.chop.active())
            ranges.insert_or_assign(note.chop.start, note.chop.end);

    int count = 0;
    for (const auto& [start, end] : ranges) {
        if (size_t(count) == manualSliceStarts.size()) break;
        manualSliceStarts[size_t(count)].store(start);
        manualSliceEnds[size_t(count)].store(end);
        manualSourceStart = std::min(manualSourceStart, start);
        manualSourceEnd = std::max(manualSourceEnd, end);
        ++count;
    }
    if (count == 0) return;
    manualLastBoundary = manualSliceStarts[size_t(count - 1)].load();
    manualSliceCount.store(count);
}

void OpenSamplApp::openSampleEditTool(int tab) {
    if (tab == 3) chopTuneInEditor = false; // The tool grid opens pad tuning.
    if (tab == 1) {
        const int sequence = activePattern.load();
        const int source = std::clamp(selectedPad.load(), 0, 127);
        if (manualChopMode.load() && (chopWorkspaceSequence != sequence || manualChopSource.load() != source))
            leaveManualChopAudition();
        // Snapshot the source sequence before chop audition overwrites
        // any live pad (often pads 1-16 holding the original drums).
        // Do not recapture the whole live kit at B3: it would bake those
        // temporary chops into the original sequence's playback kit.
        auto& kit = sequenceKits[size_t(sequence)];
        if (!kit) captureSoundKit(sequence);
        auto& sl = slots[size_t(source)];
        // The live slot can still reflect an audition. The sequence owns the
        // source sample and trim even when another sequence uses the same pad.
        const auto& assignment = (*kit)[size_t(source)];
        const auto sample = assignment.sample;
        if (sample != std::atomic_load(&sl.sample)) restoreSoundKit(sequence);
        selectedPad.store(source);
        const bool sameSource = chopWorkspaceSequence == sequence &&
            manualChopSource.load() == source && manualSourceSample == sample;
        const int mode = sameSource ? chopWorkspaceMode : 0;
        if (!sameSource && chopWorkspaceMode == 0) rememberManualChops();
        chopWorkspaceSequence = sequence;
        chopWorkspaceMode = mode;
        manualChopSource.store(source);
        if (!sameSource) {
            manualChopUndo.clear(); manualChopRedo.clear();
            manualSourceSample = sample;
            manualSourceStart = assignment.start; manualSourceEnd = assignment.end;
            manualLastBoundary = manualSourceStart;
            manualChopTunings = {};
            manualSliceCount.store(0); manualChopRunning.store(false);
            sl.chopMarker.store(0);
            if (!restoreSavedManualChops(chopWorkspaceSequence, unsigned(source)))
                restoreRecordedChopMarkers(chopWorkspaceSequence, source);
        }
        thresholdChopMode = mode == 2;
        manualChopMode.store(mode == 0); manualChopClearConfirm.store(false);
        sl.zoom.store(1.0f); chopViewportCentre.store(0.5f);
        chopFocusRight.store(false);
        chopFollowMarker.store(true);
        chopMarkerSelected.store(false);
        if (mode == 0) refreshChopTune(unsigned(source), true);
    }
    page.store(1);
    notice.store(0);
    editTab.store(tab);
    editControl.store(0);
}

bool OpenSamplApp::sampleEditToolsSurface(const SurfaceEvent& event) {
    const auto status = event.midi.status & 0xf0;
    const bool down = status == 0x90 && event.midi.value != 0;
    const bool up = status == 0x80 || (status == 0x90 && event.midi.value == 0);
    const bool pad = event.pad >= 0 && event.pad < int(sampleEditToolTabs.size());
    if (pad && up && sampleEditToolsConsumed[size_t(event.pad)]) {
        sampleEditToolsConsumed[size_t(event.pad)] = false;
        return true;
    }
    if (!sampleEditToolsOpen.load()) return false;
    if (is_button(event.input, SurfaceButton::Shift)) {
        shiftHeld.store(event.input.pressed);
        return true;
    }
    if (pad) {
        if (down) {
            const auto index = size_t(event.pad);
            sampleEditToolsConsumed[index] = true;
            const int tab = sampleEditTools(shiftHeld.load())[index];
            if (tab == 13) {
                flattenController.openForSelectedPad();
            } else if (tab == 14) {
                smartKitController.open();
            } else if (tab == 15) {
                openPadWaveEditor();
            } else if (tab >= 0) {
                openSampleEditTool(tab);
                sampleEditToolsOpen.store(false);
            }
        }
        // A pad already held before opening the picker still needs its release.
        return !up;
    }
    if (is_control(event.input, SurfaceControl::MainVolume) ||
        is_button(event.input, SurfaceButton::Play) ||
        is_button(event.input, SurfaceButton::Stop) ||
        (shiftHeld.load() && is_button(event.input, SurfaceButton::Loop))) return false;
    if (event.input.pressed && (is_button(event.input, SurfaceButton::TopLeft) ||
                                is_button(event.input, SurfaceButton::Sample))) {
        const bool main = is_button(event.input, SurfaceButton::Sample) && !shiftHeld.load();
        page.store(main ? 0 : sampleEditToolsReturnPage);
        sampleEditToolsOpen.store(false);
    }
    return true;
}

void OpenSamplApp::drawSampleEditTools(juce::Graphics& g) {
    using namespace opensampl_popup;
    constexpr std::array<const char*, 16> names {{
        "Trim", "Chop", "Pad", "Tune", "Envelope", "EQ6", "Mod", "Stretch", "Loop", "Stems",
        "Bit Reduce", "Channels", "Articulations", "Flatten Pad", "SmartKit", "Wave Edit"
    }};
    const auto text = [&](const juce::String& label, int x, int y, int w, int h, float size,
                          juce::Colour colour, juce::Justification align) {
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.setColour(colour);
        g.drawFittedText(label, x, y, w, h, align, 1);
    };
    const auto left = juce::Justification::centredLeft;
    const auto centre = juce::Justification::centred;
    screen(g);
    card(g, {5.f, 6.f, 310.f, 228.f});
    const bool shifted = shiftHeld.load();
    const auto& tools = sampleEditTools(shifted);
    text("Sample Edit", 13, 13, 195, 24, 21.f, ink, left);
    if (shifted)
        text("SHIFT BANK", 209, 16, 95, 15, 10.f, accent, juce::Justification::centredRight);
    const int samplePad = std::clamp(selectedPad.load(), 0, 127);
    const auto sample = std::atomic_load(&slots[size_t(samplePad)].sample);
    const auto padName = juce::String::charToString(juce::juce_wchar('A' + samplePad / 16)) +
        juce::String(samplePad % 16 + 1);
    text(padName + "  /  " + (sample ? sample->name : juce::String("No sample loaded")),
         14, 39, 290, 15, 10.f, muted, left);
    for (unsigned pad = 0; pad < tools.size(); ++pad) {
        const int tab = tools[pad];
        const int x = sampleToolsX + int(pad % 4) * sampleToolsDX;
        const int y = sampleToolsY + int(3 - pad / 4) * sampleToolsDY;
        const juce::Rectangle<float> rect {float(x), float(y), float(sampleToolsW), float(sampleToolsH)};
        if (tab >= 0) {
            g.setColour(selected);
            g.fillRoundedRectangle(rect, 4.f);
        }
        g.setColour(tab >= 0 ? border : border.withAlpha(.45f));
        g.drawRoundedRectangle(rect, 4.f, 1.f);
        if (tab >= 0) {
            text(juce::String(pad + 1), x + 4, y + 1, 23, 11, 8.f, accent, left);
            text(shifted && tab == 6 ? "LFO" : names[size_t(tab)], x + 3, y + 10,
                 sampleToolsW - 6, 18, 11.f, ink, centre);
        }
    }
    text("B1 BACK", 13, 213, 88, 15, 9.f, muted, left);
    text(shifted ? "RELEASE SHIFT FOR MAIN TOOLS" : "HOLD SHIFT FOR MORE TOOLS",
         96, 213, 208, 15, 10.f, accent, juce::Justification::centredRight);
}

bool OpenSamplApp::padMuteTargetsSurface(const SurfaceEvent& event) {
    const bool pad = event.pad >= 0 && event.pad < 16;
    const auto status = event.midi.status & 0xf0;
    const bool down = status == 0x90 && event.midi.value;
    const bool up = status == 0x80 || (status == 0x90 && !event.midi.value);
    if (pad && up && padMuteTargetsConsumed[size_t(event.pad)]) {
        padMuteTargetsConsumed[size_t(event.pad)] = false;
        return true;
    }
    if (!padMuteTargetsOpen) return false;
    if (is_button(event.input, SurfaceButton::Shift)) {
        shiftHeld.store(event.input.pressed);
        return true;
    }
    if (pad) {
        if (down) {
            padMuteTargetsConsumed[size_t(event.pad)] = true;
            const int source = selectedPad.load();
            const int target = padMuteTargetBank * 16 + event.pad;
            if (source != target) {
                slots[size_t(source)].muteTargets[size_t(target / 64)].fetch_xor(uint64_t(1) << (target % 64));
                publishPadPerformance(unsigned(source));
            }
        }
        return !up;
    }
    if (is_control(event.input, SurfaceControl::MainVolume) ||
        is_button(event.input, SurfaceButton::Stop) || is_button(event.input, SurfaceButton::Play)) return false;
    if (event.input.pressed && (is_button(event.input, SurfaceButton::TopLeft) ||
        is_button(event.input, SurfaceButton::Sample))) {
        padMuteTargetsOpen = false;
    } else if (event.input.pressed && is_button(event.input, SurfaceButton::PadBank)) {
        padMuteTargetBank = (padMuteTargetBank + 1) % 8;
    }
    return true;
}

void OpenSamplApp::drawPadMuteTargets(juce::Graphics& g) {
    using namespace opensampl_popup;
    screen(g);
    card(g, {5.f, 6.f, 310.f, 228.f});
    const int source = selectedPad.load();
    const auto padName = [](int pad) {
        return juce::String::charToString(juce::juce_wchar('A' + pad / 16)) + juce::String(pad % 16 + 1);
    };
    g.setColour(ink);
    g.setFont(juce::Font(opensampl_display::type(21.f)));
    g.drawText("Mute Targets", 13, 13, 294, 24, juce::Justification::centredLeft);
    g.setFont(juce::Font(opensampl_display::type(11.f)));
    g.setColour(muted);
    g.drawText(padName(source) + " mutes selected pads when hit", 14, 39, 290, 15, juce::Justification::centredLeft);
    for (int pad = 0; pad < 16; ++pad) {
        const int target = padMuteTargetBank * 16 + pad;
        const bool active = slots[size_t(source)].muteTargets[size_t(target / 64)].load() &
                            (uint64_t(1) << (target % 64));
        const int x = sampleToolsX + pad % 4 * sampleToolsDX;
        const int y = sampleToolsY + (3 - pad / 4) * sampleToolsDY;
        g.setColour(active ? selected : opensampl_popup::surface);
        g.fillRoundedRectangle(float(x), float(y), float(sampleToolsW), float(sampleToolsH), 4.f);
        g.setColour(active ? accent : target == source ? muted : ink);
        g.drawText(padName(target), x, y, sampleToolsW, sampleToolsH, juce::Justification::centred);
    }
    g.setColour(muted);
    g.drawText("B1 BACK", 13, 213, 88, 15, juce::Justification::centredLeft);
    g.drawText("PAD BANK", 217, 213, 86, 15, juce::Justification::centredRight);
}
