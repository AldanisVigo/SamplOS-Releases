// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/sample_time_stretch.h"
#include <fstream>

bool OpenSamplApp::writeFloatWav(const juce::File& file, const float* stereo, size_t frames, uint32_t rate,
                               unsigned channels) {
    if ((channels != 1 && channels != 2) || frames == 0 ||
        frames > (UINT32_MAX - 36u) / (channels * 4)) return false;
    std::ofstream out(file.getFullPathName().toStdString(), std::ios::binary);
    if (!out) return false;
    const auto write16 = [&](uint16_t value) {
        const char bytes[] = {char(value), char(value >> 8)};
        out.write(bytes, 2);
    };
    const auto write32 = [&](uint32_t value) {
        write16(uint16_t(value));
        write16(uint16_t(value >> 16));
    };
    const auto align = uint16_t(channels * sizeof(float));
    const uint32_t bytes = uint32_t(frames * align);
    out.write("RIFF", 4); write32(36 + bytes);
    out.write("WAVEfmt ", 8); write32(16); write16(3); write16(uint16_t(channels));
    write32(rate); write32(rate * align); write16(align); write16(32);
    out.write("data", 4); write32(bytes);
    // The MPC and supported Linux hosts are little endian.
    if (channels == 2) out.write(reinterpret_cast<const char*>(stereo), bytes);
    else {
        std::array<float, 4096> mono {};
        for (size_t start = 0; start < frames; start += mono.size()) {
            const auto count = std::min(mono.size(), frames - start);
            for (size_t i = 0; i < count; ++i) mono[i] = stereo[(start + i) * 2];
            out.write(reinterpret_cast<const char*>(mono.data()), std::streamsize(count * sizeof(float)));
        }
    }
    out.close();
    return out.good();
}

OpenSamplApp::SampleEditTarget OpenSamplApp::sampleEditTarget(unsigned pad) const {
    return {pad, activePattern.load(), std::atomic_load(&slots[pad].sample)};
}

void OpenSamplApp::setSampleEditFeedback(SampleEditAction action, const SampleEditTarget& target,
                                       const juce::String& message) {
    sampleEditFeedback.emplace(SampleEditFeedback{action, target.pad, target.sequence, target.sample, message});
    displayInputChanged.store(true, std::memory_order_release);
}

void OpenSamplApp::clearSampleEditFeedback(SampleEditAction action) {
    if (sampleEditFeedback && sampleEditFeedback->action == action) sampleEditFeedback.reset();
}

juce::String OpenSamplApp::sampleEditStatusFor(SampleEditAction action) const {
    std::lock_guard<std::recursive_mutex> lock(insertAutomationMutex);
    const auto target = sampleEditTarget(unsigned(std::clamp(selectedPad.load(), 0, 127)));
    if (sampleEditJob && sampleEditJob->action == action &&
        sampleEditJob->target.pad == target.pad && sampleEditJob->target.sequence == target.sequence &&
        sampleEditJob->target.sample == target.sample) {
        switch (action) {
            case SampleEditAction::Crop: return "CROPPING...";
            case SampleEditAction::Normalize: return "NORMALIZING...";
            case SampleEditAction::Pitch: return "RENDERING PITCH...";
            case SampleEditAction::Stretch: return "RENDERING STRETCH...";
            default: return "APPLYING EDIT...";
        }
    }
    if (sampleEditFeedback && sampleEditFeedback->action == action &&
        sampleEditFeedback->pad == target.pad && sampleEditFeedback->sequence == target.sequence &&
        sampleEditFeedback->sample.lock() == target.sample)
        return sampleEditFeedback->message;
    return {};
}

bool OpenSamplApp::canStartSampleEdit(const SampleEditJob& job) {
    const auto& target = job.target;
    const auto explain = [&](const char* message) {
        setSampleEditFeedback(job.action, target, message);
        if (job.action == SampleEditAction::Crop && page.load() == 0) notice.store(2);
        return false;
    };
    if (!target.sample || !target.sample->frames()) return explain("LOAD A SAMPLE FIRST");
    if (std::atomic_load(&slots[target.pad].keygroup)) return explain("CHOOSE A SAMPLE PAD");
    if (editTakeActive()) return explain("STOP RECORDING TO EDIT");
    if (sdDiskPaused.load() || !sampleStorageRoot().isDirectory()) return explain("SD CARD UNAVAILABLE");
    if (storageActivityInProgress()) return explain("WAIT FOR THE CURRENT TASK");
    return true;
}

