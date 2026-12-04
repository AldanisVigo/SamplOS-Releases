#include "../src/opensampl/arrangement_audio_mixer.h"
#include <cassert>
#include <cmath>
#include <iostream>
using namespace opensampl_arrangement;
int main(){
 Arrangement a; Track t; t.id=1;t.type=TrackType::Drums;assert(a.addTrack(t));
 Pattern p;p.id="beat";p.type=TrackType::Drums;p.length=4096;p.notes.push_back({0,256,36,127,0});assert(a.addPattern(p));
 opensampl_playlist::Clip c;c.kind=opensampl_playlist::Kind::Pattern;c.track=1;c.source="beat";c.position=0;c.length=4096;c.sourceLength=4096;c.loopLength=4096;assert(a.addClip(c));
 AudioMixer mixer;mixer.setSampleRate(48000);
 auto sample=std::make_shared<DrumSample>();sample->sampleRate=48000;sample->stereo.assign(4800*2,.4f);mixer.drumKits().assign(1,36,sample);
 std::vector<float> out(512*2);mixer.render(a,0,512,120,out.data());
 float energy=0;for(float x:out)energy+=std::abs(x);assert(energy>1.f);
 a.tracks[0].mute=true;mixer.reset();mixer.render(a,0,512,120,out.data());
 for(float x:out)assert(std::abs(x)<1e-6f);
 std::cout<<"drum render and mute OK\n";
}
