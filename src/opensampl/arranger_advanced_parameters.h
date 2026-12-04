// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "opensampl/shared_fx_catalog.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace opensampl_fx {
inline int bitcrusherBits(float amount) noexcept { return 16 - int(amount * 12.f); }
inline int bitcrusherHold(float amount) noexcept { return 1 + int(amount * amount * 95.f); }
inline constexpr size_t multibandBandCount = 4;
inline constexpr size_t advancedControlCount = 10;
using AdvancedControls = std::array<float, advancedControlCount>;

inline constexpr bool isAdvancedArrangerEffect(int type) noexcept {
    return type >= arrangerFlangerEffect && type <= arrangerSpringReverbEffect;
}

inline constexpr std::array<const char*, 4> ampCabinetNames {{
    "Tweed 1x12", "Silver 2x12", "Red Stack 4x12", "Rust 2x10"
}};
inline int ampCabinet(float value) noexcept {
    return std::clamp(int(value * ampCabinetNames.size()), 0, int(ampCabinetNames.size()) - 1);
}

inline float filterFrequency(float amount) noexcept { return 35.f * std::exp2(amount * 8.4f); }
inline float ringFrequency(float amount) noexcept { return 15.f * std::exp2(amount * 7.f); }
inline float expanderThreshold(float amount) noexcept { return -72.f + 66.f * amount; }

inline constexpr bool isAdvancedDelay(int type) noexcept {
    return type == arrangerVocalDelayEffect || type == arrangerPingPongEffect;
}
inline constexpr bool needsAdvancedHistory(int type) noexcept {
    return isAdvancedDelay(type) || type == arrangerBeatRepeatEffect || type == arrangerConvolutionEffect;
}
inline constexpr std::array<const char*, 4> convolutionRooms {{"BOX", "STUDIO", "CHAMBER", "HALL"}};
inline constexpr std::array<float, 4> convolutionDurations {{.15f, .31f, .61f, 1.16f}};
inline int convolutionRoom(float value) noexcept { return std::clamp(int(value * 4.f), 0, 3); }
inline int sidechainTrack(float value) noexcept { return std::clamp(int(value * 32.f), 0, 31); }
inline int pitchShiftInterval(float value) noexcept {
    return std::clamp(int(std::round((value - .5f) * 48.f)), -24, 24);
}
inline int harmonyInterval(float value) noexcept {
    return std::clamp(int(std::round((value - .5f) * 24.f)), -12, 12);
}

struct DelayDivision { const char* label; float quarterNotes; };
inline constexpr std::array<DelayDivision, 20> vocalDelayDivisions {{
    {"1/32", .125f}, {"1/16T", 1.f/6.f}, {"1/32D", .1875f},
    {"1/16", .25f}, {"1/8T", 1.f/3.f}, {"1/16D", .375f},
    {"1/8", .5f}, {"1/4T", 2.f/3.f}, {"1/8D", .75f},
    {"1/4", 1.f}, {"2/4T", 4.f/3.f}, {"1/4D", 1.5f},
    {"2/4", 2.f}, {"5/8", 2.5f}, {"3/4", 3.f}, {"7/8", 3.5f},
    {"4/4", 4.f}, {"5/4", 5.f}, {"6/4", 6.f}, {"8/4", 8.f}
}};
inline const DelayDivision& delayDivision(float value) noexcept {
    const auto count = int(vocalDelayDivisions.size());
    return vocalDelayDivisions[size_t(std::clamp(int(value * count), 0, count - 1))];
}
inline float freeDelaySeconds(float value) noexcept { return .005f + 3.995f * value * value; }
inline float delayHighPass(float value) noexcept { return 30.f + 1170.f * value * value; }
inline float delayDampFrequency(float value) noexcept { return 900.f + 15100.f * (1.f - value) * (1.f - value); }
inline float delayResonanceFrequency(float value) noexcept { return 150.f + 5850.f * value * value; }
inline float modulationRate(float value) noexcept { return .08f + 13.92f * value * value; }
inline float lowCrossover(float value) noexcept { return 70.f + 530.f * value * value; }
inline float highCrossover(float value) noexcept { return 800.f + 7200.f * value * value; }

