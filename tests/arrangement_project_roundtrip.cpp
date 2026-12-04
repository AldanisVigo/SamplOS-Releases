#include "../src/opensampl/arrangement_tracks.h"
#include <cassert>
#include <sstream>
using namespace opensampl_arrangement;
int main(){
 Arrangement a;
 Track drums; drums.id=0; drums.type=TrackType::Drums; assert(a.addTrack(drums));
 Track synth; synth.id=1; synth.type=TrackType::Instrument; synth.name="Triad"; assert(a.addTrack(synth));
 Track audio; audio.id=2; audio.type=TrackType::Audio; assert(a.addTrack(audio));
 Pattern p; p.id="beat"; p.type=TrackType::Drums; p.notes.push_back({0,128,36,100,0}); assert(a.addPattern(p));
 opensampl_playlist::Clip c; c.track=0; c.source="beat"; assert(a.addClip(c));
 opensampl_playlist::Clip ac; ac.track=2; ac.kind=opensampl_playlist::Kind::Audio; ac.source="voice.wav"; assert(a.addClip(ac));
 AutomationLane lane; lane.trackId=2; lane.parameter="track.gain"; lane.points={{0,.5f},{1024,1.f}}; assert(a.addLane(lane));
 std::stringstream ss; assert(a.saveProject(ss));
 Arrangement b; assert(b.loadProject(ss));
 assert(b.tracks.size()==3 && b.patterns.size()==1 && b.clips.clips().size()==2 && b.automation.size()==1);
 assert(b.clips.clips()[0].source=="beat" && b.clips.clips()[1].source=="voice.wav");
 std::stringstream invalid; invalid << "OPENSAMPL_ARRANGEMENT 2\n";
 assert(!b.loadProject(invalid) && b.tracks.size()==3);
}
