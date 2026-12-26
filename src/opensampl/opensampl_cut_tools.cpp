// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/display_type.h"
#include "opensampl/opensampl_app.h"
#include "opensampl/sample_time_stretch.h"
#include "opensampl/popup_style.h"
#include <charconv>
#include <fstream>
#include <tuple>

namespace {
using Clip = opensampl_playlist::Clip;
using Note = midi_grid::Note;
using Tick = int64_t;
constexpr size_t maxProjectNotes = 262144;
constexpr size_t maxPatternNotes = 65536;

int sequenceFor(const Clip& clip) {
    int number = 0;
    const auto* end = clip.source.data() + clip.source.size();
    const auto result = std::from_chars(clip.source.data(), end, number);
    return result.ec == std::errc{} && result.ptr == end && number >= 1 && number <= 128 ? number - 1 : -1;
}

int onset(const Note& n) { return n.start * 16 + n.fine; }
int duration(const Note& n) { return n.durationMicro > 0 ? n.durationMicro : n.length * 16; }

void setNoteRange(Note& note, int start, int length) {
    note.start = start / 16;
    note.fine = start % 16;
    note.length = (length + 15) / 16;
    note.durationMicro = length;
}

auto noteKey(const Note& n) {
    return std::make_tuple(onset(n), n.lane, n.pitch, n.velocity, duration(n));
}

// Intersect a clip range with each audible repetition of the source.
// The resulting notes are local to the new sequence and editable in its grid.
bool sliceNotes(const Clip& clip, const std::vector<Note>& notes, Tick patternLength,
                Tick begin, Tick end, std::vector<Note>& result) {
    if (notes.empty()) return true;
    const Tick period = clip.loop ? clip.loopLength : clip.length;
    const Tick sourceSpan = std::min(period, clip.sourceLength - clip.sourceOffset);
    if (sourceSpan <= 0) return true;
    for (const auto& note : notes) {
        const Tick sourceNote = onset(note);
        // A trimmed clip has no note-on for events before its source offset.
        const Tick first = (sourceNote - clip.sourceOffset % patternLength + patternLength) % patternLength;
        for (Tick offset = first; offset < sourceSpan; offset += patternLength) {
            const Tick noteLength = std::min<Tick>(duration(note), sourceSpan - offset);
            const Tick rotated = clip.loop ? (offset + period - clip.loopPhase) % period : offset;
            // Skip repetitions that end before this half of the clip.
            const Tick firstCycle = clip.loop && begin >= rotated + noteLength ?
                (1 + (begin - rotated - noteLength) / period) * period : 0;
            for (Tick start = firstCycle + rotated; start < end; start += period) {
                const Tick noteStart = std::max(start, begin);
                const Tick noteEnd = std::min(start + noteLength, end);
                if (noteStart < noteEnd) {
                    if (result.size() == maxPatternNotes) return false;
                    auto copy = note;
                    setNoteRange(copy, int(noteStart - begin), int(noteEnd - noteStart));
                    copy.selected = false;
                    copy.monitorUntil = 0;
                    result.push_back(copy);
                }
                if (!clip.loop) break;
            }
        }
    }
    std::stable_sort(result.begin(), result.end(), [](const Note& a, const Note& b) {
        return noteKey(a) < noteKey(b);
    });
    return true;
}
} // namespace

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


void OpenSamplApp::cutGridNote(int pattern, int lane, int pitch, int at) {
    auto& notes = midiEditor.notes;
    const bool piano = gridMode.load();
    const auto crossesCut = [&](const Note& note) {
        return note.pattern == pattern && gridShowsPad(note.lane) &&
            (piano ? note.pitch == pitch : note.lane == lane) &&
            onset(note) < at && at < onset(note) + duration(note);
    };
    auto hit = notes.rend();
    if (piano && pianoVisiblePads.any()) {
        hit = std::find_if(notes.rbegin(), notes.rend(), [&](const auto& note) {
            return note.lane == lane && crossesCut(note);
        });
    }
    if (hit == notes.rend()) hit = std::find_if(notes.rbegin(), notes.rend(), crossesCut);
    if (hit == notes.rend() || notes.size() >= maxProjectNotes ||
        at - onset(*hit) < midi_grid::minimumNoteMicroticks ||
        onset(*hit) + duration(*hit) - at < midi_grid::minimumNoteMicroticks) return;
    midiEditor.checkpoint();
    const int start = onset(*hit);
    const int end = start + duration(*hit);
    auto right = *hit;
    setNoteRange(*hit, start, at - start);
    setNoteRange(right, at, end - at);
    right.id = midiEditor.nextId++;
    right.monitorUntil = 0;
    notes.push_back(right);
}

