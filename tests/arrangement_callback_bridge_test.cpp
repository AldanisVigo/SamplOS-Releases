#include "opensampl/arrangement_callback_bridge.h"
#include <array>
#include <cassert>
#include <memory>
using namespace opensampl_arrangement;
int main(){
 ArrangementCallbackBridge b;
 std::array<int32_t,1024> out{};
 out.fill(12345);
 b.mixIntoInt32(out.data(),512);
 for(auto v:out)assert(v==12345); // no arrangement, preserve existing sampler
 auto arrangement=std::make_shared<Arrangement>();
 b.transport.setArrangement(arrangement);
 b.transport.play();
 b.mixIntoInt32(out.data(),512);
 for(auto v:out)assert(v==12345); // silent arrangement, preserve existing sampler
 assert(b.transport.positionFrames()==512);
 b.transport.pause();b.mixIntoInt32(out.data(),512);
 assert(b.transport.positionFrames()==512);
 // Exclusive playback must never leak stale legacy samples on pause/stop.
 out.fill(12345);
 b.renderExclusiveInt32(out.data(),512);
 for(auto v:out)assert(v==0);
 assert(b.transport.positionFrames()==512);
 b.transport.play();
 out.fill(12345);
 b.renderExclusiveInt32(out.data(),512);
 for(auto v:out)assert(v==0);
 assert(b.transport.positionFrames()==1024);
 b.transport.stop();
 out.fill(12345);
 b.renderExclusiveInt32(out.data(),512);
 for(auto v:out)assert(v==0);
 assert(b.transport.positionFrames()==0);
}
