// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/external_knob_fx.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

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

// Run with --stutterz <card> using the ARM64 Stutterz 0.2.0 bundle.
void verifyStutterz(const juce::File& card) {
    constexpr auto id = fx::externalBase + 0x5374747a; // Sttz
    Host host;
    host.scan(card, 44100, frames);
    require(host.hasKnobFxParameters(id), "Stutterz manifest or mapping did not load");
    std::array<fx::Setting, fx::knobCount> settings {};
    settings[0] = {id, fx::master, 0};
    std::array<Host::KnobParameters, fx::knobCount> parameters {};
    const SurfaceInput size {SurfaceInput::Kind::Control, uint8_t(SurfaceControl::K1), false, 0};
    const SurfaceInput mix {SurfaceInput::Kind::Control, uint8_t(SurfaceControl::K2), false, 127};
    const SurfaceInput octave {SurfaceInput::Kind::Control, uint8_t(SurfaceControl::K2), false, 64};
    host.editKnobFxParameter(id, parameters[0], size, false);
    host.editKnobFxParameter(id, parameters[0], mix, false);
    host.editKnobFxParameter(id, parameters[0], octave, true);
    const auto edits = parameters[0].read(id);
    require(edits.edited && edits.values[0] == 0.f && edits.values[1] == 1.f &&
            edits.values[4] == 64.f / 127.f && !parameters[1].read(id).edited &&
            !parameters[0].read(fx::externalBase + uid).edited,
            "Parameter banks, knob isolation or plugin isolation failed");

    for (int turn = 0; turn < 5; ++turn) {
        double output = 0;
        for (int block = 0; block < 420; ++block) {
            const bool wet = block >= 30 && block < 120;
            const bool burst = block >= 14 && block < 26;
            settings[0].amount = wet ? 127 : 0;
            std::array<float, frames> left {}, right {};
            if (burst)
                for (int frame = 0; frame < frames; ++frame)
                    left[frame] = right[frame] = .45f * std::sin((block * frames + frame) * (.081f + turn * .004f));
            const auto input = left;
            host.process(settings, parameters, left.data(), right.data(), frames, 120.f, false);
            if (burst) require(left == input && right == input, "Zero mix changed the dry input");
            if (wet) for (const auto value : left) output += std::abs(value);
        }
        require(output > 1.0, "Stutterz missed a transient while the performance mix was dry");
    }
    // The second instance starts without a capture. A quiet sustained input is
    // audible on its own but stays below Stutterz's onset threshold.
    settings[0] = {};
    settings[1] = {id, fx::master, 127};
    auto shortCapture = edits;
    shortCapture.values[3] = 0.f;
    parameters[1].store(id, shortCapture);
    double beforeCaptureError = 0.0, afterCaptureError = 0.0;
    float capturePeak = 0.f;
    for (int block = 0; block < 520; ++block) {
        const bool burst = block >= 200 && block < 220;
        std::array<float, frames> left, right;
        for (int frame = 0; frame < frames; ++frame)
            left[frame] = right[frame] = (burst ? .45f : .002f) * std::sin((block * frames + frame) * .081f);
        const auto input = left;
        host.process(settings, parameters, left.data(), right.data(), frames, 120.f, false);
        for (int frame = 0; frame < frames; ++frame) {
            if (block >= 100 && block < 195) beforeCaptureError += std::abs(left[frame] - input[frame]);
            if (block >= 226 && block < 245) capturePeak = std::max(capturePeak, std::abs(left[frame]));
            if (block >= 460) afterCaptureError += std::abs(left[frame] - input[frame]);
        }
    }
    require(beforeCaptureError < .01, "Stutterz at full wet muted input while waiting for an onset");
    require(capturePeak > .05f, "The dry fallback masked Stutterz once the capture was available");
    require(afterCaptureError < .01, "Stutterz at full wet muted input after the capture expired");

    // Use a held loud capture, then turn the live knob down and back up
    // over a different input that's too quiet to trip automatic onset.
    settings[1] = {};
    settings[2] = {id, fx::master, 127};
    auto heldCapture = edits;
    heldCapture.values[3] = 1.f;
    parameters[2].store(id, heldCapture);
    float previousPeak = 0.f, newPeak = 0.f;
    for (int block = 0; block < 800; ++block) {
        const bool firstSource = block >= 24 && block < 105;
        const bool nextSource = block >= 370 && block < 545;
        settings[2].amount = block >= 345 && block < 430 ? 0 : 127;
        std::array<float, frames> left, right;
        for (int frame = 0; frame < frames; ++frame) {
            const int sample = block * frames + frame;
            left[frame] = right[frame] = firstSource ? .45f * std::sin(.057f * sample) :
                nextSource ? .003f * std::sin(.114f * sample) : 0.f;
        }
        host.process(settings, parameters, left.data(), right.data(), frames, 120.f, false);
        for (const auto value : left) {
            if (block >= 270 && block < 330) previousPeak = std::max(previousPeak, std::abs(value));
            if (block >= 650 && block < 790) newPeak = std::max(newPeak, std::abs(value));
        }
    }
    require(previousPeak > .05f, "Stutterz did not hold the original loud capture");
    require(newPeak < .02f, "Raising the knob brought back the previous capture");
    require(newPeak > .0005f, "Raising the knob did not capture the new input");

    for (int turn = 0; turn < 5; ++turn) {
        // Alternate two audible inputs below the plugin's auto-onset threshold.
        // The previous capture differs enough in level to detect a stale loop.
        const float level = turn % 2 == 0 ? .008f : .002f;
        float repeatedPeak = 0.f;
        for (int block = 0; block < 300; ++block) {
            settings[2].amount = block < 65 ? 0 : 127;
            const bool signal = block >= 36 && block < 133;
            std::array<float, frames> left {}, right {};
            if (signal)
                for (int frame = 0; frame < frames; ++frame)
                    left[frame] = right[frame] = level * std::sin(.114f * (block * frames + frame));
            host.process(settings, parameters, left.data(), right.data(), frames, 120.f, false);
            if (block >= 230)
                for (const auto value : left) repeatedPeak = std::max(repeatedPeak, std::abs(value));
        }
        require(repeatedPeak > .65f * level && repeatedPeak < 2.2f * level,
                "Repeated live knob turns did not capture each new input");
    }

    parameters[0].store(id, {});
    require(!parameters[0].read(id).edited, "Restoring defaults retained edited parameters");
    std::puts("Stutterz passed parameter banks, dry-to-wet captures, full-mix gaps, and repeated retriggers");
}

int main(int argc, char** argv) {
    if (argc == 3 && std::strcmp(argv[1], "--stutterz") == 0) {
        verifyStutterz(juce::File(argv[2]));
        return 0;
    }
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
    std::array<Host::KnobParameters, fx::knobCount> parameters {};
    auto renderKnobFx = [&] {
        return dryLevel([&](auto& l, auto& r) {
            host.process(knobs, parameters, l.data(), r.data(), frames, 120.f, true);
        });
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
