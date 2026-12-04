#include "opensampl/arranger_advanced_fx.h"
#include "opensampl/arranger_routing.h"
#include <cassert>

namespace {
struct ShortDelay {
    static constexpr unsigned length = 16384;
    std::array<float, length> left {}, right {};
    unsigned cursor = 0;
};

void checkDelay() {
    using namespace opensampl_fx;
    constexpr float rate = 8000.f;
    constexpr float bpm = 120.f;
    ShortDelay scratch;
    AdvancedInsert fx;
    fx.prepareDelay();
    auto knobs = defaultAdvancedControls(arrangerVocalDelayEffect);
    knobs[0] = 0.f;
    knobs[4] = .5f;
    for (size_t division = 0; division < vocalDelayDivisions.size(); ++division) {
        fx.configure(0, rate, bpm, 0.f, {});
        const float control = (float(division) + .5f) / float(vocalDelayDivisions.size());
        fx.configure(arrangerVocalDelayEffect, rate, bpm, control, knobs);
        const float delay = vocalDelayDivisions[division].quarterNotes * 60.f / bpm * rate;
        int first = -1;
        for (int sample = 0; sample <= int(delay) + 8; ++sample) {
            float left = sample == 0 ? .5f : 0.f, right = left;
            fx.process(left, right, scratch);
            assert(std::isfinite(left) && left == right);
            if (first < 0 && std::abs(left) > .01f) first = sample;
        }
        assert(first >= int(delay) && first <= int(delay) + 1);
    }

    fx.configure(0, rate, bpm, 0.f, {});
    knobs[1] = 0.f;
    knobs[2] = 1.f;
    constexpr float freeControl = .1f;
    fx.configure(arrangerVocalDelayEffect, rate, bpm, freeControl, knobs);
    const float delay = freeDelaySeconds(freeControl) * rate;
    std::array<int, 2> first {{-1,-1}};
    for (int sample = 0; sample <= int(delay * 1.5f) + 8; ++sample) {
        float left = sample == 0 ? .5f : 0.f, right = left;
        fx.process(left, right, scratch);
        if (first[0] < 0 && std::abs(left) > .01f) first[0] = sample;
        if (first[1] < 0 && std::abs(right) > .01f) first[1] = sample;
    }
    assert(std::abs(float(first[0]) - delay) <= 1.f);
    assert(std::abs(float(first[1]) - delay * 1.5f) <= 1.f);
}

void checkEffects() {
    using namespace opensampl_fx;
    constexpr float rate = 44100.f;
    for (int type = arrangerFlangerEffect; type <= arrangerTapeEffect; ++type) {
        if (type == arrangerVocalDelayEffect) continue;
        AdvancedInsert fx;
        ShortDelay scratch;
        fx.configure(type, rate, 120.f, .75f, defaultAdvancedControls(type));
        double changed = 0., produced = 0.;
        for (int i = 0; i < int(rate); ++i) {
            float original = .25f * std::sin(6.2831853f * 230.f * float(i) / rate);
            float left = original, right = original;
            fx.process(left, right, scratch);
            assert(std::isfinite(left) && std::isfinite(right));
            assert(std::abs(left) <= 2.f && std::abs(right) <= 2.f);
            changed += std::abs(left - original);
            produced += std::abs(left);
        }
        assert(changed > 1. && produced > 1.);
    }
}
void checkTape() {
    using namespace opensampl_fx;
    constexpr float rate = 44100.f;
    auto clean = defaultAdvancedControls(arrangerTapeEffect);
    clean[0] = clean[1] = clean[2] = clean[3] = 0.f;
    auto wobble = clean, flutter = clean, crackle = clean, hiss = clean;
    wobble[0] = 1.f;
    flutter[1] = 1.f;
    crackle[2] = 1.f;
    hiss[3] = 1.f;
    std::array<AdvancedInsert, 5> machines;
    std::array<ShortDelay, 5> scratch {};
    const AdvancedControls settings[] = {clean, wobble, flutter, crackle, hiss};
    for (size_t fx = 0; fx < machines.size(); ++fx)
        machines[fx].configure(arrangerTapeEffect, rate, 120.f, tapeDefaultDrive, settings[fx]);

    for (int i = 0; i < 1024; ++i) {
        float left = .31f, right = -.17f;
        machines[0].process(left, right, scratch[0], 0.f);
        assert(left == .31f && right == -.17f);
    }
    double wowDifference = 0., flutterDifference = 0., noiseEnergy = 0., hissEnergy = 0.;
    for (int i = 0; i < int(2.f * rate); ++i) {
        std::array<float, 5> left {};
        for (size_t fx = 0; fx < machines.size(); ++fx) {
            left[fx] = i < int(rate) ? .28f * std::sin(2.f * 3.14159265f * 440.f * float(i) / rate) : 0.f;
            float right = left[fx];
            machines[fx].process(left[fx], right, scratch[fx]);
            assert(std::isfinite(left[fx]) && std::isfinite(right) && std::abs(left[fx]) < .7f);
        }
        if (i > 1400 && i < int(rate)) {
            wowDifference += std::abs(left[1] - left[0]);
            flutterDifference += std::abs(left[2] - left[0]);
        }
        if (i > int(rate) + 4096) {
            assert(std::abs(left[0]) < 1.e-7f);
            noiseEnergy += std::abs(left[3]);
            hissEnergy += std::abs(left[4]);
        }
    }
    assert(wowDifference > 5. && flutterDifference > 5.);
    assert(noiseEnergy > .05 && hissEnergy > .5);
    assert(machines[0].tapeReelFrames() > rate);
    assert(tapeSpeedIndex(0.f) == 0 && tapeSpeedIndex(.5f) == 1 && tapeSpeedIndex(1.f) == 2);
}

void checkBusRouting() {
    using namespace opensampl_routing;
    Routing routing;
    for (int ch = 0; ch <= lastMixerChannel; ++ch) assert(channelAt(position(ch)) == ch);
    for (int bus = 0; bus < buses; ++bus)
        assert(fxIndex(firstMixerBus + bus) == legacyFxChannels + size_t(bus));
    routing.update();
    assert(!routing.active && routing.sourceEnabled[0]);

    routing.output[0] = 8;
    routing.sends[0] = {{.5f, .25f, .125f, .0625f}};
    routing.sends[tracks + 7][3] = .5f;
    routing.bus[7].gain = .5f;
    routing.bus[subs].hasEffects = true;
    routing.bus[subs + 1].hasEffects = true;
    routing.bus[subs + 3].hasEffects = true;
    routing.update();
    assert(routing.active);
    const auto doubleReturn = [](size_t bus, float& l, float& r) {
        assert(bus >= subs);
        l *= 2.f;
        r *= 2.f;
    };
    Frame frame;
    frame.addTrack(routing, 0, 1.f, .5f);
    assert(frame.master.l == 0.f && frame.bus[7].l == 1.f);
    frame.finish(routing, doubleReturn);
    // Sub fader .5; return 3 has no insert and must not duplicate its dry send.
    assert(frame.master.l == 2.625f && frame.master.r == 1.3125f);

    routing.bus[subs + 1].solo = true;
    routing.update();
    frame = {};
    frame.addTrack(routing, 0, 1.f, .5f);
    frame.finish(routing, doubleReturn);
    assert(frame.master.l == .5f && frame.master.r == .25f);
    routing.trackMute[0] = true;
    routing.update();
    frame = {};
    frame.addTrack(routing, 0, 1.f, .5f);
    frame.finish(routing, doubleReturn);
    assert(frame.master.l == 0.f && frame.master.r == 0.f);

    // Keep processing buses with effects after their inputs go silent.
    routing.bus[subs + 1].solo = false;
    routing.bus[7].hasEffects = true;
    routing.update();
    frame = {};
    frame.finish(routing, [](size_t bus, float& l, float& r) {
        assert(l == 0.f || bus == subs + 3);
        if (bus == 7) l = 1.f;
        else if (bus == subs + 3) r = 1.f;
    });
    assert(frame.master.l == .75f && frame.master.r == 1.f);
}

void checkUsbOutputs() {
    using namespace opensampl_routing;
    Routing routing;
    for (int out = 0; out < usbOutputs; ++out) routing.output[size_t(out)] = subs + out + 1;
    routing.output[16] = lastOutput;
    routing.sends[0][0] = .5f;
    routing.bus[subs].hasEffects = true;
    routing.update();
    assert(routing.hasUsbRoutes && routing.active);
    Frame frame;
    for (int out = 0; out < usbOutputs; ++out) frame.addTrack(routing, size_t(out), float(out + 1), 0.f);
    frame.addTrack(routing, 16, .5f, .5f);
    assert(frame.master.l == 0.f && frame.master.r == 0.f);
    assert(frame.usb.front() == .5f && frame.usb.back() == 8.5f);
    for (int out = 1; out < usbOutputs - 1; ++out) assert(frame.usb[size_t(out)] == .5f * (out + 1));
    frame.finish(routing, [](size_t, float&, float&) {});
    assert(frame.master.l == .5f && frame.master.r == 0.f); // Return send still reaches Master.

    routing.trackMute[0] = true;
    routing.trackSolo[15] = true;
    routing.update();
    frame = {};
    frame.addTrack(routing, 0, 1.f, 1.f);
    frame.addTrack(routing, 15, .25f, .75f);
    frame.addTrack(routing, 16, 1.f, 1.f);
    assert(frame.usb.front() == 0.f && frame.usb.back() == .5f);
}

void checkNoiseSuppressor() {
    using namespace opensampl_fx;
    constexpr int rate = 44100;
    ShortDelay scratch;
    AdvancedInsert fx;
    fx.configure(arrangerNoiseSuppressorEffect, rate, 120.f, 0.f, {});
    float left = .25f, right = -.25f;
    fx.process(left, right, scratch);
    assert(left == .25f && right == -.25f);
    fx.configure(arrangerNoiseSuppressorEffect, rate, 120.f, 1.f, {});
    uint32_t random = 91;
    double inputPower = 0., outputPower = 0., voiced = 0., expected = 0.;
    for (int i = 0; i < 2 * rate; ++i) {
        random = 1664525u * random + 1013904223u;
        const float noise = float((double(random) / 4294967295. - .5) * .022);
        const float tone = float(std::sin(6.28318530718 * 220. * i / rate));
        left = right = noise + (i < rate ? 0.f : .14f * tone);
        fx.process(left, right, scratch);
        assert(std::isfinite(left) && left == right);
        if (i >= rate / 2 && i < rate) {
            inputPower += noise * noise;
            outputPower += left * left;
        }
        if (i >= rate + rate / 4) {
            voiced += left * tone;
            expected += .14f * tone * tone;
        }
    }
    assert(outputPower < .1 * inputPower);
    assert(std::abs(voiced / expected - 1.) < .1);
}

}

int main() {
    checkDelay();
    checkEffects();
    checkNoiseSuppressor();
    checkTape();
    checkBusRouting();
    checkUsbOutputs();
}
