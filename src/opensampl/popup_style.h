// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_graphics/juce_graphics.h>

namespace opensampl_popup {
inline const juce::Colour red {0xffe23b42};
inline const juce::Colour accent {0xffff777c};
inline const juce::Colour ink {0xfffff2f2};
inline const juce::Colour muted {0xffc5adb0};
inline const juce::Colour background {0xff161216};
inline const juce::Colour surface {0xff261b20};
inline const juce::Colour selected {0xff54262e};
inline const juce::Colour border {0xff664049};
inline const juce::Colour header {0xff321b23};

inline void screen(juce::Graphics& g) {
    g.fillAll(background);
    const auto width = g.getClipBounds().getWidth();
    g.setColour(header);
    g.fillRect(0, 0, width, 33);
    g.setColour(red);
    g.fillRect(0, 0, width, 2);
    g.setColour(border);
    g.fillRect(0, 32, width, 1);
}

inline void card(juce::Graphics& g, juce::Rectangle<float> bounds) {
    g.setColour(surface);
    g.fillRoundedRectangle(bounds, 6.f);
    g.setColour(border);
    g.drawRoundedRectangle(bounds.reduced(.5f), 6.f, 1.f);
    g.setColour(red);
    g.fillRoundedRectangle(bounds.getX() + 10.f, bounds.getY() + 7.f, 24.f, 2.f, 1.f);
}
}
