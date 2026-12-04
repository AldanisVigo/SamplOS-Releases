// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl-desktop-engine.h"
#include <cassert>

int main() {
    studio::Engine engine;
    engine.prepare(48000);
    auto arrangement = std::make_shared<studio::Arrangement>();
    studio::Track track;
    track.type = studio::TrackType::Audio;
    assert(arrangement->addTrack(track));
    opensampl_playlist::Clip clip;
    clip.source = "fixture";
    clip.kind = opensampl_playlist::Kind::Audio;
    assert(arrangement->addClip(clip));
    studio::AudioAsset asset;
    asset.sampleRate = 48000;
    asset.interleavedStereo.assign(48000 * 2, 0.25f);
    engine.install(arrangement, 120, {{"fixture", std::move(asset)}}, 4096, 1024, 2048);
    std::array<float, 512> left{}, right{};
    float* channels[]{left.data(), right.data()};
    assert(engine.send({studio::TransportCommandType::Play}));
    engine.render(channels, 2, 512);
    assert(engine.playing.load() && engine.position.load() == 512);
    assert(left[10] > 0.1f && right[10] > 0.1f);

    assert(engine.send({studio::TransportCommandType::Seek, 47900}));
    engine.render(channels, 2, 512);
    assert(engine.position.load() == 24412);
    assert(left[110] > 0.1f && right[110] > 0.1f);

    assert(engine.mixer[0].peak.load() > 0.1f);
    engine.mixer[0].mute.store(true);
    engine.render(channels, 2, 512);
    assert(left[10] == 0.f && right[10] == 0.f && engine.mixer[0].peak.load() == 0.f);
    engine.mixer[0].mute.store(false);
    engine.mixer[0].trim.store(0.5f);
    engine.mixer[0].balance.store(1.f);
    engine.render(channels, 2, 512);
    assert(left[10] == 0.f && right[10] > 0.01f && right[10] < 0.13f);

    auto moved = *arrangement;
    assert(moved.clips.move(1, 4096, 0));
    const auto position = engine.position.load();
    assert(engine.updateArrangement(moved, 8192));
    engine.render(channels, 2, 512);
    assert(engine.position.load() == position + 512);
    assert(left[10] == 0.0f && right[10] == 0.0f);

    assert(engine.send({studio::TransportCommandType::Stop}));
    engine.render(channels, 2, 512);
    assert(!engine.playing.load() && engine.position.load() == 0 && left[10] == 0.0f);
}
