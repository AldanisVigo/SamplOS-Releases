#include "opensampl/arrangement_legacy_pad_mapping.h"
#include <cassert>
int main() {
    std::array<int,32> types{}; types[1]=2;
    midi_grid::Note n{}; n.lane=7;n.pitch=60;
    auto result=opensampl_arrangement::legacyPadMapping(types,{n});
    assert(result.ok && result.trackPitch.size()==31);
    for(int pad:result.pads)assert(pad==7);
    auto second=n; second.lane=8;
    result=opensampl_arrangement::legacyPadMapping(types,{n,second});
    assert(!result.ok && result.pads.empty());
    types.fill(2);
    result=opensampl_arrangement::legacyPadMapping(types,{n,second});
    assert(result.ok && result.pads.empty());
}
