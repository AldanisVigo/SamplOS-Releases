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

void OpenSamplApp::trimSelectedSample() {
    const auto pad = unsigned(selectedPad.load());
    auto& slot = slots[pad];
    const auto source = std::atomic_load(&slot.sample);
    if (!source || !source->frames() || recording.load()) { notice.store(2); return; }
    const size_t frames = source->frames();
    const float start = std::clamp(slot.start.load(), 0.f, 1.f);
    const float end = std::clamp(slot.end.load(), start, 1.f);
    // Use the same inclusive start and exclusive end as sample playback.
    const auto begin = size_t(std::floor(start * (frames - 1)));
    const auto finish = std::min(frames, std::max(begin + 1, size_t(std::ceil(end * frames))));
    if (begin == 0 && finish == frames) { notice.store(6); return; }

    const auto root = sampleStorageRoot();
    const auto directory = root.getChildFile("OpenSampl/Trimmed");
    if (!root.isDirectory() || !directory.createDirectory()) { notice.store(2); return; }
    const auto target = directory.getNonexistentChildFile(
        juce::File::createLegalFileName(juce::File(source->path).getFileNameWithoutExtension()).substring(0, 100) +
        "-trim", ".wav", false);
    juce::TemporaryFile temporary(target);
    auto cropped = std::make_shared<Sample>();
    const auto* first = source->stereo.data() + begin * 2;
    const auto* last = source->stereo.data() + finish * 2;
    cropped->stereo.assign(first, last);
    cropped->rate = source->rate;
    cropped->name = target.getFileName();
    cropped->path = target.getFullPathName();
    const auto rate = uint32_t(source->rate);
    cropped->source = {44, uint64_t(cropped->stereo.size() * sizeof(float)), 3, 2, 32, 8, rate};
    if (!writeFloatWav(temporary.getFile(), first, finish - begin, rate) ||
        !temporary.overwriteTargetFileWithTemporary()) {
        notice.store(2);
        return;
    }

    slot.start.store(0.f);
    slot.end.store(1.f);
    slot.zoom.store(1.f);
    std::atomic_store(&slot.sample, std::shared_ptr<const Sample>(std::move(cropped)));
    const int sequence = activePattern.load();
    captureSoundKitPad(sequence, pad);
    typedDrumParametersDirty.store(true, std::memory_order_release);
    notice.store(5);
}

void OpenSamplApp::normalizeSelectedSample() {
    const auto pad = unsigned(selectedPad.load());
    auto& slot = slots[pad];
    const auto source = std::atomic_load(&slot.sample);
    if (!source || !source->frames() || recording.load()) { notice.store(2); return; }

    constexpr float targetPeak = 0.9885531f; // -0.1 dBFS
    float peak = 0.f;
    for (float value : source->stereo) {
        if (!std::isfinite(value)) { notice.store(2); return; }
        peak = std::max(peak, std::abs(value));
    }
    if (peak == 0.f) { notice.store(silentSampleNotice); return; }
    if (std::abs(peak - targetPeak) <= 1e-6f) { notice.store(sampleAtTargetNotice); return; }

    const auto root = sampleStorageRoot();
    const auto directory = root.getChildFile("OpenSampl/Normalized");
    if (!root.isDirectory() || !directory.createDirectory()) { notice.store(2); return; }
    const auto target = directory.getNonexistentChildFile(
        juce::File::createLegalFileName(juce::File(source->path).getFileNameWithoutExtension()).substring(0, 100) +
        "-normalized", ".wav", false);
    const juce::TemporaryFile temporary(target);
    auto normalized = std::make_shared<Sample>(*source);
    for (auto& value : normalized->stereo) value = (value / peak) * targetPeak;
    const auto rate = uint32_t(source->rate);
    normalized->source = {44, uint64_t(normalized->stereo.size()) * sizeof(float), 3, 2, 32, 8, rate};
    if (!writeFloatWav(temporary.getFile(), normalized->stereo.data(), normalized->frames(), rate) ||
        !temporary.overwriteTargetFileWithTemporary()) { notice.store(2); return; }
    normalized->name = target.getFileName();
    normalized->path = target.getFullPathName();

    std::atomic_store(&slot.sample, std::shared_ptr<const Sample>(std::move(normalized)));
    captureSoundKitPad(activePattern.load(), pad);
    typedDrumParametersDirty.store(true, std::memory_order_release);
    notice.store(normalizedSampleNotice);
}

