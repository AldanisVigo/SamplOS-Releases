// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/sample_trim.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>

using opensampl::trimMarkerPosition;

bool OpenSamplApp::assignManualChopsToNewSequence() {
    manualChopAssignError = nullptr;
    if (!manualSourceSample || manualSliceCount.load() <= 0) return false;
    rememberManualChops();
    const int current=activePattern.load();
    const auto* sourceKit = sequenceKits[size_t(current)].get();
    if (!sourceKit) return false;
    int next=-1;
    for (int i=0;i<128;++i) if (!sequenceCreated[size_t(i)].load()) { next=i; break; }
    if (next<0) {
        manualChopAssignError = "NO FREE SEQUENCE";
        return false;
    }
    // Manual-chop audition temporarily writes slices into live pads. Those
    // writes are NOT edits to the source sequence. Its authoritative kit was
    // captured on entry to CHOP, before any audition-pad mutation.
    // Use the saved source kit for tuning while preparing the destination.
    const auto sourcePad = unsigned(std::clamp(manualChopSource.load(), 0, 127));
    const int count = std::min(16, manualSliceCount.load());
    std::array<std::shared_ptr<const Sample>, 16> pitchedSlices;
    std::array<bool, 16> reversed {};
    std::array<double, 16> pitches {};
    std::array<std::pair<size_t, size_t>, 16> ranges {};
    uint64_t bytes = 0;
    for (int i = 0; i < count; ++i) {
        const auto* tune = stagedChopTune(sourcePad, unsigned(i), 0);
        const auto& saved = (*sourceKit)[sourcePad];
        reversed[size_t(i)] = tune ? tune->reverse.load() : saved.reverse;
        const double pitch = tune ? tune->pitch.load() + tune->fineTune.load() / 100.0 :
            saved.pitch + saved.fineTune / 100.0;
        pitches[size_t(i)] = pitch;
        if (pitch != 0.) {
            const auto first = opensampl_sample_analysis::chopFrame(manualSliceStarts[size_t(i)].load(), manualSourceSample->frames());
            const auto last = opensampl_sample_analysis::chopFrame(manualSliceEnds[size_t(i)].load(), manualSourceSample->frames());
            if (last <= first) {
                manualChopAssignError = "PITCHED SLICE TOO SHORT";
                return false;
            }
            ranges[size_t(i)] = {first, last};
            bytes += (last - first) * 2 * sizeof(float) + 44;
        }
    }
    const auto free = bytes ? sampleStorageRoot().getBytesFreeOnVolume() : 0;
    if (bytes && free >= 0 && uint64_t(free) < bytes) {
        manualChopAssignError = "SD FULL / PITCHED CHOPS";
        return false;
    }
    for (int i = 0; i < count; ++i) {
        if (!pitches[size_t(i)]) continue;
        const auto [first, last] = ranges[size_t(i)];
        pitchedSlices[size_t(i)] = renderChopPitch(*manualSourceSample, first, last, pitches[size_t(i)], true);
        if (!pitchedSlices[size_t(i)]) {
            manualChopAssignError = "PITCH RENDER FAILED";
            return false;
        }
    }
    restoreSoundKit(current);
    // Before splitting a shared legacy pad setup into a new chop sequence,
    // materialize the kit for every already-created sequence that still uses
    // the legacy shared pads. Otherwise Arranger playback of those sequences
    // falls back to the newly selected chops.
    if (sequenceKits[size_t(current)]) {
        for (int seq = 0; seq < 128; ++seq) {
            if (seq == next || !sequenceCreated[size_t(seq)].load() || sequenceKits[size_t(seq)]) continue;
            sequenceKits[size_t(seq)] = std::make_unique<SoundKit>(*sequenceKits[size_t(current)]);
            if (sequenceInsertKits[size_t(current)])
                sequenceInsertKits[size_t(seq)] = std::make_unique<InsertKit>(*sequenceInsertKits[size_t(current)]);
            publishSequenceSoundKit(seq);
        }
    }
    // A fresh chop sequence has no inherited step events or notes.
    historySteps[size_t(next)].reset();
    for (auto& lane : patterns[size_t(next)])
        for (auto& step : lane) step.store(0);
    sequenceBars[size_t(next)].store(1);
    sequenceSpeedPercent[size_t(next)].store(100);
    sequenceTempo[size_t(next)].store(0);
    sequenceMeter[size_t(next)].store(0);
    // An unoccupied sequence must not inherit orphaned MIDI notes from a
    // previously cleared/reused sequence slot.
    {
        std::lock_guard<std::mutex> lock(editMutex);
        auto& notes = midiEditor.notes;
        notes.erase(std::remove_if(notes.begin(), notes.end(), [next](const auto& note) {
            return note.pattern == next;
        }), notes.end());
    }
    publishMidi();
    sequenceKits[size_t(next)]=std::make_unique<SoundKit>();
    sequenceInsertKits[size_t(next)]=std::make_unique<InsertKit>();
    // Flush old pad voices on the audio thread before the new kit is played.
    // The callback owns Voice objects; never mutate them from the UI thread.
    stopGeneration.fetch_add(1, std::memory_order_release);
    for (auto& padHeld : held) padHeld.store(false, std::memory_order_release);
    // New sequence starts with an empty sound kit, never the previous sequence's pads.
    restoreSoundKit(next);
    for (int i=0;i<count;++i) {
        auto& slot=slots[size_t(i)];
        const auto& pitched = pitchedSlices[size_t(i)];
        std::atomic_store(&slot.sample, pitched ? pitched : manualSourceSample);
        const float start = manualSliceStarts[size_t(i)].load(), finish = manualSliceEnds[size_t(i)].load();
        const auto frames = manualSourceSample->frames();
        const float begin = i == 0 ? start :
            trimMarkerPosition(int(opensampl_sample_analysis::chopFrame(start, frames)), int(frames), true);
        const float end = i + 1 == count ? finish :
            trimMarkerPosition(int(opensampl_sample_analysis::chopFrame(finish, frames)), int(frames), false);
        slot.start.store(pitched ? 0.f : begin < end ? begin : start);
        slot.end.store(pitched ? 1.f : begin < end ? end : finish);
        slot.mono.store(true);
        slot.gated.store(false); slot.loop.store(false); slot.reverse.store(false); slot.muteGroup.store(1); slot.linkedPad.store(-1); slot.stretchValues = defaultStretchValues;
        slot.fadeIn.store(0.f); slot.fadeOut.store(0.f);
        slot.articulation.store(0); slot.articulationRate.store(3); slot.articulationHits.store(3);
        for (auto& mask : slot.muteTargets) mask.store(0);
        std::atomic_store(&sampleEq6Profiles[size_t(&slot - slots.data())], std::shared_ptr<const opensampl_input_fx::PadEq6>{});
        slot.reverse.store(reversed[size_t(i)]);
        slot.pitch.store(0);
        slot.fineTune.store(0.f);
        slot.stretch.store(1);
        assignedChopSamples[{next, unsigned(i)}] = std::atomic_load(&slot.sample);
    }
    captureSoundKit(next);
    sequenceCreated[size_t(next)].store(true);
    activePattern.store(next);
    manualChopMode.store(false);
    clearChopTune();
    activeBank.store(0); selectedPad.store(0); page.store(0);
    publishTypedDrumKit();
    return true;
}

