#include "../src/opensampl/wav_stream_reader.h"
#include <cassert>
#include <cstdio>
#include <fstream>
int main() {
    using namespace opensampl_stream;
    const std::string path = "/tmp/opensampl-stream-reader-test.pcm";
    { std::ofstream f(path, std::ios::binary); const unsigned char pcm[] = {0,0,255,127,0,128,0,0,0,64,0,192}; f.write((const char*)pcm, sizeof(pcm)); }
    WavDescriptor d; d.path=path; d.dataBytes=12; d.encoding=1; d.channels=2; d.bits=16; d.blockAlign=4; d.sampleRate=44100;
    std::vector<float> out;
    assert(readFrames(d, 1, 2, out));
    assert(out.size()==4 && out[0]==-1.0f && out[1]==0.0f);
    assert(out[2]==0.5f && out[3]==-0.5f);
    assert(!readFrames(d, 2, 2, out));
    WavFrameReader reader(d);
    float sequential[4] {};
    assert(reader.read(1, 1, sequential));
    assert(reader.read(2, 1, sequential + 2));
    assert(std::equal(out.begin(), out.end(), sequential));
    assert(reader.read(0, 1, sequential) && sequential[0] == 0.f && sequential[1] == 32767.f / 32768.f);
    d.channels=1; d.blockAlign=2; d.dataBytes=12;
    assert(readFrames(d, 0, 2, out) && out[0]==out[1]);
    std::remove(path.c_str());
}
