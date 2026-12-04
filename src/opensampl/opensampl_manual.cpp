// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/popup_style.h"
#include <opensampl-manual.h>

namespace {
using opensampl_manual::chapters;
constexpr int chapterCount = int(std::size(chapters));
constexpr int visibleChapters = 6;
constexpr int contentsTop = 47, rowHeight = 27, footerTop = 218;
constexpr int bodyTop = 44, bodyBottom = 214, captionTop = 183;
constexpr float bodyWidth = 296.f, bodySize = 14.f;
using opensampl_popup::accent;
using opensampl_popup::background;
using opensampl_popup::border;
using opensampl_popup::header;
using opensampl_popup::ink;
using opensampl_popup::muted;
using opensampl_popup::red;
using opensampl_popup::selected;

int firstChapter(int selected) {
    return std::clamp(selected - visibleChapters + 1, 0, std::max(0, chapterCount - visibleChapters));
}

void label(juce::Graphics& g, const juce::String& title, int x, int y, int width,
           int height, float size, juce::Colour colour,
           juce::Justification alignment = juce::Justification::centredLeft) {
    g.setColour(colour);
    const juce::Font font {juce::FontOptions(size)};
    const float measured = juce::GlyphArrangement::getStringWidth(font, title);
    g.setFont(measured > width ? font.withHorizontalScale(float(width) / measured) : font);
    g.drawText(title, x, y, width, height, alignment, false);
}

float topOf(const juce::TextLayout::Line& line) {
    return line.lineOrigin.y - line.ascent;
}

float bottomOf(const juce::TextLayout::Line& line) {
    return line.lineOrigin.y + line.descent;
}

}

void OpenSamplApp::paginateManualChapter() {
    if (manualLayoutChapter == manualChapter) return;

    manualReadingPages.clear();
    manualBodyLayouts.clear();
    const auto& chapter = chapters[manualChapter];
    manualBodyLayouts.resize(size_t(chapter.count));
    for (int index = 0; index < chapter.count; ++index) {
        const auto& source = chapter.pages[index];
        auto& layout = manualBodyLayouts[size_t(index)];
        juce::AttributedString body;
        body.setJustification(juce::Justification::topLeft);
        body.setLineSpacing(2.f);
        body.append(juce::String::fromUTF8(source.body), juce::Font(juce::FontOptions(bodySize)), ink);
        layout.createLayout(body, bodyWidth);
        if (source.image) {
            const float captionHeight = layout.getHeight();
            const bool fits = captionHeight <= bodyBottom - captionTop;
            manualReadingPages.push_back({index, 0.f, fits ? captionHeight : 0.f, true, false});
            if (fits) continue;
        }

        for (int first = 0; first < layout.getNumLines();) {
            const float top = topOf(layout.getLine(first));
            int end = first + 1;
            while (end < layout.getNumLines() &&
                   bottomOf(layout.getLine(end)) - top <= bodyBottom - bodyTop)
                ++end;
            manualReadingPages.push_back({index, top, bottomOf(layout.getLine(end - 1)) - top,
                                         false, source.image != nullptr || first != 0});
            first = end;
        }
    }
    manualLayoutChapter = manualChapter;
}

void OpenSamplApp::openManual() {
    manualOpen = true;
    manualReading = false;
    manualZoom = false;
    settingsDisplayRefresh.store(true);
}

int OpenSamplApp::manualButtonAt(int x, int y) {
    if (manualZoom) return int(SurfaceButton::WheelPush);
    if (y >= footerTop && x >= 8 && x < 312)
        return int(SurfaceButton::TopLeft) + std::min(2, (x - 8) / 102);
    if (manualReading) {
        paginateManualChapter();
        if (manualReadingPages[size_t(manualPage)].image && y >= 40 && y < 203)
            return int(SurfaceButton::WheelPush);
    } else if (x >= 10 && x < 310 && y >= contentsTop && y < contentsTop + visibleChapters * rowHeight) {
        const int hit = firstChapter(manualChapter) + (y - contentsTop) / rowHeight;
        if (hit < chapterCount) {
            manualChapter = hit;
            return int(SurfaceButton::WheelPush);
        }
    }
    return -1;
}

bool OpenSamplApp::manualSurface(const SurfaceEvent& event) {
    if (is_button(event.input, SurfaceButton::Shift)) {
        shiftHeld.store(event.input.pressed);
        return true;
    }
    if (event.pad >= 0 && event.pad < 16) {
        // Let note-offs for pads played before opening the book reach the app.
        return (event.midi.status & 0xf0) == 0x90 && event.midi.value != 0;
    }
    if (is_button(event.input, SurfaceButton::Stop) || is_control(event.input, SurfaceControl::MainVolume))
        return false;

    const auto& input = event.input;
    int delta = !event.syncing && is_control(input, SurfaceControl::Wheel) ? input.delta : 0;
    if (input.pressed) {
        if (is_button(input, SurfaceButton::TopLeft)) {
            if (manualZoom) manualZoom = false;
            else if (manualReading) manualReading = false;
            else manualOpen = false;
        } else if (is_button(input, SurfaceButton::WheelPush) ||
                   (!manualReading && is_button(input, SurfaceButton::TopMiddle))) {
            if (!manualReading) {
                paginateManualChapter();
                manualPage = 0;
                manualReading = true;
            } else if (manualReadingPages[size_t(manualPage)].image) manualZoom = !manualZoom;
        } else if (is_button(input, SurfaceButton::TopRight) || is_button(input, SurfaceButton::Plus))
            delta = 1;
        else if (is_button(input, SurfaceButton::TopMiddle) || is_button(input, SurfaceButton::Minus))
            delta = -1;
    }
    if (delta) {
        manualZoom = false;
        if (manualReading)
            manualPage = std::clamp(manualPage + delta, 0, int(manualReadingPages.size()) - 1);
        else
            manualChapter = std::clamp(manualChapter + delta, 0, chapterCount - 1);
    }
    if (input.pressed || delta) settingsDisplayRefresh.store(true);
    return true;
}

