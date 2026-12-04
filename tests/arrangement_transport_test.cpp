#include "../src/opensampl/arrangement_transport.h"
#include <cassert>
#include <cmath>
#include <memory>
#include <vector>
using namespace opensampl_arrangement;
int main() {
    ArrangementTransport transport(48000);
    transport.setBpm(120);
    std::vector<float> out(512*2,123.f);
    transport.process(out.data(),512);
    for(float s:out) assert(s==0.f);
    auto arrangement=std::make_shared<Arrangement>();
    Track t; t.id=0;t.type=TrackType::Audio;t.name="Audio";
    assert(arrangement->addTrack(t));
    opensampl_playlist::Clip clip;
    clip.track=0;clip.kind=opensampl_playlist::Kind::Audio;
    clip.position=0;clip.length=ticksPerBeat*4;clip.source="tone";
    assert(arrangement->addClip(clip));
    AudioAsset asset;asset.sampleRate=48000;asset.interleavedStereo.assign(48000*2,.5f);
    transport.audioMixer().setAudioAsset("tone",std::move(asset));
    transport.setArrangement(arrangement);
    transport.play();
    transport.process(out.data(),512);
    assert(transport.positionFrames()==512);
    float peak=0;for(float s:out)peak=std::max(peak,std::abs(s));
    assert(peak>.1f);
    transport.pause();transport.process(out.data(),512);
    assert(transport.positionFrames()==512);
    for(float s:out)assert(s==0.f);
    transport.seek(0);assert(transport.positionFrames()==0);
    transport.play();transport.process(out.data(),512);
    assert(transport.positionFrames()==512);
    transport.stop();assert(transport.positionFrames()==0);
    transport.process(out.data(),512);for(float s:out)assert(s==0.f);
}
