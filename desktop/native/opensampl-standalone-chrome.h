// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

namespace standalone_chrome {
// Ported from OpenSamplApp::drawNavigation. The host supplies real transport progress.
inline void drawNavigation(juce::Graphics& g, int tab, int progress) {
    constexpr int navigationTabs = 7;
    const auto mainWhite = juce::Colour(0xfffafbff);
    const auto mainGradient = [&](juce::Rectangle<float> rect, float radius, uint32_t top, uint32_t bottom) {
        g.setGradientFill(juce::ColourGradient(juce::Colour(top), rect.getX(), rect.getY(),
                                             juce::Colour(bottom), rect.getX(), rect.getBottom(), false));
        g.fillRoundedRectangle(rect, radius);
    };
    const auto drawFolder = [&](float x, float y) {
        g.drawRoundedRectangle(x, y + 2.f, 8.f, 5.5f, 1.f, .85f);
        g.drawLine(x, y + 2.f, x + 3.f, y, .85f);
        g.drawLine(x + 3.f, y, x + 5.f, y + 2.f, .85f);
    };
    const auto text = [&](const char* value, int x, int y, int w, int h, float size, juce::Colour colour) {
        g.setColour(colour);
        g.setFont(juce::Font(juce::FontOptions(size)));
        g.drawText(value, x, y, w, h, juce::Justification::centredLeft);
    };
    g.setColour(juce::Colour(0xff631b28));
    g.fillRect(0, 29, 320, 2);
    g.setColour(juce::Colour(0xffff203b));
    g.fillRect(0, 29, progress, 2);
    g.setColour(juce::Colour(0xffff7582));
    g.fillRect(progress, 29, std::min(2, 320 - progress), 2);
    constexpr const char* pages[] = {"MAIN", "SEQ", "ARR", "MIX", "FX", "BROWSE", "SET"};
    mainGradient({0.f, 31.f, 320.f, 14.f}, 0.f, 0xff191920, 0xff07070a);
    juce::Path active;
    const float left = float(tab * 320 / navigationTabs);
    const float right = float((tab + 1) * 320 / navigationTabs);
    active.startNewSubPath(left + 3.f, 32.f);
    active.lineTo(right - 1.f, 32.f);
    active.lineTo(right - 6.f, 44.f);
    active.lineTo(left + 2.f, 44.f);
    active.closeSubPath();
    g.setGradientFill(juce::ColourGradient(juce::Colour(0xff380b15), 0.f, 31.f,
                                         juce::Colour(0xffc91532), 0.f, 44.f, false));
    g.fillPath(active);
    g.setColour(juce::Colour(0xffff7582));
    g.drawLine(left + 4.f, 43.5f, right - 7.f, 43.5f, 1.f);
    for (int i = 0; i < navigationTabs; ++i) {
        const int x = i * 320 / navigationTabs;
        const float cx = float(x + 9), cy = 38.f;
        if (i) {
            g.setColour(juce::Colour(0xff34323b));
            g.drawVerticalLine(x, 34.f, 42.f);
        }
        g.setColour(i == tab ? mainWhite : juce::Colour(0xffc4cad6));
        if (i < 2) {
            for (int r = 0; r < 2; ++r)
                for (int c = 0; c < 2; ++c) {
                    const juce::Rectangle<float> square(cx - 4 + c * 4.3f, cy - 4 + r * 4.3f, 3.f, 3.f);
                    if (i == 0) g.fillRoundedRectangle(square, .6f);
                    else g.drawRoundedRectangle(square, .6f, .8f);
                }
        } else if (i == 2 || i == 3) {
            for (int j = -1; j <= 1; ++j) {
                const float px = cx + j * 3.1f;
                g.drawLine(px, cy - 4.f, px, cy + 4.f, .85f);
                g.fillRect(px - 1.1f, cy + j * 1.7f - 1.f, 2.2f, 2.f);
            }
        } else if (i == 4) {
            juce::Path cube;
            cube.startNewSubPath(cx, cy - 4);
            cube.lineTo(cx + 4, cy - 2); cube.lineTo(cx + 4, cy + 2);
            cube.lineTo(cx, cy + 4); cube.lineTo(cx - 4, cy + 2); cube.lineTo(cx - 4, cy - 2);
            cube.closeSubPath();
            cube.startNewSubPath(cx - 4, cy - 2); cube.lineTo(cx, cy);
            cube.lineTo(cx + 4, cy - 2); cube.startNewSubPath(cx, cy); cube.lineTo(cx, cy + 4);
            g.strokePath(cube, juce::PathStrokeType(.85f));
        } else if (i == 5) drawFolder(cx - 4.f, cy - 4.f);
        else {
            for (int j = 0; j < 8; ++j) {
                const float angle = float(j) * juce::MathConstants<float>::pi / 4.f;
                g.drawLine(cx + 3.f * std::cos(angle), cy + 3.f * std::sin(angle),
                           cx + 4.1f * std::cos(angle), cy + 4.1f * std::sin(angle), 1.1f);
            }
            g.drawEllipse(cx - 3.1f, cy - 3.1f, 6.2f, 6.2f, 1.f);
            g.drawEllipse(cx - 1.1f, cy - 1.1f, 2.2f, 2.2f, .8f);
        }
        text(pages[i], x + 15, 31, (i + 1) * 320 / navigationTabs - x - 15, 13,
             i == 5 ? 7.f : 8.f, i == tab ? mainWhite : juce::Colour(0xffc4cad6));
    }

}
class NavigationHit final : public juce::Button {
public:
    NavigationHit() : juce::Button({}) {}
    void paintButton(juce::Graphics&, bool, bool) override {}
};
}
