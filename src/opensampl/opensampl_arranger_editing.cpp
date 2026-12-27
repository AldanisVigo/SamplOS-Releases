// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/arranger_interaction.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>

std::vector<uint64_t> OpenSamplApp::audioClipsInCursorBar() const {
    const int track = playlistTrack.load();
    const int64_t start = int64_t(playlistCursorBar.load()) * projectBarTicks();
    const int64_t end = start + projectBarTicks();
    std::vector<std::pair<int64_t, uint64_t>> ordered;
    for (const auto& clip : playlist.clips())
        if (clip.kind == opensampl_playlist::Kind::Audio && clip.track == track &&
            clip.position < end && clip.position + clip.length > start)
            ordered.emplace_back(clip.position, clip.id);
    std::sort(ordered.begin(), ordered.end());
    std::vector<uint64_t> ids;
    ids.reserve(ordered.size());
    for (const auto& entry : ordered) ids.push_back(entry.second);
    return ids;
}

void OpenSamplApp::selectArrangerClip(uint64_t id) {
    playlistSelected.store(id);
    const auto* clip = playlist.find(id);
    if (!clip || clip->kind != opensampl_playlist::Kind::Pattern || editTakeActive()) return;
    std::string_view source(clip->source);
    constexpr std::string_view prefix = "pattern-";
    if (source.substr(0, prefix.size()) == prefix) source.remove_prefix(prefix.size());
    if (source.empty() || source.size() > 3) return;
    int number = 0;
    for (const char digit : source) {
        if (digit < '0' || digit > '9') return;
        number = number * 10 + digit - '0';
    }
    if (number >= 1 && number <= int(sequenceBars.size()) && number - 1 != activePattern.load())
        chooseSequence(number - 1, !playing.load());
}
int OpenSamplApp::emptyArrangerPlacementTrack(int after) const {
    for (int offset = 1; offset < arrangerTrackCount; ++offset) {
        const int track = (after + offset) % arrangerTrackCount;
        if (!allowsPattern(arrangerTrackType(track))) continue;
        const auto& clips = playlist.clips();
        if (std::any_of(clips.begin(), clips.end(), [track](const auto& clip) { return clip.track == track; }))
            continue;
        if (std::any_of(insertAutomationClips.begin(), insertAutomationClips.end(),
                        [track](const auto& clip) { return clip.channel == track; }))
            continue;
        return track;
    }
    return -1;
}

void OpenSamplApp::finishArrangerPlacement(opensampl_playlist::Clip clip, bool replace) {
    const int track = clip.track;
    const auto id = replace ? playlist.replaceRegion(clip) : playlist.add(std::move(clip));
    if (!id) {
        notice.store(2);
        return;
    }
    playlistTrack.store(track);
    playlistSelected.store(id);
    playlistMoving.store(false);
    playlistLoopEditing.store(false);
    selectedInsertAutomationClip = 0;
    publishPlaylist();
}
void OpenSamplApp::closeArrangerMultiCopy() {
    arrangerAutomationCopy.reset();
    arrangerMultiCopyOpen = false;
    arrangerMultiCopyFocus = 0;
    arrangerMultiCopyClips.clear();
    arrangerMultiCopyStatus.clear();
}

std::vector<uint64_t> OpenSamplApp::arrangerMultiCopyCandidates() const {
    const int track = playlistTrack.load();
    const int64_t start = int64_t(playlistCursorBar.load()) * projectBarTicks();
    const int64_t end = start + projectBarTicks();
    std::vector<uint64_t> ids;
    for (const auto& clip : playlist.clips()) {
        if (clip.track == track && clip.position < end &&
            (clip.position >= start || start - clip.position < clip.length))
            ids.push_back(clip.id);
    }
    return ids;
}

