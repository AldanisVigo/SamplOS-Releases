#include "opensampl/opensampl_app.h"
#include "opensampl/sample_time_stretch.h"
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
    if (count <= 0) {
        if (!same) clearChopTune();
        return;
    }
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
        activePattern.load() != chopTuneSequence ||
        (mode == 0 ? manualSourceSample : std::atomic_load(&slots[source].sample)) != chopTuneSample) return nullptr;
    return &chopTuneSlots[slice];
}

bool OpenSamplApp::chopTuneSurface(const SurfaceEvent& event) {
    if (event.pad < 0 || event.pad >= int(chopTuneSlots.size())) return false;
    const auto index = size_t(event.pad);
    const auto kind = event.midi.status & 0xf0;
    if (kind == 0x80 || (kind == 0x90 && !event.midi.value))
        return std::exchange(chopTunePadConsumed[index], false);
    if (shiftHeld.load() || kind != 0x90) return false;
    if (!tuningChops()) {
        const auto pad = unsigned(activeBank.load() * 16 + event.pad);
        if (page.load() != 1 || editTab.load() != 3 || sampleEditToolsOpen.load() ||
            int(pad) != selectedPad.load() || !hasSamplePitchEdit(pad)) return false;
        chopTunePadConsumed[index] = true;
        const auto& source = slots[pad];
        const auto frames = samplePitchSource->frames();
        requestChopPreview(samplePitchSource, size_t(source.start.load() * frames),
            size_t(source.end.load() * frames), samplePitchSemitones + samplePitchFineCents / 100.0,
            source.reverse.load());
        return true;
    }
    chopTunePadConsumed[index] = true;
    if (event.pad >= chopTuneCount) return true;

    chopTuneSelected = event.pad;
    const auto& tune = chopTuneSlots[index];
    const auto frames = chopTuneSample->frames();
    const size_t begin = std::min(frames, opensampl_sample_analysis::chopFrame(tune.start.load(), frames));
    const size_t end = std::min(frames, opensampl_sample_analysis::chopFrame(tune.end.load(), frames));
    if (end > begin)
        requestChopPreview(chopTuneSample, begin, end, tune.pitch.load() + tune.fineTune.load() / 100.0,
                           tune.reverse.load());
    return true;
}

bool OpenSamplApp::auditionRecordedChop(unsigned pad, std::shared_ptr<const Sample> sample,
                                       size_t first, size_t last, double pitch, bool reverse, unsigned velocity) {
    if (!recording.load() || !playing.load() || !sample || first >= last || last > sample->frames())
        return false;
    const auto frames = sample->frames();
    const unsigned strike = fullLevelEnabled.load() ? 127u : velocity;
    requestChopPreview(sample, first, last, pitch, reverse, true, strike / 127.f);
    if (sequenceRecordReady.load(std::memory_order_acquire) ||
        countInGraceWindow.load(std::memory_order_acquire) || !countInEnabled.load()) {
        recordPadNote(pad, midi_grid::drum_key_for_pad(int(pad)), strike,
                      {float(first) / frames, float(last) / frames, float(pitch), reverse});
    }
    return true;
}

void OpenSamplApp::requestChopPreview(std::shared_ptr<const Sample> sample, size_t first, size_t last,
                                     double pitch, bool reverse, bool direct, float gain) {
    if (!sample || first >= last || last > sample->frames()) return;
    const auto frames = sample->frames();
    auto rendered = direct ? nullptr : prepareChopPreview({sample, first, last, pitch});
    // Start on the next audio block even when a duration-preserving render
    // is still cooking. Use a stable voice for the entire hit.
    auto voice = std::make_shared<PreviewVoice>(PreviewVoice{
        sample, first, last, std::exp2(pitch / 12.0), reverse, 1,
        float(first) / frames, float(last) / frames, gain});
    if (rendered) {
        voice->sample = std::move(rendered);
        voice->begin = 0;
        voice->end = voice->sample->frames();
        voice->rate = 1.0;
    }
    std::atomic_store(&previewRequested, std::shared_ptr<const PreviewRequest>{});
    chopPreviewPlayhead.store(-1.f, std::memory_order_relaxed);
    std::atomic_store(&previewPublished, std::shared_ptr<const PreviewVoice>(std::move(voice)));
}