int OpenSamplApp::drawGridNote(int pattern, int lane, int pitch, int tick) {
    auto& notes = midiEditor.notes;
    if (notes.size() >= maxProjectNotes) return 0;
    const int at = tick * 16;
    constexpr auto minimum = midi_grid::minimumNoteMicroticks;
    const bool piano = gridMode.load();
    int end = std::min(at + std::max(minimum, gridZoom.load() * 16), sequenceLengthTicks(pattern));
    for (const auto& note : notes) {
        if (note.pattern != pattern || note.lane != lane || (piano && note.pitch != pitch)) continue;
        const int start = onset(note);
        if (start <= at && at < start + duration(note)) return 0;
        if (start > at) end = std::min(end, start);
    }
    if (end - at < minimum) return 0;
    const int id = midiEditor.add(lane, pitch, tick, 1, 100, pattern);
    setNoteRange(notes.back(), at, end - at);
    return id;
}

void OpenSamplApp::resizeDrawnNote(int delta) {
    std::lock_guard<std::mutex> lock(editMutex);
    auto& notes = midiEditor.notes;
    auto drawn = std::find_if(notes.begin(), notes.end(), [this](const Note& n) {
        return n.id == gridDrawNoteId && n.pattern == activePattern.load();
    });
    if (drawn == notes.end()) return;
    const int start = onset(*drawn);
    int endLimit = sequenceLengthTicks(drawn->pattern);
    for (const auto& note : notes)
        if (note.pattern == drawn->pattern && note.lane == drawn->lane && note.pitch == drawn->pitch && onset(note) > start)
            endLimit = std::min(endLimit, onset(note));
    const int limit = endLimit - start;
    if (limit < midi_grid::minimumNoteMicroticks) return;
    const int length = int(std::clamp<int64_t>(
        duration(*drawn) + int64_t(delta) * gridZoom.load() * 16, midi_grid::minimumNoteMicroticks, limit));
    if (length == duration(*drawn)) return;
    setNoteRange(*drawn, start, length);
    publishMidi();
}

bool OpenSamplApp::sameSequenceSounds(int left, int right) const {
    const auto a = size_t(left), b = size_t(right);
    const auto instrumentA = std::atomic_load(&sequenceInstruments[a]);
    const auto instrumentB = std::atomic_load(&sequenceInstruments[b]);
    if (instrumentA != instrumentB && (!instrumentA || !instrumentB ||
        instrumentA->type != instrumentB->type || instrumentA->controls != instrumentB->controls ||
        (instrumentA->type == opensampl_instruments::Instrument::XLand &&
         instrumentA->presetIndex != instrumentB->presetIndex)))
        return false;
    static const SoundKit emptyPads {};
    static const InsertKit emptyInserts {};
    return sameSoundKit(sequenceKits[a] ? *sequenceKits[a] : emptyPads,
                        sequenceKits[b] ? *sequenceKits[b] : emptyPads) &&
           sameInsertKit(sequenceInsertKits[a] ? *sequenceInsertKits[a] : emptyInserts,
                         sequenceInsertKits[b] ? *sequenceInsertKits[b] : emptyInserts);
}

