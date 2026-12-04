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
    c.push(in,4); c.push(in,1); assert(c.didOverflow()); assert(!c.isEnabled());
    c.stop();
}