bool OpenSamplApp::startSampleEdit(SampleEditJob job, std::function<SampleEditResult()> edit) {
    try {
        sampleEditTask = std::async(std::launch::async, std::move(edit));
    } catch (const std::exception&) {
        setSampleEditFeedback(job.action, job.target, "COULD NOT START EDIT");
        if (job.action == SampleEditAction::Crop && page.load() == 0) notice.store(2);
        return false;
    }
    sampleEditFeedback.reset();
    sampleEditJob.emplace(std::move(job));
    if (sampleEditJob->action == SampleEditAction::Crop) notice.store(0);
    displayInputChanged.store(true, std::memory_order_release);
    return true;
}

OpenSamplApp::SampleEditResult OpenSamplApp::saveSampleEdit(const juce::File& root, const char* folder,
    const Sample& source, const char* suffix, std::vector<float> pcm, unsigned channels, const char* success) {
    const auto directory = root.getChildFile(folder);
    if (!root.isDirectory() || !directory.createDirectory()) return {nullptr, "SD CARD UNAVAILABLE"};
    const auto target = directory.getNonexistentChildFile(
        juce::File::createLegalFileName(juce::File(source.path).getFileNameWithoutExtension()).substring(0, 100) +
        suffix, ".wav", false);
    const juce::TemporaryFile temporary(target);
    const size_t frames = pcm.size() / 2;
    const auto rate = uint32_t(source.rate);
    // Keep the live assignment and the project's reloaded samples identical.
    for (auto& value : pcm)
        value = std::isfinite(value) ? std::clamp(value, -1.f, 1.f) : 0.f;
    if (!writeFloatWav(temporary.getFile(), pcm.data(), frames, rate, channels) ||
        !temporary.overwriteTargetFileWithTemporary()) return {nullptr, "COULD NOT SAVE WAV"};
    auto result = std::make_shared<Sample>();
    result->stereo = std::move(pcm);
    result->rate = source.rate;
    result->name = target.getFileName();
    result->path = target.getFullPathName();
    const auto align = uint16_t(channels * sizeof(float));
    result->source = {44, uint64_t(frames) * align, 3, uint16_t(channels), 32, align, rate};
    return {std::move(result), success};
}

void OpenSamplApp::trimSelectedSample() {
    const auto target = sampleEditTarget(unsigned(std::clamp(selectedPad.load(), 0, 127)));
    SampleEditJob job{SampleEditAction::Crop, target};
    if (!canStartSampleEdit(job)) return;
    auto& slot = slots[target.pad];
    job.start = slot.start.load();
    job.end = slot.end.load();
    const size_t frames = target.sample->frames();
    const float start = std::clamp(job.start, 0.f, 1.f);
    const float end = std::clamp(job.end, start, 1.f);
    // Use the same inclusive start and exclusive end as sample playback.
    const auto begin = size_t(std::floor(start * (frames - 1)));
    const auto finish = std::min(frames, std::max(begin + 1, size_t(std::ceil(end * frames))));
    if (begin == 0 && finish == frames) {
        setSampleEditFeedback(job.action, target, "SET START OR END FIRST");
        if (page.load() == 0) notice.store(6);
        return;
    }

    const auto root = sampleStorageRoot();
    startSampleEdit(std::move(job), [=]() {
        const auto* first = target.sample->stereo.data() + begin * 2;
        const auto* last = target.sample->stereo.data() + finish * 2;
        const unsigned channels = target.sample->source.channels == 1 ? 1 : 2;
        return saveSampleEdit(root, "SamplOS/Trimmed", *target.sample, "-trim",
                              std::vector<float>(first, last), channels, "CROPPED  /  SHIFT+MINUS UNDO");
    });
}

void OpenSamplApp::requestSampleNormalize() {
    const auto target = sampleEditTarget(unsigned(std::clamp(selectedPad.load(), 0, 127)));
    if (canStartSampleEdit({SampleEditAction::Normalize, target})) normalizeTarget = target;
}

