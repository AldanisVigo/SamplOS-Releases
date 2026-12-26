// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/page_painter.h"
#include "opensampl/analog_insert_panel.h"

namespace opensampl_display {

void PagePainter::drawCompressorGraph(float x0, float y0, float w, float h,
                                   float threshold, float ratio, float knee,
                                   float makeup, juce::Colour theme) const {
    g.setColour(juce::Colour(0xff0a1b29));
    g.fillRoundedRectangle(x0, y0, w, h, 5.0f);
    for (int i = 0; i <= 4; ++i) {
        g.setColour(juce::Colour(0xff2c4758));
        g.drawHorizontalLine(int(y0 + i*h/4), x0, x0+w);
        g.drawVerticalLine(int(x0 + i*w/4), y0, y0+h);
    }
    auto transfer = [&](float input) {
        const float over = input - threshold;
        float gr = 0.0f;
        if (knee > 0.01f && over > -knee*.5f && over < knee*.5f)
            gr = (1.0f/ratio-1.0f)*(over+knee*.5f)*(over+knee*.5f)/(2.0f*knee);
        else if (over > 0.0f)
            gr = (1.0f/ratio-1.0f)*over;
        return input + gr + makeup;
    };
    juce::Path unity, curve;
    unity.startNewSubPath(x0, y0+h);
    unity.lineTo(x0+w, y0);
    for (int i = 0; i <= 100; ++i) {
        const float input = -60.0f + float(i)*.6f;
        const float x = x0 + w*float(i)/100.0f;
        const float y = y0 + h*(1.0f-std::clamp((transfer(input)+60.0f)/60.0f,0.0f,1.0f));
        if (i == 0) curve.startNewSubPath(x,y);
        else curve.lineTo(x,y);
    }
    g.setColour(juce::Colour(0xff4b6879));
    g.strokePath(unity,juce::PathStrokeType(1.0f));
    g.setColour(theme);
    g.strokePath(curve,juce::PathStrokeType(2.0f));
}

void PagePainter::drawCompressorMeters(float mx, float y, float mh,
                                    float inDb, float outDb, float gr,
                                    juce::Colour labelColour) const {
    constexpr float mw = 24.0f;
    auto drawLevel = [&](float x, float db, juce::Colour colour) {
        g.setColour(juce::Colour(0xff142938));
        g.fillRoundedRectangle(x, y, mw, mh, 3.0f);
        const float level = std::clamp((db + 60.0f) / 60.0f, 0.0f, 1.0f);
        g.setColour(colour);
        g.fillRoundedRectangle(x + 3.0f, y + mh * (1.0f - level),
                               mw - 6.0f, mh * level, 2.0f);
    };
    drawLevel(mx, inDb, juce::Colour(0xff66c2ff));
    drawLevel(mx + 33.0f, outDb, juce::Colour(0xff66e3a3));
    g.setColour(juce::Colour(0xff142938));
    g.fillRoundedRectangle(mx + 66.0f, y, mw, mh, 3.0f);
    const float grLevel = std::clamp(gr / 24.0f, 0.0f, 1.0f);
    g.setColour(juce::Colour(0xffffb668));
    g.fillRoundedRectangle(mx + 69.0f, y, mw - 6.0f, mh * grLevel, 2.0f);
    auto meterLabel = [&](const char* label, float x) {
        g.setColour(labelColour);
        g.setFont(juce::Font(opensampl_display::type(font, 8.0f, 10.f)));
        g.drawText(label, int(x), int(y + mh + 2.0f), int(mw), 10,
                   juce::Justification::centred, true);
    };
    meterLabel("IN", mx);
    meterLabel("OUT", mx + 33.0f);
    meterLabel("GR", mx + 66.0f);
}

void PagePainter::drawInsertPresetLabel(const juce::String& name, juce::Colour colour) const {
    text("PRESET: " + name, 150, 228, 156, 11, 9, colour, juce::Justification::centredRight);
}

void PagePainter::drawInsertEditorFrame(juce::Colour theme) const {
    opensampl_fx::drawRackFaceplate(g, theme);
}

void PagePainter::drawInsertDial(float x, float y, float value, juce::Colour theme,
                              bool active, float scale) const {
    opensampl_fx::drawAnalogKnob(g, x, y, value, theme, active, scale);
}

void PagePainter::drawPitchCorrectionMeter(opensampl_pitch::MeterReading reading, bool bypassed, bool dry) const {
    constexpr float left = 48.f, right = 272.f, center = (left + right) * 0.5f;
    constexpr float meterY = 220.f;
    constexpr int scaleCents = 100;
    const juce::Colour correctionColour(0xffdfb076);
    const bool voiced = reading.inputNote >= 0;
    const auto noteName = [](int note) {
        static constexpr const char* names[] = {"C", "C#", "D", "D#", "E", "F",
                                                   "F#", "G", "G#", "A", "A#", "B"};
        return juce::String(names[note % 12]) + juce::String(note / 12 - 1);
    };

    g.setGradientFill({juce::Colour(0xff3c291b), 11.f, 192.f, juce::Colour(0xff191510), 11.f, 234.f, false});
    g.fillRoundedRectangle(11.f, 192.f, 298.f, 42.f, 5.f);
    g.setColour(correctionColour.withAlpha(.75f));
    g.drawRoundedRectangle(11.f, 192.f, 298.f, 42.f, 5.f, 1.f);
    text("CORRECTION", 19, 195, 76, 15, 9, dim);
    if (voiced) {
        text(noteName(reading.inputNote) + "  >  " + noteName(reading.targetNote),
             98, 195, 120, 15, 12, fg, juce::Justification::centred);
        const auto cents = juce::String(reading.cents > 0 ? "+" : "") +
            juce::String(reading.cents) + " cents";
        text(cents, 220, 195, 81, 15, 11, correctionColour, juce::Justification::centredRight);
    } else {
        text(bypassed ? "BYPASSED" : dry ? "DRY" : "WAITING FOR PITCH",
             97, 195, 207, 15, 10, dim, juce::Justification::centredRight);
    }

    g.setColour(juce::Colour(0xff384754));
    g.fillRoundedRectangle(left, meterY - 3.f, right - left, 6.f, 2.f);
    if (voiced) {
        const float position = center + (right - center) *
            float(std::clamp(reading.cents, -scaleCents, scaleCents)) / float(scaleCents);
        g.setColour(correctionColour.withAlpha(0.8f));
        g.fillRect(std::min(center, position), meterY - 3.f, std::abs(position - center), 6.f);
        g.setColour(correctionColour);
        g.fillEllipse(position - 2.5f, meterY - 2.5f, 5.f, 5.f);
    }
    g.setColour(fg.withAlpha(0.65f));
    g.drawVerticalLine(int(center), meterY - 5.f, meterY + 5.f);
    text("-100", 15, 213, 30, 14, 9, dim, juce::Justification::centred);
    text("+100", 275, 213, 30, 14, 9, dim, juce::Justification::centred);
}

void PagePainter::drawCompressorEditor(float threshold, float ratio, float knee, float makeup, float inDb, float outDb, float gr, juce::Colour theme, const juce::String& parameterLabel) const {
    const float x0=25.0f,y0=83.0f,w=174.0f,h=101.0f;
    g.setColour(juce::Colour(0xff0a1b29));g.fillRoundedRectangle(x0,y0,w,h,5.0f);
    for (int i=0;i<=4;++i) {
        g.setColour(juce::Colour(0xff2c4758));
        g.drawHorizontalLine(int(y0+i*h/4),x0,x0+w);
        g.drawVerticalLine(int(x0+i*w/4),y0,y0+h);
    }
    auto transfer=[&](float input) {
        const float over=input-threshold;
        float gr=0.0f;
        if (knee>0.01f && over>-knee*.5f && over<knee*.5f)
            gr=(1.0f/ratio-1.0f)*(over+knee*.5f)*(over+knee*.5f)/(2.0f*knee);
        else if (over>0.0f) gr=(1.0f/ratio-1.0f)*over;
        return input+gr+makeup;
    };
    drawCompressorGraph(x0,y0,w,h,threshold,ratio,knee,makeup,theme);
    const float px=x0+w*std::clamp((inDb+60.0f)/60.0f,0.0f,1.0f);
    const float py=y0+h*(1.0f-std::clamp((transfer(inDb)+60.0f)/60.0f,0.0f,1.0f));
    g.setColour(juce::Colours::white);g.fillEllipse(px-3.0f,py-3.0f,6.0f,6.0f);
    drawCompressorMeters(214.0f, 88.0f, 89.0f, inDb, outDb, gr, fg);
    text("GR "+juce::String(gr,1)+"dB  OUT "+juce::String(outDb,1)+"dB",17,191,290,12,10,theme);
    text(parameterLabel,17,205,290,13,10,fg);
}

} // namespace opensampl_display
