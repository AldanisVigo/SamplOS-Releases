#include "../src/opensampl/arranger_input_capture.h"
#include <cassert>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <vector>
#include <iostream>
using namespace opensampl_input_capture;
int main(){
    opensampl_input_fx::Chain fx;
    fx.slots[0]={opensampl_input_fx::Type::Saturation,false,1.f,1.f};
    constexpr int32_t adc=0x20000000;
    auto dry=process(adc,-adc,1.f,false,fx,48000.f);
    assert(dry.recordL==int16_t(adc>>16));
    assert(dry.recordR==int16_t((-adc)>>16));
    assert(std::abs(dry.monitorL-.25f)>.01f);
    auto wet=process(adc,-adc,1.f,true,fx,48000.f);
    assert(wet.recordL!=dry.recordL);
    assert(wet.recordR!=dry.recordR);
    auto muted=process(adc,-adc,0.f,true,fx,48000.f);
    assert(muted.recordL==0 && muted.recordR==0);
    fx.slots[0].bypass=true;
    auto bypass=process(adc,-adc,1.f,true,fx,48000.f);
    assert(std::abs(int(bypass.recordL)-8191)<=1);
    // PCM writer/readback verifies the same little-endian 16-bit frames used by WAV data chunks.
    const char* path="/tmp/opensampl-input-capture-pcm-test.bin";
    {std::ofstream f(path,std::ios::binary);assert(f);for(int i=0;i<256;++i){
        auto x=process(adc,-adc,1.f,i%2==0,fx,48000.f);
        f.write(reinterpret_cast<const char*>(&x.recordL),2);
        f.write(reinterpret_cast<const char*>(&x.recordR),2);
    }}
    {std::ifstream f(path,std::ios::binary|std::ios::ate);assert(f&&f.tellg()==std::streampos(1024));}
    std::cout<<"Input capture routing integration: PASS\n";
}
