// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/external_knob_fx.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace fx = opensampl_knob_fx;
using Host = fx::ExternalFx;
constexpr int uid = 0x4d785364; // MxSd, the SDK Stereo Delay example.
constexpr int frames = 128;

void require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(1);
    }
}

template<class Process>
float dryLevel(Process process) {
    std::array<float, frames> left, right;
    for (int i = 0; i < 32; ++i) {
        left.fill(1.f);
        right.fill(1.f);
        process(left, right);
    }
    return left.back();
}

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    const juce::File card(argv[1]);
    const auto source = card.getChildFile("VST2 Plugins");
    const juce::TemporaryFile refreshedCard;
    const auto root = refreshedCard.getFile();
    require(root.createDirectory().wasOk(), "Could not create a card fixture");
    Host host;
    host.scan(root, 48000, frames);
    const auto id = fx::externalBase + uid;
    Host::RackTypes existingTypes {};
    existingTypes[0][0] = uid;
    host.prepareRacks(existingTypes, 0);
    require(!host.rackInsert(host.rackState().get(), 0, 0, uid).process, "Empty card unexpectedly loaded the effect");
    require(source.copyDirectoryTo(root.getChildFile("VST2 Plugins")), "Could not copy the SDK fixture");
    require(host.refreshEffects(root) == 1, "Catalog refresh did not discover the new effect");
    require(host.refreshEffects(root) == 0, "A second refresh reopened the same effect");
    host.prepareRacks(existingTypes, 0);
    require(host.rackInsert(host.rackState().get(), 0, 0, uid).process, "Existing insert did not resolve after catalog refresh");
    require(host.step(fx::Count - 1, 1) == id && host.step(id, 1) == fx::Off,
            "Stereo Delay is missing from KnobFX");
    require(host.stepInsert(opensampl_fx::arrangerEffectCount - 1, 1) == uid,
            "Stereo Delay is missing from mixer inserts");

    Host::InsertParameterStorage stored {};
    require(!Host::readInsertParameters(stored).edited, "Untouched parameters should use program defaults");
    const SurfaceInput knob {SurfaceInput::Kind::Control, uint8_t(SurfaceControl::K2), false, 127};
    require(host.handleMappedKnob(uid, stored, knob, false), "Primary mapping did not consume K2");
    const auto edited = Host::readInsertParameters(stored);
    require(edited.edited && edited.values[1] == 1.f && edited.values[3] == 1.f,
            "Controls mapped to one parameter did not stay in sync");
    const SurfaceInput shiftKnob {SurfaceInput::Kind::Control, uint8_t(SurfaceControl::K1), false, 0};
    require(host.handleMappedKnob(uid, stored, shiftKnob, true) &&
            Host::readInsertParameters(stored).values[1] == 0.f,
            "Shift mapping did not edit the shared parameter");

    Host::RackTypes types {};
    types[0][0] = uid;
    types[1][0] = uid;
    types[Host::firstPad][0] = uid;
    types[Host::masterRack][0] = uid;
    host.prepareRacks(types, 0);
    const auto renderRack = [&](size_t track, const Host::InsertParameters& parameters) {
        const auto state = host.rackState();
        const auto slot = host.rackInsert(state.get(), track, 0, uid, &parameters);
        require(slot.process != nullptr, "Could not prepare the rack");
        return dryLevel([&](auto& l, auto& r) {
            for (int i = 0; i < frames; ++i) slot.process(slot.context, l[i], r[i], 1.f, 120.f, true);
        });
    };
    const Host::InsertParameters defaults;
    require(renderRack(0, edited) < .03f, "Track did not apply the edited wet mix");
    const auto defaultLevel = renderRack(1, defaults);
    require(defaultLevel > .60f && defaultLevel < .70f, "A second track did not retain factory defaults");
    require(renderRack(Host::firstPad, edited) < .03f, "Pad did not apply the edited wet mix");
    host.prepareRacks(types, 1);
    require(renderRack(0, edited) < .03f, "Edited parameters did not survive a rack rebuild");

    Host::Inserts inserts {};
    inserts[0] = {uid, 1.f, edited};
    require(dryLevel([&](auto& l, auto& r) {
        host.process(inserts, l.data(), r.data(), frames, 120.f, true);
    }) < .03f, "Master did not apply the edited wet mix");

    std::array<fx::Setting, fx::knobCount> knobs {};
    knobs[0] = {id, fx::master, 0};
    auto renderKnobFx = [&] {
        return dryLevel([&](auto& l, auto& r) { host.process(knobs, l.data(), r.data(), frames, 120.f, true); });
    };
    require(renderKnobFx() == 1.f, "KnobFX at zero was not dry");
    knobs[0].amount = 127;
    const float wet = renderKnobFx();
    require(wet > .60f && wet < .70f, "KnobFX full mix did not render the factory delay");
    Host::resetInsertParameters(stored);
    require(!Host::readInsertParameters(stored).edited, "Replacement insert inherited the old settings");
    require(root.deleteRecursively(), "Could not remove the temporary card fixture");
    std::puts("SDK Stereo Delay passed catalog refresh, catalog, six-knob mapping, track/pad/master DSP, rack rebuild and KnobFX mix checks");
}