bool OpenSamplApp::arrangerMultiCopySurface(const SurfaceEvent& event) {
    if (page.load() != 7) return false;
    const bool shortcut = event.input.pressed && shiftHeld.load() &&
        is_button(event.input, SurfaceButton::PadBank);
    if (!arrangerMultiCopyOpen) {
        if (!shortcut || automationEditorOpen || flexerOpen.load() || classicSongOpen.load() ||
            pendingArrangerPlacement || editTakeActive() || projectOperationVisible.load() ||
            noteRepeatActive() || playlistTrackTypeEditing.load() || instrumentPage.load()) return false;
        arrangerMultiCopyOpen = true;
        arrangerAudioSelection = false;
        arrangerCutTool = false;
        playlistMoving.store(false);
        playlistLoopEditing.store(false);
        arrangerLoopEditing.store(false);
        selectedInsertAutomationClip = 0;
        arrangerMultiCopyFocus = playlistSelected.exchange(0);
        flexerLaneSelected = knobFxLaneSelected = false;
        playlistTrack.store(std::clamp(playlistTrack.load(), 0, arrangerTrackCount - 1));
        return true;
    }
    if (is_button(event.input, SurfaceButton::Shift)) {
        shiftHeld.store(event.input.pressed);
        return true;
    }
    if (is_button(event.input, SurfaceButton::Stop)) {
        if (event.input.pressed) closeArrangerMultiCopy();
        return false;
    }
    if (is_control(event.input, SurfaceControl::MainVolume)) return false;
    if (is_control(event.input, SurfaceControl::K1) || is_control(event.input, SurfaceControl::K3))
        return surfaceArrangerControls(event);
    const auto kind = event.midi.status & 0xf0;
    if (event.pad >= 0 && (kind == 0x80 || (kind == 0x90 && !event.midi.value))) return false;
    if (is_control(event.input, SurfaceControl::Wheel)) {
        if (event.syncing || !event.input.delta) return true;
        if (shiftHeld.load()) {
            const int step = event.input.delta < 0 ? -1 : 1;
            auto rows = arrangerTimelineRows();
            rows.resize(rows.size() - 2);
            const int index = arrangerTimelineRowIndex(rows, playlistTrack.load());
            playlistTrack.store(rows[size_t(std::clamp(index + step, 0, int(rows.size()) - 1))]);
        } else {
            playlistCursorBar.store(opensampl_arranger::cursorBarAfterTurn(playlistCursorBar.load(), event.input.delta));
        }
        arrangerMultiCopyFocus = 0;
        arrangerMultiCopyStatus.clear();
        return true;
    }
    if (!event.input.pressed) return true;
    if (shortcut || is_button(event.input, SurfaceButton::TopLeft)) {
        closeArrangerMultiCopy();
    } else if (is_button(event.input, SurfaceButton::WheelPush) ||
               is_button(event.input, SurfaceButton::TopMiddle)) {
        const auto hits = arrangerMultiCopyCandidates();
        if (hits.empty()) { arrangerMultiCopyStatus = "NO CLIP HERE"; return true; }
        const auto focus = std::find(hits.begin(), hits.end(), arrangerMultiCopyFocus);
        if (is_button(event.input, SurfaceButton::TopMiddle)) {
            arrangerMultiCopyFocus = focus != hits.end() && std::next(focus) != hits.end() ? *std::next(focus) : hits.front();
        } else {
            if (focus == hits.end()) arrangerMultiCopyFocus = hits.front();
            const auto selected = std::find(arrangerMultiCopyClips.begin(), arrangerMultiCopyClips.end(), arrangerMultiCopyFocus);
            if (selected == arrangerMultiCopyClips.end()) arrangerMultiCopyClips.push_back(arrangerMultiCopyFocus);
            else arrangerMultiCopyClips.erase(selected);
        }
        arrangerMultiCopyStatus.clear();
    } else if (!shiftHeld.load() && !event.syncing &&
               (is_button(event.input, SurfaceButton::Minus) || is_button(event.input, SurfaceButton::Plus))) {
        return surfacePageButtons(event);
    } else if (is_button(event.input, SurfaceButton::Erase) && !shiftHeld.load() && !event.syncing) {
        int erased = 0;
        for (const auto id : arrangerMultiCopyClips)
            if (playlist.erase(id)) ++erased;
        if (erased) {
            publishPlaylist();
            arrangerMultiCopyStatus = "ERASED " + juce::String(erased) + (erased == 1 ? " CLIP" : " CLIPS");
        } else {
            arrangerMultiCopyStatus = "PUSH TO SELECT CLIPS";
        }
    } else if (is_button(event.input, SurfaceButton::Mute) && !shiftHeld.load() && !event.syncing) {
        const bool mute = std::any_of(arrangerMultiCopyClips.begin(), arrangerMultiCopyClips.end(), [&](uint64_t id) {
            const auto* clip = playlist.find(id);
            return clip && !clip->muted;
        });
        bool changed = false;
        for (const auto id : arrangerMultiCopyClips) {
            const auto* clip = playlist.find(id);
            if (!clip || clip->muted == mute) continue;
            auto updated = *clip;
            updated.muted = mute;
            changed |= playlist.update(id, updated);
        }
        if (changed) publishPlaylist();
        arrangerMultiCopyStatus = arrangerMultiCopyClips.empty() ? "PUSH TO SELECT CLIPS" : juce::String{};
    } else if (is_button(event.input, SurfaceButton::TopRight)) {
        if (arrangerMultiCopyClips.empty()) { arrangerMultiCopyStatus = "PUSH TO SELECT CLIPS"; return true; }
        const auto destination = int64_t(playlistCursorBar.load()) * projectBarTicks();
        requestArrangerCopy(arrangerMultiCopyClips, destination, true);
    }
    return true;
}
void OpenSamplApp::prepareArrangerMidiTake() {
    if (!usesArrangerPlayback(page.load())) return;
    discardEmptyArrangerMidiTake();
    levelsRecordClipId.store(0);
    pendingMidiTakeSeek.store(-1);
    const int track = playlistTrack.load();
    if (mixerAutomationTake || track < 0 || track >= arrangerTrackCount ||
        !allowsPattern(arrangerTrackType(track))) return;

    const int64_t cursor = int64_t(playlistCursorBar.load()) * projectBarTicks() + playlistFineOffset.load();
    const bool running = playing.load();
    const int64_t requestedTick = running ? midiAbsoluteTick.load() : cursor;
    const int64_t at = arrangerRecordStartTick(page.load() == 7 ? cursor : requestedTick);
    int64_t nextStart = arrangerLoopEnabled.load() ? arrangerLoopEndTick() : INT64_MAX;
    const opensampl_playlist::Clip* occupied = nullptr;
    const opensampl_playlist::Clip* preceding = nullptr;
    const opensampl_playlist::Clip* following = nullptr;
    for (const auto& clip : playlist.clips()) {
        if (clip.track != track) continue;
        if (clip.position <= at && at < clip.position + clip.length &&
            (!occupied || clip.id == playlistSelected.load() ||
             (occupied->id != playlistSelected.load() && clip.position >= occupied->position)))
            occupied = &clip;
        if (clip.position > at) nextStart = std::min(nextStart, clip.position);
        if (clip.kind != opensampl_playlist::Kind::Pattern ||
            opensampl_playlist::sequenceIndex(clip.source) < 0) continue;
        if (clip.position <= at && (!preceding || clip.position >= preceding->position)) preceding = &clip;
        if (clip.position > at && (!following || clip.position < following->position)) following = &clip;
    }

    uint64_t id = 0;
    int64_t clipStart = at;
    if (occupied) {
        if (occupied->kind != opensampl_playlist::Kind::Pattern) { notice.store(2); return; }
        const int sequence = opensampl_playlist::sequenceIndex(occupied->source);
        if (sequence < 0) { notice.store(2); return; }
        id = occupied->id;
        clipStart = occupied->position;
        chooseSequence(sequence, !running);
    } else {
        const int active = std::clamp(activePattern.load(), 0, 127);
        const auto* templateClip = preceding ? preceding : following;
        const int source = templateClip && manualArrangerRecordSequence != active ?
            opensampl_playlist::sequenceIndex(templateClip->source) : active;
        const int pattern = freeArrangerSequence();
        if (pattern < 0 || pattern == source || nextStart <= at) {
            notice.store(2);
            return;
        }

        opensampl_playlist::Clip clip;
        clip.kind = opensampl_playlist::Kind::Pattern;
        clip.source = std::to_string(pattern + 1);
        clip.track = track;
        clip.position = at;
        clip.sourceLength = sequenceBarTicks(source);
        clip.length = std::min(clip.sourceLength, nextStart - at);
        clip.loopLength = clip.sourceLength;
        id = playlist.add(std::move(clip));
        if (!id) { notice.store(2); return; }
        provisionalTakeClip = id;
        provisionalTakePreviousSequence = active;

        const auto src = size_t(source), dest = size_t(pattern);
        if (source == active) captureSoundKit(source);
        sequenceKits[dest] = sequenceKits[src] ? std::make_unique<SoundKit>(*sequenceKits[src]) :
            std::make_unique<SoundKit>();
        sequenceInsertKits[dest] = sequenceInsertKits[src] ? std::make_unique<InsertKit>(*sequenceInsertKits[src]) :
            std::make_unique<InsertKit>();
        std::atomic_store(&sequenceInstruments[dest], std::atomic_load(&sequenceInstruments[src]));
        sequenceBars[dest].store(1);
        sequenceSpeedPercent[dest].store(sequenceSpeedPercent[src].load());
        sequenceTempo[dest].store(sequenceTempo[src].load());
        sequenceMeter[dest].store(sequenceMeter[src].load());
        historySteps[dest].reset();
        for (auto& lane : patterns[dest])
            for (auto& step : lane) step.store(0);
        {
            std::lock_guard<std::mutex> lock(editMutex);
            auto& notes = midiEditor.notes;
            notes.erase(std::remove_if(notes.begin(), notes.end(),
                [pattern](const auto& note) { return note.pattern == pattern; }), notes.end());
            publishMidi();
        }
        // Live pads use restoreSoundKit, but the Arranger callback reads the
        // immutable per-sequence kit. Publish it before exposing the new clip.
        publishSequenceSoundKit(pattern);
        chooseSequence(pattern, !running);
        publishPlaylist();
    }

    manualArrangerRecordSequence = -1;
    playlistSelected.store(id);
    levelsRecordClipStart.store(clipStart);
    levelsRecordClipId.store(id, std::memory_order_release);
    if (!running) {
        midiAbsoluteTick.store(at);
        midiTick.store(int(at % projectBarTicks()));
    } else if (at != requestedTick) {
        pendingMidiTakeSeek.store(at, std::memory_order_release);
        arrangerSeekTick.store(at, std::memory_order_release);
    }
    playlistMode.store(true);
}

