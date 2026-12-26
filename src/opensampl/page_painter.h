// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "opensampl/display_type.h"
#include "opensampl/popup_style.h"
#include "opensampl/vocal_pitch_correction.h"

namespace opensampl_display {

class PagePainter {
public:
    PagePainter(juce::Graphics& g, const juce::Typeface::Ptr& font) : g(g), font(font) {}

    juce::Graphics& g;
    const juce::Colour bg = juce::Colour(0xff101216);
    const juce::Colour panel = juce::Colour(0xff22262d);
    const juce::Colour line = juce::Colour(0xff8b3037);
    const juce::Colour fg = juce::Colour(0xfff0f0eb);
    const juce::Colour dim = juce::Colour(opensampl_display::largeText ? 0xffc4cad3 : 0xffa3a9b0);
    const juce::Colour accent = opensampl_display::largeText ? opensampl_popup::accent : opensampl_popup::red;
    const juce::Colour blue = juce::Colour(0xff5db7d8);
    const juce::Colour mainRed = juce::Colour(0xffff203b);
    const juce::Colour mainWhite = juce::Colour(0xfffafbff);

    void text(const juce::String& value, int x, int y, int w, int h, float size, juce::Colour colour, juce::Justification align = juce::Justification::centredLeft) const;
    void box(int x, int y, int w, int h, juce::Colour fill, bool selected = false) const;
    void meter(int x, int y, int w, float value, juce::Colour colour) const;
    void mainGradient(juce::Rectangle<float> rect, float radius, uint32_t top, uint32_t bottom) const;
    void mainFolder(float x, float y, float scale) const;
    void drawCompressorGraph(float x0, float y0, float w, float h,
                                   float threshold, float ratio, float knee,
                                   float makeup, juce::Colour theme) const;
    void drawCompressorMeters(float mx, float y, float mh,
                                    float inDb, float outDb, float gr,
                                    juce::Colour labelColour) const;
    void drawInsertPresetLabel(const juce::String& name, juce::Colour colour) const;
    void drawInsertEditorFrame(juce::Colour theme) const;
    void drawInsertDial(float x, float y, float value, juce::Colour theme,
                              bool active, float scale = 1.f) const;
    void drawPitchCorrectionMeter(opensampl_pitch::MeterReading reading, bool bypassed, bool dry) const;
    void drawCompressorEditor(float threshold, float ratio, float knee, float makeup, float inDb, float outDb, float gr, juce::Colour theme, const juce::String& parameterLabel) const;

    template<class Value, class Label, class Display>
    void drawInsertParameterBank(int count, int selected, juce::Colour theme,
                                       const Value& getValue, const Label& getLabel,
                                       const Display& getDisplay, int verticalOffset = 0) const {
        const int first = (selected / 3) * 3;
        for (int column = 0; column < 3 && first + column < count; ++column) {
            const int i = first + column;
            const float value = std::clamp(getValue(i), 0.f, 1.f);
            const int x = 61 + column * 99;
            const bool active = selected == i;
            drawInsertDial(float(x), 115.f + verticalOffset, value, theme, active);
            text(getLabel(i), x - 45, 143 + verticalOffset, 90, 13, 9,
                 active ? theme : fg, juce::Justification::centred);
            text(getDisplay(i, value), x - 47, 156 + verticalOffset, 94, 14, 11,
                 fg, juce::Justification::centred);
        }
    }
private:
    const juce::Typeface::Ptr& font;
};

} // namespace opensampl_display