void OpenSamplApp::applySampleOfflineEdit(bool reduceBits) {
    const auto pad = unsigned(std::clamp(selectedPad.load(), 0, 127));
    auto& slot = slots[pad];
    const auto source = std::atomic_load(&slot.sample);
    sampleToolEdited = false;
    if (!source || !source->frames() || recording.load()) { notice.store(2); return; }
    const auto directory = sampleStorageRoot().getChildFile("OpenSampl/Edited");
    if (!sampleStorageRoot().isDirectory() || !directory.createDirectory()) { notice.store(2); return; }
    const char* suffix = reduceBits ? "-bits" : sampleChannelMode == 0 ? "-mono" :
                         sampleChannelMode == 1 ? "-left" : "-right";
    const auto target = directory.getNonexistentChildFile(
        juce::File(source->path).getFileNameWithoutExtension().substring(0, 100) + suffix, ".wav", false);
    const juce::TemporaryFile temporary(target);

    auto edited = std::make_shared<Sample>(*source);
    if (reduceBits) {
        const float scale = float(1u << (sampleBitDepth - 1));
        for (auto& value : edited->stereo)
            value = std::clamp(std::round(std::clamp(value, -1.f, 1.f) * scale), -scale, scale - 1.f) / scale;
    } else {
        for (size_t i = 0; i < edited->stereo.size(); i += 2) {
            const float l = edited->stereo[i], r = edited->stereo[i + 1];
            const float mono = sampleChannelMode == 0 ? .5f * l + .5f * r : sampleChannelMode == 1 ? l : r;
            edited->stereo[i] = edited->stereo[i + 1] = mono;
        }
    }
    const auto rate = uint32_t(source->rate);
    if (!writeFloatWav(temporary.getFile(), edited->stereo.data(), edited->frames(), rate) ||
        !temporary.overwriteTargetFileWithTemporary()) { notice.store(2); return; }
    edited->source = {44, uint64_t(edited->stereo.size()) * sizeof(float), 3, 2, 32, 8, rate};
    edited->name = target.getFileName();
    edited->path = target.getFullPathName();
    std::atomic_store(&slot.sample, std::shared_ptr<const Sample>(std::move(edited)));
    captureSoundKitPad(activePattern.load(), pad);
    typedDrumParametersDirty.store(true, std::memory_order_release);
    sampleToolEdited = true;
    notice.store(0);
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
    sampleStretchMessage.clear();
}

bool OpenSamplApp::hasSamplePitchEdit(unsigned pad) const {
    return samplePitchPad == int(pad) && samplePitchSequence == activePattern.load() &&
        samplePitchSource && samplePitchSource == std::atomic_load(&slots[pad].sample);
}

void OpenSamplApp::setSamplePitchEdit(unsigned pad, int control, int value) {
    if (sampleStretchTask.valid()) return;
    if (!hasSamplePitchEdit(pad)) {
        samplePitchPad = int(pad);
        samplePitchSequence = activePattern.load();
        samplePitchSource = std::atomic_load(&slots[pad].sample);
        samplePitchSemitones = slots[pad].pitch.load();
        samplePitchFineCents = int(std::lround(slots[pad].fineTune.load()));
    }
    if (control == 0) samplePitchSemitones = std::clamp(value, -24, 24);
    else samplePitchFineCents = std::clamp(value, -100, 100);
    if (samplePitchSource) {
        const auto frames = samplePitchSource->frames();
        const auto& slot = slots[pad];
        prepareChopPreview({samplePitchSource, size_t(slot.start.load() * frames), size_t(slot.end.load() * frames),
                            samplePitchSemitones + samplePitchFineCents / 100.0});
    }
    sampleStretchMessage.clear();
}

