#include "../src/opensampl/arrangement_audio_mixer.h"
#include <cassert>
#include <cmath>
#include <vector>
using namespace opensampl_arrangement;
int main() {
 Arrangement a;
 Track d;d.id=0;d.type=TrackType::Drums;d.name="Drums";assert(a.addTrack(d));
 Pattern p;p.id="kick";p.type=TrackType::Drums;p.length=4096;p.notes.push_back({0,256,36,127,0});assert(a.addPattern(p));
 opensampl_playlist::Clip c;c.track=0;c.source="kick";c.length=4096;c.sourceLength=4096;assert(a.addClip(c));
 auto sample=std::make_shared<DrumSample>();sample->stereo.assign(9600,.5f);
 AudioMixer mixer;mixer.setSampleRate(48000);mixer.drumKits().assign(0,36,sample);
 std::vector<float> out(2048*2);mixer.render(a,0,2048,120,out.data());
 float peak=0;for(float x:out)peak=std::max(peak,std::abs(x));assert(peak>.1f);
 AutomationLane lane;lane.trackId=0;lane.parameter="track.gain";lane.points={{0,0.f}};assert(a.addLane(lane));
 mixer.reset();mixer.render(a,0,2048,120,out.data());for(float x:out)assert(std::abs(x)<1e-6f);
 // Instrument gain automation must also silence the rendered voice.
 Arrangement b;Track t;t.id=1;t.type=TrackType::Instrument;t.name="Synth";assert(b.addTrack(t));
 Pattern q;q.id="note";q.type=TrackType::Instrument;q.length=4096;q.notes.push_back({0,1024,60,127,0});assert(b.addPattern(q));
 opensampl_playlist::Clip ic;ic.track=1;ic.source="note";ic.length=4096;ic.sourceLength=4096;assert(b.addClip(ic));
 AutomationLane il;il.trackId=1;il.parameter="track.gain";il.points={{0,0.f}};assert(b.addLane(il));
 mixer.reset();mixer.render(b,0,2048,120,out.data());for(float x:out)assert(std::abs(x)<1e-6f);
}
