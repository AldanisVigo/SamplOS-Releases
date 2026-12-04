#include "opensampl/arrangement_pad_kit.h"
#include <cassert>
#include <cmath>
#include <iostream>
using namespace opensampl_arrangement;
int main() {
    std::array<PadSampleView,128> pads{};
    std::vector<float> pcm(200*2, .5f);
    pads[3].stereo=&pcm;
    pads[3].sampleRate=48000;
    pads[3].start=.25f;pads[3].end=.75f;
    pads[3].reverse=true;pads[3].loop=true;
    pads[3].gain=.6f;pads[3].pan=-.2f;
    pads[3].semitones=12.f;pads[3].speed=.5f;
    pads[3].attack=.02f;pads[3].decay=.3f;
    pads[3].sustain=.4f;pads[3].release=.5f;
    auto kit=buildPadKit(pads,{{1,36}},{3});
    assert(kit && kit->size()==1);
    const auto& sample=*kit->at({1,36});
    assert(sample.stereo.size()==pcm.size());
    assert(sample.start==.25f && sample.end==.75f);
    assert(sample.reverse && sample.loop);
    assert(sample.gain==.6f && sample.pan==-.2f);
    assert(sample.semitones==12.f && sample.speed==.5f);
    assert(sample.attack==.02f && sample.decay==.3f);
    assert(sample.sustain==.4f && sample.release==.5f);
    Arrangement a;Track t;t.id=1;t.type=TrackType::Drums;assert(a.addTrack(t));
    DrumRenderer renderer;renderer.setKitSnapshot(kit);
    Event e{};e.kind=EventKind::NoteOn;e.trackId=1;e.pitch=36;e.velocity=127;
    renderer.trigger(e);
    float total=0;
    for(int i=0;i<400;++i){float l=0,r=0;renderer.next(a,l,r);assert(std::isfinite(l)&&std::isfinite(r));total+=std::abs(l)+std::abs(r);}
    assert(total>0);
    std::cout<<"drum pad parameters and reverse looping OK\n";
}
