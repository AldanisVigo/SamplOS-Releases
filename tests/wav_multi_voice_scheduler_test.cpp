#include "../src/opensampl/wav_multi_voice_scheduler.h"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <thread>
using namespace opensampl_stream;
int main() {
    const char* path = "/tmp/opensampl167-voices.raw";
    { std::ofstream out(path, std::ios::binary); for (int i=0;i<24000;++i) {
        const unsigned char b[2] = {static_cast<unsigned char>(i & 255), static_cast<unsigned char>((i >> 8) & 255)};
        out.write(reinterpret_cast<const char*>(b), 2);
    }}
    WavDescriptor d; d.path=path; d.dataBytes=48000; d.encoding=1; d.channels=1;
    d.bits=16; d.blockAlign=2; d.sampleRate=44100;
    WavMultiVoiceScheduler scheduler(d);
    const char* otherPath = "/tmp/opensampl168-other.raw";
    { std::ofstream out(otherPath, std::ios::binary); for (int i=0;i<24000;++i) {
        const int16_t value = int16_t(-i);
        const unsigned char b[2] = {static_cast<unsigned char>(uint16_t(value) & 255),
                                    static_cast<unsigned char>((uint16_t(value) >> 8) & 255)};
        out.write(reinterpret_cast<const char*>(b), 2);
    }}
    WavDescriptor other = d; other.path = otherPath;
    assert(!scheduler.configureVoice(32, other));
    assert(scheduler.configureVoice(1, other));
    assert(scheduler.start());
    assert(!scheduler.configureVoice(2, other));
    for (size_t v=0;v<32;++v) scheduler.request(v, 8192 + v * 128);
    for (size_t v=0;v<32;++v) {
        const uint64_t frame=8192+v*128;
        WavMultiVoiceScheduler::View view;
        for (int retry=0;retry<1000 && !view.stereo;++retry) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            view=scheduler.acquire(v,frame);
        }
        assert(view.stereo);
        assert(view.stereo[0] == float(v == 1 ? int16_t(-int(frame)) : int16_t(frame))/32768.0f);
        scheduler.request(v, 17000);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        assert(view.stereo[0] == float(v == 1 ? int16_t(-int(frame)) : int16_t(frame))/32768.0f);
        scheduler.release(view);
    }

    const auto dynamic = std::make_shared<const WavDescriptor>(other);
    constexpr uint64_t firstFrame = 18000;
    const int lane = scheduler.claim(dynamic, firstFrame);
    assert(lane >= 0);
    WavMultiVoiceScheduler::View view;
    for (int retry = 0; retry < 1000 && !view.stereo; ++retry) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        view = scheduler.acquire(size_t(lane), firstFrame, dynamic.get());
    }
    assert(view.stereo && view.stereo[0] == -float(firstFrame) / 32768.0f);
    assert(!scheduler.acquire(size_t(lane), 0, dynamic.get()).stereo);
    scheduler.release(view);
    scheduler.unclaim(lane);

    scheduler.stop();
    std::remove(path);
    std::remove(otherPath);
}
