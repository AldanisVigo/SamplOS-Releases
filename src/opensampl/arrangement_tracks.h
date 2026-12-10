// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
// Typed arrangement authoring model. Not yet wired to the audio callback or UI.
#include "opensampl/playlist.h"
#include "opensampl/chop_slice.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <istream>
#include <limits>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

namespace opensampl_arrangement {
using Tick = int64_t;
using opensampl_playlist::ticksPerBeat;
enum class TrackType : int { Drums=0, Instrument=1, Audio=2, Automation=3, Mixed=4 };
enum class InstrumentType : int { Triad3=0, Clap=1 };
struct Track {
    int id=0;
    TrackType type=TrackType::Drums;
    std::string name="Drums";
    bool mute=false, solo=false;
    float gain=1.f, pan=0.f;
    InstrumentType instrument=InstrumentType::Triad3;
    std::string pluginId; // CLAP identifier, not an executable path
};
struct Note { Tick start=0, duration=ticksPerBeat; int pitch=60, velocity=100, channel=0; int sourcePad=-1; int pan=0; opensampl::ChopSlice chop {}; };
struct Pattern { std::string id; TrackType type=TrackType::Drums; Tick length=4*ticksPerBeat; std::vector<Note> notes; };
struct AutomationPoint { Tick tick=0; float value=0.f; };
struct AutomationLane { int trackId=0; std::string parameter; std::vector<AutomationPoint> points; };
inline bool valid(const Track& t) {
    return t.id>=0 && t.id<64 && !t.name.empty() && t.name.size()<=80 &&
           int(t.type)>=0 && int(t.type)<=4 && int(t.instrument)>=0 && int(t.instrument)<=1 &&
           std::isfinite(t.gain) && t.gain>=0.f && t.gain<=8.f &&
           std::isfinite(t.pan) && t.pan>=-1.f && t.pan<=1.f && t.pluginId.size()<=256;
}
inline bool valid(const Note& n, Tick length) {
    return n.start>=0 && n.duration>0 && n.start<length && n.duration<=length-n.start &&
           n.pitch>=0 && n.pitch<=127 && n.sourcePad>=-1 && n.sourcePad<128 && n.velocity>=1 && n.velocity<=127 && n.channel>=0 && n.channel<=15 && n.chop.valid();
}
inline bool valid(const Pattern& p) {
    if(p.id.empty() || p.id.size()>128 || p.length<=0 || p.length>ticksPerBeat*4*4096 ||
       (p.type!=TrackType::Drums && p.type!=TrackType::Instrument) || p.notes.size()>65536) return false;
    for(const auto& n:p.notes) if(!valid(n,p.length)) return false;
    return true;
}
inline bool valid(const AutomationLane& l) {
    if(l.trackId<0 || l.trackId>=64 || l.parameter.empty() || l.parameter.size()>256 || l.points.size()>65536)return false;
    Tick last=-1;
    for(const auto& p:l.points) {
        if(p.tick<0 || p.tick<=last || !std::isfinite(p.value) || p.value<0.f || p.value>1.f)return false;
        last=p.tick;
    }
    return true;
}
inline float automationValue(const AutomationLane& lane, Tick tick) {
    if(lane.points.empty())return 0.f;
    if(tick<=lane.points.front().tick)return lane.points.front().value;
    if(tick>=lane.points.back().tick)return lane.points.back().value;
    auto right=std::upper_bound(lane.points.begin(),lane.points.end(),tick,[](Tick t,const AutomationPoint& p){return t<p.tick;});
    const auto& b=*right; const auto& a=*(right-1);
    const double fraction=double(tick-a.tick)/double(b.tick-a.tick);
    return float(a.value+(b.value-a.value)*fraction);
}
struct Arrangement {
    std::vector<Track> tracks;
    std::vector<Pattern> patterns;
    std::vector<AutomationLane> automation;
    opensampl_playlist::Playlist clips;
    int swingPercent = 50;
    const Track* track(int id) const {
        auto it=std::find_if(tracks.begin(),tracks.end(),[&](const Track& t){return t.id==id;});
        return it==tracks.end()?nullptr:&*it;
    }
    const Pattern* pattern(const std::string& id) const {
        auto it=std::find_if(patterns.begin(),patterns.end(),[&](const Pattern& p){return p.id==id;});
        return it==patterns.end()?nullptr:&*it;
    }
    bool addTrack(Track t) {
        if(!valid(t)||track(t.id)||tracks.size()>=64)return false;
        tracks.push_back(std::move(t)); return true;
    }
    bool addPattern(Pattern p) {
        if(!valid(p)||pattern(p.id)||patterns.size()>=4096)return false;
        patterns.push_back(std::move(p)); return true;
    }
    bool addLane(AutomationLane lane) {
        const Track* t=track(lane.trackId);
        if(!t || !valid(lane) || automation.size()>=4096)return false;
        for(const auto& l:automation)if(l.trackId==lane.trackId && l.parameter==lane.parameter)return false;
        automation.push_back(std::move(lane));return true;
    }
    bool addClip(opensampl_playlist::Clip c) {
        const Track* t=track(c.track);
        if(!t)return false;
        const bool audio=t->type==TrackType::Audio;
        if(t->type != TrackType::Mixed && audio != (c.kind==opensampl_playlist::Kind::Audio))return false;
        if(t->type==TrackType::Automation)return false; // lanes have point timelines, not pattern clips
        if(c.kind == opensampl_playlist::Kind::Pattern) {
            const Pattern* p=pattern(c.source);
            if(!p || (t->type != TrackType::Mixed && p->type!=t->type))return false;
        }
        return clips.add(std::move(c))!=0;
    }
    // Full typed arrangement project. The legacy playlist serializer remains unchanged.
    // Load is transactional: malformed projects never partially replace the current arrangement.
    bool saveProject(std::ostream& out) const {
        out << "OPENSAMPL_ARRANGEMENT 1\n";
        if(!saveMetadata(out) || !clips.save(out)) return false;
        return bool(out);
    }
    bool loadProject(std::istream& in) {
        std::string magic; int version=0;
        if(!(in >> magic >> version) || magic!="OPENSAMPL_ARRANGEMENT" || version!=1)return false;
        Arrangement fresh;
        if(!fresh.loadMetadata(in) || !fresh.clips.load(in))return false;
        for(const auto& c:fresh.clips.clips()) {
            const Track* t=fresh.track(c.track);
            if(!t || t->type==TrackType::Automation)return false;
            if(c.kind==opensampl_playlist::Kind::Audio) {
                if(t->type!=TrackType::Audio && t->type!=TrackType::Mixed)return false;
            } else {
                const Pattern* p=fresh.pattern(c.source);
                if(!p || (t->type!=TrackType::Mixed && p->type!=t->type))return false;
            }
        }
        *this=std::move(fresh);
        return true;
    }
    // Backward-compatible: existing playlist remains independently serialized in its V1 format.
    bool saveMetadata(std::ostream& out) const {
        const bool hasChops = std::any_of(patterns.begin(), patterns.end(), [](const Pattern& pattern) {
            return std::any_of(pattern.notes.begin(), pattern.notes.end(), [](const Note& note) {
                return note.chop.active();
            });
        });
        out<<"OPENSAMPL_TRACKS "<<(hasChops ? 2 : 1)<<' '<<tracks.size()<<' '<<patterns.size()<<' '<<automation.size()<<'\n';
        for(const auto& t:tracks) {
            if(!valid(t))return false;
            out<<t.id<<' '<<int(t.type)<<' '<<std::quoted(t.name)<<' '<<int(t.mute)<<' '<<int(t.solo)<<' '
               <<t.gain<<' '<<t.pan<<' '<<int(t.instrument)<<' '<<std::quoted(t.pluginId)<<'\n';
        }
        for(const auto& p:patterns) {
            if(!valid(p))return false;
            out<<std::quoted(p.id)<<' '<<int(p.type)<<' '<<p.length<<' '<<p.notes.size()<<'\n';
            for(const auto& n:p.notes) {
                out<<n.start<<' '<<n.duration<<' '<<n.pitch<<' '<<n.velocity<<' '<<n.channel;
                if (hasChops) {
                    const auto precision = out.precision(std::numeric_limits<float>::max_digits10);
                    out<<' '<<n.sourcePad<<' '<<n.pan<<' '<<n.chop.start<<' '<<n.chop.end
                       <<' '<<n.chop.semitones<<' '<<int(n.chop.reverse);
                    out.precision(precision);
                }
                out<<'\n';
            }
        }
        for(const auto& l:automation) {
            if(!valid(l))return false;
            out<<l.trackId<<' '<<std::quoted(l.parameter)<<' '<<l.points.size()<<'\n';
            for(const auto& p:l.points)out<<p.tick<<' '<<p.value<<'\n';
        }
        return bool(out);
    }
    bool loadMetadata(std::istream& in) {
        std::string magic; int version; size_t nt,np,nl;
        if(!(in>>magic>>version>>nt>>np>>nl)||magic!="OPENSAMPL_TRACKS"||(version!=1 && version!=2)||nt>64||np>4096||nl>4096)return false;
        Arrangement fresh;
        for(size_t i=0;i<nt;++i){
            Track t;int type,mute,solo,inst;
            if(!(in>>t.id>>type>>std::quoted(t.name)>>mute>>solo>>t.gain>>t.pan>>inst>>std::quoted(t.pluginId)))return false;
            if((mute!=0&&mute!=1)||(solo!=0&&solo!=1))return false;
            t.type=TrackType(type);t.instrument=InstrumentType(inst);t.mute=mute;t.solo=solo;
            if(!fresh.addTrack(std::move(t)))return false;
        }
        for(size_t i=0;i<np;++i){
            Pattern p;int type;size_t count;
            if(!(in>>std::quoted(p.id)>>type>>p.length>>count)||count>65536)return false;
            p.type=TrackType(type);
            for(size_t j=0;j<count;++j) {
                Note n;
                if(!(in>>n.start>>n.duration>>n.pitch>>n.velocity>>n.channel))return false;
                if (version == 2) {
                    int reverse = 0;
                    if (!(in>>n.sourcePad>>n.pan>>n.chop.start>>n.chop.end>>n.chop.semitones>>reverse) ||
                        (reverse != 0 && reverse != 1) || n.pan < -100 || n.pan > 100) return false;
                    n.chop.reverse = reverse != 0;
                }
                p.notes.push_back(n);
            }
            if(!fresh.addPattern(std::move(p)))return false;
        }
        for(size_t i=0;i<nl;++i){
            AutomationLane lane;size_t count;
            if(!(in>>lane.trackId>>std::quoted(lane.parameter)>>count)||count>65536)return false;
            for(size_t j=0;j<count;++j){AutomationPoint p;if(!(in>>p.tick>>p.value))return false;lane.points.push_back(p);}
            if(!fresh.addLane(std::move(lane)))return false;
        }
        tracks=std::move(fresh.tracks);patterns=std::move(fresh.patterns);automation=std::move(fresh.automation);
        return true;
    }
};
} // namespace opensampl_arrangement
