// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"

float OpenSamplApp::snapChopMarker(const Sample* sample, float requested, float low, float high,
                                  float start, float end, float direction) {
    if (!sample || !sample->frames() || end <= start) return requested;

    using namespace opensampl_sample_analysis;
    const size_t frames = sample->frames();
    const auto absolute = [start, end](float marker) {
        return double(start) + double(end - start) * marker;
    };
    size_t first = size_t(std::ceil(absolute(low) * frames));
    size_t last = size_t(std::floor(absolute(high) * frames));
    const size_t target = chopFrame(float(absolute(requested)), frames);
    // Relative controls must advance towards the next crossing as the
    // knob moves, even when the current crossing is closer to the target.
    if (direction > 0.f) first = std::max(first, target);
    if (direction < 0.f) last = std::min(last, target);
    const auto radius = std::max(size_t(1), size_t(sample->rate * 0.005));
    const auto snapped = nearestZeroCrossing(sample->stereo, target, first, last, radius);
    if (!snapped) return requested;
    return std::clamp(float((double(*snapped) / frames - start) / (end - start)), low, high);
}

float OpenSamplApp::editChopMarker(const Sample* sample, float requested, float low, float high,
                                   float start, float end, float direction) const {
    const float proposed = std::clamp(requested, low, high);
    return chopZeroSnap ? snapChopMarker(sample, proposed, low, high, start, end, direction) : proposed;
}

void OpenSamplApp::snapChopRegions(unsigned pad) {
    auto& slot = slots[pad];
    const auto source = std::atomic_load(&slot.sample);
    const float start = slot.start.load(), end = slot.end.load();
    if (!source || !source->frames() || end <= start) return;
    const float frame = 1.f / (source->frames() * (end - start));
    for (int i = 1, count = slot.chopCount.load(); i < count; ++i) {
        auto& marker = slot.chopPositions[size_t(i)];
        const float low = slot.chopPositions[size_t(i - 1)].load() + frame;
        const float high = slot.chopPositions[size_t(i + 1)].load() - frame;
        const float current = marker.load();
        if (current >= low && current <= high)
            marker.store(snapChopMarker(source.get(), current, low, high, start, end));
    }
}

void OpenSamplApp::setChopRegionCount(unsigned pad, int count) {
    auto& slot = slots[pad];
    count = std::clamp(count, 2, 16);
    if (count == slot.chopCount.load()) return;
    slot.chopCount.store(count);
    slot.chopMarker.store(std::clamp(slot.chopMarker.load(), 0, count - 1));
    for (int i = 0; i <= count; ++i) slot.chopPositions[size_t(i)].store(float(i) / count);
    if (chopZeroSnap) snapChopRegions(pad);
    if (chopTuneMode == 1) clearChopTune();
}

void OpenSamplApp::snapThresholdMarkers() {
    if (!thresholdSource || !thresholdSource->frames() || thresholdEnd <= thresholdStart) return;
    const float frame = 1.f / (thresholdSource->frames() * (thresholdEnd - thresholdStart));
    for (size_t i = 1; i + 1 < thresholdBoundaries.size(); ++i) {
        const float low = thresholdBoundaries[i - 1] + frame;
        const float high = thresholdBoundaries[i + 1] - frame;
        auto& marker = thresholdBoundaries[i];
        if (marker >= low && marker <= high)
            marker = snapChopMarker(thresholdSource.get(), marker, low, high, thresholdStart, thresholdEnd);
    }
}

void OpenSamplApp::setManualChopEdge(int marker, bool startEdge, float position, int count, bool gesture) {
    const auto index = size_t(marker);
    if ((startEdge ? manualSliceStarts : manualSliceEnds)[index].load() == position) return;
    if (gesture) {
        const int edge = marker * 2 + int(startEdge);
        const auto now = Clock::now();
        if (manualEdgeGesture != edge || now - manualEdgeTime > std::chrono::milliseconds(300))
            checkpointManualChop();
        manualEdgeGesture = edge;
        manualEdgeTime = now;
    }
    if (startEdge) {
        const float previous = manualSliceStarts[size_t(marker)].exchange(position);
        if (marker > 0 && manualSliceEnds[size_t(marker - 1)].load() == previous)
            manualSliceEnds[size_t(marker - 1)].store(position);
    } else {
        const float previous = manualSliceEnds[size_t(marker)].exchange(position);
        if (marker + 1 < count && manualSliceStarts[size_t(marker + 1)].load() == previous)
            manualSliceStarts[size_t(marker + 1)].store(position);
    }
    manualLastBoundary = manualSliceStarts[size_t(count - 1)].load();
    chopViewportCentre.store(position);
}

void OpenSamplApp::toggleChopZeroSnap() {
    chopZeroSnap = !chopZeroSnap;
    if (!chopZeroSnap) return;

    const unsigned pad = unsigned(selectedPad.load());
    if (thresholdChopMode) {
        refreshThresholdPreview(pad);
        snapThresholdMarkers();
    } else if (manualChopMode.load()) {
        const int count = manualSliceCount.load();
        if (!manualSourceSample || !manualSourceSample->frames() || count < 2) return;
        const float gap = std::max(0.0001f, 1.f / manualSourceSample->frames());
        bool changed = false;
        for (int i = 1; i < count; ++i) {
            const float current = manualSliceStarts[size_t(i)].load();
            const float low = manualSliceStarts[size_t(i - 1)].load() + gap;
            const float high = manualSliceEnds[size_t(i)].load() - gap;
            if (current < low || current > high) continue;
            const float snapped = snapChopMarker(manualSourceSample.get(), current, low, high);
            if (snapped == current) continue;
            if (!changed) checkpointManualChop();
            changed = true;
            setManualChopEdge(i, true, snapped, count);
        }
    } else {
        snapChopRegions(pad);
        publishSampleEditFields(pad, 1, 3);
    }
}
