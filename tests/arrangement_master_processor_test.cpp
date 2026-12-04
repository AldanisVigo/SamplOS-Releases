#include "../src/opensampl/arrangement_callback_bridge.h"
#include <array>
#include <cassert>
#include <cmath>
using namespace opensampl_arrangement;
int main() {
    ArrangementCallbackBridge bridge;
    int calls=0;
    bridge.setMasterProcessorWhileStopped([](void* p,float& l,float& r) {
        ++*static_cast<int*>(p);
        l+=0.125f; r-=0.125f;
    }, &calls);
    std::array<int32_t,256> output{};
    bridge.renderExclusiveInt32(output.data(),128);
    assert(calls==128);
    assert(std::abs(double(output[0])/2147483648.0-0.125)<1e-6);
    assert(std::abs(double(output[1])/2147483648.0+0.125)<1e-6);
    bridge.renderExclusiveInt32(output.data(),128);
    assert(calls==256);
}
