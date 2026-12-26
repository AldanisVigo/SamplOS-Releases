// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/page_painter.h"

namespace opensampl_display {

void PagePainter::text(const juce::String& value, int x, int y, int w, int h, float size, juce::Colour colour, juce::Justification align) const {
    g.setColour(colour);
    g.setFont(juce::Font(opensampl_display::type(font, size, float(h))));
    if (opensampl_display::largeText)
        g.drawFittedText(value, x, y, w, h, align, 1, .83f);
    else
        g.drawText(value, x, y, w, h, align, true);
}

void PagePainter::box(int x, int y, int w, int h, juce::Colour fill, bool selected) const {
    g.setColour(fill); g.fillRoundedRectangle(float(x), float(y), float(w), float(h), 3.0f);
    g.setColour(selected ? accent : line); g.drawRoundedRectangle(float(x)+0.5f, float(y)+0.5f, float(w)-1.0f, float(h)-1.0f, 3.0f, 1.0f);
}

void PagePainter::meter(int x, int y, int w, float value, juce::Colour colour) const {
    value = std::clamp(value, 0.0f, 1.0f);
    g.setColour(line); g.fillRect(x,y,w,5);
    g.setColour(colour); g.fillRect(x,y,int(float(w)*value),5);
}

void PagePainter::mainGradient(juce::Rectangle<float> rect, float radius, uint32_t top, uint32_t bottom) const {
    g.setGradientFill(juce::ColourGradient(juce::Colour(top), rect.getX(), rect.getY(),
                                         juce::Colour(bottom), rect.getX(), rect.getBottom(), false));
    g.fillRoundedRectangle(rect, radius);
}

void PagePainter::mainFolder(float x, float y, float scale) const {
    juce::Path folder;
    folder.startNewSubPath(x, y + 9 * scale);
    folder.lineTo(x, y + 2 * scale);
    folder.quadraticTo(x, y, x + 2 * scale, y);
    folder.lineTo(x + 6 * scale, y);
    folder.lineTo(x + 9 * scale, y + 3 * scale);
    folder.lineTo(x + 14 * scale, y + 3 * scale);
    folder.quadraticTo(x + 17 * scale, y + 3 * scale, x + 17 * scale, y + 6 * scale);
    folder.lineTo(x + 17 * scale, y + 12 * scale);
    folder.quadraticTo(x + 17 * scale, y + 14 * scale, x + 15 * scale, y + 14 * scale);
    folder.lineTo(x + 2 * scale, y + 14 * scale);
    folder.quadraticTo(x, y + 14 * scale, x, y + 12 * scale);
    folder.lineTo(x, y + 9 * scale);
    folder.quadraticTo(x + 1 * scale, y + 5 * scale, x + 4 * scale, y + 5 * scale);
    folder.lineTo(x + 17 * scale, y + 5 * scale);
    g.strokePath(folder, juce::PathStrokeType(std::max(.85f, 1.25f * scale), juce::PathStrokeType::curved));
}

} // namespace opensampl_display
