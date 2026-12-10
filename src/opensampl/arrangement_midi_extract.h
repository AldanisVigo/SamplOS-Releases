// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
// Control-thread conversion of legacy one-bar MIDI grid patterns.
#include "opensampl/arrangement_tracks.h"
#include "opensampl/midi_grid.h"
#include <array>
#include <charconv>
#include <string>
#include <vector>

namespace opensampl_arrangement {
struct MidiExtractionResult {
    bool ok=false;
    std::string error;
    std::vector<Pattern> patterns;
};
// Only extract patterns actually referenced by the playlist. Do not invent notes,
// truncate out-of-bar notes, or silently lose microtiming precision.
inline MidiExtractionResult extractLegacyMidiPatterns(
    const opensampl_playlist::Playlist& playlist,
    const std::array<int,32>& trackTypes,
    const std::vector<midi_grid::Note>& notes,
    const std::array<int,128>* sequenceBars = nullptr,
    const std::array<int,128>* barTicks = nullptr) {
    MidiExtractionResult result;
    constexpr Tick microticksPerBar=Tick(midi_grid::ticks_per_bar)*16;
    static_assert(microticksPerBar == 4*ticksPerBeat, "Legacy and arrangement bar durations differ");
    const int sequenceCount = sequenceBars ? 128 : 8;
    std::array<bool,128> needed{};
    std::array<TrackType,128> types{};
    std::array<bool,128> specialized {};
    for(const auto& clip:playlist.clips()) {
        if(clip.kind!=opensampl_playlist::Kind::Pattern)continue;
        if(clip.track<0 || clip.track>=32 || (trackTypes[size_t(clip.track)]>1 && trackTypes[size_t(clip.track)]!=int(TrackType::Mixed)) || trackTypes[size_t(clip.track)]<0) {
            result.error="Pattern clip has invalid track type"; return result;
        }
        const auto& id=clip.source;
        int number = 0;
        if (id.rfind("pattern-",0)!=0) {
            result.error="Unknown legacy pattern identifier: " + id; return result;
        }
        const auto parsed = std::from_chars(id.data() + 8, id.data() + id.size(), number);
        if (parsed.ec != std::errc{} || parsed.ptr != id.data() + id.size() ||
            number < 1 || number > sequenceCount || id != "pattern-" + std::to_string(number)) {
            result.error="Unknown legacy pattern identifier: " + id; return result;
        }
        const size_t index = size_t(number - 1);
        const auto type=TrackType(trackTypes[size_t(clip.track)]);
        if(type != TrackType::Mixed) {
            if(specialized[index] && types[index]!=type) {
                result.error="Pattern shared across incompatible track types"; return result;
            }
            types[index]=type;
            specialized[index]=true;
        }
        needed[index]=true;
    }
    for(size_t index=0;index<size_t(sequenceCount);++index) {
        if(!needed[index])continue;
        Pattern pattern;
        pattern.id="pattern-"+std::to_string(index+1);
        pattern.type=types[index];
        pattern.length=(barTicks ? (*barTicks)[index] : microticksPerBar)*(sequenceBars ? std::clamp((*sequenceBars)[index], 1, 256) : 1);
        for(const auto& legacy:notes) {
            if(legacy.pattern!=int(index))continue;
            const Tick start=Tick(legacy.start)*16+legacy.fine;
            const Tick duration=legacy.durationMicro>0?legacy.durationMicro:Tick(legacy.length)*16;
            // A shorter meter can hide notes without deleting their saved positions.
            if (barTicks && start >= pattern.length) continue;
            Note note;
            note.start=start;note.duration=barTicks ? std::min(duration, pattern.length - start) : duration;
            note.pitch=legacy.pitch;note.velocity=legacy.velocity;note.sourcePad=legacy.lane;note.pan=legacy.pan;note.chop=legacy.chop;
            if(!valid(note,pattern.length)) {
                result.error="Invalid or out-of-bar legacy MIDI note in " + pattern.id;return result;
            }
            pattern.notes.push_back(note);
        }
        if(!valid(pattern)) {result.error="Invalid legacy pattern";return result;}
        result.patterns.push_back(std::move(pattern));
    }
    result.ok=true;
    return result;
}
} // namespace opensampl_arrangement
