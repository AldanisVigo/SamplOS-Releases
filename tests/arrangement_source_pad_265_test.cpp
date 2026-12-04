#include "opensampl/arrangement_drum_renderer.h"
#include "opensampl/arrangement_midi_extract.h"
#include <cassert>
int main() {
    using namespace opensampl_arrangement;
    Note drum; drum.pitch=60; drum.sourcePad=8;
    Note chop; chop.pitch=60; chop.sourcePad=0;
    assert(drum.pitch==chop.pitch && drum.sourcePad!=chop.sourcePad);
    DrumRenderer renderer;
    auto drums=std::make_shared<DrumSample>();
    drums->sourcePad=8; drums->sourcePattern=0; drums->stereo.assign(64,0.25f);
    auto chops=std::make_shared<DrumSample>();
    chops->sourcePad=0; chops->sourcePattern=1; chops->stereo.assign(64,0.75f);
    auto kits=std::make_shared<DrumRenderer::SourceKitMap>();
    (*kits)[{0,0,8}]=drums; (*kits)[{1,0,0}]=chops;
    renderer.setSourceKitSnapshot(kits);
    Event a; a.kind=EventKind::NoteOn; a.source="pattern-1"; a.trackId=0; a.pitch=60; a.sourcePad=8; a.velocity=127;
    Event b=a; b.source="pattern-2"; b.sourcePad=0;
    renderer.trigger(a); renderer.trigger(b);
    return 0;
}
