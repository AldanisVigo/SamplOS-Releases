#include "../src/opensampl/arrangement_scheduler.h"
#include "../src/opensampl/triad3_engine.h"
#include <cassert>
#include <vector>
using namespace opensampl_arrangement;
int main(){
 Arrangement a;
 assert(a.addTrack({0,TrackType::Drums,"Drums"}));
 assert(a.addTrack({1,TrackType::Instrument,"Triad"}));
 assert(a.addTrack({2,TrackType::Audio,"Audio"}));
 assert(a.addTrack({3,TrackType::Automation,"Automation"}));
 assert(a.addPattern({"beat",TrackType::Drums,1024,{{0,100,36,110,0}}}));
 assert(a.addPattern({"melody",TrackType::Instrument,1024,{{256,512,60,100,0}}}));
 opensampl_playlist::Clip c;c.track=0;c.source="beat";c.length=2048;c.loop=true;c.loopLength=1024;c.sourceLength=1024;assert(a.addClip(c));
 c.track=1;c.source="melody";c.length=1024;c.loop=false;assert(a.addClip(c));
 c.track=2;c.kind=opensampl_playlist::Kind::Audio;c.source="clip.wav";assert(a.addClip(c));
 assert(a.addLane({3,"triad.cutoff",{{0,0.f},{1024,1.f}}}));
 std::vector<Event> events;
 auto collect=[&](Event e){events.push_back(e);};
 schedule(a,0,256,collect);
 int on=0,off=0,audio=0,automation=0;
 for(auto e:events){on+=e.kind==EventKind::NoteOn;off+=e.kind==EventKind::NoteOff;audio+=e.kind==EventKind::AudioStart;automation+=e.kind==EventKind::Automation;}
 assert(on==1 && off==1 && audio==1 && automation==1);
 events.clear();schedule(a,256,512,collect);
 assert(events.size()==2); // instrument on, automation, no note off yet
 assert(events[0].kind==EventKind::NoteOn && events[0].pitch==60);
 events.clear();schedule(a,1024,1124,collect);
 assert(events[0].kind==EventKind::NoteOn && events[0].trackId==0);
 a.tracks[0].mute=true;events.clear();schedule(a,1024,1124,collect);
 for(auto e:events)assert(!(e.kind==EventKind::NoteOn && e.trackId==0));
 triad3::Engine synth;synth.noteOn(60,1.f);float energy=0;
 for(int i=0;i<4096;++i)energy+=std::abs(synth.next());
 assert(energy>0.01f);
}
