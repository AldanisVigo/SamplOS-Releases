#pragma once

#include <juce_graphics/juce_graphics.h>
#include <array>
#include "opensampl/arranger_advanced_parameters.h"

namespace opensampl_fx {

struct AnalogReadout {
    float input = 0.f, wet = 0.f, reduction = 0.f;
    std::array<float, multibandBandCount> bandInput {}, bandReduction {};
    std::array<float, 36> spectrum {};
    int note = -1, targetNote = -1, correctionCents = 0;
    int bitcrusherSampleRate = 0, ampCabinetIndex = 0, tapeReelFrame = 0;
    float noiseReductionDb = 0.f;
    float tempo = 0.f;
    int bank = 0;
    float frequencyOverride = 0.f;
    float filterMix = 1.f, filterSampleRate = 48000.f;
    bool padFilter = false;
    juce::String digitalValue;
};

inline constexpr int padLowPassPanel = 1002, padTiltPanel = 1003;

bool hasDedicatedRackFaceplate(int type);
bool drawOriginalFxPanel(juce::Graphics&, int arrangerType, const AnalogReadout&, float depth, float rate, bool enabled);
void drawAmpCabinet(juce::Graphics&, int cabinet, juce::Rectangle<int> bounds);
void drawCompressorRackPlate(juce::Graphics&);
void drawEq6RackPlate(juce::Graphics&);
void drawRackControls(juce::Graphics&);
void drawReferenceKnob(juce::Graphics&, float x, float y, float value, bool selected, int saturationDial = -1);
void drawRackFaceplate(juce::Graphics&, juce::Colour accent);
void drawAnalogKnob(juce::Graphics&, float x, float y, float value,
                    juce::Colour accent, bool selected, float scale = 1.f);
bool drawAnalogInsert(juce::Graphics&, int arrangerType, const AnalogReadout&,
                      float amount, float mix, float extra, float seconds, bool bypassed, float frequencyOverride = 0.f);
}
