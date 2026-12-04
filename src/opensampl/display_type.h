// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_graphics/juce_graphics.h>
#include <chrono>
#include <cmath>

namespace opensampl_display {

// Scoped to the display pass so embedded art and other applications keep
// their original typography. The control thread sets the preference only.
inline thread_local bool largeText = false;

inline float readableHeight(float height, float limit = 100.f) {
    if (!largeText || height <= 0.f || height >= 20.f) return height;
    const float enlarged = height + std::clamp((20.f - height) * .23f, 0.f, 2.25f);
    return std::clamp(limit, height, enlarged);
}

inline juce::FontOptions type(float height, float limit = 100.f) {
    const float readable = readableHeight(height, limit);
    const auto options = juce::FontOptions(readable,
        largeText && height <= 10.f ? juce::Font::bold : juce::Font::plain);
    // Hold the approximate horizontal footprint for compact legends and tabs.
    return readable > height ? options.withHorizontalScale(height / readable) : options;
}

inline juce::FontOptions type(const juce::Typeface::Ptr& face, float height, float limit = 100.f) {
    const float readable = readableHeight(height, limit);
    const auto options = juce::FontOptions(face).withHeight(readable);
    return readable > height ? options.withHorizontalScale(height / readable) : options;
}

inline juce::FontOptions type(const juce::String& family, float height, int style) {
    const float readable = readableHeight(height);
    const auto options = juce::FontOptions(family, readable, style);
    return readable > height ? options.withHorizontalScale(height / readable) : options;
}

inline void transportRhythm(juce::Graphics& g, bool metronome, bool moving, bool countIn,
                            int remainingCount, int bpm, juce::Colour accent, float xOffset = 0.f) {
    if (metronome || remainingCount > 0) {
        g.setColour(juce::Colour(0xffe5b35c));
        juce::Path body;
        body.startNewSubPath(xOffset + 203.f, 5.f);
        body.lineTo(xOffset + 196.f, 23.f);
        body.lineTo(xOffset + 210.f, 23.f);
        body.closeSubPath();
        g.strokePath(body, juce::PathStrokeType(1.2f));
        g.drawLine(xOffset + 195.f, 24.f, xOffset + 211.f, 24.f, 1.3f);
        float swing = 0.f;
        if (moving || remainingCount > 0) {
            const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count();
            const double beats = double(nowMs) * double(std::max(1, bpm)) / 60000.0;
            swing = float(std::sin(beats * juce::MathConstants<double>::pi)) * 5.f;
        }
        g.drawLine(xOffset + 203.f, 18.f, xOffset + 203.f + swing, 7.f, 1.6f);
        g.fillEllipse(xOffset + 201.5f + swing, 5.5f, 3.f, 3.f);
    }
    for (int beat = 0; beat < 4; ++beat) {
        const bool lit = remainingCount > 0 ? beat < remainingCount : countIn;
        g.setColour(lit ? accent : juce::Colour(0xff56656c));
        g.fillRoundedRectangle(xOffset + 213.f + 2.8f * float(beat), beat == 0 ? 9.f : 12.f,
                               1.8f, beat == 0 ? 11.f : 8.f, .6f);
    }
}

} // namespace opensampl_display
