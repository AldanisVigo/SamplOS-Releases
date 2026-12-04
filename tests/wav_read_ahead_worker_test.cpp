#include "../src/opensampl/wav_read_ahead_worker.h"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <thread>
using namespace opensampl_stream;
int main() {
    const char* path = "/tmp/opensampl163-stream-test.raw";
    { std::ofstream out(path, std::ios::binary); for (int i=0;i<12000;i++) { const unsigned char bytes[2]={static_cast<unsigned char>(i & 255),static_cast<unsigned char>((i >> 8)&255)}; out.write(reinterpret_cast<const char*>(bytes),2); } }
    WavDescriptor d; d.path=path; d.dataBytes=24000; d.encoding=1; d.channels=1; d.bits=16; d.blockAlign=2; d.sampleRate=44100;
    WavReadAheadWorker worker(d);
    assert(worker.start());
    assert(!worker.acquire(10).stereo);
    worker.request(10);
    WavReadAheadWorker::BlockView view;
    for(int i=0;i<500 && !view.stereo;i++) { std::this_thread::sleep_for(std::chrono::milliseconds(2)); view=worker.acquire(10); }
    assert(view.stereo && view.frames >= 1);
    assert(view.stereo[0] == 10.0f/32768.0f && view.stereo[1] == view.stereo[0]);
    worker.request(9000);
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    assert(view.stereo[0] == 10.0f/32768.0f); // leased data cannot be overwritten
    worker.release(view);
    WavReadAheadWorker::BlockView later;
    for(int i=0;i<500 && !later.stereo;i++) { worker.request(9000); std::this_thread::sleep_for(std::chrono::milliseconds(2)); later=worker.acquire(9000); }
    assert(later.stereo && later.stereo[0] == 9000.0f/32768.0f);
    worker.release(later);
    worker.stop();
    std::remove(path);
}
