#include "../src/opensampl/arranger_input_fx.h"
#include <cassert>
#include <cmath>
#include <cstdio>
int main() {
 using namespace opensampl_input_fx;
 Chain chain;
 auto &slot=chain.slots[0];
 slot.type=Type::Eq6;slot.bypass=false;slot.mix=1.f;
 for(int b=0;b<6;++b){slot.eq6[b*3]=std::log(1000.f/30.f)/std::log(600.f);slot.eq6[b*3+1]=.5f;slot.eq6[b*3+2]=.4f;}
 slot.eq6[1]=0.f; // -18 dB at 1 kHz
 chain.updateEqCoefficients(48000.f);
 double input=0, output=0;
 for(int i=0;i<48000;++i){float l=std::sin(2*3.141592653589793*1000*i/48000),r=l;chain.process(l,r,48000);if(i>24000){input+=.5;output+=double(l)*l;}}
 double ratio=std::sqrt(output/(input));
 std::printf("Arranger EQ6 1kHz output/input RMS ratio: %.4f\n",ratio);
 assert(ratio < .25 && ratio > .07);
}