inline AdvancedControls defaultAdvancedControls(int type) noexcept {
    if (type == arrangerSpringReverbEffect) return {.55f, .65f};
    if (type == arrangerNoiseSuppressorEffect) return {};
    if (type == arrangerSidechainEffect) return {0.f, .45f, .16f, .39f};
    if (type == arrangerConvolutionEffect) return {.1f, .48f, .75f};
    if (type == arrangerBeatRepeatEffect) return {.8f, 0.f};
    if (type == arrangerPingPongEffect) return {.40f, 1.f, .5f, .24f, .5f, .36f, 0.f, .45f};
    if (type == arrangerPitchShiftEffect) return {.45f};
    if (type == arrangerHarmonizerEffect) return {.5f + 7.f / 24.f, .65f, .75f};
    if (type == arrangerVibratoEffect) return {.44f, .5f};
    if (type == arrangerDoublerEffect) return {.24f, .85f};
    if (type == arrangerVolumeShapeEffect) return {.5f, .5f, .25f};
    if (type == arrangerUtilityEffect) return {0.f, 0.f, .5f};
    if (type == arrangerExpanderEffect) return {.33f, .24f, .42f};
    if (type == arrangerNotchEffect || type == arrangerBandPassEffect) return {.35f};
    if (type == arrangerAutoFilterEffect) return {.22f, .25f, .34f};
    if (type == arrangerRingModEffect) return {.5f};
    if (type == arrangerRotaryEffect) return {.65f, .70f, .50f};
    if (type == arrangerAmpEffect) return {0.f, .5f, .5f, .5f};
    if (type == arrangerVocalDelayEffect) return {.30f, 1.f, .5f, .25f, .65f, .40f, 0.f, .45f, 0.f, 0.f};
    if (type == arrangerTapeEffect) return {.20f, .16f, .08f, 0.f, .75f, .5f, .5f};
    if (type == arrangerMultibandEffect) return {.58f, .58f, .58f, .28f, .28f, .28f, .52f, .55f, .22f, .28f};
    if (type == arrangerTransientEffect) return {.5f, .5f};
    if (type == arrangerBitcrusherEffect) return {.35f};
    return {.2f, .2f, .7f};
}

