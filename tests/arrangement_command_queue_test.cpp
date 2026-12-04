#include "opensampl/arrangement_command_queue.h"
#include <cassert>
using namespace opensampl_arrangement;
int main() {
    ArrangementCommandQueue q;
    ArrangementTransport transport;
    assert(q.push({TransportCommandType::Play}));
    q.drain(transport);
    assert(transport.isPlaying());
    assert(q.push({TransportCommandType::Seek,2048}));
    q.drain(transport);
    assert(transport.positionFrames()==2048);
    assert(q.push({TransportCommandType::Pause}));
    q.drain(transport);
    assert(!transport.isPlaying());
    for(unsigned i=0;i<ArrangementCommandQueue::capacity;++i)
        assert(q.push({TransportCommandType::Play}));
    assert(!q.push({TransportCommandType::Play}));
    q.drain(transport);
    assert(q.push({TransportCommandType::Stop}));
    q.drain(transport);
    assert(!transport.isPlaying() && transport.positionFrames()==0);
}
