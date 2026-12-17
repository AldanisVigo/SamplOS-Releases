// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_graphics/juce_graphics.h>
#include <algorithm>
#include <array>
#include <cmath>

namespace opensampl_knob_fx {

struct PluginInsertPanel {
    juce::Image background;
    juce::Colour accent = juce::Colour(0xfff4bf66);
    float knobX = 0.f, knobY = 0.f, knobRadius = 0.f;
    juce::Rectangle<int> mixLabel, bypassLabel, tempoLabel;
    float quarterNotes = 0.f;

    static PluginInsertPanel load(const juce::File& bundle) {
        PluginInsertPanel panel;
        const auto skins = bundle.getChildFile("Plugin Skins");
        const auto descriptor = skins.getChildFile("insert-panel.json");
        if (skins.isSymbolicLink() || descriptor.isSymbolicLink() ||
            !descriptor.existsAsFile() || descriptor.getSize() > 8192) return {};
        const auto json = juce::JSON::parse(descriptor);
        if (json.getProperty("version", 0) != juce::var(1)) return {};
        const auto filename = json.getProperty("background", {}).toString();
        if (filename.isEmpty() || filename.containsAnyOf("/\\:") || !filename.endsWithIgnoreCase(".png")) return {};
        const auto image = skins.getChildFile(filename);
        if (image.isSymbolicLink() || !image.existsAsFile() || image.getSize() > 500000) return {};
        auto stream = image.createInputStream();
        if (!stream || stream->readInt64BigEndian() != int64_t(0x89504e470d0a1a0aULL) ||
            stream->readIntBigEndian() != 13 || stream->readIntBigEndian() != 0x49484452 ||
            stream->readIntBigEndian() != 300 || stream->readIntBigEndian() != 130) return {};
        stream->setPosition(0);
        panel.background = juce::PNGImageFormat().decodeImage(*stream);
        if (!panel.background.isValid()) return {};
        const auto box = [](const juce::var& value) {
            const auto* coordinates = value.getArray();
            if (!coordinates || coordinates->size() != 4) return juce::Rectangle<int>{};
            std::array<int, 4> bounded {};
            for (int i = 0; i < 4; ++i) {
                if (!(*coordinates)[i].isInt()) return juce::Rectangle<int>{};
                bounded[size_t(i)] = int((*coordinates)[i]);
                if (bounded[size_t(i)] < 0 || bounded[size_t(i)] > 300) return juce::Rectangle<int>{};
            }
            const juce::Rectangle<int> area(bounded[0], bounded[1], bounded[2], bounded[3]);
            return juce::Rectangle<int>(0, 0, 300, 130).contains(area) ? area : juce::Rectangle<int>{};
        };
        panel.mixLabel = box(json.getProperty("mixLabel", {}));
        panel.bypassLabel = box(json.getProperty("bypassLabel", {}));
        if (panel.mixLabel.isEmpty() || panel.bypassLabel.isEmpty()) return {};
        const auto accentText = json.getProperty("accent", {}).toString();
        if (accentText.length() == 8 && accentText.containsOnly("0123456789abcdefABCDEF"))
            panel.accent = juce::Colour(uint32_t(accentText.getHexValue32()));
        const auto knob = json.getProperty("mixKnob", {});
        panel.knobX = float(knob.getProperty("x", 0));
        panel.knobY = float(knob.getProperty("y", 0));
        const float radius = float(knob.getProperty("radius", 0));
        if (radius >= 8.f && radius <= 50.f && panel.knobX >= radius + 2 &&
            panel.knobX <= 298 - radius && panel.knobY >= radius + 2 && panel.knobY <= 128 - radius)
            panel.knobRadius = radius;
        const auto timing = json.getProperty("tempo", {});
        const float beats = float(timing.getProperty("quarterNotes", 0));
        if (beats >= .125f && beats <= 16.f) {
            panel.quarterNotes = beats;
            panel.tempoLabel = box(timing.getProperty("label", {}));
        }
        return panel;
    }

    bool draw(juce::Graphics& g, float mix, float tempo, bool bypassed) const {
        if (!background.isValid()) return false;
        constexpr int x = 10, y = 73;
        g.drawImageAt(background, x, y);
        const auto foreground = juce::Colour(0xfff6ecd8), dim = juce::Colour(0xff9cacaf);
        const auto active = bypassed ? dim : accent;
        const auto text = [&](const juce::String& value, juce::Rectangle<int> area, float size,
                              juce::Colour colour, juce::Justification alignment) {
            if (area.isEmpty()) return;
            g.setColour(colour);
            g.setFont(juce::Font(juce::FontOptions(size, juce::Font::bold)));
            g.drawFittedText(value, area.translated(x, y), alignment, 1);
        };
        if (knobRadius > 0.f) {
            const float cx = x + knobX, cy = y + knobY;
            constexpr float start = 3.82f, end = 8.75f;
            const float angle = start + (end - start) * std::clamp(mix, 0.f, 1.f);
            juce::Path ring;
            ring.addCentredArc(cx, cy, knobRadius, knobRadius, 0.f, start, end, true);
            g.setColour(juce::Colour(0xff0c161d));
            g.strokePath(ring, juce::PathStrokeType(3.f));
            if (mix > 0.f) {
                ring.clear();
                ring.addCentredArc(cx, cy, knobRadius, knobRadius, 0.f, start, angle, true);
                g.setColour(active);
                g.strokePath(ring, juce::PathStrokeType(3.f));
            }
            g.setColour(active);
            g.drawLine(cx + std::sin(angle) * knobRadius * .38f, cy - std::cos(angle) * knobRadius * .38f,
                       cx + std::sin(angle) * knobRadius * .69f, cy - std::cos(angle) * knobRadius * .69f, 2.5f);
        }
        if (quarterNotes > 0.f)
            text(juce::String(juce::roundToInt(60000.f * quarterNotes / std::clamp(tempo, 30.f, 300.f))) + " ms",
                 tempoLabel, 9.f, dim, juce::Justification::centredLeft);
        text("K2 MIX " + juce::String(juce::roundToInt(100.f * mix)) + "%", mixLabel, 11.f, foreground,
             juce::Justification::centred);
        text(bypassed ? "B3 ENABLE" : "B3 BYPASS", bypassLabel, 9.f, active, juce::Justification::centred);
        return true;
    }
};

} // namespace opensampl_knob_fx
