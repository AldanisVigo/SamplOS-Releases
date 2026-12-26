// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/samplos_performance_api.h"
#include "opensampl/arrangement_publication.h"
#include "opensampl/arrangement_legacy_pad_mapping.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>

void OpenSamplApp::publishTypedArrangement() {
    // Control-thread only: a failed conversion never replaces the last valid snapshot.
    // The legacy audio path remains the playback owner until explicit activation.
    std::array<int, arrangerTrackCount> types{};
    for (size_t i = 0; i < types.size(); ++i)
        types[i] = arrangerTrackType(int(i)) == flexibleTrack ?
            int(opensampl_arrangement::TrackType::Mixed) : arrangerTrackType(int(i));
    const auto linkedNotes = notesWithPadLinks(midiEditor.notes);
    const auto result = opensampl_arrangement::publishLegacySong(
        arrangementBridge, playlist, types, linkedNotes.empty() ? midiEditor.notes : linkedNotes);
    typedArrangementSyncOk.store(result.ok, std::memory_order_release);
    if (result.ok) {
        typedArrangementSyncRevision.fetch_add(1, std::memory_order_release);
        publishTypedDrumKit();
    }
}

void OpenSamplApp::publishTypedDrumKit() {
    // Control thread only. Snapshot all pad pointers before copying PCM;
    // never read or mutate audio-owned DrumRenderer state here.
    std::array<int,arrangerTrackCount> types{};
    for (size_t i=0;i<types.size();++i)
        types[i]=playlistTrackTypes[i].load(std::memory_order_relaxed);
    // A global (track,pitch)->pad mapping is not valid across independent
    // sequences: two patterns can legitimately play the same pitch using
    // different pad lanes. Never let that optional fallback mapping prevent
    // publication of the authoritative (pattern,track,pitch) source kits.
    const auto mapping=opensampl_arrangement::legacyPadMapping(types,midiEditor.notes);
    std::array<opensampl_arrangement::PadSampleView,128> views{};
    std::array<std::shared_ptr<const Sample>,128> keepAlive{};
    for(size_t i=0;i<views.size();++i) {
        keepAlive[i]=std::atomic_load(&slots[i].sample);
        if(keepAlive[i]) {
            views[i].sampleRate=int(keepAlive[i]->rate);
            views[i].stereo=&keepAlive[i]->stereo;
            views[i].start=slots[i].start.load();views[i].end=slots[i].end.load();
            views[i].gain=slots[i].gain.load();views[i].pan=slots[i].pan.load();
            views[i].semitones=float(slots[i].pitch.load())+slots[i].fineTune.load()/100.f;
            views[i].speed=slots[i].stretch.load();
            views[i].attack=slots[i].attack.load();views[i].decay=slots[i].decay.load();
            views[i].sustain=slots[i].sustain.load();views[i].release=slots[i].release.load();
            views[i].eqLow=slots[i].eqLow.load();views[i].eqMid=slots[i].eqMid.load();
            views[i].eqHigh=slots[i].eqHigh.load();
            views[i].mono=slots[i].mono.load();
            views[i].muteGroup=slots[i].muteGroup.load();
            views[i].eq6=std::atomic_load(&sampleEq6Profiles[i]);
            views[i].modRate=slots[i].modRate.load(); views[i].modDepth=slots[i].modDepth.load();
            views[i].modShape=slots[i].modShape.load(); views[i].modTarget=slots[i].modTarget.load();
            views[i].modDivision=slots[i].modDivision.load(); views[i].modFree=slots[i].modFree.load();
            views[i].fadeIn=slots[i].fadeIn.load(); views[i].fadeOut=slots[i].fadeOut.load();
            for (size_t j = 0; j < views[i].muteTargets.size(); ++j)
                views[i].muteTargets[j]=slots[i].muteTargets[j].load();
            views[i].articulation=slots[i].articulation.load();
            views[i].articulationRate=slots[i].articulationRate.load();
            views[i].articulationHits=slots[i].articulationHits.load();
            views[i].reverse=slots[i].reverse.load();views[i].loop=slots[i].loop.load();
        }
    }
    if (mapping.ok) {
        auto kit=opensampl_arrangement::buildPadKit(views,mapping.trackPitch,mapping.pads);
        if(kit) arrangementBridge.publishDrumKit(std::move(kit));
    }
    // Typed clips identify their source as pattern-1 ... pattern-8. Publish
    // immutable per-pattern PCM snapshots instead of resolving every pattern
    // through the currently selected global pad assignments.
    auto sourceKit=std::make_shared<opensampl_arrangement::DrumRenderer::SourceKitMap>();
    // Resolve by the note's original pad lane, never by MIDI pitch. Multiple
    // pads can share a pitch, and each sequence owns independent assignments.
    std::map<std::tuple<int,int,int>,int> sourceMappings;
    for (int track=0;track<arrangerTrackCount;++track) {
        if (types[size_t(track)]!=0 && types[size_t(track)]!=flexibleTrack) continue;
        for (const auto& note:midiEditor.notes) {
            if (note.pattern<0 || note.pattern>=8 || note.lane<0 || note.lane>=128) continue;
            sourceMappings.emplace(std::make_tuple(note.pattern,track,note.lane),note.lane);
            const int target = linkedPadForNote(note);
            if (target >= 0) sourceMappings.emplace(std::make_tuple(note.pattern,track,target),target);
        }
    }
    std::map<std::pair<int,int>,std::shared_ptr<const opensampl_arrangement::DrumSample>> converted;
    for (const auto& [key,pad]:sourceMappings) {
        const auto [pattern,track,padLane]=key;
        const auto* assigned=sequenceKits[size_t(pattern)].get();
        if (!assigned) continue;
        const auto& src=(*assigned)[size_t(pad)];
        if (!src.sample || src.sample->stereo.size()<2) continue;
        const auto cacheKey=std::make_pair(pattern,pad);
        auto it=converted.find(cacheKey);
        if (it==converted.end()) {
            auto drum=std::make_shared<opensampl_arrangement::DrumSample>();
            drum->sourcePad=pad;drum->sourcePattern=pattern;drum->sampleRate=int(src.sample->rate);
            drum->stereo=src.sample->stereo;
            drum->start=src.start;drum->end=src.end;drum->gain=src.gain;drum->pan=src.pan;
            drum->semitones=float(src.pitch)+src.fineTune/100.f;drum->speed=src.stretch;
            drum->attack=src.attack;drum->decay=src.decay;drum->sustain=src.sustain;drum->release=src.release;
            drum->eqLow=src.eqLow;drum->eqMid=src.eqMid;drum->eqHigh=src.eqHigh;
            drum->mono=src.mono;
            drum->muteGroup=src.muteGroup;
            drum->eq6=src.eq6;
            drum->modRate=src.modRate; drum->modDepth=src.modDepth;
            drum->modShape=src.modShape; drum->modTarget=src.modTarget;
            drum->modDivision=src.modDivision; drum->modFree=src.modFree;
            drum->fadeIn=src.fadeIn; drum->fadeOut=src.fadeOut; drum->muteTargets=src.muteTargets;
            drum->articulation=src.articulation; drum->articulationRate=src.articulationRate;
            drum->articulationHits=src.articulationHits;
            drum->reverse=src.reverse;drum->loop=src.loop;
            it=converted.emplace(cacheKey,std::move(drum)).first;
        }
        (*sourceKit)[{pattern,track,padLane}]=it->second;
    }
    arrangementBridge.publishSourceDrumKit(std::move(sourceKit));
}
std::shared_ptr<const std::vector<opensampl_playlist::Clip>> OpenSamplApp::publishedPlaylist() const {
    const auto snapshot = std::atomic_load(&playlistPlayback);
    return {snapshot, &snapshot->clips};
}

