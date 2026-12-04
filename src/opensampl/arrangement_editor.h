// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
// UI-thread-only typed playlist editor. Publish an immutable Arrangement snapshot
// to the audio engine after successful edits; never call from the audio callback.
#include "opensampl/arrangement_tracks.h"
#include <algorithm>
#include <cstdint>
#include <string>

namespace opensampl_arrangement {
class ArrangementEditor {
public:
    explicit ArrangementEditor(Arrangement& model) : arrangement(model) {}
    bool addTrack(TrackType type, const std::string& name) {
        int id=0;
        while (arrangement.track(id) && id<64) ++id;
        if(id>=64)return false;
        Track t; t.id=id; t.type=type; t.name=name;
        return arrangement.addTrack(std::move(t));
    }
    // Track management runs only on the control thread, never in render().
    bool renameTrack(int trackId,const std::string& name) {
        if(name.empty() || name.size()>80)return false;
        for(auto& track:arrangement.tracks)if(track.id==trackId){track.name=name;return true;}
        return false;
    }
    // Destructive deletion is explicit: clips and automation belonging to the
    // track are removed. Patterns remain in the library for other clips/tracks.
    bool removeTrack(int trackId) {
        auto it=std::find_if(arrangement.tracks.begin(),arrangement.tracks.end(),
            [trackId](const Track& t){return t.id==trackId;});
        if(it==arrangement.tracks.end())return false;
        std::vector<uint64_t> clipIds;
        for(const auto& clip:arrangement.clips.clips())
            if(clip.track==trackId)clipIds.push_back(clip.id);
        for(auto id:clipIds)arrangement.clips.erase(id);
        arrangement.automation.erase(std::remove_if(arrangement.automation.begin(),arrangement.automation.end(),
            [trackId](const AutomationLane& lane){return lane.trackId==trackId;}),arrangement.automation.end());
        arrangement.tracks.erase(it);
        return true;
    }
    bool addPattern(Pattern pattern) { return arrangement.addPattern(std::move(pattern)); }
    // A referenced pattern cannot be deleted: this prevents dangling clips.
    bool removePattern(const std::string& patternId) {
        auto it=std::find_if(arrangement.patterns.begin(),arrangement.patterns.end(),
            [&](const Pattern& p){return p.id==patternId;});
        if(it==arrangement.patterns.end())return false;
        for(const auto& clip:arrangement.clips.clips())
            if(clip.kind==opensampl_playlist::Kind::Pattern && clip.source==patternId)return false;
        arrangement.patterns.erase(it);
        return true;
    }
    // Refuse type changes that would orphan existing clips or patterns.
    bool setTrackType(int trackId,TrackType type) {
        if(int(type)<0 || int(type)>3)return false;
        for(auto& track:arrangement.tracks)if(track.id==trackId) {
            if(track.type==type)return true;
            for(const auto& clip:arrangement.clips.clips())if(clip.track==trackId)return false;
            track.type=type;
            return true;
        }
        return false;
    }
    bool setTrackSolo(int trackId,bool value) {
        for(auto& track:arrangement.tracks)if(track.id==trackId){track.solo=value;return true;}
        return false;
    }
    bool setTrackMix(int trackId,float gain,float pan) {
        if(!std::isfinite(gain)||gain<0.f||gain>8.f||!std::isfinite(pan)||pan< -1.f||pan>1.f)return false;
        for(auto& track:arrangement.tracks)if(track.id==trackId){track.gain=gain;track.pan=pan;return true;}
        return false;
    }
    bool removeAutomationPoint(int trackId,const std::string& parameter,Tick at) {
        for(auto lane=arrangement.automation.begin();lane!=arrangement.automation.end();++lane) {
            if(lane->trackId!=trackId||lane->parameter!=parameter)continue;
            auto point=std::lower_bound(lane->points.begin(),lane->points.end(),at,
                [](const AutomationPoint& p,Tick tick){return p.tick<tick;});
            if(point==lane->points.end()||point->tick!=at)return false;
            lane->points.erase(point);
            if(lane->points.empty())arrangement.automation.erase(lane);
            return true;
        }
        return false;
    }
    bool addPatternClip(int trackId,const std::string& patternId,Tick at,Tick duration) {
        const Track* track=arrangement.track(trackId);
        const Pattern* pattern=arrangement.pattern(patternId);
        if(!track || !pattern || track->type!=pattern->type || at<0 || duration<=0)return false;
        opensampl_playlist::Clip clip;
        clip.track=trackId; clip.kind=opensampl_playlist::Kind::Pattern;
        clip.source=patternId; clip.position=at; clip.length=duration;
        clip.sourceLength=pattern->length; clip.loopLength=pattern->length;
        clip.loop=duration>pattern->length;
        if(!clip.loop && duration>pattern->length)return false;
        return arrangement.addClip(clip);
    }
    bool addAudioClip(int trackId,const std::string& source,Tick at,Tick duration) {
        const Track* track=arrangement.track(trackId);
        if(!track || (track->type!=TrackType::Audio && track->type!=TrackType::Mixed) || source.empty() || at<0 || duration<=0)return false;
        opensampl_playlist::Clip clip;
        clip.track=trackId; clip.kind=opensampl_playlist::Kind::Audio;
        clip.source=source; clip.position=at; clip.length=duration;
        clip.sourceLength=duration; clip.loopLength=duration;
        return arrangement.addClip(clip);
    }
    // Audio-only timeline editing. All operations run on the UI/control thread;
    // publish a fresh immutable arrangement after a successful edit.
    // sourceLength is the decoded file duration expressed in project ticks.
    bool setAudioClipSourceLength(uint64_t id,Tick sourceLength) {
        const auto* clip=arrangement.clips.find(id);
        if(!clip || clip->kind!=opensampl_playlist::Kind::Audio || sourceLength<=0)return false;
        auto updated=*clip;
        updated.sourceLength=sourceLength;
        if(updated.sourceOffset>sourceLength || updated.length>sourceLength-updated.sourceOffset)return false;
        return arrangement.clips.update(id,updated);
    }
    bool trimAudioClipLeft(uint64_t id,Tick delta) {
        const auto* clip=arrangement.clips.find(id);
        return clip && clip->kind==opensampl_playlist::Kind::Audio && arrangement.clips.trimLeft(id,delta);
    }
    bool resizeAudioClipRight(uint64_t id,Tick length) {
        const auto* clip=arrangement.clips.find(id);
        return clip && clip->kind==opensampl_playlist::Kind::Audio && arrangement.clips.resizeRight(id,length);
    }
    bool slipAudioClip(uint64_t id,Tick offset) {
        const auto* clip=arrangement.clips.find(id);
        return clip && clip->kind==opensampl_playlist::Kind::Audio && arrangement.clips.slip(id,offset);
    }
    bool splitAudioClip(uint64_t id,Tick at) {
        const auto* clip=arrangement.clips.find(id);
        return clip && clip->kind==opensampl_playlist::Kind::Audio && arrangement.clips.split(id,at);
    }
    bool setAudioClipFades(uint64_t id,Tick fadeIn,Tick fadeOut) {
        const auto* clip=arrangement.clips.find(id);
        if(!clip || clip->kind!=opensampl_playlist::Kind::Audio || fadeIn<0 || fadeOut<0 ||
           fadeIn>clip->length || fadeOut>clip->length-fadeIn)return false;
        auto updated=*clip;updated.fadeIn=fadeIn;updated.fadeOut=fadeOut;
        return arrangement.clips.update(id,updated);
    }
    bool moveClip(uint64_t id,Tick at,int trackId) {
        const auto* clip=arrangement.clips.find(id);
        const Track* track=arrangement.track(trackId);
        if(!clip || !track || at<0 || track->type==TrackType::Automation)return false;
        if (track->type != TrackType::Mixed &&
            (clip->kind==opensampl_playlist::Kind::Audio)!=(track->type==TrackType::Audio))return false;
        if(clip->kind==opensampl_playlist::Kind::Pattern) {
            const auto* pattern=arrangement.pattern(clip->source);
            if(!pattern || pattern->type!=track->type)return false;
        }
        return arrangement.clips.move(id,at,trackId);
    }
    bool removeClip(uint64_t id) {return arrangement.clips.erase(id);}
    bool setTrackMute(int trackId,bool value) {
        for(auto& t:arrangement.tracks)if(t.id==trackId){t.mute=value;return true;}
        return false;
    }
    bool addAutomationPoint(int trackId,const std::string& parameter,Tick at,float value) {
        if(!arrangement.track(trackId) || parameter.empty() || at<0 || !std::isfinite(value) || value<0 || value>1)return false;
        for(auto& lane:arrangement.automation)if(lane.trackId==trackId && lane.parameter==parameter) {
            auto it=std::lower_bound(lane.points.begin(),lane.points.end(),at,[](const AutomationPoint& p,Tick tick){return p.tick<tick;});
            if(it!=lane.points.end() && it->tick==at){it->value=value;return true;}
            if(lane.points.size()>=65536)return false;
            lane.points.insert(it,{at,value});return true;
        }
        AutomationLane lane;lane.trackId=trackId;lane.parameter=parameter;lane.points.push_back({at,value});
        return arrangement.addLane(std::move(lane));
    }
private:
    Arrangement& arrangement;
};
} // namespace opensampl_arrangement
