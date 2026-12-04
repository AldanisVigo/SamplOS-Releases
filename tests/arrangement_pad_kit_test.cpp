#include "opensampl/arrangement_pad_kit.h"
#include <cassert>
int main() {
    using namespace opensampl_arrangement;
    std::array<PadSampleView,128> pads{};
    std::vector<float> pcm{0.25f,-0.25f,0.5f,-0.5f};
    pads[4]={44100,&pcm};
    auto kit=buildPadKit(pads,{{0,36},{1,48}},{4,4});
    assert(kit && kit->size()==2);
    assert(kit->at({0,36})->sourcePad==4);
    assert(kit->at({1,48})->sourcePad==4);
    assert(kit->at({0,36})==kit->at({1,48}));
    pcm[0]=0.9f;
    assert(kit->at({0,36})->stereo[0]==0.25f);
    assert(!buildPadKit(pads,{{0,36}},{128}));
    assert(!buildPadKit(pads,{{0,36},{1,48}},{4}));
    DrumRenderer renderer;
    renderer.setKitSnapshot(kit);
    Event e{}; e.kind=EventKind::NoteOn; e.trackId=0; e.pitch=36; e.velocity=127;
    struct Probe { int count=0,track=-1,pad=-1; } probe;
    renderer.setPadVoiceProcessor([](void* ctx,int track,int pad,float& left,float& right) {
        auto& p=*static_cast<Probe*>(ctx); ++p.count; p.track=track; p.pad=pad;
        left*=0.5f; right*=0.5f;
    },&probe);
    renderer.trigger(e);
    Arrangement a; Track t; t.id=0; t.type=TrackType::Drums; assert(a.addTrack(t));
    float l=0,r=0;
    for(int i=0;i<4;++i) renderer.next(a,l,r);
    assert(l!=0 && r!=0);
    assert(probe.count>0 && probe.track==0 && probe.pad==4);
    struct BusProbe { int calls=0, track=-1, pad=-1, silent=0; } bus;
    renderer.reset();
    renderer.setPadBusProcessor([](void* ctx,int track,int pad,float& left,float& right) {
        auto& b=*static_cast<BusProbe*>(ctx);
        ++b.calls; b.track=track; b.pad=pad;
        if (left==0.f && right==0.f) ++b.silent;
        left+=0.01f; right+=0.01f; // simulated persistent FX tail
    }, &bus);
    renderer.trigger(e);
    for(int i=0;i<16;++i) { float x=0,y=0; renderer.next(a,x,y); }
    assert(bus.calls==16 && bus.track==0 && bus.pad==4);
    assert(bus.silent>0); // callback still runs after voice ends
    renderer.clearPadBusTails();
    int before=bus.calls;
    float x=0,y=0; renderer.next(a,x,y);
    assert(bus.calls==before);
    // Silent bus retirement must not retain stale indices or lose reactivation.
    renderer.setPadBusProcessor([](void*,int,int,float&,float&) {},nullptr);
    renderer.setPadBusSilenceRetirement(2);
    renderer.trigger(e);
    for(int i=0;i<20;++i) { float q=0,w=0; renderer.next(a,q,w); renderer.next(a,q,w); }
    // After the voice finishes, two silent frames retire the bus.
    renderer.trigger(e);
    float q=0,w=0; renderer.next(a,q,w); renderer.next(a,q,w);
    assert(q!=0 || w!=0);
    // Retired buses must not mix the final pre-retirement frame into a retrigger.
    renderer.reset();
    struct ReactivationProbe { float first=0.f, second=0.f; int nonzero=0; } reactivation;
    renderer.setPadBusProcessor([](void* ctx,int,int,float& left,float& right) {
        auto& p=*static_cast<ReactivationProbe*>(ctx);
        if (left!=0.f || right!=0.f) {
            if (p.nonzero++==0) p.first=left;
            else if (p.nonzero==2) p.second=left;
        }
    }, &reactivation);
    renderer.setPadBusSilenceRetirement(2);
    renderer.trigger(e);
    for (int i=0;i<20;++i) { float aL=0,aR=0; renderer.next(a,aL,aR); }
    renderer.trigger(e);
    for (int i=0;i<4;++i) { float aL=0,aR=0; renderer.next(a,aL,aR); }
    assert(reactivation.nonzero>=4);
    assert(std::abs(reactivation.first-reactivation.second)<1e-6f);
}
