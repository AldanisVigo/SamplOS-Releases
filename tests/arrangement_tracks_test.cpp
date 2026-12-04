#include "../src/opensampl/arrangement_tracks.h"
#include <cassert>
#include <sstream>
using namespace opensampl_arrangement;
int main(){
 Arrangement a;
 assert(a.addTrack({0,TrackType::Drums,"Drums"}));
 assert(a.addTrack({1,TrackType::Instrument,"Triad-3"}));
 assert(a.addTrack({2,TrackType::Audio,"Vocals"}));
 assert(a.addTrack({3,TrackType::Automation,"Filter automation"}));
 assert(!a.addTrack({1,TrackType::Drums,"Duplicate"}));
 Pattern drums{"beat",TrackType::Drums,4*ticksPerBeat,{{0,256,36,110,0}}};
 Pattern synth{"bass",TrackType::Instrument,4*ticksPerBeat,{{0,1024,36,100,0}}};
 assert(a.addPattern(drums));assert(a.addPattern(synth));
 opensampl_playlist::Clip c;c.track=0;c.source="beat";assert(a.addClip(c));
 c.track=1;c.source="bass";assert(a.addClip(c));
 c.track=2;c.kind=opensampl_playlist::Kind::Audio;c.source="vocals.wav";assert(a.addClip(c));
 c.track=1;assert(!a.addClip(c));
 AutomationLane lane{3,"triad.filter.cutoff",{{0,0.f},{1024,1.f}}};
 assert(a.addLane(lane));assert(automationValue(lane,512)>.49f && automationValue(lane,512)<.51f);
 std::stringstream s;assert(a.saveMetadata(s));Arrangement b;assert(b.loadMetadata(s));
 assert(b.tracks.size()==4 && b.patterns.size()==2 && b.automation.size()==1);
 assert(b.pattern("bass") && b.track(2)->type==TrackType::Audio);
 std::stringstream clips;assert(a.clips.save(clips));assert(b.clips.load(clips));assert(b.clips.clips().size()==3);
}
