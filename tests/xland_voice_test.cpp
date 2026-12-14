#include "opensampl/xland_voice.h"
#include <cassert>

int main() {
    using namespace opensampl_xland;
    auto audio = std::make_shared<Audio>();
    audio->pcm.assign(64, 16384);
    audio->source = std::make_shared<const opensampl_stream::WavDescriptor>(
        opensampl_stream::WavDescriptor{"sample.raw", 0, 256, 1, 1, 16, 2, 44100});

    Region region;
    region.audio = audio;
    Program program;
    auto& layer = program.layers[0];
    layer.enabled = layer.samples = true;
    layer.left = layer.right = 1.f;
    layer.regions = std::make_shared<const std::vector<Region>>(std::vector<Region>{region});

    Voice voice;
    assert(voice.start(program, 60, 127, 44100.f));
    auto& part = voice.parts[0];
    std::array<float, 12> controls;
    controls.fill(.5f);

    // An exact frame is playable at the end of the RAM cache, even when its
    // unused neighbor has not been loaded from storage yet.
    float left = 0.f, right = 0.f;
    part.position = 63.;
    assert(voice.mix(program, controls.data(), false, left, right));
    assert(left > 0.f && right == left && part.streamFade == 1.f);

    part.position = 63.5;
    assert(voice.mix(program, controls.data(), false, left, right));
    assert(part.streamFade < 1.f);
}
