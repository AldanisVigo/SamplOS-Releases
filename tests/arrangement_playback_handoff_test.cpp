#include "opensampl/arrangement_playback_handoff.h"
#include <cassert>
#include <cmath>
using namespace opensampl_arrangement;
int main() {
    ArrangementCallbackBridge bridge;
    assert(!queuePlayAtTempo(bridge, NAN));
    assert(!queuePlayAtTempo(bridge, 0));
    assert(queuePlayAtTempo(bridge, 90));
    bridge.commands.drain(bridge.transport);
    assert(bridge.transport.isPlaying());
    assert(queueStoppedHandoff(bridge, 140));
    bridge.commands.drain(bridge.transport);
    assert(!bridge.transport.isPlaying());
    // Full queue must not partially enqueue a Tempo/Play pair.
    for(unsigned i=0;i<ArrangementCommandQueue::capacity-1;++i)
        assert(bridge.submit({TransportCommandType::Pause}));
    assert(bridge.commands.freeSlots()==1);
    assert(!queuePlayAtTempo(bridge, 120));
    assert(bridge.commands.freeSlots()==1);
}
