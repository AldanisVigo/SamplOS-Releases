// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"

using opensampl_midi_link::TrackInput;

bool OpenSamplApp::hasArmedMidiInputs() const {
    for (int track = 0; track < arrangerTrackCount; ++track) {
        const auto index = size_t(track);
        if (arrangerTrackMidiArmed[index].load() && allowsPattern(arrangerTrackType(track)) &&
            TrackInput(unsigned(arrangerTrackMidiInput[index].load())).port != TrackInput::Off) return true;
    }
    return false;
}

bool OpenSamplApp::pushRoutedMidiEvent(const RoutedInputEvent& event) {
    const auto write = routedInputWrite.load(std::memory_order_relaxed);
    // Reserve one release slot for each possible held note.
    const auto capacity = routedInputQueue.size() - (event.velocity ? routedInputGates.size() : 0);
    if (write - routedInputRead.load(std::memory_order_acquire) >= capacity) return false;
    routedInputQueue[write % routedInputQueue.size()] = event;
    routedInputWrite.store(write + 1, std::memory_order_release);
    return true;
}

void OpenSamplApp::releaseRoutedMidiGate(RoutedInputGate& gate) {
    auto release = gate.onset;
    release.velocity = 0;
    const auto now = midiRenderTick.load(std::memory_order_relaxed);
    release.duration = int(std::clamp<uint64_t>(now - std::min(now, release.rendered), 1,
                                               midi_grid::max_record_microticks));
    pushRoutedMidiEvent(release);
    gate.onset.token = 0;
}

bool OpenSamplApp::growRoutedRecordingClip(uint64_t id, int64_t end) {
    const auto* clip = playlist.find(id);
    if (!clip || clip->loop) return false;
    if (end <= clip->position + clip->length) return true;
    const int pattern = opensampl_playlist::sequenceIndex(clip->source);
    if (pattern < 0) return false;
    int64_t limit = arrangerLoopEnabled.load() ? arrangerLoopEndTick() : INT64_MAX;
    for (const auto& other : playlist.clips())
        if (other.track == clip->track && other.position > clip->position)
            limit = std::min(limit, other.position);
    if (end > limit) return false;
    const int64_t bar = sequenceBarTicks(pattern);
    const auto bars = std::min<int64_t>(256, (clip->sourceOffset + end - clip->position + bar - 1) / bar);
    auto grown = *clip;
    grown.sourceLength = std::max(grown.sourceLength, bars * bar);
    grown.loopLength = grown.sourceLength;
    grown.length = std::min(limit - clip->position, grown.sourceLength - clip->sourceOffset);
    if (grown.position + grown.length < end || !playlist.update(id, grown)) return false;
    auto& sequenceSize = sequenceBars[size_t(pattern)];
    sequenceSize.store(std::max(sequenceSize.load(), int(bars)));
    publishPlaylist();
    return true;
}

uint64_t OpenSamplApp::routedRecordingClip(const RoutedInputEvent& event) {
    if (!allowsPattern(arrangerTrackType(event.track)) || event.tick < 0 ||
        (arrangerLoopEnabled.load() && event.tick >= arrangerLoopEndTick())) return 0;
    const auto track = size_t(event.track);
    auto& last = routedInputClips[track];
    const opensampl_playlist::Clip* covering = nullptr;
    const opensampl_playlist::Clip* prior = nullptr;
    int64_t next = arrangerLoopEnabled.load() ? arrangerLoopEndTick() : INT64_MAX;
    for (const auto& clip : playlist.clips()) {
        if (clip.track != event.track) continue;
        if (clip.position > event.tick) {
            next = std::min(next, clip.position);
        } else if (event.tick - clip.position < clip.length) {
            if (!covering || clip.position >= covering->position) covering = &clip;
        } else if (!prior || clip.position + clip.length > prior->position + prior->length) {
            prior = &clip;
        }
    }
    if (covering) {
        if (covering->kind != opensampl_playlist::Kind::Pattern) return 0;
        const int source = opensampl_playlist::sequenceIndex(covering->source);
        if (source < 0) return 0;
        const bool shared = std::any_of(playlist.clips().begin(), playlist.clips().end(), [&](const auto& other) {
            return other.id != covering->id && other.kind == opensampl_playlist::Kind::Pattern &&
                opensampl_playlist::sequenceIndex(other.source) == source;
        }) || std::any_of(classicSong.begin(), classicSong.end(), [source](const auto& entry) {
            return entry.sequence == source;
        });
        if (!shared) return covering->id;
        const int pattern = freeArrangerSequence();
        if (pattern < 0) return 0;
        auto detached = *covering;
        detached.source = std::to_string(pattern + 1);
        if (!playlist.update(detached.id, detached)) return 0;
        if (source == activePattern.load()) captureSoundKit(source);
        copySequenceContents(source, pattern, true);
        sequenceSpeedPercent[size_t(pattern)].store(sequenceSpeedPercent[size_t(source)].load());
        publishPlaylist();
        return detached.id;
    }

    if (prior && last.first == event.take && last.second == prior->id &&
        int64_t(event.tick) - prior->position - prior->length < projectBarTicks() &&
        growRoutedRecordingClip(prior->id, int64_t(event.tick) + 1)) return last.second;

    const int pattern = freeArrangerSequence(event.pattern);
    if (pattern < 0) return 0;
    const int64_t bar = projectBarTicks();
    const int64_t start = std::max<int64_t>(event.tick / bar * bar, prior ? prior->position + prior->length : 0);
    const int64_t end = std::min(next, (event.tick / bar + 1) * bar);
    if (event.tick >= end) return 0;
    opensampl_playlist::Clip clip;
    clip.kind = opensampl_playlist::Kind::Pattern;
    clip.track = event.track;
    clip.source = std::to_string(pattern + 1);
    clip.position = start;
    clip.length = end - start;
    const int64_t sourceBar = sequenceBarTicks(event.pattern);
    const int bars = int((clip.length + sourceBar - 1) / sourceBar);
    clip.sourceLength = clip.loopLength = bars * sourceBar;
    const auto id = playlist.add(std::move(clip));
    if (!id) return 0;
    if (event.pattern == activePattern.load()) captureSoundKit(event.pattern);
    copySequenceContents(event.pattern, pattern, false);
    sequenceBars[size_t(pattern)].store(bars);
    sequenceSpeedPercent[size_t(pattern)].store(sequenceSpeedPercent[size_t(event.pattern)].load());
    last = {event.take, id};
    publishPlaylist();
    return id;
}