void OpenSamplApp::leaveManualChopAudition() {
    if (!manualChopMode.load(std::memory_order_relaxed)) return;
    rememberManualChops();
    // The pad voices used to audition slices are temporary. Restore the
    // authoritative source-sequence kit, including ALL overlapping drum pads.
    // Slice boundaries and source sample are retained for reopening CHOP.
    stopGeneration.fetch_add(1, std::memory_order_release);
    for (auto& padHeld : held) padHeld.store(false, std::memory_order_release);
    manualAuditionPad.store(-1, std::memory_order_relaxed);
    manualAuditionSerial.fetch_add(1, std::memory_order_release);
    manualChopRunning.store(false);
    manualChopMode.store(false, std::memory_order_relaxed);
    // An old audition must never restore its pad selection into a new sequence.
    if (chopWorkspaceSequence == activePattern.load(std::memory_order_relaxed)) {
        restoreSoundKit(chopWorkspaceSequence);
        const int source = manualChopSource.load();
        if (source >= 0 && source < 128) selectedPad.store(source);
    }
}

void OpenSamplApp::chooseSequence(int index, bool stopVoices) {
    if (index < 0 || index >= 128) return;
    const int previous=activePattern.load();
    if (previous!=index && manualChopMode.load(std::memory_order_relaxed))
        leaveManualChopAudition();
    if (previous!=index) {
        // Request the audio callback to retire all voices and pending triggers.
        // It observes this generation change before starting new voices.
        if (stopVoices) {
            stopGeneration.fetch_add(1, std::memory_order_release);
            for (auto& padHeld : held) padHeld.store(false, std::memory_order_release);
        }
        // The saved sequence kit is authoritative. A transient empty live bank
        // must never overwrite its sample assignments on sequence selection.
        if (!sequenceKits[size_t(previous)]) captureSoundKit(previous);
        if (!sequenceKits[size_t(index)]) {
            // A newly created sequence starts with an empty kit.
            sequenceKits[size_t(index)]=std::make_unique<SoundKit>();
        }
        if (!sequenceInsertKits[size_t(index)])
            sequenceInsertKits[size_t(index)]=std::make_unique<InsertKit>();
        restoreSoundKit(index);
    }
    // Pad banks are a UI selection, not part of a sequence sound kit. A bank
    // left at B-H can appear entirely empty despite a populated Bank A.
    // Prefer the current bank if populated; otherwise show the first populated bank.
    if (sequenceKits[size_t(index)]) {
        const auto& kit = *sequenceKits[size_t(index)];
        const int bank = std::clamp(activeBank.load(), 0, 7);
        auto hasSamples = [&](int b) {
            for (int p=b*16; p<(b+1)*16; ++p) if (kit[size_t(p)].sample) return true;
            return false;
        };
        if (!hasSamples(bank)) {
            for (int b=0;b<8;++b) if (hasSamples(b)) { activeBank.store(b); break; }
        }
        selectedPad.store(activeBank.load()*16);
    }
    sequenceCreated[size_t(index)].store(true);
    activePattern.store(index);
    if (previous != index) {
        chopRequested.reset();
        if (page.load() == 1 && editTab.load() == 1 && !sampleEditToolsOpen.load())
            openSampleEditTool(1);
    }
    if (stopVoices) currentStep.store(0);
    gridCursor.store(0);
    gridSelecting.store(false);
    gridK1Remainder = 0;
    editStep.store(0);
    // Keep existing sequence notes and drum steps untouched.
}
void OpenSamplApp::deleteSequence(int sequence) {
    const size_t index = size_t(sequence);
    if (index >= sequenceCreated.size() || !sequenceCreated[index].load() || editTakeActive()) return;

    const auto number = std::to_string(sequence + 1);
    playlist.eraseMatching([&](const auto& clip) {
        return clipUsesSequence(clip, number);
    });
    if (!playlist.find(playlistSelected.load())) playlistSelected.store(0);

    stopGeneration.fetch_add(1, std::memory_order_release);
    if (activePattern.load() == sequence) {
        // Keep the deleted slot empty, including when it was the last sequence.
        const auto next = std::find_if(sequenceCreated.begin(), sequenceCreated.end(), [&](const auto& created) {
            return &created != &sequenceCreated[index] && created.load();
        });
        chooseSequence(next != sequenceCreated.end() ? int(next - sequenceCreated.begin())
                                                     : (sequence + 1) % int(sequenceCreated.size()));
    }

    classicSong.erase(std::remove_if(classicSong.begin(), classicSong.end(),
        [sequence](const SongEntry& entry) { return entry.sequence == sequence; }), classicSong.end());
    sequenceCreated[index].store(false);
    sequenceKits[index].reset();
    sequenceInsertKits[index].reset();
    std::atomic_store(&sequenceInstruments[index], std::shared_ptr<const InstrumentAssignment>{});
    publishSequenceSoundKit(sequence);
    sequenceBars[index].store(1);
    sequenceTempo[index].store(0);
    sequenceMeter[index].store(0);
    sequenceSpeedPercent[index].store(100);
    historySteps[index].reset();
    for (auto& lane : patterns[index])
        for (auto& step : lane) step.store(0);
    {
        std::lock_guard<std::mutex> lock(editMutex);
        auto& notes = midiEditor.notes;
        notes.erase(std::remove_if(notes.begin(), notes.end(), [sequence](const auto& note) {
            return note.pattern == sequence;
        }), notes.end());
        publishMidi();
    }
    publishPlaylist();
    publishTypedDrumKit();
}