void OpenSamplApp::discardEmptyArrangerMidiTake() {
    if (!provisionalTakeClip || editTakeActive() ||
        repeatRead.load(std::memory_order_acquire) != repeatWrite.load(std::memory_order_acquire) ||
        levelRecordRead.load(std::memory_order_acquire) != levelRecordWrite.load(std::memory_order_acquire)) return;
    const auto id = std::exchange(provisionalTakeClip, 0);
    const int previous = std::exchange(provisionalTakePreviousSequence, -1);
    const auto* clip = playlist.find(id);
    if (!clip || clip->kind != opensampl_playlist::Kind::Pattern) return;
    const int sequence = opensampl_playlist::sequenceIndex(clip->source);
    if (sequence < 0) return;
    const auto number = std::to_string(sequence + 1);
    if (std::any_of(playlist.clips().begin(), playlist.clips().end(), [&](const auto& other) {
        return other.id != id && clipUsesSequence(other, number);
    }) || std::any_of(classicSong.begin(), classicSong.end(),
        [sequence](const auto& entry) { return entry.sequence == sequence; })) return;
    {
        std::lock_guard<std::mutex> lock(editMutex);
        if (std::any_of(midiEditor.notes.begin(), midiEditor.notes.end(),
            [sequence](const auto& note) { return note.pattern == sequence; })) return;
    }
    for (const auto& lane : patterns[size_t(sequence)])
        for (const auto& step : lane) if (step.load()) return;
    if (activePattern.load() == sequence && previous >= 0 && sequenceCreated[size_t(previous)].load())
        chooseSequence(previous, !playing.load());
    deleteSequence(sequence);
    if (levelsRecordClipId.load() == id) levelsRecordClipId.store(0);
}

