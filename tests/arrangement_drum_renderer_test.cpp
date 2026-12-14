#include "../src/opensampl/arrangement_audio_mixer.h"
#include <cassert>
#include <cmath>
#include <iostream>
using namespace opensampl_arrangement;

static void chopStartsWithoutPadArticulation() {
    Arrangement arrangement;
    Track track;
    track.id = 1;
    track.type = TrackType::Drums;
    assert(arrangement.addTrack(track));

    DrumRenderer renderer;
    auto sample = std::make_shared<DrumSample>();
    sample->stereo.assign(128 * 2, .4f);
    sample->attack = 0.f;
    sample->sustain = 1.f;
    sample->release = 0.f;
    sample->articulation = 2;
    renderer.assign(track.id, 36, sample);

    Event chop;
    chop.trackId = track.id;
    chop.pitch = 36;
    chop.velocity = 127;
    chop.chop = {.25f, .75f};
    renderer.trigger(chop);
    float left = 0.f, right = 0.f;
    renderer.next(arrangement, left, right);
    assert(left > .25f && right > .25f);
}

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
 chopStartsWithoutPadArticulation();
 std::cout<<"drum render and mute OK\n";
}