std::vector<midi_grid::Note> OpenSamplApp::notesForSequenceEdit(int sequence) const {
    std::vector<Note> notes;
    const auto length = sequenceLengthTicks(sequence);
    for (const auto& note : midiEditor.notes)
        if (note.pattern == sequence && onset(note) < length) notes.push_back(note);
    if (!notes.empty() || std::any_of(midiEditor.notes.begin(), midiEditor.notes.end(),
            [sequence](const Note& n) { return n.pattern == sequence; })) return notes;

    const int barLength = sequenceBarTicks(sequence);
    for (int step = 0; step < (barLength + 255) / 256; ++step)
        for (int lane = 0; lane < 128; ++lane) {
            const int velocity = patterns[size_t(sequence)][size_t(lane)][size_t(step % 16)].load();
            if (!velocity) continue;
            for (int start = step * 256; start < length; start += barLength) {
                Note note;
                note.lane = lane;
                note.pitch = midi_grid::drum_key_for_pad(lane);
                note.velocity = velocity;
                setNoteRange(note, start, 256);
                if (notes.size() == maxPatternNotes + 1) return notes;
                notes.push_back(note);
            }
        }
    return notes;
}

juce::String OpenSamplApp::cutPatternClip(const Clip& original, Tick at) {
    const int source = sequenceFor(original);
    if (source < 0 || original.track >= arrangerTrackCount) return "SEQUENCE UNAVAILABLE";
    const Tick split = at - original.position;
    const std::array<Tick, 3> edges {{0, split, original.length}};
    const int bar = sequenceBarTicks(source);
    const float tempo = sequenceTempo[size_t(source)].load();
    const int meter = sequenceMeter[size_t(source)].load();
    std::array<bool, 128> used {};
    std::array<bool, 128> incompatible {};
    const int type = playlistTrackTypes[size_t(original.track)].load();
    for (const auto& clip : playlist.clips()) {
        if (clip.kind != opensampl_playlist::Kind::Pattern || clip.track >= arrangerTrackCount) continue;
        const int sequence = sequenceFor(clip);
        if (sequence < 0) continue;
        used[size_t(sequence)] = true;
        const auto candidateType = arrangerTrackType(clip.track);
        if (candidateType != type && candidateType != flexibleTrack && type != flexibleTrack)
            incompatible[size_t(sequence)] = true;
    }
    for (size_t i = 0; i < used.size(); ++i)
        used[i] = used[i] || sequenceCreated[i].load();
    used[size_t(activePattern.load())] = true;
    std::array<int, 2> sequences {{-1, -1}};
    std::array<int, 2> bars {};
    std::array<bool, 2> create {};
    std::array<std::vector<Note>, 2> pieces;
    std::lock_guard<std::mutex> lock(editMutex);
    for (const auto& note : midiEditor.notes) used[size_t(note.pattern)] = true;
    const auto sourceNotes = notesForSequenceEdit(source);
    if (sourceNotes.size() > maxPatternNotes) return "TOO MANY NOTES TO CUT";
    const auto matches = [](const std::vector<Note>& a, const std::vector<Note>& b) {
        return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(),
            [](const Note& left, const Note& right) { return noteKey(left) == noteKey(right); });
    };
    size_t added = 0;
    for (size_t part = 0; part < pieces.size(); ++part) {
        const auto length = edges[part + 1] - edges[part];
        if (length > int64_t(bar) * 256) return "CUT SEQUENCE TOO LONG";
        bars[part] = int((length + bar - 1) / bar);
        if (!sliceNotes(original, sourceNotes, sequenceLengthTicks(source), edges[part], edges[part + 1], pieces[part]))
            return "TOO MANY NOTES TO CUT";

        for (int candidate = 0; candidate < 128; ++candidate) {
            const auto i = size_t(candidate);
            if (!used[i] || incompatible[i] || (part && create[0] && candidate == sequences[0]) ||
                sequenceBars[i].load() != bars[part] || sequenceTempo[i].load() != tempo ||
                sequenceMeter[i].load() != meter || !sameSequenceSounds(source, candidate)) continue;
            auto existing = notesForSequenceEdit(candidate);
            std::stable_sort(existing.begin(), existing.end(),
                [](const Note& a, const Note& b) { return noteKey(a) < noteKey(b); });
            if (matches(pieces[part], existing)) { sequences[part] = candidate; break; }
        }
        if (sequences[part] < 0 && part && bars[0] == bars[part] && matches(pieces[0], pieces[part]))
            sequences[part] = sequences[0];
        if (sequences[part] >= 0) continue;
        const auto free = std::find(used.begin(), used.end(), false);
        if (free == used.end()) return "NO FREE SEQUENCES";
        sequences[part] = int(free - used.begin());
        *free = true;
        create[part] = true;
        added += pieces[part].size();
    }
    if (midiEditor.notes.size() + added > maxProjectNotes) return "PROJECT NOTE LIMIT";

    auto next = playlist;
    for (size_t part = 0; part < pieces.size(); ++part) {
        Clip clip = original;
        clip.source = std::to_string(sequences[part] + 1);
        clip.position += edges[part];
        clip.length = edges[part + 1] - edges[part];
        clip.sourceOffset = 0;
        clip.sourceLength = clip.loopLength = int64_t(bars[part]) * bar;
        clip.loop = false;
        clip.fadeIn = part == 0 ? std::min(clip.fadeIn, clip.length) : 0;
        clip.fadeOut = part == 1 ? std::min(clip.fadeOut, clip.length) : 0;
        if (part == 0 ? !next.update(original.id, clip) : !next.add(clip)) return "COULD NOT CUT CLIP";
    }

    for (size_t part = 0; part < pieces.size(); ++part) {
        if (!create[part]) continue;
        const int target = sequences[part];
        const auto i = size_t(target);
        if (sequenceKits[size_t(source)])
            sequenceKits[i] = std::make_unique<SoundKit>(*sequenceKits[size_t(source)]);
        else sequenceKits[i].reset();
        if (sequenceInsertKits[size_t(source)])
            sequenceInsertKits[i] = std::make_unique<InsertKit>(*sequenceInsertKits[size_t(source)]);
        else sequenceInsertKits[i].reset();
        std::atomic_store(&sequenceInstruments[i], std::atomic_load(&sequenceInstruments[size_t(source)]));
        sequenceBars[i].store(bars[part]);
        sequenceTempo[i].store(tempo);
        sequenceMeter[i].store(meter);
        sequenceCreated[i].store(true);
        for (auto& pad : patterns[i]) for (auto& step : pad) step.store(0);
        historySteps[i].reset();
        for (auto note : pieces[part]) {
            note.pattern = target;
            note.id = midiEditor.nextId++;
            midiEditor.notes.push_back(note);
        }
        publishSequenceSoundKit(target);
    }
    playlist = std::move(next);
    playlistSelected.store(playlist.clips().back().id);
    publishMidi();
    publishPlaylist();
    return "CLIP CUT";
}