int64_t OpenSamplApp::arrangerLoopEndTick() const noexcept {
    return int64_t(std::clamp(arrangerLoopBars.load(std::memory_order_relaxed), 1, 256)) * projectBarTicks();
}

int64_t OpenSamplApp::arrangerLoopStartTick() const noexcept {
    const int barTicks = projectBarTicks();
    return std::clamp(int64_t(arrangerLoopStartBar.load(std::memory_order_relaxed)) * barTicks,
                      int64_t(0), arrangerLoopEndTick() - barTicks);
}

int64_t OpenSamplApp::arrangerRecordStartTick(int64_t tick) const noexcept {
    if (!arrangerLoopEnabled.load(std::memory_order_relaxed)) return tick;
    const auto start = arrangerLoopStartTick();
    return tick >= start && tick < arrangerLoopEndTick() ? tick : start;
}

void OpenSamplApp::extendArrangerMidiClip(uint64_t id, int pattern, int64_t sourceEnd, int64_t timelineEnd) {
    const auto* clip = playlist.find(id);
    if (!clip || !clipUsesSequence(*clip, std::to_string(pattern + 1))) return;
    auto extended = *clip;
    const int64_t lengthLimit = arrangerLoopEnabled.load()
        ? std::max<int64_t>(0, arrangerLoopEndTick() - clip->position) : INT64_MAX;
    if (lengthLimit == 0) return;
    if (!clip->loop && lengthLimit != INT64_MAX)
        sourceEnd = std::min(sourceEnd, clip->sourceOffset + lengthLimit);
    const int bar = sequenceBarTicks(pattern);
    const auto roundBar = [bar](int64_t end) {
        return std::clamp<int64_t>((end + bar - 1) / bar, 1, 256) * bar;
    };
    if (clip->loop) {
        if (timelineEnd > clip->position + clip->length)
            extended.length = std::max(extended.length, roundBar(timelineEnd - clip->position));
    } else {
        const auto end = roundBar(sourceEnd);
        auto& bars = sequenceBars[size_t(pattern)];
        bars.store(std::max(bars.load(), int(end / bar)));
        if (sourceEnd > clip->sourceOffset + clip->length)
            extended.length = std::max(extended.length, end - clip->sourceOffset);
        extended.sourceLength = std::max(extended.sourceLength, end);
        extended.loopLength = std::max(extended.loopLength, end);
    }
    extended.length = std::clamp(extended.length, clip->length, std::max(clip->length, lengthLimit));
    if ((extended.length != clip->length || extended.sourceLength != clip->sourceLength ||
         extended.loopLength != clip->loopLength) && playlist.update(id, extended))
        publishPlaylist();
}

