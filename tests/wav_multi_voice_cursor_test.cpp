#include "../src/opensampl/wav_multi_voice_cursor.h"
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <thread>
using namespace opensampl_stream;
int main() {
    const char* path = "/tmp/opensampl169-cursor.raw";
    { std::ofstream f(path, std::ios::binary); for (int i=0;i<24000;++i) {
        int16_t v = int16_t(i); unsigned char b[2] = {static_cast<unsigned char>(v & 255),static_cast<unsigned char>((uint16_t(v)>>8)&255)};
        f.write(reinterpret_cast<const char*>(b),2);
    }}
    WavDescriptor d; d.path=path; d.dataBytes=48000; d.encoding=1; d.channels=1;
    d.bits=16; d.blockAlign=2; d.sampleRate=44100;
    WavAttackCache attack; assert(preloadWavAttack(d,attack));
    WavMultiVoiceScheduler scheduler(d); assert(scheduler.start());
    WavMultiVoiceCursor cursor(attack,scheduler,0);
    float l=0,r=0;
    assert(cursor.interpolate(10.5,24000,l,r));
    assert(std::fabs(l-10.5f/32768.0f)<1e-6f && l==r);
    assert(!cursor.interpolate(10000.5,24000,l,r)); // cold miss is nonblocking
    bool ready=false;
    for (int i=0;i<1000 && !ready;++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        ready=cursor.interpolate(10000.5,24000,l,r);
    }
    assert(ready && std::fabs(l-10000.5f/32768.0f)<1e-6f && l==r);
    cursor.endBlock();
    assert(!cursor.interpolate(-1,24000,l,r));
    assert(!cursor.interpolate(24000,24000,l,r));
    scheduler.stop(); std::remove(path);
}
