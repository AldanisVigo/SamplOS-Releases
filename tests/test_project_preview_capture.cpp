#include "opensampl/project_preview_capture.h"
#include <cassert>
#include <cstdint>
int main() {
    opensampl_preview::Capture c(4);
    const int32_t in[]={1,2,3,4,5,6,7,8};
    int32_t out[8]{};
    c.push(in,2); assert(c.pop(out,4)==0);
    c.start(); c.push(in,3); assert(c.pop(out,2)==2);
    for(int i=0;i<4;++i) assert(out[i]==in[i]);
    c.push(in+6,1); assert(c.pop(out,4)==2);
    assert(out[0]==5 && out[1]==6 && out[2]==7 && out[3]==8);
    // Both the producer and the consumer cross the physical end of the ring.
    c.push(in,2); assert(c.pop(out,2)==2);
    c.push(in,4);
    c.push(in,1); assert(c.didOverflow()); assert(!c.isEnabled());
    assert(c.pop(out,4)==4);
    for (int i=0; i<8; ++i) assert(out[i]==in[i]);
    c.stop();
    c.start();
    assert(c.isEnabled() && !c.didOverflow());
    assert(c.pop(out,4)==0);
    c.push(in+4,2); assert(c.pop(out,4)==2);
    for (int i=0; i<4; ++i) assert(out[i]==in[i+4]);

    dsp::StereoFrameQueue<int16_t> queue(0);
    const int16_t silence[2]{};
    int16_t frame[2]{};
    assert(!queue.push(silence, 1));
    assert(queue.pop(frame, 1)==0);
}