std::shared_ptr<const OpenSamplApp::Sample> OpenSamplApp::prepareChopPreview(const ChopPreviewPitch& key) {
    // Four cached previews of at most 384k stereo frames keep PCM bounded.
    if (!key.source || key.pitch == 0. || key.end <= key.begin ||
        key.end > key.source->frames() || key.end - key.begin > 384000) return {};
    for (const auto& cached : chopPreviewCache)
        if (key == cached.key) return cached.audio;
    if (!(key == renderingChopPreview)) pendingChopPreview = key;
    return {};
}

void OpenSamplApp::prepareChopTunePreview(const Slot& slot) {
    const auto sample = std::atomic_load(&slot.sample);
    if (!sample) return;
    const auto frames = sample->frames();
    prepareChopPreview({sample, opensampl_sample_analysis::chopFrame(slot.start.load(), frames),
                        opensampl_sample_analysis::chopFrame(slot.end.load(), frames),
                        slot.pitch.load() + slot.fineTune.load() / 100.0});
}

void OpenSamplApp::serviceChopPreview() {
    std::lock_guard<std::recursive_mutex> lock(insertAutomationMutex);
    if (chopPreviewRender.valid()) {
        if (chopPreviewRender.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        std::shared_ptr<const Sample> rendered;
        try { rendered = chopPreviewRender.get(); }
        catch (const std::exception&) {}
        chopPreviewCache[nextChopPreviewCache] = {std::exchange(renderingChopPreview, {}), std::move(rendered)};
        nextChopPreviewCache = (nextChopPreviewCache + 1) % chopPreviewCache.size();
    }
    if (!pendingChopPreview.source) return;
    renderingChopPreview = std::exchange(pendingChopPreview, {});
    try {
        chopPreviewRender = std::async(std::launch::async, [this, key = renderingChopPreview] {
            return renderChopPitch(*key.source, key.begin, key.end, key.pitch, false);
        });
    } catch (const std::exception&) { renderingChopPreview = {}; }
}

std::shared_ptr<const OpenSamplApp::Sample> OpenSamplApp::renderChopPitch(
    const Sample& source, size_t first, size_t last, double pitch, bool save) {
    if (first >= last || last > source.frames() || last - first > size_t(source.rate * 60)) return {};
    std::vector<float> pcm(source.stereo.begin() + first * 2, source.stereo.begin() + last * 2);
    pcm.resize(std::max<size_t>(pcm.size(), 128), 0.f);
    auto audio = opensampl_sample_stretch::render(pcm, source.rate, 1.0, pitch);
    if (audio.empty()) return {};
    audio.resize((last - first) * 2);
    auto result = std::make_shared<Sample>();
    result->rate = source.rate;
    result->stereo = std::move(audio);
    if (save) {
        const auto folder = sampleStorageRoot().getChildFile("OpenSampl/Stretched");
        if (!folder.createDirectory()) return {};
        const auto file = folder.getNonexistentChildFile(
            juce::File(source.path).getFileNameWithoutExtension().substring(0, 90) + "-chop-pitch", ".wav", false);
        const juce::TemporaryFile temporary(file);
        const auto rate = uint32_t(source.rate);
        if (!writeFloatWav(temporary.getFile(), result->stereo.data(), result->frames(), rate) ||
            !temporary.overwriteTargetFileWithTemporary()) return {};
        result->source = {44, uint64_t(result->stereo.size()) * sizeof(float), 3, 2, 32, 8, rate};
        result->name = file.getFileName();
        result->path = file.getFullPathName();
    }
    return result;
}
