// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/note_intervals.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>

void OpenSamplApp::setRecordGridTicks(int ticks) {
    midiEditor.quantizeTicks = ticks;
    if (ticks != 0) lastRecordGridTicks = ticks;
    recordGridTicks.store(ticks, std::memory_order_relaxed);
}

// The grid surface holds editMutex while editing the model.
void OpenSamplApp::moveGridSelection(int microsteps, int grid) {
    const int pattern = activePattern.load();
    const int onset = midiEditor.moveSelected(microsteps, pattern, sequenceLengthTicks(pattern), grid);
    if (onset < 0) return;
    gridCursor.store(onset / 16);
    publishMidi();
}

void OpenSamplApp::moveGridSelectionBySteps(int steps, bool fine) {
    const int grid = !fine && recordQuantizeEnabled.load(std::memory_order_relaxed)
        ? midi_grid::recordGrid(midiEditor.quantizeTicks) : 0;
    const int step = fine ? 1 : grid ? midi_grid::gridStep(grid) : gridZoom.load() * 16;
    moveGridSelection(steps * step, grid);
}

void OpenSamplApp::publishMidi() {
    auto snapshot = std::make_shared<MidiPlayback>();
    snapshot->notes = midiEditor.notes;
    for (size_t i = 0; i < snapshot->notes.size(); ++i) {
        const auto& note = snapshot->notes[i];
        if (note.pattern < 0 || size_t(note.pattern) >= snapshot->byPattern.size()) continue;
        const int onset = note.start * 16 + note.fine;
        snapshot->byPattern[size_t(note.pattern)].push_back({onset / midi_grid::swing_pair_microticks, i});
    }
    // Keep the original triggering order for chords and for notes that swing
    // places on the same tick.
    for (auto& pattern : snapshot->byPattern)
        std::stable_sort(pattern.begin(), pattern.end(),
                         [](const auto& a, const auto& b) { return a.pair < b.pair; });
    std::atomic_store(&midiPlayback, std::shared_ptr<const MidiPlayback>(snapshot));
    midiHasNotes.store(!snapshot->notes.empty(), std::memory_order_release);
    publishTypedArrangement();
}
void OpenSamplApp::editPatternStep(int pattern, int pad, int step, uint8_t value) {
    if (pattern < 0 || pattern >= 128 || pad < 0 || pad >= 128 || step < 0 || step >= 16) return;
    std::lock_guard<std::mutex> lock(editMutex);
    auto& cell = patterns[size_t(pattern)][size_t(pad)][size_t(step)];
    const uint8_t before = cell.load();
    if (before == value) return;
    if (undoSteps.size() == 128) undoSteps.erase(undoSteps.begin());
    undoSteps.push_back({pattern, pad, step, before, value});
    redoSteps.clear();
    cell.store(value);
    historySteps[size_t(pattern)].reset();
}
void OpenSamplApp::undoPatternStep(bool redo) {
    std::lock_guard<std::mutex> lock(editMutex);
    auto& source = redo ? redoSteps : undoSteps;
    auto& target = redo ? undoSteps : redoSteps;
    if (source.empty()) return;
    const auto edit = source.back();
    source.pop_back();
    patterns[size_t(edit.pattern)][size_t(edit.pad)][size_t(edit.step)].store(redo ? edit.after : edit.before);
    historySteps[size_t(edit.pattern)].reset();
    target.push_back(edit);
}
void OpenSamplApp::stepRepeatRate(int delta) {
    if (!delta) return;
    const int selected = noteRepeatDivision.load(std::memory_order_relaxed);
    const auto found = std::find(repeatRates.begin(), repeatRates.end(), selected);
    const int index = found != repeatRates.end() ? int(found - repeatRates.begin()) : (selected < 8 ? 0 : 3);
    const int count = int(repeatRates.size());
    noteRepeatDivision.store(repeatRates[size_t((index + delta % count + count) % count)],
                             std::memory_order_relaxed);
}