void OpenSamplApp::normalizeSelectedSample(const SampleEditTarget& target) {
    const auto current = sampleEditTarget(target.pad);
    SampleEditJob job{SampleEditAction::Normalize, target};
    if (current.sequence != target.sequence || current.sample != target.sample ||
        selectedPad.load() != int(target.pad)) {
        setSampleEditFeedback(job.action, sampleEditTarget(unsigned(std::clamp(selectedPad.load(), 0, 127))),
                              "PAD CHANGED  /  PRESS B3 AGAIN");
        return;
    }
    if (!canStartSampleEdit(job)) return;

    const auto root = sampleStorageRoot();
    startSampleEdit(std::move(job), [source = target.sample, root]() -> SampleEditResult {
        constexpr float targetPeak = 0.9885531f; // -0.1 dBFS
        float peak = 0.f;
        for (float value : source->stereo) {
            if (!std::isfinite(value)) return {nullptr, "INVALID SAMPLE DATA"};
            peak = std::max(peak, std::abs(value));
        }
        if (peak == 0.f) return {nullptr, "SAMPLE IS SILENT"};
        if (std::abs(peak - targetPeak) <= 1e-6f) return {nullptr, "ALREADY NORMALIZED"};
        auto pcm = source->stereo;
        for (auto& value : pcm) value = (value / peak) * targetPeak;
        return saveSampleEdit(root, "SamplOS/Normalized", *source, "-normalized", std::move(pcm),
                              source->source.channels == 1 ? 1 : 2, "NORMALIZED  /  SHIFT+MINUS UNDO");
    });
}

void OpenSamplApp::applySampleOfflineEdit(bool reduceBits) {
    const auto target = sampleEditTarget(unsigned(std::clamp(selectedPad.load(), 0, 127)));
    SampleEditJob job{reduceBits ? SampleEditAction::BitDepth : SampleEditAction::Channels, target};
    if (!canStartSampleEdit(job)) return;
    const auto root = sampleStorageRoot();
    const int bitDepth = sampleBitDepth, channelMode = sampleChannelMode;
    startSampleEdit(std::move(job), [source = target.sample, root, reduceBits, bitDepth, channelMode]() {
        auto pcm = source->stereo;
        if (reduceBits) {
            const float scale = float(1u << (bitDepth - 1));
            for (auto& value : pcm)
                value = std::clamp(std::round(std::clamp(value, -1.f, 1.f) * scale),
                                   -scale, scale - 1.f) / scale;
        } else {
            for (size_t i = 0; i < pcm.size(); i += 2) {
                const float l = pcm[i], r = pcm[i + 1];
                const float mono = channelMode == 0 ? .5f * l + .5f * r : channelMode == 1 ? l : r;
                pcm[i] = pcm[i + 1] = mono;
            }
        }
        if (pcm == source->stereo) return SampleEditResult{nullptr, "SAMPLE ALREADY MATCHES"};
        const bool mono = !reduceBits || source->source.channels == 1;
        const char* suffix = reduceBits ? "-bits" : channelMode == 0 ? "-mono" :
                             channelMode == 1 ? "-left" : "-right";
        return saveSampleEdit(root, "SamplOS/Edited", *source, suffix, std::move(pcm), mono ? 1 : 2,
                              "APPLIED  /  SHIFT+MINUS UNDO");
    });
}

void OpenSamplApp::setSampleStretchValue(unsigned pad, int control, int value) {
    const int low = control == 0 ? 0 : control <= 2 ? -1 : -2;
    const int high = control < 2 ? 271 : 11;
    auto& live = slots[pad].stretchValues[size_t(control)];
    value = std::clamp(value, low, high);
    if (live == value) return;
    live = value;
    const int sequence = activePattern.load();
    auto& kit = sequenceKits[size_t(sequence)];
    if (!kit) captureSoundKitPad(sequence, pad, false);
    (*kit)[pad].stretchValues[size_t(control)] = value;
    publishSequenceSoundKit(sequence);
    clearSampleEditFeedback(SampleEditAction::Stretch);
}

