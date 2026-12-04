#include "opensampl/shared_fx_selection.h"
#include <cassert>
#include <cstring>
int main() {
    using namespace opensampl_fx;
    assert(arrangerEffectCount == arrangerTapeEffect + 1);
    assert(cycleArrangerEffect(9, 1) == arrangerPitchEffect);
    assert(cycleArrangerEffect(arrangerPitchEffect, 1) == arrangerFlangerEffect
        && cycleArrangerEffect(arrangerMultibandEffect, 1) == arrangerTapeEffect);
    assert(cycleArrangerEffect(0, -1) == arrangerTapeEffect
        && cycleArrangerEffect(arrangerTapeEffect, 1) == 0);
    assert(cycleArrangerEffect(2, 2 * arrangerEffectCount + 2) == 4);
    assert(arrangerCanonicalEffect(2) == Effect::Compressor);
    assert(arrangerCanonicalEffect(5) == Effect::DeEsser);
    assert(std::strcmp(arrangerEffectName(5), "DE-ESS") == 0);
    assert(std::strcmp(arrangerEffectName(-100), "EMPTY") == 0);
}
