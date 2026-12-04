#include "../src/opensampl/arrangement_audio_mixer.h"
#include <cassert>
#include <cmath>
#include <memory>
#include <vector>
using namespace opensampl_arrangement;
struct Probe { int calls=0; int wrong=0; };
int main() {
    Arrangement a;
    Track t; t.id=1; t.type=TrackType::Drums; assert(a.addTrack(t));
    Pattern p; p.id="beat"; p.type=TrackType::Drums; p.length=4096;
    p.notes.push_back({0,256,36,127,0}); assert(a.addPattern(p));
    opensampl_playlist::Clip c; c.kind=opensampl_playlist::Kind::Pattern;
    c.track=1; c.source="beat"; c.length=4096; c.sourceLength=4096;
    c.loopLength=4096; assert(a.addClip(c));
    AudioMixer mixer; mixer.setSampleRate(48000);
    auto sample=std::make_shared<DrumSample>(); sample->sourcePad=36;
    sample->stereo.assign(512*2,.4f); mixer.drumKits().assign(1,36,sample);
    Probe probe;
    mixer.setDrumPadBusProcessorWhileStopped([](void* ctx,int track,int pad,float& l,float& r) {
        auto& p=*static_cast<Probe*>(ctx); ++p.calls;
        if(track!=1 || pad!=36) ++p.wrong;
        l=0.f; r=0.f;
    },&probe);
    std::vector<float> out(512*2);
    mixer.render(a,0,512,120,out.data());
    assert(probe.calls>0 && probe.wrong==0);
    for(float s:out) assert(std::abs(s)<1e-6f);
    // Muting is after the callback, not before it.
    a.tracks[0].mute=true; probe.calls=0;
    AudioMixer mutedMixer; mutedMixer.setSampleRate(48000);
    mutedMixer.drumKits().assign(1,36,sample);
    mutedMixer.setDrumPadBusProcessorWhileStopped([](void* ctx,int,int,float& l,float& r) {
        ++static_cast<Probe*>(ctx)->calls; l=0.f; r=0.f;
    },&probe);
    mutedMixer.render(a,0,512,120,out.data()); assert(probe.calls>0);
}