void OpenSamplApp::explodeArrangerClip() {
    if (playing.load() || editTakeActive()) { cutStatus = "STOP TO EXPLODE"; return; }
    const auto cursor = int64_t(playlistCursorBar.load()) * projectBarTicks() + playlistFineOffset.load();
    const auto track = playlistTrack.load();
    const Clip* selected = playlist.find(playlistSelected.load());
    if (!selected || selected->track != track) {
        selected = nullptr;
        for (const auto& clip : playlist.clips())
            if (clip.track == track && clip.position <= cursor && cursor < clip.position + clip.length)
                selected = &clip;
    }
    if (!selected || selected->kind != opensampl_playlist::Kind::Pattern || track < 0 || track >= arrangerTrackCount) {
        cutStatus = "SELECT A DRUM CLIP";
        return;
    }
    const Clip original = *selected;
    const int source = opensampl_playlist::sequenceIndex(original.source);
    if (source < 0 || arrangerTrackType(track) == 1 || std::atomic_load(&sequenceInstruments[size_t(source)])) {
        cutStatus = "SELECT A DRUM CLIP";
        return;
    }
    captureSoundKit(activePattern.load());
    std::unique_lock<std::mutex> lock(editMutex);
    const auto notes = notesForSequenceEdit(source);
    if (notes.size() > maxPatternNotes || midiEditor.notes.size() + notes.size() > maxProjectNotes) {
        cutStatus = "PROJECT NOTE LIMIT";
        return;
    }
    std::array<std::vector<Note>, 128> padNotes;
    for (const auto& note : notes)
        if (note.lane >= 0 && note.lane < int(padNotes.size())) padNotes[size_t(note.lane)].push_back(note);
    const auto usedPads = std::count_if(padNotes.begin(), padNotes.end(), [](const auto& lane) { return !lane.empty(); });
    if (usedPads < 2) { cutStatus = "CLIP HAS ONE SOUND"; return; }
    if (usedPads > arrangerTrackCount) { cutStatus = "NOT ENOUGH ARRANGER TRACKS"; return; }

    std::array<bool, 128> usedSequences {};
    for (size_t i = 0; i < usedSequences.size(); ++i) usedSequences[i] = sequenceCreated[i].load();
    std::array<bool, arrangerTrackCount> occupiedTracks {};
    for (const auto& clip : playlist.clips()) {
        if (clip.track >= 0 && clip.track < arrangerTrackCount) occupiedTracks[size_t(clip.track)] = true;
        const int sequence = clip.kind == opensampl_playlist::Kind::Pattern ?
            opensampl_playlist::sequenceIndex(clip.source) : -1;
        if (sequence >= 0) usedSequences[size_t(sequence)] = true;
    }
    for (const auto& note : midiEditor.notes)
        if (note.pattern >= 0 && note.pattern < 128) usedSequences[size_t(note.pattern)] = true;
    usedSequences[size_t(activePattern.load())] = true;
    for (const auto& region : insertAutomationClips)
        if (region.channel < arrangerTrackCount) occupiedTracks[region.channel] = true;
    for (const auto& point : insertAutomationPoints)
        if (point.channel < arrangerTrackCount) occupiedTracks[point.channel] = true;
    std::vector<int> destinations {track};
    for (int offset = 1; offset < arrangerTrackCount && destinations.size() < size_t(usedPads); ++offset) {
        const int candidate = (track + offset) % arrangerTrackCount;
        const auto row = size_t(candidate);
        const auto isActive = [](const auto& value) { return value.load() != 0; };
        if (!occupiedTracks[row] && arrangerTrackType(candidate) == flexibleTrack && !arrangerFolderGroups[row].load() &&
            !arrangerTrackMidiArmed[row].load() && !arrangerTrackMidi[row].load() && !arrangerTrackMidiInput[row].load() &&
            !arrangerTrackOutput[row].load() && !arrangerMuted[row].load() && !arrangerSolo[row].load() &&
            arrangerGain[row].load() == 1.f && arrangerPan[row].load() == 0.f &&
            std::none_of(arrangerChannelFxType[row].begin(), arrangerChannelFxType[row].end(), isActive) &&
            std::none_of(arrangerSends[row].begin(), arrangerSends[row].end(), isActive)) destinations.push_back(candidate);
    }
    if (destinations.size() != size_t(usedPads)) { cutStatus = "NOT ENOUGH FREE TRACKS"; return; }
    std::vector<int> sequences;
    for (int i = 0; i < 128 && sequences.size() < size_t(usedPads); ++i)
        if (!usedSequences[size_t(i)]) sequences.push_back(i);
    if (sequences.size() != size_t(usedPads)) { cutStatus = "NOT ENOUGH FREE SEQUENCES"; return; }

    int group = arrangerFolderGroups[size_t(track)].load();
    if (!group) {
        std::array<bool, arrangerTrackCount> usedGroups {};
        for (const auto& value : arrangerFolderGroups)
            if (value.load()) usedGroups[size_t(value.load() - 1)] = true;
        const auto free = std::find(usedGroups.begin(), usedGroups.end(), false);
        if (free == usedGroups.end()) { cutStatus = "NO FREE FOLDER"; return; }
        group = int(free - usedGroups.begin()) + 1;
    }
    auto next = playlist;
    for (size_t i = 0; i < sequences.size(); ++i) {
        Clip child = original;
        child.track = destinations[i];
        child.source = std::to_string(sequences[i] + 1);
        if (i == 0 ? !next.update(original.id, child) : !next.add(child)) {
            cutStatus = "COULD NOT EXPLODE CLIP";
            return;
        }
    }
    midiEditor.checkpoint();
    size_t part = 0;
    for (const auto& lane : padNotes) {
        if (lane.empty()) continue;
        const int target = sequences[part];
        const auto sequence = size_t(target);
        const auto destination = size_t(destinations[part]);
        if (sequenceKits[size_t(source)]) sequenceKits[sequence] = std::make_unique<SoundKit>(*sequenceKits[size_t(source)]);
        else sequenceKits[sequence].reset();
        if (sequenceInsertKits[size_t(source)]) sequenceInsertKits[sequence] = std::make_unique<InsertKit>(*sequenceInsertKits[size_t(source)]);
        else sequenceInsertKits[sequence].reset();
        std::atomic_store(&sequenceInstruments[sequence], std::atomic_load(&sequenceInstruments[size_t(source)]));
        sequenceBars[sequence].store(sequenceBars[size_t(source)].load());
        sequenceTempo[sequence].store(sequenceTempo[size_t(source)].load());
        sequenceMeter[sequence].store(sequenceMeter[size_t(source)].load());
        sequenceSpeedPercent[sequence].store(sequenceSpeedPercent[size_t(source)].load());
        for (auto& pad : patterns[sequence]) for (auto& step : pad) step.store(0);
        historySteps[sequence].reset();
        for (auto note : lane) {
            note.pattern = target;
            note.id = midiEditor.nextId++;
            note.selected = false;
            note.monitorUntil = 0;
            midiEditor.notes.push_back(note);
        }
        sequenceCreated[sequence].store(true);
        publishSequenceSoundKit(target);
        arrangerFolderGroups[destination].store(group);
        if (part > 0) {
            playlistTrackTypes[destination].store(0);
            playlistTrackColors[destination].store(playlistTrackColors[size_t(track)].load());
            arrangerGain[destination].store(arrangerGain[size_t(track)].load());
            arrangerPan[destination].store(arrangerPan[size_t(track)].load());
            arrangerMuted[destination].store(arrangerMuted[size_t(track)].load());
            arrangerSolo[destination].store(arrangerSolo[size_t(track)].load());
            arrangerTrackOutput[destination].store(arrangerTrackOutput[size_t(track)].load());
            arrangerTrackMidi[destination].store(arrangerTrackMidi[size_t(track)].load());
            const auto copyRow = [destination, track](auto& rows) {
                for (size_t i = 0; i < rows[destination].size(); ++i)
                    rows[destination][i].store(rows[size_t(track)][i].load());
            };
            copyRow(arrangerSends);
            copyRow(arrangerChannelFxType);
            copyRow(arrangerChannelFxAmount);
            copyRow(arrangerChannelFxMix);
            copyRow(arrangerChannelFxBypass);
            const auto copyParameters = [destination, track](auto& rows) {
                for (size_t slot = 0; slot < rows[destination].size(); ++slot)
                    for (size_t parameter = 0; parameter < rows[destination][slot].size(); ++parameter)
                        rows[destination][slot][parameter].store(rows[size_t(track)][slot][parameter].load());
            };
            copyParameters(arrangerEq6Params);
            copyParameters(arrangerCompressorParams);
            copyParameters(arrangerTimeFxParams);
            copyParameters(arrangerPitchParams);
            copyParameters(arrangerAdvancedParams);
        }
        ++part;
    }
    arrangerFolderCollapsed[size_t(group - 1)].store(false);
    playlist = std::move(next);
    publishMidi();
    publishPlaylist();
    lock.unlock();
    selectArrangerClip(original.id);
    cutStatus = "EXPLODED " + juce::String(int(usedPads)) + " SOUNDS";
}

