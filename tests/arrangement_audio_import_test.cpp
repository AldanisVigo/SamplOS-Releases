#include "opensampl/arrangement_transport.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <memory>
#include <vector>
using namespace opensampl_arrangement;
static void w16(std::vector<unsigned char>& b,unsigned x){b.push_back(x&255);b.push_back((x>>8)&255);}
static void w32(std::vector<unsigned char>& b,unsigned x){w16(b,x);w16(b,x>>16);}
int main(){
 const char* path="/tmp/opensampl_arrangement_import.wav";
 std::vector<unsigned char> b={'R','I','F','F'};w32(b,44);b.insert(b.end(),{'W','A','V','E','f','m','t',' '});w32(b,16);
 w16(b,1);w16(b,1);w32(b,48000);w32(b,96000);w16(b,2);w16(b,16);
 b.insert(b.end(),{'d','a','t','a'});w32(b,8);for(int i=0;i<4;++i)w16(b,16384);
 {std::ofstream f(path,std::ios::binary);f.write((const char*)b.data(),b.size());}
 ArrangementTransport t(48000);
 assert(t.importWavWhileStopped("kick",path));
 assert(!t.importWavWhileStopped("",path));
 assert(!t.importWavWhileStopped("kick","/tmp/no-such-file.wav"));
 auto a=std::make_shared<Arrangement>();Track tr;tr.id=0;tr.type=TrackType::Audio;assert(a->addTrack(tr));
 opensampl_playlist::Clip c;c.track=0;c.kind=opensampl_playlist::Kind::Audio;c.source="kick";c.length=ticksPerBeat;assert(a->addClip(c));
 t.setArrangement(a);t.play();assert(!t.importWavWhileStopped("kick",path));
 std::vector<float> out(8,0.f);t.process(out.data(),4);
 assert(out[0]>.2f);assert(out[1]>.2f);
 t.stop();assert(t.importWavWhileStopped("kick",path));
 std::remove(path);
}
