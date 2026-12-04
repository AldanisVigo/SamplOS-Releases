#include "opensampl/arrangement_callback_bridge.h"
#include <array>
#include <cassert>
#include <memory>
using namespace opensampl_arrangement;
int main() {
    ArrangementCallbackBridge bridge(44100);
    std::array<int32_t,256> output{};
    auto first=std::make_shared<Arrangement>();
    assert(bridge.publishArrangement(first));
    bridge.renderExclusiveInt32(output.data(),128);
    assert(bridge.snapshots.revision()==0);
    auto second=std::make_shared<Arrangement>();
    assert(bridge.publishArrangement(second));
    bridge.renderExclusiveInt32(output.data(),128);
    assert(bridge.snapshots.revision()==1);
}