void OpenSamplApp::duplicateSequence(int source, int destination) {
    if (source < 0 || source >= 128 || destination < 0 || destination >= 128 || source == destination ||
        !sequenceCreated[size_t(source)].load()) return;
    // Capture the currently edited kit before cloning, including when it is
    // the source. Do not accidentally capture it into a different sequence.
    captureSoundKit(activePattern.load());
    copySequenceContents(source, destination, true);
    if (activePattern.load() == destination) {
        // Replacing the active sequence cannot use chooseSequence(): its
        // same-index fast path deliberately skips restoring the sound kit.
        // Retire live voices before replacing their pad/sample assignments.
        stopGeneration.fetch_add(1, std::memory_order_release);
        for (auto& padHeld : held) padHeld.store(false, std::memory_order_release);
        restoreSoundKit(destination);
        currentStep.store(0);
        gridCursor.store(0);
        editStep.store(0);
    } else {
        chooseSequence(destination);
    }
}

void OpenSamplApp::copySequenceContents(int source, int destination, bool copyNotes) {
    // Copy step events and edited MIDI notes. Keep a separate note identity for every copy.
    historySteps[size_t(destination)].reset();
    for (int pad = 0; pad < 128; ++pad)
        for (int step = 0; step < 16; ++step)
            patterns[size_t(destination)][size_t(pad)][size_t(step)].store(
                copyNotes ? patterns[size_t(source)][size_t(pad)][size_t(step)].load() : 0);
    sequenceBars[size_t(destination)].store(copyNotes ? sequenceBars[size_t(source)].load() : 1);
    sequenceTempo[size_t(destination)].store(sequenceTempo[size_t(source)].load());
    sequenceMeter[size_t(destination)].store(sequenceMeter[size_t(source)].load());
    {
        std::lock_guard<std::mutex> lock(editMutex);
        midiEditor.checkpoint();
        auto& notes = midiEditor.notes;
        notes.erase(std::remove_if(notes.begin(), notes.end(), [destination](const auto& n) {
            return n.pattern == destination;
        }), notes.end());
        const size_t count = notes.size();
        for (size_t i = 0; copyNotes && i < count; ++i) {
            if (notes[i].pattern != source) continue;
            auto copy = notes[i];
            copy.pattern = destination;
            copy.id = midiEditor.nextId++;
            copy.selected = false;
            notes.push_back(copy);
        }
    }
    if (sequenceKits[size_t(source)])
        sequenceKits[size_t(destination)]=std::make_unique<SoundKit>(*sequenceKits[size_t(source)]);
    else
        sequenceKits[size_t(destination)]=std::make_unique<SoundKit>();
    if (sequenceInsertKits[size_t(source)])
        sequenceInsertKits[size_t(destination)]=std::make_unique<InsertKit>(*sequenceInsertKits[size_t(source)]);
    else sequenceInsertKits[size_t(destination)]=std::make_unique<InsertKit>();
    std::atomic_store(&sequenceInstruments[size_t(destination)], std::atomic_load(&sequenceInstruments[size_t(source)]));
    publishMidi();
    sequenceCreated[size_t(destination)].store(true);
    publishSequenceSoundKit(destination);
}

