#include "../src/opensampl/arrangement_audio_mixer.h"
#include "../src/opensampl/arrangement_pad_kit.h"
#include <cassert>
#include <cmath>
#include <iostream>
using namespace opensampl_arrangement;
static float energy(float db) {
 Arrangement a;Track t;t.id=1;t.type=TrackType::Drums;assert(a.addTrack(t));
 Pattern p;p.id="beat";p.type=TrackType::Drums;p.length=4096;p.notes.push_back({0,256,36,127,0});assert(a.addPattern(p));
 opensampl_playlist::Clip c;c.kind=opensampl_playlist::Kind::Pattern;c.track=1;c.source="beat";c.position=0;c.length=4096;c.sourceLength=4096;c.loopLength=4096;assert(a.addClip(c));
 std::vector<float> pcm(4800*2,.4f);std::array<PadSampleView,128> pads{};
 pads[0].stereo=&pcm;pads[0].eqLow=db;pads[0].eqMid=db;pads[0].eqHigh=db;
 auto kit=buildPadKit(pads,{{1,36}},{0});assert(kit && kit->size()==1);
 assert(std::abs(kit->at({1,36})->eqLow-db)<1e-6f);
 AudioMixer mixer;mixer.setSampleRate(48000);mixer.drumKits().setKitSnapshot(kit);
 std::vector<float> out(512*2);mixer.render(a,0,512,120,out.data());
 float sum=0;for(float x:out)sum+=std::abs(x);return sum;
}
int main(){float neutral=energy(0),boost=energy(6),cut=energy(-6);assert(cut<neutral && neutral<boost);assert(boost/neutral>1.8f);std::cout<<"drum EQ snapshot and gains OK\n";}
