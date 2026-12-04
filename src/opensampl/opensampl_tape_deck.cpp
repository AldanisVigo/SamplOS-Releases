// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/display_type.h"
#include "opensampl/opensampl_tape_deck.h"
#include "opensampl/arranger_advanced_parameters.h"
#include "opensampl/tape_emulation.h"

namespace {
juce::String speedLabel(float value) {
    const float speed = opensampl_fx::tapeSpeeds[size_t(opensampl_fx::tapeSpeedIndex(value))];
    return juce::String(speed, speed == 7.5f ? 1 : 0) + " IPS";
}
}

void drawOpenSamplTapeDeck(juce::Graphics& g, const std::array<float, 9>& controls,
                          int selected, uint32_t frames, float sampleRate, float peak, bool bypassed) {
    const auto ink = juce::Colour(0xfff2e6d2), label = juce::Colour(0xffb8a58a);
    const auto amber = juce::Colour(0xffefb46a), dark = juce::Colour(0xff1b1717);
    const auto text = [&](const juce::String& value, int x, int y, int w, int h, float size,
                          juce::Colour colour, juce::Justification align = juce::Justification::centredLeft) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.drawFittedText(value, x, y, w, h, align, 1);
    };

    g.setGradientFill(juce::ColourGradient(juce::Colour(0xff3a2824), 0.f, 90.f,
                                            dark, 0.f, 175.f, false));
    g.fillRoundedRectangle(11.f, 89.f, 298.f, 86.f, 6.f);
    g.setColour(juce::Colour(0xff71604c));
    g.drawRoundedRectangle(11.5f, 89.5f, 297.f, 85.f, 5.5f, 1.f);
    text("TAPE", 19, 92, 55, 17, 13, ink);
    text(bypassed ? juce::String("BYPASSED") : speedLabel(controls[7]),
         229, 92, 72, 15, 9, bypassed ? label : amber, juce::Justification::centredRight);

    const double time = double(frames) / double(sampleRate);
    const double speed = opensampl_fx::tapeSpeeds[size_t(opensampl_fx::tapeSpeedIndex(controls[7]))] / 15.0;
    const auto angle = [&](double turnsPerSecond) {
        const double irregularity = .032 * controls[2] * std::sin(time * 3.3) +
                                    .006 * controls[3] * std::sin(time * 51.0);
        return float(std::fmod(time * speed * turnsPerSecond + irregularity, 1.0) *
                     juce::MathConstants<double>::twoPi);
    };
    const auto reel = [&](float x, float tapeRadius, float phase) {
        constexpr float y = 129.f, radius = 30.f;
        g.setColour(juce::Colour(0xff141114));
        g.fillEllipse(x - radius - 2.f, y - radius - 1.f, 64.f, 64.f);
        g.setColour(juce::Colour(0xff8a775d));
        g.drawEllipse(x - radius, y - radius, radius * 2.f, radius * 2.f, 1.f);
        g.setColour(juce::Colour(0xff62422e));
        g.fillEllipse(x - tapeRadius, y - tapeRadius, tapeRadius * 2.f, tapeRadius * 2.f);
        g.setColour(juce::Colour(0xffa27449));
        g.drawEllipse(x - tapeRadius, y - tapeRadius, tapeRadius * 2.f, tapeRadius * 2.f, 1.2f);
        for (int spoke = 0; spoke < 3; ++spoke) {
            const float a = phase + juce::MathConstants<float>::twoPi * float(spoke) / 3.f;
            const float dx = std::cos(a), dy = std::sin(a);
            g.setColour(juce::Colour(0xff181417));
            g.drawLine(x + dx * 8.f, y + dy * 8.f, x + dx * 25.f, y + dy * 25.f, 8.f);
            g.setColour(juce::Colour(0xffc8b599));
            g.drawLine(x + dx * 9.f, y + dy * 9.f, x + dx * 24.f, y + dy * 24.f, 4.f);
        }
        g.setColour(juce::Colour(0xffd0c0a6));
        g.fillEllipse(x - 7.f, y - 7.f, 14.f, 14.f);
        g.setColour(juce::Colour(0xff343033));
        g.fillEllipse(x - 3.f, y - 3.f, 6.f, 6.f);
    };
    constexpr float leftReel = 94.f, rightReel = 226.f;
    reel(leftReel, 23.f, angle(.69));
    reel(rightReel, 18.f, angle(.89));
    juce::Path tape;
    tape.startNewSubPath(leftReel + 16.f, 145.f);
    tape.lineTo(123.f, 160.f);
    tape.lineTo(198.f, 160.f);
    tape.lineTo(rightReel - 13.f, 143.f);
    g.setColour(juce::Colour(0xffc09058));
    g.strokePath(tape, juce::PathStrokeType(1.6f));
    for (const float x : {122.f, 198.f}) {
        g.setColour(juce::Colour(0xff786c5e));
        g.fillEllipse(x - 4.f, 158.f, 8.f, 8.f);
        g.setColour(ink);
        g.fillEllipse(x - 1.f, 161.f, 2.f, 2.f);
    }
    g.setColour(juce::Colour(0xff100e0f));
    g.fillRoundedRectangle(136.f, 117.f, 48.f, 26.f, 3.f);
    const int lit = std::clamp(int(std::sqrt(std::max(0.f, peak)) * 8.f), 0, 8);
    for (int i = 0; i < 8; ++i) {
        g.setColour(i < lit && !bypassed ? (i >= 6 ? juce::Colour(0xfff08360) : amber) :
                                                            juce::Colour(0xff47352b));
        g.fillRoundedRectangle(140.f + float(i) * 5.f, 129.f, 3.f, 8.f, 1.f);
    }

    const int bank = std::clamp(selected, 0, 8) / 3;
    for (int knob = 0; knob < 3; ++knob) {
        const int i = bank * 3 + knob;
        const int x = 12 + knob * 100;
        const float value = std::clamp(controls[size_t(i)], 0.f, 1.f);
        g.setColour(juce::Colour(0xff251e1d));
        g.fillRoundedRectangle(float(x), 181.f, 96.f, 46.f, 5.f);
        if (i == selected) {
            g.setColour(amber.withAlpha(.7f));
            g.drawRoundedRectangle(float(x) + .5f, 181.5f, 95.f, 45.f, 4.5f, 1.f);
        }
        const char* name = i == 2 ? "WOW / WOBBLE" :
            opensampl_fx::advancedParameterLabel(opensampl_fx::arrangerTapeEffect, i);
        text(name, x + 7, 183, 82, 15, 9, i == selected ? amber : label);
        const juce::String valueText = i == 7 ? speedLabel(value) : i == 8 ?
            juce::String(opensampl_fx::tapeOutputDb(value), 1) + " dB" :
            juce::String(juce::roundToInt(value * 100.f)) + "%";
        text(valueText, x + 7, 199, 82, 17, 12, ink);
        g.setColour(dark);
        g.fillRect(x + 7, 219, 82, 3);
        g.setColour(amber);
        g.fillRect(x + 7, 219, juce::roundToInt(82.f * value), 3);
    }
    text("WHEEL: PARAMETERS", 14, 229, 104, 10, 8, label);
    text(juce::String(bank + 1) + " / 3", 118, 229, 25, 10, 8, label, juce::Justification::centredRight);
}