bool OpenSamplApp::applySamplePitchEdit(unsigned pad, int nextTab) {
    if (!hasSamplePitchEdit(pad)) return true;
    const double pitch = samplePitchSemitones + samplePitchFineCents / 100.0;
    if (pitch == 0.0 && slots[pad].pitch.load() == 0 && slots[pad].fineTune.load() == 0.f) {
        samplePitchSource.reset();
        return true;
    }
    if (startSampleStretch(pad, 1.0, pitch)) samplePitchNextTab = nextTab;
    return false;
}

bool OpenSamplApp::startSampleStretch(unsigned pad, double ratio, double pitch) {
    if (sampleStretchTask.valid()) return false;
    const bool pitchOnly = hasSamplePitchEdit(pad) && ratio == 1.0;
    const bool lengthOnly = ratio > 0.0 && !pitchOnly;
    const auto& slot = slots[pad];
    const auto source = std::atomic_load(&slot.sample);
    if (!source || source->frames() < 64) {
        sampleStretchMessage = "LOAD A SAMPLE FIRST";
        return false;
    }
    const auto folder = sampleStorageRoot().getChildFile("OpenSampl/Stretched");
    const auto values = slot.stretchValues;
    const auto begin = size_t(slot.start.load() * source->frames());
    const auto end = std::min(source->frames(), size_t(slot.end.load() * source->frames()));
    const int tempo = ratio > 0.0 ? 0 : values[1] < 0 ? 0 : values[1] ? values[1] + 29 : bpm.load();
    const int targetKey = ratio > 0.0 ? -1 : values[3] == -2 ? levelsRoot.load() : values[3];
    const bool needsBpm = tempo > 0 && values[0] == 0;
    const bool needsKey = targetKey >= 0 && values[2] < 0;
    sampleStretchSource = source;
    sampleStretchPad = int(pad);
    sampleStretchSequence = activePattern.load();
    sampleStretchMessage = "RENDERING STRETCH...";
    try {
        sampleStretchTask = std::async(std::launch::async, [=] () -> SampleStretchResult {
            opensampl_sample_analysis::Result analysis;
            if (needsBpm || needsKey)
                analysis = opensampl_sample_analysis::analyze(source->stereo, begin, end, source->rate);
            const int originalTempo = needsBpm ? analysis.bpm : values[0] + 29;
            const int originalKey = values[2] < 0 ? analysis.root : values[2];
            if (tempo > 0 && !originalTempo) return {nullptr, "BPM UNKNOWN: SET FROM BPM"};
            if (targetKey >= 0 && originalKey < 0) return {nullptr, "KEY UNKNOWN: SET FROM KEY"};
            const double semitones = ratio > 0.0 ? pitch : targetKey < 0 ? 0 : (targetKey - originalKey + 18) % 12 - 6;
            if ((!tempo || originalTempo == tempo) && !semitones && (ratio == 0.0 || (ratio == 1.0 && !pitchOnly))) return {nullptr, "ALREADY AT TARGET"};
            auto pcm = lengthOnly ? opensampl_sample_stretch::renderVarispeed(source->stereo, source->rate, ratio) :
                opensampl_sample_stretch::render(source->stereo, source->rate,
                                                       ratio > 0.0 ? ratio : tempo ? double(originalTempo) / tempo : 1.0, semitones);
            if (pcm.empty()) return {nullptr, "RANGE TOO LARGE OR SAMPLE TOO SHORT"};
            if (!folder.createDirectory()) return {nullptr, "COULD NOT OPEN SD FOLDER"};
            const auto file = folder.getNonexistentChildFile(juce::File(source->path)
                .getFileNameWithoutExtension().substring(0, 100) + (pitchOnly ? "-pitch" : "-stretch"), ".wav", false);
            const juce::TemporaryFile temporary(file);
            const uint32_t rate = uint32_t(source->rate);
            if (!writeFloatWav(temporary.getFile(), pcm.data(), pcm.size() / 2, rate) ||
                !temporary.overwriteTargetFileWithTemporary()) return {nullptr, "COULD NOT SAVE STRETCH"};
            auto rendered = std::make_shared<Sample>();
            rendered->stereo = std::move(pcm);
            rendered->source = {44, uint64_t(rendered->stereo.size()) * sizeof(float), 3, 2, 32, 8, rate};
            rendered->rate = source->rate;
            rendered->name = file.getFileName();
            rendered->path = file.getFullPathName();
            return {std::move(rendered), pitchOnly ? "PITCH APPLIED" : "STRETCHED SAMPLE ASSIGNED", tempo, targetKey, pitchOnly, lengthOnly};
        });
    } catch (const std::exception&) {
        sampleStretchSource.reset();
        sampleStretchMessage = "COULD NOT START STRETCH";
        return false;
    }
    return true;
}

