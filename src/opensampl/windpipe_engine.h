// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "opensampl/wavetable_synth.h"
#include <cstdint>

namespace opensampl_windpipe {

enum class Target { Air, Edge, Pitch, Level };

struct Patch {
    const opensampl_wavetable::Bank* bank = nullptr;
    float air = 0.f, body = 0.f, edge = 0.f;
    float vibrato = 0.f, vibratoHz = 5.f, bend = 0.f;
    float buzz = 0.f, flutter = 0.f, drone = 0.f;
    float lfoHz = .15f, lfoDepth = 0.f;
    Target lfoTarget = Target::Air;
    float bloom = 0.f, drift = 0.f, doubleMix = 0.f;
    float chiff = 0.f, reed = 0.f, swell = 0.f;
};

inline float attack(float value) { return .004f + .24f * value * value; }
inline float release(float value) { return .018f + .70f * value * value; }
inline float vibratoRate(float value) { return 2.f + 7.f * value; }

inline float lfoRate(float value) { return .15f + 17.85f * value * value; }
inline Target lfoTarget(float value) { return Target(std::clamp(int(value * 4.f), 0, 3)); }
inline constexpr const char* targetNames[] {"Air", "Edge", "Pitch", "Level"};

struct Voice {
    float phase = 0.f, vibratoPhase = 0.f, noiseLow = 0.f, noiseHigh = 0.f;
    float onset = 1.f, vibratoFade = 0.f, lfoPhase = 0.f, flutterPhase = 0.f;
    bool droneHalf = false;
    float bloomPhase = 0.f, doublePhase = 0.f, driftPhase = 0.f;
    uint32_t random = 1;

    float next(const Patch& patch, float step, float inverseRate) {
        const auto sine = [&](float cycle) { return patch.bank->sample(0, cycle, 0.f); };
        float air = patch.air, edge = patch.edge, level = 1.f;
        float offset = patch.vibrato * .026f * vibratoFade * sine(vibratoPhase) +
                       patch.bend * .11f * onset;
        const bool expressive = patch.bloom + patch.drift + patch.doubleMix + patch.chiff + patch.reed + patch.swell > 0.f;
        if (expressive) {
            const float breathLine = sine(driftPhase);
            const float bloom = patch.bloom * bloomPhase;
            air = std::clamp(air + .32f * patch.drift * breathLine, 0.f, 1.f);
            edge = std::clamp(edge * (1.f - .65f * patch.bloom) + .60f * bloom, 0.f, 1.f);
            offset += .011f * patch.drift * breathLine;
            level *= (1.f - .37f * patch.swell * (1.f - bloomPhase)) *
                     (1.f + .16f * patch.drift * breathLine);
            bloomPhase += (1.f - bloomPhase) * 9.f * inverseRate;
            driftPhase += (1.18f + .34f * patch.drift) * inverseRate;
            if (driftPhase >= 1.f) driftPhase -= 1.f;
        }
        if (patch.lfoDepth > 0.f) {
            const float modulation = sine(lfoPhase) * patch.lfoDepth;
            switch (patch.lfoTarget) {
                case Target::Air: air = std::clamp(air + .6f * modulation, 0.f, 1.f); break;
                case Target::Edge: edge = std::clamp(edge + .7f * modulation, 0.f, 1.f); break;
                case Target::Pitch: offset += .055f * modulation; break;
                case Target::Level: level -= .45f * (patch.lfoDepth - modulation); break;
            }
            lfoPhase += patch.lfoHz * inverseRate;
            if (lfoPhase >= 1.f) lfoPhase -= 1.f;
        }
        if (patch.flutter > 0.f) {
            level *= 1.f - patch.flutter * .26f * (1.f - sine(flutterPhase));
            flutterPhase += 23.f * inverseRate;
            if (flutterPhase >= 1.f) flutterPhase -= 1.f;
        }
        const float tunedStep = std::min(.48f, step * (1.f + offset));
        phase += tunedStep;
        if (phase >= 1.f) {
            phase -= 1.f;
            droneHalf = !droneHalf;
        }
        vibratoPhase += patch.vibratoHz * inverseRate;
        if (vibratoPhase >= 1.f) vibratoPhase -= 1.f;
        onset *= 1.f - 24.f * inverseRate;
        vibratoFade += (1.f - vibratoFade) * 5.f * inverseRate;

        const float fundamental = sine(phase);
        const float cosine = sine(phase < .75f ? phase + .25f : phase - .75f);
        const float second = 2.f * fundamental * cosine;
        const float third = 2.f * second * cosine - fundamental;
        const float fourth = 2.f * third * cosine - second;
        const float secondGain = std::clamp(2.f - tunedStep * 8.f, 0.f, 1.f);
        const float thirdGain = std::clamp(2.f - tunedStep * 12.f, 0.f, 1.f);
        const float fourthGain = std::clamp(2.f - tunedStep * 16.f, 0.f, 1.f);

        float breath = 0.f;
        if (air > 0.f || patch.chiff > 0.f) {
            random ^= random << 13;
            random ^= random >> 17;
            random ^= random << 5;
            const float noise = float(random >> 8) * (2.f / 16777216.f) - 1.f;
            noiseLow += .075f * (noise - noiseLow);
            noiseHigh += .33f * (noise - noiseHigh);
            breath = (noiseHigh - noiseLow) * air * (.27f + .92f * onset) *
                     (.82f + .18f * fundamental);
            breath += (noise - noiseHigh) * patch.chiff * .65f * onset * onset;
        }
        float tone = .76f * fundamental + .30f * patch.body * secondGain * second -
                     .37f * edge * thirdGain * third +
                     .15f * edge * patch.body * fourthGain * fourth + breath;
        if (patch.buzz > 0.f) {
            const float fifth = 2.f * fourth * cosine - third;
            const float seventh = (4.f * cosine * cosine - 2.f) * fifth - third;
            tone += patch.buzz * (.26f * std::clamp(2.f - tunedStep * 20.f, 0.f, 1.f) * fifth +
                                  .17f * std::clamp(2.f - tunedStep * 28.f, 0.f, 1.f) * seventh);
        }
        if (patch.drone > 0.f)
            tone += .40f * patch.drone * sine(.5f * phase + (droneHalf ? .5f : 0.f));
        if (patch.reed > 0.f) {
            const float transient = .16f + .58f * onset + .30f * bloomPhase;
            tone += patch.reed * transient * (.38f * second * secondGain + .24f * fourth * fourthGain);
        }
        if (patch.doubleMix > 0.f) {
            doublePhase += std::min(.49f, tunedStep * 1.007f);
            if (doublePhase >= 1.f) doublePhase -= 1.f;
            const float companion = sine(doublePhase);
            tone = tone * (1.f - .23f * patch.doubleMix) + .36f * patch.doubleMix * companion;
        }
        return level * tone;
    }
};

} // namespace opensampl_windpipe