int OpenSamplApp::freeArrangerSequence(int excluded) const {
    std::array<bool, 128> referenced {};
    for (const auto& clip : playlist.clips()) {
        if (clip.kind != opensampl_playlist::Kind::Pattern) continue;
        const char* source = clip.source.c_str();
        if (clip.source.compare(0, 8, "pattern-") == 0) source += 8;
        const int index = std::atoi(source) - 1;
        if (index >= 0 && index < int(referenced.size()))
            referenced[size_t(index)] = true;
    }
    for (int index = 0; index < int(referenced.size()); ++index)
        if (index != excluded && !sequenceCreated[size_t(index)].load() && !referenced[size_t(index)]) return index;
    return -1;
}
void OpenSamplApp::stopSequencerTransport() {
    const auto tick = midiAbsoluteTick.load();
    extendMixerAutomationTake(tick);
    arrangerSeekTick.store(-1);
    arrangerVocalStartTick.store(-1);
    if (flexerPerformanceRecording && flexerActiveRecordingPad >= 0 && !flexerTakes.empty())
        flexerTakes.back().end = std::max<int64_t>(flexerTakes.back().start + 1, tick);
    flexerRecordingStartTick = -1;
    flexerLastRecordTick = -1;
    flexerActiveRecordingPad = -1;
    flexerPerformanceRecording = false;
    if (arrangerCapture.load()) requestCaptureStop();
    playing.store(false);
    recording.store(false);
    routedInputTake.store(0, std::memory_order_release);
    insertAutomationArmed = false;
    mixerAutomationTake = false;
    {
        std::lock_guard<std::mutex> lock(editMutex);
        midiEditor.endRecordingTake();
    }
    currentStep.store(0);
    songPosition.store(0);
    midiAbsoluteTick.store(0);
    midiTick.store(0);
    stopGeneration.fetch_add(1, std::memory_order_release);
}
