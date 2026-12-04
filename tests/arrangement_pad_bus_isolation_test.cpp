#include "opensampl/arrangement_pad_kit.h"
#include <cassert>
#include <cmath>
using namespace opensampl_arrangement;
struct Probe { int hits[2]{}; int silent[2]{}; };
int main() {
    std::array<PadSampleView,128> pads{};
    std::vector<float> pcm(16,0.5f);
    pads[4]={48000,&pcm};
    auto kit=buildPadKit(pads,{{0,36},{1,48}},{4,4});
    assert(kit);
    DrumRenderer renderer;
    renderer.setKitSnapshot(kit);
    Probe probe;
    renderer.setPadBusProcessor([](void* ctx,int track,int pad,float& l,float& r){
        auto& p=*static_cast<Probe*>(ctx);
        assert(track==0 || track==1); assert(pad==4);
        ++p.hits[track];
        if(l==0 && r==0) ++p.silent[track];
        l+=track==0?0.01f:0.02f;
        r+=track==0?0.01f:0.02f;
    },&probe);
    Arrangement arrangement;
    for(int i=0;i<2;++i) { Track t; t.id=i; t.type=TrackType::Drums; assert(arrangement.addTrack(t)); }
    Event e{}; e.kind=EventKind::NoteOn; e.velocity=127; e.trackId=0; e.pitch=36;
    renderer.trigger(e);
    std::array<std::array<float,2>,64> buses{};
    for(int i=0;i<20;++i) { buses={}; renderer.nextBuses(arrangement,buses); assert(buses[1][0]==0); }
    assert(probe.hits[0]==20 && probe.hits[1]==0 && probe.silent[0]>0);
    e.trackId=1; e.pitch=48; renderer.trigger(e);
    buses={}; renderer.nextBuses(arrangement,buses);
    assert(probe.hits[0]==21 && probe.hits[1]==1);
    assert(buses[0][0]>0 && buses[1][0]>0);
    renderer.clearPadBusTails();
    const int before0=probe.hits[0], before1=probe.hits[1];
    renderer.reset(); buses={}; renderer.nextBuses(arrangement,buses);
    assert(probe.hits[0]==before0 && probe.hits[1]==before1);
}
