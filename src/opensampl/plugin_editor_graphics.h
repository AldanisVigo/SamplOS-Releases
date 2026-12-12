// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "opensampl/samplos_plugin_api.h"
#include <juce_graphics/juce_graphics.h>
#include <cmath>

namespace opensampl_knob_fx {

class PluginEditorGraphics {
public:
    explicit PluginEditorGraphics(juce::Graphics& graphics) : g(graphics) {}
    ~PluginEditorGraphics() {
        while (clipDepth > 0) restoreClip(this);
    }

    const SamplOSGraphicsV1 table {
        sizeof(SamplOSGraphicsV1), this, rectangle, ellipse, line, text, clip, restoreClip, bitmap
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

    static void bitmap(void* context, float x, float y, float w, float h,
                       const uint32_t* pixels, uint32_t width, uint32_t height) {
        if (!pixels || width == 0 || height == 0 || width > 640 || height > 480 ||
            !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(w) || !std::isfinite(h) ||
            w <= 0.f || h <= 0.f) return;
        juce::Image image(juce::Image::ARGB, int(width), int(height), false);
        {
            const juce::Image::BitmapData data(image, juce::Image::BitmapData::writeOnly);
            for (uint32_t row = 0; row < height; ++row) {
                auto* target = reinterpret_cast<juce::PixelARGB*>(data.getLinePointer(int(row)));
                for (uint32_t col = 0; col < width; ++col) {
                    const auto pixel = pixels[row * width + col];
                    target[col].setARGB(uint8_t(pixel >> 24), uint8_t(pixel >> 16),
                                        uint8_t(pixel >> 8), uint8_t(pixel));
                    target[col].premultiply();
                }
            }
        }
        auto& g = static_cast<PluginEditorGraphics*>(context)->g;
        g.setOpacity(1.f);
        g.drawImage(image, juce::Rectangle<float>(x, y, w, h));
    }

    juce::Graphics& g;
    unsigned clipDepth = 0;
};

}