SamplOSArrangementFrameV2 OpenSamplApp::performanceEditorFrame() const {
    const auto playback = std::atomic_load(&playlistPlayback);
    const int64_t bar = projectBarTicks();
    const int64_t last = playback->endTick > 0 ? ((playback->endTick - 1) / bar + 1) * bar : 0;
    const int64_t cursor = int64_t(playlistCursorBar.load()) * bar + playlistFineOffset.load();
    SamplOSArrangementFrameV2 frame {};
    frame.arrangement = {sizeof(frame.arrangement), SAMPLOS_ARRANGEMENT_API_V2, 1024, 1, last, cursor};
    frame.playing = playing.load();
    frame.playhead_tick = frame.playing ? midiAbsoluteTick.load() : cursor;
    return frame;
}

void OpenSamplApp::publishPlaylist() {
    arrangerMultiCopyClips.erase(std::remove_if(arrangerMultiCopyClips.begin(), arrangerMultiCopyClips.end(),
        [&](const auto id) { return !playlist.find(id); }), arrangerMultiCopyClips.end());
    if (!playlist.find(arrangerMultiCopyFocus)) arrangerMultiCopyFocus = 0;
    auto snapshot = std::make_shared<const opensampl_playlist::PlaybackIndex>(playlist.clips());
    std::atomic_store(&playlistPlayback, std::move(snapshot));
    publishTypedArrangement();
}