void OpenSamplApp::applySamplePitchEdit(unsigned pad) {
    const int semitones = slots[pad].pitch.load();
    const float fineTune = slots[pad].fineTune.load();
    const double pitch = semitones + fineTune / 100.0;
    if (pitch != 0.0) startSampleStretch(pad, 1.0, pitch);
    else {
        const auto target = sampleEditTarget(pad);
        if (canStartSampleEdit({SampleEditAction::Pitch, target}))
            setSampleEditFeedback(SampleEditAction::Pitch, target, "CHANGE PITCH OR FINE FIRST");
    }
}

bool OpenSamplApp::startSampleStretch(unsigned pad, double ratio, double pitch) {
    const bool pitchOnly = pitch != 0.0;
    const bool lengthOnly = ratio > 0.0 && !pitchOnly;
    const auto action = pitchOnly ? SampleEditAction::Pitch : SampleEditAction::Stretch;
    const auto target = sampleEditTarget(pad);
    SampleEditJob job{action, target};
    if (!canStartSampleEdit(job)) return false;
    const auto source = target.sample;
    if (source->frames() < 64) {
        setSampleEditFeedback(action, target, "SAMPLE TOO SHORT TO RENDER");
        return false;
    }
    const auto root = sampleStorageRoot();
    const auto& slot = slots[pad];
    const auto values = slot.stretchValues;
    job.start = slot.start.load();
    job.end = slot.end.load();
    job.speed = slot.stretch.load();
    job.pitch = slot.pitch.load();
    job.fine = slot.fineTune.load();
    job.stretchValues = values;
    job.lengthOnly = lengthOnly;
    const auto frames = source->frames();
    const auto begin = size_t(std::floor(std::clamp(job.start, 0.f, 1.f) * (frames - 1)));
    const auto end = std::min(frames, std::max(begin + 1, size_t(std::ceil(std::clamp(job.end, 0.f, 1.f) * frames))));
    const float tempo = ratio > 0.0 ? 0 : values[1] < 0 ? 0 : values[1] ? values[1] + 29 : bpm.load();
    const int targetKey = ratio > 0.0 ? -1 : values[3] == -2 ? levelsRoot.load() : values[3];
    const bool needsBpm = tempo > 0 && values[0] == 0;
    const bool needsKey = targetKey >= 0 && values[2] < 0;
    job.analyzedTrim = needsBpm || needsKey;
    return startSampleEdit(std::move(job), [=]() -> SampleEditResult {
        opensampl_sample_analysis::Result analysis;
        if (needsBpm || needsKey)
            analysis = opensampl_sample_analysis::analyze(source->stereo, begin, end, source->rate);
        const int originalTempo = needsBpm ? analysis.bpm : values[0] + 29;
        const int originalKey = values[2] < 0 ? analysis.root : values[2];
        if (tempo > 0 && !originalTempo) return {nullptr, "BPM UNKNOWN: SET FROM BPM"};
        if (targetKey >= 0 && originalKey < 0) return {nullptr, "KEY UNKNOWN: SET FROM KEY"};
        const double semitones = ratio > 0.0 ? pitch : targetKey < 0 ? 0 : (targetKey - originalKey + 18) % 12 - 6;
        if ((!tempo || originalTempo == tempo) && !semitones && (ratio == 0.0 || ratio == 1.0))
            return {nullptr, "ALREADY AT TARGET"};
        auto pcm = lengthOnly ? opensampl_sample_stretch::renderVarispeed(source->stereo, source->rate, ratio) :
            opensampl_sample_stretch::render(source->stereo, source->rate,
                                               ratio > 0.0 ? ratio : tempo ? double(originalTempo) / tempo : 1.0,
                                               semitones);
        if (pcm.empty()) return {nullptr, "RANGE TOO LARGE OR SAMPLE TOO SHORT"};
        auto result = saveSampleEdit(root, "SamplOS/Stretched", *source, pitchOnly ? "-pitch" : "-stretch",
            std::move(pcm), source->source.channels == 1 ? 1 : 2,
            pitchOnly ? "PITCH APPLIED  /  SHIFT+MINUS UNDO" : "STRETCH APPLIED  /  SHIFT+MINUS UNDO");
        result.tempo = int(std::lround(tempo));
        result.key = targetKey;
        return result;
    });
}

