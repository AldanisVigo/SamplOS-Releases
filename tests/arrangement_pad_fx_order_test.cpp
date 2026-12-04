#include "opensampl/arrangement_pad_kit.h"
#include <cassert>
#include <cmath>
using namespace opensampl_arrangement;
struct Probe { int voice=0, bus=0; float firstBusInput=-1; bool order=true; };
int main() {
    Arrangement a; Track t; t.id=2; t.type=TrackType::Drums; assert(a.addTrack(t));
    DrumRenderer r; auto s=std::make_shared<DrumSample>();
    s->sourcePad=7; s->stereo.assign(32,.5f); s->attack=.001f;
    r.assign(2,60,s);
    Probe p;
    r.setPadVoiceProcessor([](void* ctx,int track,int pad,float& l,float& right){
        auto& p=*static_cast<Probe*>(ctx); assert(track==2 && pad==7);
        ++p.voice; l+=.25f; right+=.25f;
    },&p);
    r.setPadBusProcessor([](void* ctx,int track,int pad,float& l,float& right){
        auto& p=*static_cast<Probe*>(ctx); assert(track==2 && pad==7);
        if (!p.voice) p.order=false;
        if (p.bus==0) p.firstBusInput=l;
        ++p.bus; l+=.125f; right+=.125f;
    },&p);
    Event e{}; e.kind=EventKind::NoteOn; e.trackId=2; e.pitch=60; e.velocity=127;
    r.trigger(e);
    std::array<std::array<float,2>,64> buses{};
    for (int i=0;i<30;++i) { buses={}; r.nextBuses(a,buses); assert(buses[0][0]==0.f); }
    assert(p.order && p.voice>0 && p.bus==30);
    assert(p.firstBusInput>=.25f); // voice processor precedes bus processor
    const int before=p.bus;
    r.reset(); buses={}; r.nextBuses(a,buses);
    assert(p.bus==before); // reset cancels tails
}
