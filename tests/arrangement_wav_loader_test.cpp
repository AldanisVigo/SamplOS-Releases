#include "opensampl/arrangement_wav_loader.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <vector>
using namespace opensampl_arrangement;
static void put16(std::vector<unsigned char>& b,unsigned n){b.push_back(n&255);b.push_back((n>>8)&255);}
static void put32(std::vector<unsigned char>& b,unsigned n){put16(b,n);put16(b,n>>16);}
int main(){
 std::vector<unsigned char> b={'R','I','F','F'};put32(b,40);b.insert(b.end(),{'W','A','V','E','f','m','t',' '});put32(b,16);
 put16(b,1);put16(b,1);put32(b,44100);put32(b,88200);put16(b,2);put16(b,16);
 b.insert(b.end(),{'d','a','t','a'});put32(b,4);put16(b,16384);put16(b,49152);
 const char* path="/tmp/opensampl_wav_loader_test.wav";
 {std::ofstream f(path,std::ios::binary);f.write(reinterpret_cast<const char*>(b.data()),b.size());}
 AudioAsset a;assert(loadWavAsset(path,a));assert(a.sampleRate==44100);assert(a.frames()==2);
 assert(std::abs(a.interleavedStereo[0]-.5f)<.0001f);assert(a.interleavedStereo[0]==a.interleavedStereo[1]);
 assert(std::abs(a.interleavedStereo[2]+.5f)<.0001f);
 AudioAsset old=a;assert(!loadWavAsset(path,a,1));assert(a.frames()==old.frames());
 // A 24-bit mono Extensible WAV with one frame and no final pad byte.
 std::vector<unsigned char> ext={'R','I','F','F'};put32(ext,63);
 ext.insert(ext.end(),{'W','A','V','E','f','m','t',' '});put32(ext,40);
 put16(ext,0xfffe);put16(ext,1);put32(ext,48000);put32(ext,144000);put16(ext,3);put16(ext,24);
 put16(ext,22);put16(ext,24);put32(ext,4);
 ext.insert(ext.end(),{1,0,0,0,0,0,0x10,0,0x80,0,0,0xaa,0,0x38,0x9b,0x71});
 ext.insert(ext.end(),{'d','a','t','a'});put32(ext,3);ext.insert(ext.end(),{0,0,0x40});
 {std::ofstream f(path,std::ios::binary);f.write(reinterpret_cast<const char*>(ext.data()),ext.size());}
 const char* error=nullptr;
 assert(loadWavAsset(path,a,1,&error));assert(!error && a.frames()==1 && a.sampleRate==48000);
 assert(a.interleavedStereo[0]==.5f && a.interleavedStereo[1]==.5f);
 assert(!loadWavAsset(path,a,0,&error) && std::strcmp(error,"WAV EXCEEDS ARRANGER SIZE LIMIT")==0);
 // Odd-sized PCM followed by metadata without an alignment byte.
 ext.insert(ext.end(), {'L','I','S','T',4,0,0,0,'I','N','F','O'});
 ext[4] = static_cast<unsigned char>(ext.size() - 8);
 {std::ofstream f(path,std::ios::binary);f.write(reinterpret_cast<const char*>(ext.data()),ext.size());}
 opensampl_stream::WavDescriptor descriptor;
 assert(describeWav(path,descriptor));
 std::vector<float> samples;
 assert(opensampl_stream::readFrames(descriptor,0,1,samples));
 assert(samples.size()==2 && samples[0]==.5f && samples[1]==.5f);
 // Factory WAVs can add chunks without updating their RIFF size.
 ext.insert(ext.begin()+60, {'m','e','t','a',4,0,0,0,1,2,3,4});
 {std::ofstream f(path,std::ios::binary);f.write(reinterpret_cast<const char*>(ext.data()),ext.size());}
 assert(describeWav(path,descriptor) && descriptor.dataOffset==80);
 assert(opensampl_stream::readFrames(descriptor,0,1,samples) && samples[0]==.5f);
 ext.erase(ext.begin()+60,ext.begin()+72);
 // Audio payload truncation must still be rejected.
 {std::ofstream f(path,std::ios::binary);f.write(reinterpret_cast<const char*>(ext.data()),ext.size()-13);}
 assert(!describeWav(path,descriptor));
 ext[59]=0xff; // An unknown subtype GUID must stay unsupported.
 {std::ofstream f(path,std::ios::binary);f.write(reinterpret_cast<const char*>(ext.data()),ext.size());}
 assert(!loadWavAsset(path,a));
 std::remove(path);return 0;
}