void OpenSamplApp::serviceSampleEdit() {
    std::lock_guard<std::recursive_mutex> lock(insertAutomationMutex);
    if (!sampleEditTask.valid() || editTakeActive() ||
        sampleEditTask.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    const auto job = std::move(*sampleEditJob);
    sampleEditJob.reset();
    const auto& target = job.target;
    const auto current = sampleEditTarget(target.pad);
    const bool isPitch = job.action == SampleEditAction::Pitch;
    const bool isStretch = job.action == SampleEditAction::Stretch;
    const bool isCrop = job.action == SampleEditAction::Crop;
    const bool showCropNotice = isCrop && page.load() == 0 && selectedPad.load() == int(target.pad) &&
        current.sequence == target.sequence;
    auto& slot = slots[target.pad];
    SampleEditResult result;
    try { result = sampleEditTask.get(); }
    catch (const std::exception&) { result.message = "SAMPLE EDIT FAILED"; }

    const bool sourceChanged = current.sequence != target.sequence || current.sample != target.sample;
    const bool trimChanged = slot.start.load() != job.start || slot.end.load() != job.end;
    const bool controlsChanged = ((isCrop || job.analyzedTrim) && trimChanged) ||
        (isPitch && (slot.pitch.load() != job.pitch || slot.fineTune.load() != job.fine)) ||
        (isStretch && (slot.stretch.load() != job.speed ||
                      (!job.lengthOnly && slot.stretchValues != job.stretchValues)));
    if (sourceChanged || controlsChanged) {
        if (result.sample) setSampleEditFeedback(job.action, current, "PAD CHANGED  /  WAV SAVED TO SD");
        if (showCropNotice) notice.store(2);
        return;
    }
    if (!result.sample) {
        setSampleEditFeedback(job.action, current, result.message);
        if (showCropNotice) notice.store(2);
        return;
    }

    EditHistoryScope history(*this);
    if (isCrop) {
        slot.start.store(0.f);
        slot.end.store(1.f);
        slot.zoom.store(1.f);
    } else if (isPitch) {
        slot.pitch.store(0);
        slot.fineTune.store(0.f);
    } else if (isStretch) {
        slot.stretch.store(1.f);
        if (job.lengthOnly) sampleStretchPercent = 100;
        if (result.tempo) slot.stretchValues[0] = result.tempo - 29;
        if (result.key >= 0) slot.stretchValues[2] = result.key;
    }
    const bool keepChopBoundaries = !isCrop && (!isStretch || job.lengthOnly);
    if (keepChopBoundaries) {
        const auto saved = savedManualChops.find({target.sequence, target.pad});
        if (saved != savedManualChops.end() && saved->second.sample.lock() == target.sample)
            saved->second.sample = result.sample;
        if (chopWorkspaceSequence == target.sequence && manualChopSource.load() == int(target.pad) &&
            manualSourceSample == target.sample) manualSourceSample = result.sample;
    }
    if (chopTuneSequence == target.sequence && chopTuneSource == int(target.pad) && chopTuneSample == target.sample) {
        if (!keepChopBoundaries || isPitch) clearChopTune();
        else {
            chopTuneSample = result.sample;
            for (int i = 0; i < chopTuneCount; ++i)
                std::atomic_store(&chopTuneSlots[size_t(i)].sample, result.sample);
        }
    }
    std::atomic_store(&slot.sample, result.sample);
    auto& kit = sequenceKits[size_t(target.sequence)];
    if (!kit) captureSoundKitPad(target.sequence, target.pad, false);
    auto& assignment = (*kit)[target.pad];
    assignment.sample = result.sample;
    if (isCrop) {
        assignment.start = 0.f;
        assignment.end = 1.f;
        assignment.zoom = 1.f;
    } else if (isPitch) {
        assignment.pitch = 0;
        assignment.fineTune = 0.f;
    } else if (isStretch) {
        assignment.stretch = 1.f;
        assignment.stretchValues = slot.stretchValues;
    }
    publishSequenceSoundKit(target.sequence);
    typedDrumParametersDirty.store(true, std::memory_order_release);
    setSampleEditFeedback(job.action, {target.pad, target.sequence, result.sample}, result.message);
    if (showCropNotice) notice.store(5);
}