bool OpenSamplApp::usesArrangerPlayback(int currentPage) const {
    if (playing.load(std::memory_order_relaxed)) {
        const auto take = std::atomic_load(&looperTake);
        if (take && take->arrangementTick >= 0 &&
            take->state.load(std::memory_order_relaxed) != LooperState::Paused) return true;
    }
    if (classicSongOpen.load(std::memory_order_relaxed)) return false;
    // The grid has its own sequence audition. 16 Levels inherits the source
    // it was opened with, including standalone sequence performances.
    if (currentPage == 2) return false;
    if (currentPage == 9) return levelsFromArranger.load(std::memory_order_relaxed);
    if (currentPage == 7 ||
        (currentPage == 3 && arrangerMixerOpen.load(std::memory_order_relaxed))) return true;
    if (currentPage == 5 &&
        (browserReturnPage == 7 || browserForAudioTrack.load(std::memory_order_relaxed) ||
         (browserReturnPage == 9 && levelsFromArranger.load(std::memory_order_relaxed))))
        return true;

    // Keep an existing timeline playing across utility screens, including
    // sample browsing. With no timeline, pad-only projects still audition
    // their current sequence from Main.
    return !publishedPlaylist()->empty() || !flexerTakes.empty() ||
        !std::atomic_load(&knobFxPlayback)->empty();
}
