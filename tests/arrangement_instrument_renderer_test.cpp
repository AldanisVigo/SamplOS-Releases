#include "opensampl/arrangement_instrument_renderer.h"
#include <cassert>
#include <cmath>
using namespace opensampl_arrangement;
int main() {
    Arrangement a;
    Track t; t.id=1; t.type=TrackType::Instrument; t.name="Triad";
    assert(a.addTrack(t));
    Pattern p; p.id="lead"; p.type=TrackType::Instrument; p.length=4096;
    p.notes.push_back({0,2048,60,110,0});
    assert(a.addPattern(p));
    opensampl_playlist::Clip c;
    c.track=1;c.kind=opensampl_playlist::Kind::Pattern;c.source="lead";
    c.position=0;c.length=4096;c.sourceLength=4096;
    assert(a.addClip(c));
    InstrumentRenderer renderer;renderer.setSampleRate(48000);
    int ons=0,offs=0;
    schedule(a,0,1024,[&](const Event& e){ if(e.kind==EventKind::NoteOn){++ons;renderer.dispatch(a,e);} });
    assert(ons==1);
    double energy=0;
    for(int i=0;i<4800;++i){float l=0,r=0;renderer.next(a,l,r);assert(std::isfinite(l)&&std::isfinite(r));energy+=std::abs(l)+std::abs(r);}
    assert(energy>0.01);
    schedule(a,2048,2049,[&](const Event& e){if(e.kind==EventKind::NoteOff){++offs;renderer.dispatch(a,e);}});
    assert(offs==1);
    renderer.reset();
    return 0;
}