void OpenSamplApp::recordPadNote(unsigned pad, int pitch, unsigned velocity, opensampl::ChopSlice chop) {
    std::lock_guard<std::mutex> lock(editMutex);
    // Playback clock is already in 1/1024-note microticks.
    // Preserve the exact timing when record quantization is OFF.
    const bool earlyDownbeat = !sequenceRecordReady.load(std::memory_order_acquire) &&
        countInGraceWindow.load(std::memory_order_acquire);
    const uint64_t renderTick = midiRenderTick.load(std::memory_order_relaxed);
    const unsigned monitorStop = stopGeneration.load(std::memory_order_relaxed);
    // In Arranger mode, MIDI notes belong to the selected clip's
    // source timeline, not the looping global sequence clock.
    // This is essential when recording at bar 20, for example.
    const int pattern = activePattern.load();
    const int loopLength = sequenceLengthTicks(pattern);
    int64_t rawMicro64 = earlyDownbeat ? 0 : midiTick.load(std::memory_order_relaxed);
    const auto* clip = playlistMode.load(std::memory_order_relaxed)
        ? playlist.find(levelsRecordClipId.load()) : nullptr;
    const bool arrangerTake = clip && clipUsesSequence(*clip, std::to_string(pattern + 1));
    const int64_t pending = arrangerTake ? pendingMidiTakeSeek.load(std::memory_order_acquire) : -1;
    const int64_t absolute = pending >= 0 ? pending : midiAbsoluteTick.load(std::memory_order_relaxed);
    if (arrangerTake && absolute < clip->position) return;
    if (arrangerTake) {
        const auto localTick = absolute - clip->position;
        rawMicro64 = clip->sourceOffset + (clip->loop ? (localTick + clip->loopPhase) % clip->loopLength : localTick);
    }
    const int division = recordQuantizeEnabled.load() ? midiEditor.quantizeTicks : 0;
    const int grid = midi_grid::recordGrid(division);
    auto timing = midi_grid::record_onset(rawMicro64, grid, arrangerTake ? 0 : loopLength);
    if (arrangerTake && clip->loop) {
        const int64_t first = clip->sourceOffset;
        const int64_t end = first + std::min(clip->loopLength, clip->sourceLength - first);
        if (grid && end > first) {
            const int64_t firstGrid = midi_grid::gridCeil(first, grid);
            const int64_t lastGrid = midi_grid::gridLine(midi_grid::gridFloorIndex(end - 1, grid), grid);
            if (firstGrid <= lastGrid && timing.tick >= end) {
                timing = {int(firstGrid), int(end - rawMicro64 + firstGrid - first)};
            } else if (firstGrid <= lastGrid && timing.tick < firstGrid) {
                timing = {int(firstGrid), int(std::max<int64_t>(0, firstGrid - rawMicro64))};
            } else if (firstGrid > lastGrid) {
                timing = {int(std::clamp<int64_t>(rawMicro64, first, end - 1)), 0};
            }
        }
        timing.tick %= loopLength;
    }
    int durationLimit = midi_grid::max_record_microticks;
    if (arrangerTake && arrangerLoopEnabled.load()) {
        const int64_t remaining = std::max<int64_t>(1, arrangerLoopEndTick() - absolute);
        if (timing.forward >= remaining) timing = {int(rawMicro64), 0};
        durationLimit = int(std::min<int64_t>(durationLimit, remaining - timing.forward));
    }
    const int atMicro = timing.tick;
    const auto clipId = arrangerTake ? clip->id : 0;
    if (clipId) extendArrangerMidiClip(clipId, pattern, int64_t(atMicro) + 1, absolute + 1);
    // One-shot chops use a fixed grid note length. Other pads track release.
    const int noteLength = grid ? midi_grid::gridStep(grid) : 256;
    const int id = midiEditor.add(int(pad), pitch, atMicro / 16,
                   (noteLength + 15) / 16, int(velocity), pattern);
    for (auto& note : midiEditor.notes) if (note.id == id) {
        note.chop = chop;
        note.fine = atMicro % 16;
        if (division < 0 || durationLimit < noteLength) {
            note.durationMicro = std::min(durationLimit, noteLength);
            note.length = (note.durationMicro + 15) / 16;
        }
        // The pad was already heard live. Skip its written onset
        // this pass, even when recording quantize moves it forward.
        note.monitorUntil = renderTick + 1 + uint64_t(timing.forward);
        note.monitorStopGeneration = monitorStop;
        break;
    }
    if (!chop.active()) {
        recordedNoteId[pad] = id;
        recordedNoteClip[pad] = clipId;
        recordedStartTick[pad] = renderTick;
        recordedDurationLimit[pad] = durationLimit;
    }
    publishMidi();
}
void OpenSamplApp::serviceHeldPadErase() {
    if (!playing.load(std::memory_order_acquire) || !eraseHeld.load(std::memory_order_acquire)) {
        eraseLastTick = -1;
        for (auto& pad : erasePadHeld) pad.store(false, std::memory_order_release);
        return;
    }
    if (page.load() != 0 || shiftHeld.load() || playlistMode.load() || songMode.load()) {
        eraseLastTick = -1;
        return;
    }
    bool active = false;
    for (const auto& pad : erasePadHeld) if (pad.load(std::memory_order_acquire)) { active = true; break; }
    if (!active) { eraseLastTick = -1; return; }

    const int64_t now = midiAbsoluteTick.load(std::memory_order_acquire);
    const auto first = std::exchange(eraseLastTick, now);
    const int pattern = std::clamp(audibleSequence(), 0, 127);
    const int previous = std::exchange(eraseLastSequence, pattern);
    if (previous != pattern || first < 0 || now <= first) return;
    const int loopMicro = sequenceLengthTicks(pattern);
    const int swing = swingPercent.load(std::memory_order_relaxed);
    const int origin = int(first % loopMicro);
    constexpr int pair = midi_grid::swing_pair_microticks;
    const auto swungTick = [swing](int onset) {
        const int phase = onset % pair;
        return onset - phase + midi_grid::swing_phase(phase, swing);
    };
    const int bar = sequenceBarTicks(pattern);
    const int barOrigin = int(first % bar);
    for (size_t pad = 0; pad < erasePadHeld.size(); ++pad) {
        if (!erasePadHeld[pad].load(std::memory_order_relaxed)) continue;
        for (int step = 0; step < 16; ++step) {
            const int tick = swungTick(step * midi_grid::sixteenth_microticks);
            if (tick < bar && (tick - barOrigin + bar) % bar < now - first &&
                patterns[size_t(pattern)][pad][size_t(step)].exchange(0, std::memory_order_relaxed))
                historySteps[size_t(pattern)].reset();
        }
    }
    std::lock_guard<std::mutex> lock(editMutex);
    auto& notes = midiEditor.notes;
    const auto match = [&](const midi_grid::Note& note) {
        if (note.pattern != pattern || note.lane < 0 || note.lane >= 128 ||
            !erasePadHeld[size_t(note.lane)].load(std::memory_order_relaxed)) return false;
        const int onset = note.start * 16 + note.fine;
        const int tick = swungTick(onset);
        return tick >= 0 && tick < loopMicro && (tick - origin + loopMicro) % loopMicro < now - first;
    };
    if (std::any_of(notes.begin(), notes.end(), match)) {
        midiEditor.checkpoint();
        notes.erase(std::remove_if(notes.begin(), notes.end(), match), notes.end());
        publishMidi();
    }
}

// Keep the headphone signal live; only switch the separate built-in speaker.
// Jack callbacks run on the service thread after the kernel debounce, including
// an initial event when the sensor first becomes available. The hardware mixer
// handles codec startup holds and restores changed controls on shutdown.

using opensampl_note_intervals::onset;
using opensampl_note_intervals::duration;
using opensampl_note_intervals::maxProjectNotes;
using opensampl_note_intervals::setNoteRange;
using Note = midi_grid::Note;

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