inline int advancedParameterCount(int type) noexcept {
    switch (type) {
        case arrangerSpringReverbEffect: return 4;
        case arrangerNoiseSuppressorEffect: return 2;
        case arrangerTapeEffect: return 9;
        case arrangerAmpEffect: return 6;
        case arrangerPitchShiftEffect: return 3;
        case arrangerBeatRepeatEffect: return 4;
        case arrangerConvolutionEffect: return 5;
        case arrangerSidechainEffect: return 6;
        case arrangerHarmonizerEffect: return 5;
        case arrangerPingPongEffect: return 10;
        case arrangerVibratoEffect:
        case arrangerDoublerEffect: return 4;
        case arrangerVolumeShapeEffect:
        case arrangerRotaryEffect:
        case arrangerUtilityEffect:
        case arrangerExpanderEffect:
        case arrangerAutoFilterEffect: return 5;
        case arrangerNotchEffect:
        case arrangerBandPassEffect:
        case arrangerRingModEffect: return 3;
        case arrangerVocalDelayEffect: return 10;
        case arrangerMultibandEffect: return 12;
        case arrangerBitcrusherEffect: return 3;
        case arrangerTransientEffect:
        case arrangerTremoloEffect: return 4;
        case arrangerChorusEffect:
        case arrangerFlangerEffect:
        case arrangerPhaserEffect: return 5;
        default: return 2;
    }
}
inline const char* advancedParameterLabel(int type, int parameter) noexcept {
    static constexpr const char* utility[] = {"TRIM", "MIX", "POLARITY", "MONO", "MID/SIDE"};
    static constexpr const char* expander[] = {"THRESHOLD", "MIX", "RATIO", "ATTACK", "RELEASE"};
    static constexpr const char* filter[] = {"FREQUENCY", "MIX", "Q", "LFO RATE", "LFO DEPTH"};
    static constexpr const char* ring[] = {"FREQUENCY", "MIX", "STEREO PHASE"};
    static constexpr const char* sidechain[] = {"THRESHOLD", "MIX", "SOURCE", "RATIO", "ATTACK", "RELEASE"};
    static constexpr const char* convolution[] = {"ROOM", "MIX", "PREDELAY", "DAMP", "WIDTH"};
    static constexpr const char* repeat[] = {"DIVISION", "MIX", "GATE", "HOLD"};
    static constexpr const char* shift[] = {"SEMITONES", "MIX", "WINDOW"};
    static constexpr const char* harmony[] = {"VOICE 1", "MIX", "VOICE 2", "BLEND", "WIDTH"};
    static constexpr const char* pingPong[] = {"TIME", "MIX", "FEEDBACK", "SYNC", "RATIO", "HPF",
        "WIDTH", "DAMP", "RESO", "RESO FREQ"};
    static constexpr const char* vibrato[] = {"DEPTH", "MIX", "RATE", "STEREO"};
    static constexpr const char* doubler[] = {"SPREAD", "MIX", "DETUNE", "WIDTH"};
    static constexpr const char* shape[] = {"DEPTH", "MIX", "DIVISION", "CURVE", "PHASE"};
    static constexpr const char* rotary[] = {"SPEED", "MIX", "DEPTH", "WIDTH", "BALANCE"};
    static constexpr const char* amp[] = {"DRIVE", "MIX", "CAB", "TONE", "PRESENCE", "OUTPUT"};
    static constexpr const char* tape[] = {"DRIVE", "MIX", "WOW", "FLUTTER", "CRACKLE", "HISS", "TONE", "SPEED", "OUTPUT"};
    static constexpr const char* delay[] = {"TIME", "MIX", "FEEDBACK", "SYNC", "RATIO", "HPF",
        "WIDTH", "DAMP", "RESO", "RESO FREQ"};
    static constexpr const char* multi[] = {"OUTPUT", "MIX", "LOW THRESH", "MID THRESH",
        "HIGH THRESH", "LOW RATIO", "MID RATIO", "HIGH RATIO", "LOW XOVER", "HIGH XOVER", "ATTACK", "RELEASE"};
    static constexpr const char* modulation[] = {"DEPTH", "MIX", "RATE", "FEEDBACK", "WIDTH"};
    static constexpr const char* tremolo[] = {"DEPTH", "MIX", "RATE", "WIDTH"};
    static constexpr const char* bitcrush[] = {"BITS", "MIX", "RATE REDUCE"};
    static constexpr const char* transient[] = {"ATTACK", "MIX", "SUSTAIN", "OUTPUT"};
    const int index = std::clamp(parameter, 0, advancedParameterCount(type) - 1);
    switch (type) {
        case arrangerSpringReverbEffect: {
            static constexpr const char* spring[] = {"DECAY", "MIX", "TONE", "SPREAD"};
            return spring[index];
        }
        case arrangerNoiseSuppressorEffect: return index == 0 ? "SUPPRESS" : "MIX";
        case arrangerTapeEffect: return tape[index];
        case arrangerAmpEffect: return amp[index];
        case arrangerBeatRepeatEffect: return repeat[index];
        case arrangerConvolutionEffect: return convolution[index];
        case arrangerSidechainEffect: return sidechain[index];
        case arrangerPitchShiftEffect: return shift[index];
        case arrangerHarmonizerEffect: return harmony[index];
        case arrangerPingPongEffect: return pingPong[index];
        case arrangerVibratoEffect: return vibrato[index];
        case arrangerDoublerEffect: return doubler[index];
        case arrangerVolumeShapeEffect: return shape[index];
        case arrangerRotaryEffect: return rotary[index];
        case arrangerUtilityEffect: return utility[index];
        case arrangerExpanderEffect: return expander[index];
        case arrangerNotchEffect:
        case arrangerBandPassEffect:
        case arrangerAutoFilterEffect: return filter[index];
        case arrangerRingModEffect: return ring[index];
        case arrangerVocalDelayEffect: return delay[index];
        case arrangerMultibandEffect: return multi[index];
        case arrangerTremoloEffect: return tremolo[index];
        case arrangerBitcrusherEffect: return bitcrush[index];
        case arrangerTransientEffect: return transient[index];
        default: return modulation[index];
    }
}
} // namespace opensampl_fx
