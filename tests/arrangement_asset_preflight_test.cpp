#include "opensampl/arrangement_asset_preflight.h"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <string>
using namespace opensampl_arrangement;
static void wav(const std::string& p) {
    // 4 mono PCM16 frames, 44100 Hz.
    const unsigned char b[]={
        'R','I','F','F',44,0,0,0,'W','A','V','E',
        'f','m','t',' ',16,0,0,0,1,0,1,0,0x44,0xac,0,0,0x88,0x58,1,0,2,0,16,0,
        'd','a','t','a',8,0,0,0,0,0,0xff,0x3f,0,0,0xff,0x3f
    };
    std::ofstream f(p,std::ios::binary); f.write((const char*)b,sizeof(b));
}
int main(){
    const std::string p="/tmp/opensampl_asset_preflight_test.wav";
    wav(p);
    Arrangement a;
    Track tr;tr.id=0;tr.type=TrackType::Audio;tr.name="Audio";
    assert(a.addTrack(tr));
    opensampl_playlist::Clip c;
    c.kind=opensampl_playlist::Kind::Audio;c.track=0;c.source=p;
    c.position=0;c.length=1024;c.sourceLength=1024;c.loopLength=1024;
    assert(a.addClip(c));
    c.position=1024;assert(a.addClip(c));
    ArrangementTransport transport(44100);
    auto ok=prepareArrangementAudioWhileStopped(a,transport);
    assert(ok.ok && ok.loaded==1);
    transport.play();
    assert(!prepareArrangementAudioWhileStopped(a,transport).ok);
    transport.stop();
    c.source="/tmp/opensampl_missing_preflight.wav";c.position=2048;
    assert(a.addClip(c));
    auto fail=prepareArrangementAudioWhileStopped(a,transport);
    assert(!fail.ok && fail.failedSource==c.source);
    std::remove(p.c_str());
}
