#include "opensampl/opensampl_app.h"
#include <utility>

void OpenSamplApp::refreshChopTune(unsigned source, bool manual) {
    const auto& slot = slots[source];
    const auto sample = manual ? manualSourceSample : std::atomic_load(&slot.sample);
    const int mode = manual ? 0 : thresholdChopMode ? 2 : 1;
    const float first = slot.start.load(), last = slot.end.load();
    const bool thresholdReady = thresholdSource == sample && thresholdStart == first &&
        thresholdEnd == last && previewSensitivity == thresholdSensitivity;
    const int count = !sample ? 0 : manual ? manualSliceCount.load() :
        thresholdChopMode ? (thresholdReady && !thresholdBoundaries.empty() ? int(thresholdBoundaries.size()) - 1 : 0) :
        std::clamp(slot.chopCount.load(), 2, 16);
    const bool same = chopTuneSource == int(source) && chopTuneSequence == activePattern.load() &&
        chopTuneMode == mode && chopTuneSample == sample;
    const int priorCount = same ? chopTuneCount : 0;
    chopTuneSource = int(source);
    chopTuneSequence = activePattern.load();
    chopTuneMode = mode;
    if (count <= 0) { clearChopTune(); return; }
    chopTuneSample = sample;
    chopTuneCount = std::clamp(count, 0, int(chopTuneSlots.size()));
    chopTuneSelected = chopMarkerSelected.load() ? std::clamp(slot.chopMarker.load(), 0, chopTuneCount - 1) : 0;
    const auto edge = [&](int i) {
        const float relative = thresholdChopMode ? thresholdBoundaries[size_t(i)] : slot.chopPositions[size_t(i)].load();
        return first + (last - first) * relative;
    };
    for (int i = 0; i < chopTuneCount; ++i) {
        auto& tune = chopTuneSlots[size_t(i)];
        const float begin = manual ? manualSliceStarts[size_t(i)].load() : edge(i);
        const float end = manual ? manualSliceEnds[size_t(i)].load() : edge(i + 1);
        if (i >= priorCount) {
            const auto* kit = manual ? sequenceKits[size_t(activePattern.load())].get() : nullptr;
            tune.pitch.store(kit ? (*kit)[source].pitch : slot.pitch.load());
            tune.fineTune.store(kit ? (*kit)[source].fineTune : slot.fineTune.load());
            tune.reverse.store(kit ? (*kit)[source].reverse : slot.reverse.load());
        }
        std::atomic_store(&tune.sample, sample);
        tune.start.store(begin);
        tune.end.store(end);
    }
}

void OpenSamplApp::clearChopTune() {
    if (!chopTuneCount && !chopTuneSample) return;
    chopTuneCount = 0;
    chopTuneSample.reset();
    for (auto& tune : chopTuneSlots) std::atomic_store(&tune.sample, std::shared_ptr<const Sample>{});
}

const OpenSamplApp::Slot* OpenSamplApp::stagedChopTune(unsigned source, unsigned slice, int mode) const {
    if (int(source) != chopTuneSource || int(slice) >= chopTuneCount || mode != chopTuneMode ||
        activePattern.load() != chopTuneSequence) return nullptr;
    return &chopTuneSlots[slice];
}

bool OpenSamplApp::chopTuneSurface(const SurfaceEvent& event) {
    if (event.pad < 0 || event.pad >= int(chopTuneSlots.size())) return false;
    const auto index = size_t(event.pad);
    const auto kind = event.midi.status & 0xf0;
    if (kind == 0x80 || (kind == 0x90 && !event.midi.value))
        return std::exchange(chopTunePadConsumed[index], false);
    if (!tuningChops() || shiftHeld.load() || kind != 0x90) return false;
    chopTunePadConsumed[index] = true;
    if (event.pad >= chopTuneCount) return true;

    chopTuneSelected = event.pad;
    const auto& tune = chopTuneSlots[index];
    const auto frames = chopTuneSample->frames();
    const size_t begin = std::min(frames, size_t(tune.start.load() * frames));
    const size_t end = std::min(frames, size_t(tune.end.load() * frames));
    if (end > begin) {
        const double pitch = tune.pitch.load() + tune.fineTune.load() / 100.0;
        std::atomic_store(&previewRequested, std::shared_ptr<const PreviewRequest>{});
        std::atomic_store(&previewPublished, std::make_shared<const PreviewVoice>(
            PreviewVoice{chopTuneSample, begin, end, std::exp2(pitch / 12.0), tune.reverse.load(), 1}));
    }
    return true;
}
