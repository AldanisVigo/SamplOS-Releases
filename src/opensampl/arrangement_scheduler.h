// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
// Deterministic, allocation-free-on-dispatch event traversal for typed arrangement snapshots.
// Caller owns immutable Arrangement snapshot and invokes this from a single transport thread.
#include "opensampl/arrangement_tracks.h"
#include "opensampl/midi_grid.h"
#include <algorithm>
#include <cstdint>

namespace opensampl_arrangement {
enum class EventKind { NoteOn, NoteOff, AudioStart, AudioStop, Automation };
struct Event {
    EventKind kind=EventKind::NoteOn;
    Tick tick=0;
    int trackId=0, pitch=0, velocity=0, channel=0; int sourcePad=-1;
    uint64_t clipId=0;
    const char* source=nullptr; // valid while arrangement snapshot is alive
    const char* parameter=nullptr;
    float value=0;
    int pan=0;
    opensampl::ChopSlice chop {};
};
inline bool anySoloed(const Arrangement& a) {
    return std::any_of(a.tracks.begin(), a.tracks.end(), [](const Track& track) { return track.solo; });
}
inline bool audible(const Track& t, bool anySolo) {
    return !t.mute && (!anySolo || t.solo);
}
inline bool audible(const Arrangement& a, const Track& t) {
    return audible(t, !t.mute && anySoloed(a));
}
// Half-open [begin,end), so adjacent blocks never duplicate events.
// Event ordering is chronological only within each clip; host may sort at a higher layer.
// For audio, AudioStart and AudioStop mark clip boundaries; decoding/mixing is host-owned.
template<bool NotesOnly = false, class Emit>
void schedule(const Arrangement& a, Tick begin, Tick end, Emit&& emit, bool includeMuted=false) {
    if(end<=begin || begin<0)return;
    const bool anySolo = (!includeMuted || !NotesOnly) && anySoloed(a);
    for(const auto& clip:a.clips.clips()) {
        if (clip.muted) continue;
        if constexpr (NotesOnly) {
            if (clip.kind == opensampl_playlist::Kind::Audio) continue;
        }
        const Tick clipEnd=clip.position+clip.length;
        if(clipEnd<begin || clip.position>=end)continue;
        const auto* track=a.track(clip.track);
        if(!track || (!includeMuted && !audible(*track,anySolo)))continue;
        auto send=[&](Event e) { if(e.tick>=begin && e.tick<end)emit(e); };
        if(clip.kind==opensampl_playlist::Kind::Audio) {
            Event e; e.trackId=track->id;e.clipId=clip.id;e.source=clip.source.c_str();
            e.tick=clip.position;e.kind=EventKind::AudioStart;send(e);
            e.tick=clipEnd;e.kind=EventKind::AudioStop;send(e);
            continue;
        }
        const Pattern* pattern=a.pattern(clip.source);
        if(!pattern || (track->type!=TrackType::Mixed && pattern->type!=track->type))continue;
        const Tick repeat=clip.loop?clip.loopLength:clip.length;
        if(repeat<=0)continue;
        // Skip repeats that cannot overlap the queried interval.
        const Tick firstRepeat=std::max<Tick>(0,(begin-clip.position-pattern->length)/repeat-1);
        for(Tick r=firstRepeat;r<=((end-1-clip.position)/repeat) && r*repeat<clip.length;++r) {
            const Tick repeatStart=r*repeat;
            for(const auto& note:pattern->notes) {
                // Pattern notes are relative to sourceOffset; loop repeats reset at loopLength.
                Tick start = note.start;
                if (a.swingPercent != midi_grid::straight_swing) {
                    const int phase = int(start % midi_grid::swing_pair_microticks);
                    start += midi_grid::swing_phase(phase, a.swingPercent) - phase;
                }
                const Tick local=start-clip.sourceOffset;
                if(local<0 || local>=repeat || local>=clip.sourceLength-clip.sourceOffset)continue;
                const Tick offset = clip.loop ? (local + repeat - clip.loopPhase) % repeat : local;
                const Tick on=clip.position+repeatStart+offset;
                if(on>=clipEnd)continue;
                Event e;e.trackId=track->id;e.clipId=clip.id;e.pitch=note.pitch;e.sourcePad=note.sourcePad;
                e.velocity=note.velocity;e.pan=note.pan;e.chop=note.chop;e.channel=note.channel;e.source=clip.source.c_str();
                e.kind=EventKind::NoteOn;e.tick=on;send(e);
                e.kind=EventKind::NoteOff;e.tick=std::min(on+note.duration,clipEnd);send(e);
            }
        }
    }
    // Automation values are sampled at the start of each block; interpolate within a lane.
    // A host can request smaller blocks for higher automation resolution.
    if constexpr (!NotesOnly) {
        for(const auto& lane:a.automation) {
            const Track* t=a.track(lane.trackId);
            if(!t || !audible(*t,anySolo) || lane.points.empty())continue;
            Event e;e.kind=EventKind::Automation;e.tick=begin;e.trackId=t->id;
            e.parameter=lane.parameter.c_str();e.value=automationValue(lane,begin);emit(e);
        }
    }
}
} // namespace opensampl_arrangement
