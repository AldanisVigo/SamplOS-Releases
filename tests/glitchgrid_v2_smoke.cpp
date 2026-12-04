// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/external_knob_fx.h"
#include "runtime/app.h"
#include <juce_events/juce_events.h>

#include <cmath>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace {
using opensampl_knob_fx::ExternalFx;
constexpr int uid = 0x56734430; // VsD0

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
}

int main(int argc, char** argv) {
    require(argc == 2, "Pass an SD directory containing the ARM64 GlitchGrid plug-in");
    juce::ScopedJuceInitialiser_GUI juce;
    ExternalFx fx;
    fx.scan(juce::File::getCurrentWorkingDirectory().getChildFile(argv[1]), 48000, 128);
    ExternalFx::RackTypes types{};
    types[0][0] = types[1][0] = uid;
    types[ExternalFx::masterRack][0] = uid;
    fx.prepareRacks(types, 0);
    const auto process = [&](size_t rack, double ppq, int count) {
        const auto state = fx.rackState();
        const auto insert = fx.rackInsert(state.get(), rack, 0, uid);
        require(insert.process, "GlitchGrid ARM64 could not open");
        float change = 0;
        for (int frame = 0; frame < count; ++frame) {
            const double beat = ppq + frame / 24000.0;
            ExternalFx::setEffectTransport({true, true, false, beat, 120.0,
                                           4 * std::floor(beat / 4), 0, 0, 4, 4, 4096*320, 0});
            const float dry = 0.4f * std::sin(frame * 0.023);
            float left = dry;
            float right = -0.5f * dry;
            insert.process(insert.context, left, right, 1, 120, true);
            require(std::isfinite(left) && std::abs(right + 0.5f * left) < 1e-6f, "Stereo render mismatch");
            change += std::abs(left - dry);
        }
        return change;
    };
    const auto send = [&](MidiEvent midi, int pad = -1) {
        return fx.handlePerformance(uid, 0, 0, {midi, surface_input(midi), pad}, false);
    };
    const SurfaceEvent release{{0x89, 36, 0}, {}, 0};
    process(0, 1, 4096);
    const int masterize = 0x564d7a31;
    const int cathedral = 0x56436131;
    for (int legacy : {masterize, cathedral}) {
        const auto name=fx.insertName(legacy);
        require(name=="Masterize" || name=="Cathedral Reverb", "Current device legacy plug-in did not load");
        require(!fx.handlePerformance(legacy,0,0,{{0x99,36,127},{},0},false),
                "A conventional insert consumed performance pads");
    }
    require(send({0x90, 73, 127}), "Sample Record not captured");
    require(send({0x99, 36, 127}, 0), "Pad 1 not captured");
    require(send({0x99, 37, 127}, 1), "Pad 2 not captured");
    constexpr double onset=4*128+.25;
    const auto live = process(0, onset, 6400);
    std::cerr << "Live fixture difference: " << live << "\n";
    require(live > 10, "Live effect did not process");
    require(fx.consumeCapturedPadRelease({{0x89,37,0},{},1}), "Independent second release escaped");
    require(fx.consumeCapturedPadRelease(release), "Captured pad release escaped to host");
    require(process(0, onset+6400.0/24000, 512) > 0, "Missing crossfade at release");
    require(process(0, onset+6912.0/24000, 512) < .001f, "Pad stayed active after release");
    fx.clearPerformanceFocus();

    std::stringstream saved;
    fx.writePerformanceState(saved);
    std::string tag;
    saved >> tag;
    require(tag == "PERFORMANCE_INSERTS_V1", "No state in host project section");
    std::vector<ExternalFx::SavedChunk> chunks;
    require(ExternalFx::readPerformanceState(saved, chunks) && chunks.size() == 3, "Track and master chunks did not round-trip");
    require(chunks[0].bytes != chunks[1].bytes, "Patterns were shared across insert instances");
    {
        std::istringstream malformed("1 0 0 1450394672 0x");
        std::vector<ExternalFx::SavedChunk> invalid;
        require(!ExternalFx::readPerformanceState(malformed, invalid), "Malformed chunk accepted");
    }

    fx.prepareRacks(types, 1);
    process(0, 1.0, 8192);
    require(process(0, 4*128+.375, 1024) > 1, "Stop generation lost the recorded pattern");
    fx.restorePerformanceState({});
    fx.prepareRacks(types, 2);
    process(0, 1.0, 8192);
    require(process(0, 4*128+.375, 1024) < .001f, "New project inherited the recorded pattern");
    fx.restorePerformanceState(std::move(chunks));
    fx.prepareRacks(types, 3);
    process(0, 1.0, 8192);
    process(1, 1.0, 8192);
    require(process(0, 4*128+.375, 1024) > 1, "Saved pattern missing after rack restore");
    require(process(1, 4*128+.375, 1024) < .001f, "Second rack inherited the saved pattern");
    std::cout << "PASS: ARM64 load, simultaneous captured pads/releases, arrangement metadata, bar-129 PPQ playback, stop, master/track chunks and independent racks.\n";
}