void OpenSamplApp::cutArrangerAtCursor() {
    if (editTakeActive()) { cutStatus = "STOP RECORDING TO CUT"; return; }
    const Tick cursor = int64_t(playlistCursorBar.load()) * projectBarTicks() + playlistFineOffset.load();
    const Tick at = playing.load() ? midiAbsoluteTick.load() : cursor;
    const auto crosses = [at](Tick start, Tick end) { return start < at && at < end; };
    if (knobFxLaneSelected) { cutStatus = "EDIT KNOB FX TAKE WITH PUSH"; return; }
    if (flexerLaneSelected) {
        auto hit = std::find_if(flexerTakes.begin(), flexerTakes.end(), [&](const auto& take) {
            return crosses(take.start, take.end);
        });
        if (hit != flexerTakes.end()) {
            const auto end = hit->end;
            hit->end = at;
            const auto right = flexerTakes.insert(std::next(hit), {at, end});
            flexerSelectedTake = int(right - flexerTakes.begin());
            cutStatus = "FLEXER TAKE CUT";
        } else cutStatus = "NO TAKE AT PLAYHEAD";
        return;
    }
    const int track = playlistTrack.load();
    if (selectedInsertAutomationClip) {
        for (auto& region : insertAutomationClips) {
            if (region.id != selectedInsertAutomationClip || region.channel != track ||
                !crosses(region.start, region.end)) continue;
            auto right = region;
            right.id = nextInsertAutomationClipId++;
            right.start = at;
            region.end = at;
            insertAutomationClips.push_back(right);
            selectedInsertAutomationClip = right.id;
            cutStatus = "AUTOMATION CUT";
            return;
        }
    }
    const Clip* clip = playlist.find(playlistSelected.load());
    if (!clip || clip->track != track || !crosses(clip->position, clip->position + clip->length)) {
        clip = nullptr;
        for (const auto& candidate : playlist.clips())
            if (candidate.track == track && crosses(candidate.position, candidate.position + candidate.length))
                clip = &candidate;
    }
    if (!clip) { cutStatus = "NO CLIP AT PLAYHEAD"; return; }
    if (clip->kind == opensampl_playlist::Kind::Pattern) {
        cutStatus = cutPatternClip(*clip, at);
        return;
    }
    if (playlist.split(clip->id, at)) {
        playlistSelected.store(playlist.clips().back().id);
        std::atomic_store(&audioWindows, std::shared_ptr<const std::vector<AudioWindow>>{});
        publishPlaylist();
        cutStatus = "AUDIO CLIP CUT";
    }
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
                flattenPad = std::clamp(selectedPad.load(), 0, 127);
                flattenSequence = activePattern.load();
                flattenMessage.clear();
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

juce::String OpenSamplApp::convertClassicSong(bool toArranger) {
    const auto clips = classicSongClips();
    if (clips.empty()) return "ADD A SEQUENCE FIRST";
    const auto length = clips.back().position + clips.back().length;
    if (toArranger) {
        const int64_t bar = projectBarTicks();
        int64_t lastTick = 0;
        std::array<bool, arrangerTrackCount> occupied {};
        for (const auto& clip : playlist.clips()) {
            lastTick = std::max(lastTick, clip.position + clip.length);
            if (clip.track < arrangerTrackCount) occupied[size_t(clip.track)] = true;
        }
        for (const auto& take : flexerTakes) lastTick = std::max(lastTick, take.end);
        for (const auto& take : *std::atomic_load(&knobFxPlayback)) lastTick = std::max(lastTick, take.end);
        for (const auto& automation : insertAutomationClips) lastTick = std::max(lastTick, automation.end);
        const int64_t start = ((lastTick + bar - 1) / bar) * bar;
        if (start + length > 256 * bar) return "ARRANGER WOULD EXCEED 256 BARS";

        std::array<int, 2> tracks {{-1, -1}};
        auto next = playlist;
        uint64_t first = 0;
        for (const auto& clip : clips) {
            const int pattern = sequenceFor(clip);
            const int type = std::atomic_load(&sequenceInstruments[size_t(pattern)]) ? 1 : 0;
            auto& track = tracks[size_t(type)];
            if (track < 0) {
                for (int candidate = 0; candidate < arrangerTrackCount; ++candidate)
                    if (!occupied[size_t(candidate)] && playlistTrackTypes[size_t(candidate)].load() == type) {
                        track = candidate;
                        break;
                    }
                if (track < 0) {
                    const auto found = std::find(occupied.begin(), occupied.end(), false);
                    if (found == occupied.end()) return "NEED A FREE ARRANGER TRACK";
                    track = int(found - occupied.begin());
                }
                occupied[size_t(track)] = true;
            }

            auto region = clip;
            region.track = track;
            region.position += start;
            region.loop = false;
            region.length = clip.loopLength;
            for (int64_t played = 0; played < clip.length; played += region.length) {
                const auto id = next.add(region);
                if (!id) return "COULD NOT ADD SONG CLIP";
                if (!first) first = id;
                region.position += region.length;
            }
        }
        for (size_t type = 0; type < tracks.size(); ++type)
            if (tracks[type] >= 0 && arrangerTrackType(tracks[type]) != flexibleTrack)
                playlistTrackTypes[size_t(tracks[type])].store(int(type));
        playlist = std::move(next);
        playlistSelected.store(first);
        playlistTrack.store(playlist.find(first)->track);
        playlistCursorBar.store(int(start / bar));
        playlistFineOffset.store(0);
        stopClassicSong();
        classicSongOpen.store(false);
        playlistMode.store(true);
        publishPlaylist();
        return {};
    }

    const int source = sequenceFor(clips.front());
    const int meter = sequenceMeter[size_t(source)].load();
    const int bar = sequenceBarTicks(source);
    if (length > int64_t(bar) * 256) return "SEQUENCE WOULD EXCEED 256 BARS";
    for (const auto& entry : classicSong) {
        if (sequenceMeter[size_t(entry.sequence)].load() != meter) return "MIXED METERS: USE ARRANGER";
        if (!sameSequenceSounds(source, entry.sequence)) return "DIFFERENT KITS: USE ARRANGER";
    }

    std::array<bool, 128> used {};
    for (size_t i = 0; i < used.size(); ++i) used[i] = sequenceCreated[i].load();
    used[size_t(activePattern.load())] = true;
    for (const auto& entry : classicSong) used[size_t(entry.sequence)] = true;
    for (const auto& clip : playlist.clips()) {
        if (clip.kind != opensampl_playlist::Kind::Pattern) continue;
        const int sequence = opensampl_playlist::sequenceIndex(clip.source);
        if (sequence >= 0) used[size_t(sequence)] = true;
    }

    int target;
    {
        std::lock_guard<std::mutex> lock(editMutex);
        for (const auto& note : midiEditor.notes) used[size_t(note.pattern)] = true;
        const auto free = std::find(used.begin(), used.end(), false);
        if (free == used.end()) return "NO FREE SEQUENCES";
        target = int(free - used.begin());

        std::vector<Note> notes;
        for (const auto& clip : clips) {
            const int pattern = sequenceFor(clip);
            const auto sourceNotes = notesForSequenceEdit(pattern);
            std::vector<Note> region;
            if (sourceNotes.size() > maxPatternNotes ||
                !sliceNotes(clip, sourceNotes, sequenceLengthTicks(pattern), 0, clip.length, region) ||
                notes.size() + region.size() > maxPatternNotes)
                return "SEQUENCE NOTE LIMIT";
            for (auto& note : region) {
                setNoteRange(note, int(onset(note) + clip.position), duration(note));
                notes.push_back(note);
            }
        }
        if (midiEditor.notes.size() + notes.size() > maxProjectNotes) return "PROJECT NOTE LIMIT";

        const auto i = size_t(target);
        if (sequenceKits[size_t(source)])
            sequenceKits[i] = std::make_unique<SoundKit>(*sequenceKits[size_t(source)]);
        else sequenceKits[i].reset();
        if (sequenceInsertKits[size_t(source)])
            sequenceInsertKits[i] = std::make_unique<InsertKit>(*sequenceInsertKits[size_t(source)]);
        else sequenceInsertKits[i].reset();
        std::atomic_store(&sequenceInstruments[i], std::atomic_load(&sequenceInstruments[size_t(source)]));
        sequenceBars[i].store(int(length / bar));
        sequenceTempo[i].store(bpm.load());
        sequenceMeter[i].store(meter);
        sequenceCreated[i].store(true);
        for (auto& pad : patterns[i]) for (auto& step : pad) step.store(0);
        historySteps[i].reset();
        for (auto& note : notes) {
            note.pattern = target;
            note.id = midiEditor.nextId++;
            midiEditor.notes.push_back(note);
        }
        publishSequenceSoundKit(target);
        publishMidi();
    }
    stopClassicSong();
    classicSongOpen.store(false);
    chooseSequence(target);
    gridCursor.store(0);
    page.store(2);
    return {};
}
