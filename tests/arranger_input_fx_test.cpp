#include "../src/opensampl/arranger_input_fx.h"
#include <cassert>
#include <cmath>
int main() {
    using namespace opensampl_input_fx;
    Chain chain;
    float l=.8f,r=-.6f;
    chain.process(l,r,48000);assert(l==.8f && r==-.6f);
    chain.slots[0]={Type::Saturation,false,1.f,1.f};
    l=.8f;r=-.6f;chain.process(l,r,48000);assert(std::abs(l)>.8f);
    chain.slots[0].bypass=true;l=.8f;r=-.6f;chain.process(l,r,48000);assert(l==.8f && r==-.6f);
    chain.slots[0].bypass=false;chain.slots[0].mix=0.f;l=.8f;r=-.6f;chain.process(l,r,48000);assert(l==.8f && r==-.6f);
    chain.slots[0]={Type::Compressor,false,1.f,1.f};
    for(int i=0;i<48000;++i){l=.9f;r=.9f;chain.process(l,r,48000);}assert(l<.9f);
    for(auto type:{Type::HighPass,Type::Gate,Type::DeEsser,Type::Delay,Type::Reverb,Type::Limiter}) {
        Chain chain;
        chain.slots[0]={type,false,.8f,1.f};
        for(int i=0;i<48000;++i){l=(i%17==0)?.8f:0.f;r=-l;chain.process(l,r,48000);assert(std::isfinite(l)&&std::isfinite(r));}
    }
    Chain limiter;
    limiter.slots[0]={Type::Limiter,false,1.f,1.f};
    limiter.updateEqCoefficients(48000);
    l=.4f; r=-.2f;
    limiter.processPrepared(l,r,48000);
    const float ceiling=std::pow(10.f,-18.f/20.f);
    assert(std::abs(l-ceiling)<.0001f && std::abs(r+.5f*ceiling)<.0001f);
    limiter.slots[0].amount=0.f;
    limiter.updateEqCoefficients(48000);
    l=.4f; r=-.2f;
    limiter.processPrepared(l,r,48000);
    assert(l==.4f && r==-.2f);

    InsertChain<1> delay;
    delay.slots[0] = {Type::Delay, false, 1.f, 1.f};
    delay.slots[0].timeExtra[1] = 1.f;
    delay.updateEqCoefficients(48000);
    const int leftDelay = int((.020f + .320f) * 48000);
    for (int frame = 0; frame <= int(State::length); ++frame) {
        l = r = frame == 0 ? 1.f : 0.f;
        delay.processPrepared(l, r, 48000);
        assert(l == (frame == leftDelay ? 1.f : 0.f));
        assert(r == (frame == int(State::length) ? 1.f : 0.f));
    }
}
