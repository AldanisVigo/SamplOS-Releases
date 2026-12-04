#include "opensampl/wav_stream_voice.h"
#include <cassert>
int main() {
    opensampl_stream::WavAttackCache cache;
    cache.sourceFrames = 20000;
    cache.stereo = {0.25f, -0.25f, 0.5f, -0.5f};
    opensampl_stream::WavDescriptor descriptor;
    descriptor.path = "/nonexistent.wav";
    descriptor.dataOffset = 44;
    descriptor.dataBytes = 20000 * 4;
    descriptor.encoding = 1;
    descriptor.channels = 2;
    descriptor.bits = 16;
    descriptor.blockAlign = 4;
    descriptor.sampleRate = 44100;
    opensampl_stream::WavReadAheadWorker worker(descriptor);
    opensampl_stream::StreamVoiceCursor voice(cache, worker);
    float l = 0, r = 0;
    assert(voice.sample(1, l, r) && l == 0.5f && r == -0.5f);
    assert(!voice.sample(8192, l, r) && l == 0 && r == 0);
    assert(voice.misses() == 1);
    voice.endBlock();
}
