// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "opensampl/samplos_plugin_api.h"
#include <juce_graphics/juce_graphics.h>

namespace opensampl_knob_fx {

class PluginEditorGraphics {
public:
    explicit PluginEditorGraphics(juce::Graphics& graphics) : g(graphics) {}
    ~PluginEditorGraphics() {
        while (clipDepth > 0) restoreClip(this);
    }

    const SamplOSGraphicsV1 table {
        sizeof(SamplOSGraphicsV1), this, rectangle, ellipse, line, text, clip, restoreClip
    };

private:
    static juce::Graphics& graphics(void* context, uint32_t color) {
        auto& graphics = static_cast<PluginEditorGraphics*>(context)->g;
        graphics.setColour(juce::Colour(color));
        return graphics;
    }

    static void rectangle(void* context, float x, float y, float w, float h, float radius, uint32_t color) {
        graphics(context, color).fillRoundedRectangle(x, y, w, h, radius);
    }

    static void ellipse(void* context, float x, float y, float w, float h, float stroke, uint32_t color) {
        graphics(context, color).drawEllipse(x, y, w, h, stroke);
    }

    static void line(void* context, float x1, float y1, float x2, float y2, float stroke, uint32_t color) {
        graphics(context, color).drawLine(x1, y1, x2, y2, stroke);
    }

    static void text(void* context, const char* value, int32_t x, int32_t y, int32_t w, int32_t h,
                     float height, uint32_t color) {
        if (!value) return;
        auto& g = graphics(context, color);
        g.setFont(juce::Font(juce::FontOptions(height, juce::Font::bold)));
        g.drawFittedText(juce::String::fromUTF8(value), x, y, w, h, juce::Justification::centredLeft, 1);
    }

    static void clip(void* context, int32_t x, int32_t y, int32_t w, int32_t h) {
        auto& self = *static_cast<PluginEditorGraphics*>(context);
        self.g.saveState();
        ++self.clipDepth;
        self.g.reduceClipRegion(x, y, w, h);
    }

    static void restoreClip(void* context) {
        auto& self = *static_cast<PluginEditorGraphics*>(context);
        if (self.clipDepth == 0) return;
        self.g.restoreState();
        --self.clipDepth;
    }

    juce::Graphics& g;
    unsigned clipDepth = 0;
};

}
