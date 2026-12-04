// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/boot_screen.h"
#include <algorithm>
#include <cmath>

namespace opensampl {
void drawBootScreen(juce::Graphics& g, int progress, double elapsedSeconds) {
    constexpr float pi = juce::MathConstants<float>::pi;
    constexpr float cx = 160.f, cy = 81.f;
    const auto ink = juce::Colour(0xfff3ede8);
    const auto steel = juce::Colour(0xffa4abb3);
    const auto red = juce::Colour(0xffff6b65);
    const auto warm = juce::Colour(0xffffb18a);
    const int percent = std::clamp(progress, 0, 100);
    const float time = float(elapsedSeconds);

    g.fillAll(juce::Colour(0xff10141c));
    juce::ColourGradient glow(juce::Colour(0xff382029), cx, cy,
                               juce::Colour(0xff10141c), cx, cy + 100.f, true);
    g.setGradientFill(glow);
    g.fillRect(0, 0, 320, 194);

    // Oscilloscope line inside the wordmark's O. Keep the outline anchored
    // while the waveform and the highlight travel across it independently.
    g.setColour(juce::Colour(0xff53343e));
    g.drawEllipse(cx - 37.f, cy - 37.f, 74.f, 74.f, 1.2f);
    g.setColour(juce::Colour(0xff883e49));
    g.drawEllipse(cx - 30.f, cy - 30.f, 60.f, 60.f, 1.4f);
    juce::Path arc;
    const float angle = std::fmod(time * 2.9f, 2.f * pi);
    arc.addCentredArc(cx, cy, 37.f, 37.f, 0.f, angle, angle + .72f * pi, true);
    g.setColour(red);
    g.strokePath(arc, juce::PathStrokeType(2.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    const float end = angle + .72f * pi;
    g.setColour(warm);
    g.fillEllipse(cx + std::sin(end) * 37.f - 2.5f, cy - std::cos(end) * 37.f - 2.5f, 5.f, 5.f);

    juce::Path waveform;
    for (int x = 0; x <= 52; ++x) {
        const float u = float(x) / 52.f;
        const float envelope = std::sin(pi * u);
        const float signal = std::sin(4.f * pi * u - time * 6.f) +
            .28f * std::sin(10.f * pi * u + time * 4.f);
        const float y = cy - 12.f * envelope * signal;
        if (x == 0) waveform.startNewSubPath(cx - 26.f, y);
        else waveform.lineTo(cx - 26.f + float(x), y);
    }
    g.setColour(red.withAlpha(.20f));
    g.strokePath(waveform, juce::PathStrokeType(5.f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour(ink);
    g.strokePath(waveform, juce::PathStrokeType(1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    g.setFont(juce::Font(juce::FontOptions(32.f).withStyle("Bold")));
    g.setColour(red);
    g.drawText("SamplOS", 0, 129, 320, 35, juce::Justification::centred);

    const char* status = percent >= 100 ? "Ready" : percent >= 90 ? "Checking controls" :
        percent >= 76 ? "Starting audio" : percent >= 36 ? "Loading pad samples" :
        percent >= 20 ? "Scanning sample library" : "Starting SamplOS";
    g.setColour(steel);
    g.setFont(juce::Font(juce::FontOptions(11.f)));
    g.drawText(status, 46, 178, 175, 14, juce::Justification::centredLeft);
    g.drawText(juce::String(percent) + "%", 225, 178, 49, 14, juce::Justification::centredRight);

    constexpr float x = 46.f, y = 197.f, width = 228.f;
    g.setColour(juce::Colour(0xff34404b));
    g.fillRoundedRectangle(x, y, width, 5.f, 2.5f);
    if (percent > 0) {
        const float fill = width * float(percent) / 100.f;
        g.setGradientFill(juce::ColourGradient(red, x, y, warm, x + width, y, false));
        g.fillRoundedRectangle(x, y, fill, 5.f, 2.5f);
    }

    g.setColour(ink);
    g.setFont(juce::Font(juce::FontOptions(12.f).withStyle("Bold")));
    g.drawText("0.1.0 Beta", 46, 207, 228, 14, juce::Justification::centred);
    g.setColour(steel);
    g.setFont(juce::Font(juce::FontOptions(10.f)));
    g.drawText("by VigoBeatz", 46, 222, 228, 13, juce::Justification::centred);
}
}
