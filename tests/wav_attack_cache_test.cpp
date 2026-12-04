#include "opensampl/wav_attack_cache.h"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

int main() {
    const std::string path = "/tmp/opensampl-attack-cache-test.raw";
    {
        std::ofstream out(path, std::ios::binary);
        for (int i = 0; i < 10000; ++i) {
            const unsigned char sample[2] = {0x00, 0x40};
            out.write(reinterpret_cast<const char*>(sample), 2);
        }
    }
    opensampl_stream::WavDescriptor d;
    d.path = path; d.dataBytes = 20000; d.encoding = 1; d.channels = 1;
    d.bits = 16; d.blockAlign = 2; d.sampleRate = 44100;
    opensampl_stream::WavAttackCache cache;
    assert(opensampl_stream::preloadWavAttack(d, cache));
    assert(cache.cachedFrames() == 8192);
    assert(cache.sourceFrames == 10000);
    float l = 0, r = 0;
    assert(cache.frame(8191, l, r));
    assert(l == 0.5f && r == 0.5f);
    assert(!cache.frame(8192, l, r));
    std::remove(path.c_str());
}
