// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/arranger_input_fx.h"
#include "opensampl/shared_fx_time.h"
#include "drivers/audio.h"
#include "opensampl/opensampl_fx_presets.h"
#include "opensampl/shared_fx_dynamics.h"
#include "opensampl/shared_fx_selection.h"
#include <algorithm>
#include <cmath>

namespace opensampl_fx {
juce::String advancedValueLabel(int type, int parameter, float value, bool sync) {
    const auto hz = [](float frequency) { return juce::String(juce::roundToInt(frequency)) + " Hz"; };
    if (type == arrangerSidechainEffect) {
        if (parameter == 0) return juce::String(expanderThreshold(value), 1) + " dB";
        if (parameter == 2) return "TRACK " + juce::String(sidechainTrack(value) + 1);
        if (parameter == 3) return juce::String(1.f + value * 19.f, 1) + ":1";
    }
    if (type == arrangerConvolutionEffect && parameter == 0) return convolutionRooms[size_t(convolutionRoom(value))];
    if (type == arrangerConvolutionEffect && parameter == 2) return juce::String(1.f + value * 100.f, 0) + " ms";
    if (type == arrangerBeatRepeatEffect && parameter == 0) return delayDivision(value).label;
    if (type == arrangerBeatRepeatEffect && parameter == 3) return value >= .5f ? "HOLD" : "LIVE";
    if (type == arrangerPitchShiftEffect && parameter == 0)
        return juce::String(pitchShiftInterval(value)) + " st";
    if (type == arrangerPitchShiftEffect && parameter == 2)
        return juce::String(18.f + 50.f * value, 0) + " ms";
    if (type == arrangerHarmonizerEffect && (parameter == 0 || parameter == 2))
        return juce::String(harmonyInterval(value)) + " st";
    if (type == arrangerUtilityEffect) {
        static constexpr const char* polarity[] {"NORMAL", "LEFT", "RIGHT", "BOTH"};
        if (parameter == 0) return juce::String((value - .5f) * 48.f, 1) + " dB";
        if (parameter == 2) return polarity[std::clamp(int(value * 4.f), 0, 3)];
    }
    if (type == arrangerExpanderEffect) {
        if (parameter == 0) return juce::String(expanderThreshold(value), 1) + " dB";
        if (parameter == 2) return juce::String(1.f + value * 7.f, 1) + ":1";
    }
    if (type >= arrangerNotchEffect && type <= arrangerAutoFilterEffect) {
        if (parameter == 0) return hz(filterFrequency(value));
        if (parameter == 2) return juce::String(.35f + 7.65f * value, 2);
        if (parameter == 3) return juce::String(modulationRate(value), 2) + " Hz";
    }
    if (type == arrangerRingModEffect && parameter == 0) return hz(ringFrequency(value));
    if (type == arrangerVibratoEffect && parameter == 2) return juce::String(modulationRate(value), 2) + " Hz";
    if (type == arrangerVolumeShapeEffect && parameter == 2) return delayDivision(value).label;
    if (type == arrangerAmpEffect && parameter == 2) return ampCabinetNames[size_t(ampCabinet(value))];
    if (type == arrangerRotaryEffect && parameter == 0) return juce::String(.45f + 7.15f * value * value, 2) + " Hz";
    if (isAdvancedDelay(type)) {
        if (parameter == 0) return sync ? juce::String(delayDivision(value).label) :
            juce::String(juce::roundToInt(freeDelaySeconds(value) * 1000.f)) + " ms";
        if (parameter == 3) return value >= .5f ? "ON" : "OFF";
        if (parameter == 4) return juce::String(.5f + value, 2) + "x";
        if (parameter == 5) return hz(delayHighPass(value));
        if (parameter == 7) return hz(delayDampFrequency(value));
        if (parameter == 9) return hz(delayResonanceFrequency(value));
    } else if (type == arrangerMultibandEffect) {
        if (parameter == 0) return juce::String((value - .5f) * 24.f, 1) + " dB";
        if (parameter >= 2 && parameter <= 4) return juce::String(-60.f + value * 60.f, 1) + " dB";
        if (parameter >= 5 && parameter <= 7) return juce::String(1.f + value * 11.f, 1) + ":1";
        if (parameter == 8) return hz(lowCrossover(value));
        if (parameter == 9) return hz(highCrossover(value));
        if (parameter == 10) return juce::String(1.f + 69.f * value * value, 1) + " ms";
        if (parameter == 11) return juce::String(25.f + 775.f * value * value, 1) + " ms";
    } else if (type == arrangerBitcrusherEffect) {
        if (parameter == 0) return juce::String(bitcrusherBits(value)) + " bit";
        if (parameter == 2) return juce::String(juce::roundToInt(float(audio_rate) / bitcrusherHold(value))) + " Hz";
    } else if (type <= arrangerTremoloEffect && parameter == 2) {
        return juce::String(modulationRate(value), 2) + " Hz";
    }
    return juce::String(juce::roundToInt(value * 100.f)) + "%";
}

// 0 = main/drive, 1 = wet/dry; remaining indices are effect-specific.
juce::String fxParameterDisplay(int type, int index, float v) {
    if (type == 17 && index == 2) return juce::String(int(opensampl_fx::deEsserFrequency(v))) + " Hz";
    if (type==15) {
        if (index>=18) { static const char* shapes[]={"BELL","SHELF","CUT"}; return shapes[std::clamp(int(v*3.0f),0,2)]; }
        if (index%3==0) return juce::String(int(eq6Frequency(v)))+" Hz";
        if (index%3==1) return juce::String(eq6Gain(v),1)+" dB";
        return juce::String(eq6Q(v),2);
    }
    if (type==5 && index==2) {
        static const char* names[]={"VINYL","TAPE","TUBE","TRANSFORMER","TRANSISTOR","DIGITAL","VINTAGE CLIP","SOFT CLIP"};
        return names[std::clamp(int(v*8.0f),0,7)];
    }
    if (type==4 && index==0) return juce::String(int(-48.0f + v*42.0f)) + " dB";
    if (type==4 && index==2) return juce::String(1.0f + v*19.0f,1) + ":1";
    if (type==4 && index==3) return juce::String(int(v*24.0f)) + " dB";
    if (type==4 && index==4) return juce::String(1.0f+v*99.0f,1) + " ms";
    if (type==4 && index==5) return juce::String(int(20+v*780)) + " ms";
    if (type==4 && index==6) return juce::String(v*18.0f,1) + " dB";
    if (type==6 && (index==2 || index==4)) return juce::String(int(2+v*(index==2?198:798))) + " ms";
    if (type==11 && index==0) return juce::String(-18.0f+v*17.9f,1) + " dB";
    if (type==11 && index==2) return juce::String(int(20+v*780)) + " ms";
    if (type==12 && index==0) return juce::String(0.1f+v*9.9f,1) + " Hz";
    if (type==14 && index==0) return juce::String(int(20+v*320)) + " ms";
    if (type==13 && index==0) return juce::String(0.2f+v*5.8f,1) + " s";
    if (type==5 && index==4) return juce::String(int(-18+v*24)) + " dB";
    if (type==6 && (index==0 || index==3)) return juce::String(int((v-0.5f)*200)) + "%";
    return juce::String(int(v*100)) + "%";
}
// Four deterministic factory presets per processor, indexed by the physical K3.
// Values use the same normalized parameters as the DSP and the existing editor.
const char* eq6PresetName(int index) {
    static const char* names[] = {"FLAT", "LOW PASS", "HIGH PASS", "LOW SHELF", "HIGH SHELF", "BASS BOOST", "VOCAL CLEAN", "AIR"};
    return names[std::clamp(index,0,7)];
}
void applyEq6Preset(std::array<std::atomic<float>,20>& eq, int preset) {
    constexpr float frequencies[] = {.14f,.31f,.44f,.58f,.72f,.9f};
    for (size_t band = 0; band < 6; ++band) {
        eq[band * 3].store(frequencies[band]);
        eq[band * 3 + 1].store(.5f);
        eq[band * 3 + 2].store(.4f);
    }
    eq[18].store(0.f);
    eq[19].store(0.f);
    switch (preset) {
        case 1: eq[19].store(.85f); eq[15].store(.60f); break;
        case 2: eq[18].store(.85f); eq[0].store(.33f); break;
        case 3: eq[18].store(.50f); eq[1].store(.68f); break;
        case 4: eq[19].store(.50f); eq[16].store(.68f); break;
        case 5: eq[1].store(.68f); eq[4].store(.58f); break;
        case 6: eq[4].store(.35f); eq[13].store(.57f); break;
        case 7: eq[16].store(.67f); eq[19].store(.50f); break;
        default: break;
    }
}
const FxPreset& factoryPreset(int type, int index) {
    static const FxPreset presets[18][4] = {
        { {"INIT",.5f,1,{.5f,.5f,.5f,.5f,.5f,.5f}}, {"INIT",.5f,1,{}}, {"INIT",.5f,1,{}}, {"INIT",.5f,1,{}} },
        { {"CLEAN",.15f,1,{}}, {"DRUM PUNCH",.5f,1,{}}, {"GRIT",.8f,.85f,{}}, {"PARALLEL",.9f,.4f,{}} },
        { {"WARM",.8f,1,{}}, {"DARK",.4f,1,{}}, {"SUB ONLY",.18f,1,{}}, {"SOFT",.65f,.6f,{}} },
        { {"NEUTRAL",.5f,1,{}}, {"WARM",.3f,1,{}}, {"BRIGHT",.75f,1,{}}, {"GENTLE",.6f,.5f,{}} },
        { {"VOCAL",.67f,1,{.16f,.25f,.08f,.3f,.3f,.3f}}, {"DRUM BUS",.58f,1,{.27f,.25f,.1f,.25f,.22f,.4f}}, {"BASS",.5f,1,{.35f,.2f,.2f,.5f,.3f,.5f}}, {"PARALLEL",.45f,.45f,{.5f,.25f,.05f,.15f,.3f,.6f}} },
        { {"TAPE",.35f,1,{.1875f,.5f,.75f}}, {"TUBE",.55f,1,{.3125f,.55f,.75f}}, {"VINYL",.25f,.7f,{.0625f,.35f,.75f}}, {"CLIP",.75f,.85f,{.6875f,.5f,.6f}} },
        { {"SNARE SNAP",.75f,1,{.15f,.4f,.3f,.5f}}, {"KICK PUNCH",.65f,1,{.25f,.55f,.3f,.5f}}, {"SHORTEN",.35f,1,{.3f,.25f,.15f,.5f}}, {"ROOM BODY",.5f,1,{.3f,.7f,.6f,.5f}} },
        { {"12 BIT",.55f,1,{}}, {"8 BIT",.8f,1,{}}, {"DUSTY",.35f,.6f,{}}, {"HARD",1,1,{}} },
        { {"MONO",0,1,{}}, {"NARROW",.3f,1,{}}, {"WIDE",.8f,1,{}}, {"SUBTLE",.6f,.6f,{}} },
        { {"SLOW",.2f,1,{}}, {"PULSE",.5f,1,{}}, {"CHOP",.9f,1,{}}, {"SOFT",.35f,.5f,{}} },
        { {"CLEAN LOW",.15f,1,{}}, {"VOCAL",.3f,1,{}}, {"THIN",.65f,1,{}}, {"SWEEP",.85f,1,{}} },
        { {"SAFE PEAKS",.9f,1,{.45f}}, {"DRUMS",.8f,1,{.2f}}, {"LOUD",.98f,1,{.3f}}, {"GENTLE",.65f,1,{.6f}} },
        { {"SLOW SWEEP",.18f,1,{.85f}}, {"FAST",.7f,1,{1}}, {"SUBTLE",.3f,.65f,{.3f}}, {"FULL",.5f,1,{1}} },
        { {"SMALL ROOM",.22f,.22f,{.1f,.65f,.6f}}, {"PLATE",.5f,.35f,{.2f,.6f,.75f}}, {"HALL",.8f,.4f,{.4f,.45f,.9f}}, {"AMBIENT",.95f,.6f,{.65f,.35f,1}} },
        { {"SLAP",.18f,.3f,{.15f,.25f,.65f}}, {"ECHO",.45f,.35f,{.4f,.5f,.5f}}, {"DUB",.7f,.5f,{.75f,.8f,.4f}}, {"WIDE",.5f,.35f,{.45f,1,.65f}} },
        { {"FLAT",.5f,1,{}}, {"BASS BOOST",.5f,1,{}}, {"VOCAL CLEAN",.5f,1,{}}, {"AIR",.5f,1,{}} },
        { {"LIGHT GATE",.25f,1,{}}, {"VOCAL GATE",.48f,1,{}}, {"DRUM GATE",.7f,1,{}}, {"HARD GATE",.92f,1,{}} },
        { {"SOFT S",.25f,1,{.5f}}, {"VOCAL S",.48f,1,{.5f}}, {"BRIGHT VOX",.7f,.85f,{.65f}}, {"STRONG S",.9f,1,{.5f}} }
    };
    return presets[std::clamp(type,0,17)][std::clamp(index,0,3)];
}
FxPreset arrangerFactoryPreset(int legacyType, int index) {
    using namespace opensampl_fx;
    if (legacyType == arrangerSpringReverbEffect) {
        static constexpr FxPreset presets[] = {
            {"SHORT TANK", .25f, .23f, {.57f, .45f}}, {"GUITAR SPRING", .52f, .30f, {.66f, .52f}},
            {"DARK SPRING", .62f, .36f, {.28f, .65f}}, {"DUB SPRING", .88f, .46f, {.76f, .88f}}
        };
        return presets[std::clamp(index, 0, 3)];
    }
    if (legacyType == arrangerNoiseSuppressorEffect) {
        static constexpr FxPreset presets[] = {
            {"LIGHT ROOM", .28f, 1.f, {}}, {"VOCAL CLEAN", .50f, 1.f, {}},
            {"FAN NOISE", .72f, 1.f, {}}, {"DEEP CLEAN", .93f, 1.f, {}}
        };
        return presets[std::clamp(index, 0, 3)];
    }
    if (legacyType >= arrangerUtilityEffect && legacyType <= arrangerSidechainEffect) {
        static constexpr FxPreset presets[][4] = {
            {{"UNITY", .5f, 1.f, {0,0,.5f}}, {"MONO", .5f, 1.f, {0,1,.5f}},
             {"FLIP LEFT", .5f, 1.f, {.375f,0,.5f}}, {"FLIP BOTH", .5f, 1.f, {.875f,0,.5f}}},
            {{"GENTLE", .45f, 1.f, {.18f,.27f,.33f}}, {"DRUM CLEAN", .65f, 1.f, {.52f,.8f,.45f}},
             {"VOCAL ROOM", .46f, 1.f, {.26f,.7f,.29f}}, {"TIGHT", .61f, 1.f, {.77f,.62f,.74f}}},
            {{"LOW HUM", .097f, 1.f, {.86f}}, {"BOX CUT", .38f, 1.f, {.42f}},
             {"MID CUT", .58f, 1.f, {.38f}}, {"TOP CUT", .77f, 1.f, {.3f}}},
            {{"TELEPHONE", .58f, 1.f, {.1f}}, {"LOW MID", .37f, 1.f, {.24f}},
             {"HI MID", .7f, 1.f, {.22f}}, {"NARROW", .55f, 1.f, {.75f}}},
            {{"SLOW SWEEP", .62f, 1.f, {.3f,.13f,.63f}}, {"PULSE FILTER", .53f, .85f, {.45f,.48f,.64f}},
             {"DARK WAVE", .37f, 1.f, {.29f,.28f,.43f}}, {"RESO RISE", .66f, 1.f, {.72f,.31f,.66f}}},
            {{"LOW METAL", .31f, .68f, {.5f}}, {"BELL", .65f, .74f, {.34f}},
             {"WIDE", .55f, .7f, {1.f}}, {"HIGH FIZZ", .84f, .65f, {.63f}}},
            {{"SLOW WOBBLE", .38f, 1.f, {.29f,.3f}}, {"TAPE SWAY", .51f, 1.f, {.31f,.7f}},
             {"FAST", .53f, 1.f, {.73f,.2f}}, {"DEEP", .72f, .75f, {.52f,.67f}}},
            {{"VOCAL DOUBLE", .35f, .27f, {.17f,.75f}}, {"WIDE DOUBLE", .66f, .32f, {.39f,1.f}},
             {"TIGHT DOUBLE", .16f, .29f, {.19f,.54f}}, {"LOOSE DOUBLE", .84f, .36f, {.51f,.86f}}},
            {{"QUARTER PUMP", .72f, 1.f, {.475f,.58f,0}}, {"EIGHTH PULSE", .8f, 1.f, {.325f,.48f,0}},
             {"TRIPLET", .67f, 1.f, {.375f,.32f,0}}, {"SLOW SWELL", .83f, 1.f, {.625f,.8f,0}}},
            {{"EIGHTH BOUNCE", .325f, .33f, {.4f,1.f,.5f,.24f,.5f,.36f}},
             {"DOTTED", .425f, .36f, {.47f,1.f,.5f,.24f,.5f,.5f}},
             {"QUARTER WIDE", .475f, .34f, {.46f,1.f,.5f,.3f,.7f,.36f}},
             {"SLAP", .13f, .25f, {.29f,0.f,.5f,.2f,.5f,.55f}}},
            {{"OCTAVE UP", .75f, 1.f, {.48f}}, {"OCTAVE DOWN", .25f, 1.f, {.48f}},
             {"FIFTH UP", .5f + 7.f/48.f, 1.f, {.43f}}, {"SUB BLEND", .25f, .38f, {.66f}}},
            {{"THIRD + FIFTH", .5f + 4.f/24.f, .45f, {.5f + 7.f/24.f,.5f,.6f}},
             {"MINOR STACK", .625f, .5f, {.5f + 7.f/24.f,.5f,.65f}},
             {"OCTAVES", 0.f, .46f, {1.f,.48f,.65f}}, {"FIFTHS", .5f - 5.f/24.f, .44f, {.5f + 7.f/24.f,.55f,.6f}}},
            {{"EIGHTH", .325f, 1.f, {.87f,0.f}}, {"SIXTEENTH", .175f, 1.f, {.75f,0.f}},
             {"TRIPLET", .375f, 1.f, {.65f,0.f}}, {"QUARTER STUTTER", .475f, 1.f, {.43f,0.f}}},
            {{"BOX", .125f, .24f, {.04f,.51f,.48f}}, {"STUDIO", .375f, .27f, {.16f,.42f,.72f}},
             {"CHAMBER", .625f, .34f, {.18f,.29f,.81f}}, {"HALL", .875f, .38f, {.22f,.6f,1.f}}},
            {{"KICK DUCK", .60f, 1.f, {0.f,.55f,.13f,.39f}}, {"GENTLE", .65f, .8f, {0.f,.22f,.22f,.30f}},
             {"DEEP PUMP", .52f, 1.f, {0.f,.8f,.16f,.58f}}, {"QUICK DIP", .59f, .85f, {0.f,.4f,.07f,.22f}}}
        };
        return presets[legacyType - arrangerUtilityEffect][index];
    }
    if (legacyType == arrangerAmpEffect) {
        constexpr FxPreset amps[] = {
            {"TWEED BREAKUP", .43f, 1.f, {.125f, .46f, .42f, .49f}},
            {"SILVER CLEAN", .18f, 1.f, {.375f, .62f, .54f, .5f}},
            {"RED STACK", .76f, 1.f, {.625f, .45f, .64f, .42f}},
            {"RUST CRUNCH", .55f, 1.f, {.875f, .42f, .3f, .47f}}
        };
        return amps[index];
    }
    if (legacyType == arrangerRotaryEffect) {
        constexpr FxPreset rotary[] = {
            {"SLOW CAB", .17f, 1.f, {.63f, .74f, .5f}},
            {"FAST CAB", .91f, 1.f, {.8f, .7f, .56f}},
            {"WIDE ORGAN", .72f, .9f, {.76f, 1.f, .45f}},
            {"GUITAR SWIRL", .47f, .73f, {.51f, .71f, .62f}}
        };
        return rotary[index];
    }
    const int canonical = int(opensampl_fx::arrangerCanonicalEffect(legacyType));
    if (legacyType == opensampl_fx::arrangerTremoloEffect) {
        constexpr FxPreset tremolo[] = {
            {"SLOW WAVE",.58f,1,{.15f,.28f}}, {"PULSE",.75f,1,{.34f,.12f}},
            {"CHOP",.95f,1,{.58f,0}}, {"WIDE",.55f,.63f,{.22f,.9f}}
        };
        return tremolo[index];
    }
    if (legacyType == opensampl_fx::arrangerBitcrusherEffect) {
        constexpr FxPreset crush[] = {
            {"12 BIT",.28f,1,{.12f}}, {"8 BIT",.55f,1,{.35f}},
            {"DUSTY",.43f,.55f,{.52f}}, {"HARD",.87f,1,{.75f}}
        };
        return crush[index];
    }
    if (canonical <= 17) {
        auto preset = factoryPreset(canonical, index);
        if (canonical == 4) {
            const float knee = preset.extra[4];
            std::move_backward(preset.extra + 1, preset.extra + 4, preset.extra + 5);
            preset.extra[1] = knee;
        }
        return preset;
    }
    static constexpr FxPreset presets[][4] = {
        {{"NATURAL",.42f,1,{0,0,.43f,.5f}}, {"TIGHT",.78f,1,{0,0,.8f,.5f}}, {"HARD TUNE",1,1,{0,0,1.f,.5f}}, {"SOFT BLEND",.55f,.65f,{0,0,.6f,.5f}}},
        {{"JET",.75f,.55f,{.26f,.42f,.7f}}, {"SLOW SWEEP",.55f,.45f,{.11f,.28f,.7f}}, {"METALLIC",.9f,.6f,{.32f,.6f,.55f}}, {"SOFT",.32f,.25f,{.18f,.18f,.65f}}},
        {{"VOCAL DOUBLE",.32f,.28f,{.17f,.07f,.72f}}, {"WIDE KEYS",.48f,.4f,{.17f,.13f,.92f}}, {"ENSEMBLE",.68f,.48f,{.22f,.18f,.84f}}, {"SHIMMER",.52f,.32f,{.37f,.2f,.95f}}},
        {{"CLASSIC",.52f,.5f,{.21f,.25f,.6f}}, {"SLOW PAD",.65f,.37f,{.08f,.23f,.92f}}, {"FUNK",.7f,.58f,{.35f,.48f,.7f}}, {"DEEP",.89f,.58f,{.21f,.62f,.62f}}},
        {{"VOCAL SLAP",.175f,.25f,{.13f,1,.5f,.32f,.55f,.4f}}, {"EIGHTH",.325f,.3f,{.31f,1,.5f,.35f,.7f,.48f}}, {"DOTTED",.425f,.34f,{.37f,1,.52f,.32f,.8f,.58f}}, {"WIDE THROW",.475f,.48f,{.48f,1,.6f,.36f,1,.63f}}},
        {{"GENTLE GLUE",.5f,1,{.67f,.67f,.67f,.15f,.15f,.15f}}, {"CONTROL BASS",.5f,1,{.5f,.7f,.7f,.42f,.16f,.16f}}, {"SMOOTH VOX",.5f,1,{.65f,.56f,.52f,.2f,.32f,.4f}}, {"PARALLEL",.5f,.45f,{.43f,.44f,.5f,.5f,.52f,.42f}}},
        {{"WARM TAPE",.35f,1,{.14f,.11f,.04f,0,.72f,.5f}}, {"LO-FI",.52f,.65f,{.43f,.26f,.24f,.16f,.5f,.35f}}, {"CASSETTE",.58f,.78f,{.3f,.4f,.1f,.18f,.48f,.41f}}, {"STUDIO",.25f,1,{.02f,.03f,0,0,.8f,.65f}}}
    };
    return presets[canonical - 18][index];
}
} // namespace opensampl_fx