void OpenSamplApp::serviceRoutedMidiInput() {
    if (routedInputRead.load(std::memory_order_relaxed) == routedInputWrite.load(std::memory_order_acquire)) return;
    std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
    const auto through = routedInputWrite.load(std::memory_order_acquire);
    EditHistoryScope history(*this);
    unsigned read = routedInputRead.load(std::memory_order_relaxed);
    bool notesChanged = false;
    while (read != through) {
        const auto event = routedInputQueue[read++ % routedInputQueue.size()];
        if (!event.velocity) {
            const auto found = routedInputNotes.find(event.token);
            if (found == routedInputNotes.end()) continue;
            const auto recording = found->second;
            routedInputNotes.erase(found);
            auto* clip = playlist.find(recording.clip);
            if (!clip || opensampl_playlist::sequenceIndex(clip->source) != recording.pattern) continue;
            const auto clipId = clip->id;
            const auto& created = routedInputClips[size_t(event.track)];
            const auto end = clip->position + recording.local + event.duration;
            if (created.first == event.take && created.second == clipId && end > clip->position + clip->length)
                growRoutedRecordingClip(clipId, end);
            clip = playlist.find(clipId);
            int64_t remaining = std::min<int64_t>(clip->length - recording.local,
                sequenceLengthTicks(recording.pattern) - recording.onset);
            if (clip->loop)
                remaining = std::min(remaining, clip->sourceOffset + clip->loopLength - recording.onset);
            if (arrangerLoopEnabled.load())
                remaining = std::min(remaining, arrangerLoopEndTick() - clip->position - recording.local);
            const int duration = int(std::clamp<int64_t>(event.duration, 1, std::max<int64_t>(1, remaining)));
            std::lock_guard<std::mutex> lock(editMutex);
            const auto note = std::find_if(midiEditor.notes.begin(), midiEditor.notes.end(), [&](const auto& n) {
                return n.id == recording.id && n.pattern == recording.pattern;
            });
            if (note == midiEditor.notes.end()) continue;
            note->durationMicro = duration;
            note->length = (duration + 15) / 16;
            notesChanged = true;
            continue;
        }

        const auto id = routedRecordingClip(event);
        const auto* clip = playlist.find(id);
        if (!clip) { notice.store(2); continue; }
        const int pattern = opensampl_playlist::sequenceIndex(clip->source);
        const auto raw = event.tick - clip->position;
        const auto timing = midi_grid::record_onset(raw, event.grid);
        int64_t lastTick = clip->length - 1;
        if (arrangerLoopEnabled.load()) lastTick = std::min(lastTick, arrangerLoopEndTick() - clip->position - 1);
        if (lastTick < 0) continue;
        const int local = int(std::min<int64_t>(timing.tick, lastTick));
        const auto source = opensampl_playlist::sourceTick(*clip, local);
        if (source < 0 || source >= sequenceLengthTicks(pattern)) continue;
        const int pitch = std::atomic_load(&sequenceInstruments[size_t(pattern)]) ?
            event.pitch : midi_grid::drum_key_for_pad(event.pad) + event.pitch - 60;
        std::lock_guard<std::mutex> lock(editMutex);
        const int noteId = midiEditor.add(event.pad, pitch, int(source / 16), 1, event.velocity, pattern);
        auto& note = midiEditor.notes.back();
        note.fine = int(source % 16);
        note.durationMicro = 1;
        note.monitorUntil = event.rendered + uint64_t(std::max<int64_t>(0, local - raw)) + 1;
        note.monitorStopGeneration = event.transport;
        routedInputNotes.emplace(event.token, RoutedInputNote{id, noteId, pattern, int(source), local});
        notesChanged = true;
    }
    routedInputRead.store(read, std::memory_order_release);
    if (notesChanged) {
        std::lock_guard<std::mutex> lock(editMutex);
        publishMidi();
    }
}
