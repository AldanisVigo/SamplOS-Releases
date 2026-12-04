#include "../src/opensampl/arranger_input_fx.h"
#include <cassert>
#include <cmath>
#include <iostream>
using namespace opensampl_input_fx;
int main() {
    Chain clean; float l=.25f,r=-.2f; clean.process(l,r,48000.f);
    assert(l==.25f && r==-.2f);
    Chain bypass; bypass.slots[0]={Type::Saturation,true,1.f,1.f};
    l=.25f;r=-.2f;bypass.process(l,r,48000.f);assert(l==.25f&&r==-.2f);
    Chain dry; dry.slots[0]={Type::Saturation,false,1.f,0.f};
    l=.25f;r=-.2f;dry.process(l,r,48000.f);assert(l==.25f&&r==-.2f);
    Chain wet; wet.slots[0]={Type::Saturation,false,1.f,1.f};
    l=.25f;r=-.2f;wet.process(l,r,48000.f);assert(std::abs(l-.25f)>.01f);
    for(int type=1;type<=8;++type) {
        Chain chain;chain.slots[0]={static_cast<Type>(type),false,.75f,1.f};
        for(int i=0;i<96000;++i) {
            l= i%128==0 ? .8f : 0.f;r=-l;
            chain.process(l,r,48000.f);
            assert(std::isfinite(l)&&std::isfinite(r));
            assert(std::abs(l)<5.f&&std::abs(r)<5.f);
        }
    }
    // Independent chains must not share their delay state.
    Chain a,b; a.slots[0]={Type::Delay,false,1.f,1.f};b.slots[0]=a.slots[0];
    for(int i=0;i<15000;++i){l=i==0?1.f:0.f;r=l;a.process(l,r,48000.f);}
    l=0;r=0;b.process(l,r,48000.f);assert(l==0.f&&r==0.f);
    std::cout << "Input FX audio DSP integration: PASS\n";
}