void OpenSamplApp::drawManual(juce::Graphics& g) {
    g.fillAll(background);
    if (!manualZoom) {
        g.setColour(header);
        g.fillRect(0, 0, 320, 42);
        g.setColour(red);
        g.fillRect(0, 0, 320, 2);
        g.setColour(opensampl_popup::surface);
        g.fillRect(0, footerTop, 320, 240 - footerTop);
        g.setColour(border);
        g.fillRect(0, 41, 320, 1);
        g.fillRect(0, footerTop - 1, 320, 1);
    }
    if (!manualReading) {
        label(g, "User Manual", 12, 6, 205, 25, 21, ink);
        label(g, juce::String(manualChapter + 1) + " / " + juce::String(chapterCount),
              224, 9, 84, 18, 11, muted, juce::Justification::centredRight);
        label(g, "Contents", 12, 30, 148, 14, 11, muted);
        label(g, "Wheel to browse", 163, 30, 145, 14, 10, muted, juce::Justification::centredRight);
        const int first = firstChapter(manualChapter);
        for (int row = 0; row < visibleChapters && first + row < chapterCount; ++row) {
            const int index = first + row;
            const int y = contentsTop + row * rowHeight;
            const bool focused = index == manualChapter;
            g.setColour(focused ? selected : opensampl_popup::surface);
            g.fillRoundedRectangle(10.f, float(y), 300.f, 24.f, 4.f);
            if (focused) {
                g.setColour(red);
                g.fillRoundedRectangle(11.f, float(y + 4), 3.f, 16.f, 1.5f);
            }
            label(g, juce::String::fromUTF8(chapters[index].title), 19, y, 268, 24, 13, focused ? accent : ink);
            if (focused) label(g, ">", 289, y, 14, 24, 12, accent);
        }
        label(g, "B1 SETTINGS", 10, footerTop, 90, 20, 10, muted);
        label(g, "B2 / PUSH OPEN", 106, footerTop, 108, 20, 10, accent, juce::Justification::centred);
        label(g, "B3 NEXT", 228, footerTop, 82, 20, 10, muted, juce::Justification::centredRight);
        return;
    }

    paginateManualChapter();
    const auto& chapter = chapters[manualChapter];
    const auto& reading = manualReadingPages[size_t(manualPage)];
    const auto& page = chapter.pages[reading.source];
    if (reading.image && manualImageBytes != page.image) {
        manualImage = juce::ImageFileFormat::loadFrom(page.image, page.size);
        manualImageBytes = page.image;
    }
    if (reading.image && manualZoom && manualImage.isValid()) {
        g.setImageResamplingQuality(juce::Graphics::mediumResamplingQuality);
        g.drawImageWithin(manualImage, 0, 0, 320, 240, juce::RectanglePlacement::centred);
        return;
    }

    label(g, juce::String::fromUTF8(chapter.title), 12, 4, 232, 14, 10, accent);
    label(g, juce::String(manualPage + 1) + " / " + juce::String(manualReadingPages.size()),
          238, 4, 69, 14, 10, muted, juce::Justification::centredRight);
    const auto title = juce::String::fromUTF8(page.title);
    label(g, reading.continued ? title + " (cont.)" : title, 12, 17, 296, 23, 18, ink);
    if (reading.image && manualImage.isValid()) {
        const int imageHeight = reading.height > 0.f ? captionTop - 44 : 155;
        g.setColour(opensampl_popup::surface);
        g.fillRoundedRectangle(54.f, 41.f, 212.f, float(imageHeight + 4), 4.f);
        g.setImageResamplingQuality(juce::Graphics::mediumResamplingQuality);
        g.drawImageWithin(manualImage, 56, 42, 208, imageHeight, juce::RectanglePlacement::centred);
        label(g, "PUSH", 270, 100, 42, 19, 10, accent);
        label(g, "FULL", 270, 114, 42, 19, 10, accent);
    }
    if (reading.height > 0.f) {
        const int top = reading.image ? captionTop : bodyTop;
        juce::Graphics::ScopedSaveState clip(g);
        g.reduceClipRegion(12, top, int(bodyWidth), int(std::ceil(reading.height)));
        const auto& body = manualBodyLayouts[size_t(reading.source)];
        body.draw(g, {12.f, float(top) - reading.top, bodyWidth, body.getHeight()});
    }

    label(g, "B1 CONTENTS", 10, footerTop, 96, 20, 10, muted);
    label(g, "B2 PREV", 110, footerTop, 100, 20, 10, muted, juce::Justification::centred);
    label(g, "B3 NEXT", 228, footerTop, 82, 20, 10, muted, juce::Justification::centredRight);
}