void OpenSamplApp::serviceSampleStretch() {
    std::lock_guard<std::recursive_mutex> lock(insertAutomationMutex);
    if (!sampleStretchTask.valid() ||
        sampleStretchTask.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    SampleStretchResult result;
    try { result = sampleStretchTask.get(); }
    catch (const std::exception&) { result.message = "STRETCH FAILED"; }
    sampleStretchMessage = result.message;
    const auto pad = unsigned(sampleStretchPad);
    if (result.sample) {
        if (activePattern.load() != sampleStretchSequence ||
            std::atomic_load(&slots[pad].sample) != sampleStretchSource) {
            sampleStretchMessage = "PAD CHANGED: WAV SAVED TO SD";
        } else {
            EditHistoryScope history(*this);
            std::atomic_store(&slots[pad].sample, result.sample);
            auto& slot = slots[pad];
            if (result.pitchOnly) {
                slot.pitch.store(0);
                slot.fineTune.store(0.f);
                samplePitchSource.reset();
                clearChopTune();
                if (page.load() == 1 && editTab.load() == 3 && selectedPad.load() == int(pad) && samplePitchNextTab >= 0)
                    openSampleEditTool(samplePitchNextTab);
            } else {
                slot.stretch.store(1.f);
                if (result.lengthOnly) {
                    sampleStretchPercent = 100;
                    // Varispeed preserves normalized slice boundaries and offsets.
                    if (manualChopSource.load() == int(pad) && manualSourceSample == sampleStretchSource &&
                        chopWorkspaceSequence == sampleStretchSequence)
                        manualSourceSample = result.sample;
                    if (chopTuneSource == int(pad) && chopTuneSample == sampleStretchSource &&
                        chopTuneSequence == sampleStretchSequence) {
                        chopTuneSample = result.sample;
                        for (int i = 0; i < chopTuneCount; ++i)
                            std::atomic_store(&chopTuneSlots[size_t(i)].sample, result.sample);
                    }
                }
            }
            if (result.tempo) slot.stretchValues[0] = result.tempo - 29;
            if (result.key >= 0) slot.stretchValues[2] = result.key;
            auto& kit = sequenceKits[size_t(sampleStretchSequence)];
            if (!kit) captureSoundKitPad(sampleStretchSequence, pad, false);
            (*kit)[pad].sample = std::atomic_load(&slot.sample);
            (*kit)[pad].stretch = slot.stretch.load();
            (*kit)[pad].pitch = slot.pitch.load();
            (*kit)[pad].fineTune = slot.fineTune.load();
            (*kit)[pad].stretchValues = slot.stretchValues;
            publishSequenceSoundKit(sampleStretchSequence);
            typedDrumParametersDirty.store(true, std::memory_order_release);
        }
    }
    samplePitchNextTab = -1;
    sampleStretchSource.reset();
}

void OpenSamplApp::cutGridNote(int pattern, int lane, int pitch, int at) {
    auto& notes = midiEditor.notes;
    const bool piano = gridMode.load();
    auto hit = std::find_if(notes.rbegin(), notes.rend(), [&](const Note& n) {
        return n.pattern == pattern && (piano ? n.pitch == pitch : n.lane == lane) &&
               onset(n) < at && at < onset(n) + duration(n);
    });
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
        if (note.pattern != pattern || (piano ? note.pitch != pitch : note.lane != lane)) continue;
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
        if (note.pattern == drawn->pattern && note.pitch == drawn->pitch && onset(note) > start)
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
    const int tempo = sequenceTempo[size_t(source)].load();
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
    if (tab == 1) {
        const int source = std::clamp(selectedPad.load(), 0, 127);
        // Snapshot the source sequence before chop audition overwrites
        // any live pad (often pads 1-16 holding the original drums).
        // Do not recapture the whole live kit at B3: it would bake those
        // temporary chops into the original sequence's playback kit.
        if (!manualChopMode.load(std::memory_order_relaxed))
            captureSoundKit(activePattern.load(std::memory_order_relaxed));
        auto& sl = slots[size_t(source)];
        const auto sample = std::atomic_load(&sl.sample);
        const bool sameSource = chopWorkspaceSequence == activePattern.load() &&
            manualChopSource.load() == source && manualSourceSample == sample;
        const int mode = sameSource ? chopWorkspaceMode : 0;
        if (!sameSource && chopWorkspaceMode == 0) rememberManualChops();
        chopWorkspaceSequence = activePattern.load();
        chopWorkspaceMode = mode;
        manualChopSource.store(source);
        if (!sameSource) {
            manualChopUndo.clear(); manualChopRedo.clear();
            manualSourceSample = sample;
            manualSourceStart = sl.start.load(); manualSourceEnd = sl.end.load();
            manualLastBoundary = manualSourceStart;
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
    }
    page.store(1);
    sampleToolEdited = false;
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
            const int tab = sampleEditToolTabs[index];
            if (tab == 13) {
                flattenPad = std::clamp(selectedPad.load(), 0, 127);
                flattenSequence = activePattern.load();
                flattenMessage.clear();
            } else if (tab == 14) {
                openSmartKit();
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
    text("Sample Edit", 13, 13, 294, 24, 21.f, ink, left);
    const int samplePad = std::clamp(selectedPad.load(), 0, 127);
    const auto sample = std::atomic_load(&slots[size_t(samplePad)].sample);
    const auto padName = juce::String::charToString(juce::juce_wchar('A' + samplePad / 16)) +
        juce::String(samplePad % 16 + 1);
    text(padName + "  /  " + (sample ? sample->name : juce::String("No sample loaded")),
         14, 39, 290, 15, 10.f, muted, left);
    for (unsigned pad = 0; pad < sampleEditToolTabs.size(); ++pad) {
        const int tab = sampleEditToolTabs[pad];
        const int x = sampleToolsX + int(pad % 4) * sampleToolsDX;
        const int y = sampleToolsY + int(3 - pad / 4) * sampleToolsDY;
        const juce::Rectangle<float> rect {float(x), float(y), float(sampleToolsW), float(sampleToolsH)};
        if (tab >= 0) {
            g.setColour(selected);
            g.fillRoundedRectangle(rect, 4.f);
        }
        g.setColour(tab >= 0 ? border : border.withAlpha(.45f));
        g.drawRoundedRectangle(rect, 4.f, 1.f);
        text(juce::String(pad + 1), x + 4, y + 1, 23, 11, 8.f, tab >= 0 ? accent : muted, left);
        if (tab >= 0)
            text(names[size_t(tab)], x + 3, y + 10, sampleToolsW - 6, 18, 11.f, ink, centre);
    }
    text("B1 BACK", 13, 213, 88, 15, 9.f, muted, left);
    text("TAP A LIT PAD", 103, 213, 201, 15, 10.f, accent, juce::Justification::centredRight);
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
