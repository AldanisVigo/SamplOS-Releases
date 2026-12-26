// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/display_type.h"
#include "opensampl/opensampl_app.h"
#include "opensampl/note_intervals.h"
#include "opensampl/popup_style.h"
#include <charconv>
#include <fstream>
#include <tuple>

namespace {
using Clip = opensampl_playlist::Clip;
using Note = midi_grid::Note;
using Tick = int64_t;
using opensampl_note_intervals::maxProjectNotes;
constexpr size_t maxPatternNotes = 65536;

int sequenceFor(const Clip& clip) {
    int number = 0;
    const auto* end = clip.source.data() + clip.source.size();
    const auto result = std::from_chars(clip.source.data(), end, number);
    return result.ec == std::errc{} && result.ptr == end && number >= 1 && number <= 128 ? number - 1 : -1;
}

using opensampl_note_intervals::onset;
using opensampl_note_intervals::duration;

using opensampl_note_intervals::setNoteRange;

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

void OpenSamplApp::explodeArrangerTrack() {
    if (playing.load() || editTakeActive()) { cutStatus = "STOP TO EXPLODE"; return; }
    const int track = playlistTrack.load();
    if (track < 0 || track >= arrangerTrackCount || arrangerTrackType(track) == 1) {
        cutStatus = "SELECT A DRUM TRACK";
        return;
    }

    struct PadPart {
        int pad;
        int target = -1;
        std::vector<Note> notes;
    };
    struct SourceParts {
        bool scanned = false;
        std::vector<PadPart> pads;
    };
    std::array<SourceParts, 128> sources;
    std::array<bool, 128> usedPads {};
    size_t partCount = 0, addedNotes = 0;
    std::unique_lock<std::mutex> lock(editMutex);
    for (const auto& clip : playlist.clips()) {
        if (clip.track != track || clip.kind != opensampl_playlist::Kind::Pattern) continue;
        const int source = opensampl_playlist::sequenceIndex(clip.source);
        if (source < 0 || std::atomic_load(&sequenceInstruments[size_t(source)])) continue;
        auto& parts = sources[size_t(source)];
        if (parts.scanned) continue;
        parts.scanned = true;

        const auto notes = notesForSequenceEdit(source);
        if (notes.size() > maxPatternNotes || midiEditor.notes.size() + addedNotes + notes.size() > maxProjectNotes) {
            cutStatus = "PROJECT NOTE LIMIT";
            return;
        }
        addedNotes += notes.size();
        std::array<std::vector<Note>, 128> padNotes;
        for (const auto& note : notes)
            if (note.lane >= 0 && note.lane < int(padNotes.size())) padNotes[size_t(note.lane)].push_back(note);
        for (size_t pad = 0; pad < padNotes.size(); ++pad) {
            if (padNotes[pad].empty()) continue;
            usedPads[pad] = true;
            parts.pads.push_back({int(pad), -1, std::move(padNotes[pad])});
            ++partCount;
        }
    }
    const auto soundCount = size_t(std::count(usedPads.begin(), usedPads.end(), true));
    if (soundCount == 0) { cutStatus = "NO DRUM NOTES ON TRACK"; return; }
    if (soundCount == 1) { cutStatus = "TRACK HAS ONE SOUND"; return; }
    if (soundCount > arrangerTrackCount) { cutStatus = "NOT ENOUGH ARRANGER TRACKS"; return; }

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
    for (int offset = 1; offset < arrangerTrackCount && destinations.size() < soundCount; ++offset) {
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
    if (destinations.size() != soundCount) { cutStatus = "NOT ENOUGH FREE TRACKS"; return; }
    std::array<int, 128> padTracks {};
    size_t row = 0;
    for (size_t pad = 0; pad < usedPads.size(); ++pad)
        if (usedPads[pad]) padTracks[pad] = destinations[row++];

    if (size_t(std::count(usedSequences.begin(), usedSequences.end(), false)) < partCount) {
        cutStatus = "NOT ENOUGH FREE SEQUENCES";
        return;
    }
    auto freeSequence = usedSequences.begin();
    for (auto& source : sources) {
        for (auto& part : source.pads) {
            freeSequence = std::find(freeSequence, usedSequences.end(), false);
            part.target = int(freeSequence - usedSequences.begin());
            ++freeSequence;
        }
    }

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
    const auto selected = playlistSelected.load();
    bool selectionSplit = false;
    for (const auto& original : playlist.clips()) {
        if (original.track != track || original.kind != opensampl_playlist::Kind::Pattern) continue;
        const int source = opensampl_playlist::sequenceIndex(original.source);
        if (source < 0) continue;
        bool first = true;
        for (const auto& part : sources[size_t(source)].pads) {
            Clip child = original;
            child.track = padTracks[size_t(part.pad)];
            child.source = std::to_string(part.target + 1);
            if (first ? !next.update(original.id, child) : !next.add(child)) {
                cutStatus = "COULD NOT EXPLODE TRACK";
                return;
            }
            if (first && original.id == selected) selectionSplit = true;
            first = false;
        }
    }

    captureSoundKit(activePattern.load());
    midiEditor.checkpoint();
    for (size_t source = 0; source < sources.size(); ++source) {
        for (const auto& part : sources[source].pads) {
            const auto target = size_t(part.target);
            if (sequenceKits[source]) sequenceKits[target] = std::make_unique<SoundKit>(*sequenceKits[source]);
            else sequenceKits[target].reset();
            if (sequenceInsertKits[source]) sequenceInsertKits[target] = std::make_unique<InsertKit>(*sequenceInsertKits[source]);
            else sequenceInsertKits[target].reset();
            std::atomic_store(&sequenceInstruments[target], std::atomic_load(&sequenceInstruments[source]));
            sequenceBars[target].store(sequenceBars[source].load());
            sequenceTempo[target].store(sequenceTempo[source].load());
            sequenceMeter[target].store(sequenceMeter[source].load());
            sequenceSpeedPercent[target].store(sequenceSpeedPercent[source].load());
            for (auto& pad : patterns[target]) for (auto& step : pad) step.store(0);
            historySteps[target].reset();
            for (auto note : part.notes) {
                note.pattern = part.target;
                note.id = midiEditor.nextId++;
                note.selected = false;
                note.monitorUntil = 0;
                midiEditor.notes.push_back(note);
            }
            sequenceCreated[target].store(true);
            publishSequenceSoundKit(part.target);
        }
    }
    for (const int childTrack : destinations) {
        const auto destination = size_t(childTrack);
        arrangerFolderGroups[destination].store(group);
        if (childTrack != track) {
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
    }
    arrangerFolderCollapsed[size_t(group - 1)].store(false);
    playlist = std::move(next);
    publishMidi();
    publishPlaylist();
    lock.unlock();
    if (selectionSplit) {
        playlistTrack.store(playlist.find(selected)->track);
        selectArrangerClip(selected);
    }
    cutStatus = "EXPLODED " + juce::String(int(soundCount)) + " SOUNDS";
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
