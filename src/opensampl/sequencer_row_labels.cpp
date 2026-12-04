// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/display_type.h"
#include "opensampl/sequencer_row_labels.h"
#include <initializer_list>
#include <iterator>

namespace opensampl_grid_labels {
juce::String pitchLabel(int pitch) {
    static constexpr const char* names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    pitch = std::clamp(pitch, 0, 127);
    return juce::String(names[pitch % 12]) + juce::String(pitch / 12 - 1);
}

void drawPianoKey(juce::Graphics& g, juce::Rectangle<int> bounds, int pitch, bool focused) {
    const bool accidental = blackKey(pitch);
    const auto ivory = juce::Colour(0xffe9e3d8), ink = juce::Colour(0xff222932);
    const auto focus = juce::Colour(0xff77decc);
    g.setColour(focused && !accidental ? focus : ivory);
    g.fillRect(bounds);
    if (accidental) {
        auto black = bounds.withWidth(bounds.getWidth() - 8);
        g.setColour(juce::Colour(0xff25313b));
        g.fillRect(black);
        if (bounds.getHeight() > 9) {
            g.setColour(juce::Colour(0xff40505e));
            g.fillRect(black.withWidth(2));
        }
        if (focused) {
            g.setColour(focus);
            g.fillRect(bounds.withLeft(bounds.getRight() - 8));
        }
    } else {
        g.setColour(focused ? juce::Colour(0xff4eb8a8) : juce::Colour(0xffbbc0bd));
        g.fillRect(bounds.withLeft(bounds.getRight() - 2));
    }
    g.setColour(accidental ? (focused ? focus : ivory) : ink);
    g.setFont(juce::Font(opensampl_display::type(bounds.getHeight() < 10 ? 7.f : 10.f)));
    g.drawFittedText(pitchLabel(pitch), bounds.getX() + 4, bounds.getY(), 29, bounds.getHeight(),
                     juce::Justification::centredLeft, 1);
}

void drawDrumIcon(juce::Graphics& g, DrumIcon icon, juce::Rectangle<float> bounds, juce::Colour colour) {
    const float scale = std::min(bounds.getWidth(), bounds.getHeight()) / 20.f;
    const auto x = [&](float value) { return bounds.getCentreX() + (value - 10.f) * scale; };
    const auto y = [&](float value) { return bounds.getCentreY() + (value - 10.f) * scale; };
    const float width = std::max(.85f, 1.65f * scale);
    const auto line = [&](float ax, float ay, float bx, float by) {
        g.drawLine(x(ax), y(ay), x(bx), y(by), width);
    };
    const auto oval = [&](float left, float top, float w, float h) {
        g.drawEllipse(x(left), y(top), w * scale, h * scale, width);
    };
    const auto dot = [&](float cx, float cy) {
        const float r = std::max(.55f, .9f * scale);
        g.fillEllipse(x(cx) - r, y(cy) - r, r * 2.f, r * 2.f);
    };
    const auto outline = [&](std::initializer_list<juce::Point<float>> points, bool close = false) {
        juce::Path path;
        path.startNewSubPath(x(points.begin()->x), y(points.begin()->y));
        for (auto it = std::next(points.begin()); it != points.end(); ++it) path.lineTo(x(it->x), y(it->y));
        if (close) path.closeSubPath();
        g.strokePath(path, juce::PathStrokeType(width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    };
    g.setColour(colour);
    switch (icon) {
        case DrumIcon::Auto:
            outline({{3,16},{10,3},{17,16}});
            line(6,12,14,12);
            break;
        case DrumIcon::Kick:
            oval(3,2,14,14); oval(6,5,8,8);
            line(5,14,3,18); line(15,14,17,18);
            break;
        case DrumIcon::Snare:
            oval(2,4,16,5);
            outline({{2,7},{2,13},{5,15},{15,15},{18,13},{18,7}});
            line(3,12,17,12);
            line(6,11,8,14); line(10,11,12,14);
            break;
        case DrumIcon::ClosedHat:
        case DrumIcon::OpenHat: {
            const float gap = icon == DrumIcon::OpenHat ? 4.f : 1.f;
            outline({{2,9},{8,7},{12,7},{18,9}}, true);
            line(2,9+gap,18,9+gap);
            line(10,9+gap,10,18); line(7,18,13,18);
            break;
        }
        case DrumIcon::Crash:
            outline({{2,10},{9,6},{13,5},{18,7}});
            line(7,11,16,8);
            line(11,9,11,18); line(8,18,14,18);
            line(3,6,2,3); line(6,5,7,2);
            break;
        case DrumIcon::Ride:
            outline({{2,10},{7,8},{9,5},{12,5},{14,8},{18,10}}, true);
            line(10,10,10,18); line(7,18,13,18);
            break;
        case DrumIcon::Clap:
            outline({{3,13},{6,16},{11,17},{16,12},{14,9},{11,12},{6,8},{4,10}}, true);
            line(7,5,6,2); line(11,5,12,2); line(15,6,18,4);
            break;
        case DrumIcon::Tom:
            oval(4,3,12,5);
            outline({{4,6},{5,15},{8,17},{12,17},{15,15},{16,6}});
            line(8,8,8,14); line(12,8,12,14);
            break;
        case DrumIcon::Sample:
            g.drawRoundedRectangle(x(1), y(4), 18.f * scale, 12.f * scale, scale, width);
            outline({{3,10},{6,10},{8,6},{11,14},{13,8},{15,10},{17,10}});
            break;
        case DrumIcon::Sfx:
            outline({{11,2},{4,11},{9,11},{7,18},{17,8},{12,8}}, true);
            break;
        case DrumIcon::Cowbell:
            outline({{6,3},{13,3},{17,15},{3,16}}, true);
            line(4,13,16,12);
            break;
        case DrumIcon::Stick:
            line(3,15,16,4); line(7,17,18,6);
            dot(16,4); dot(18,6);
            break;
        case DrumIcon::Tambourine:
            oval(3,3,14,14);
            dot(10,2); dot(10,18); dot(2,10); dot(18,10);
            line(7,10,13,10);
            break;
        case DrumIcon::Congas:
            oval(2,5,7,3); oval(11,3,7,3);
            outline({{2,7},{4,16},{7,16},{9,7}});
            outline({{11,5},{13,17},{16,17},{18,5}});
            break;
        case DrumIcon::Shaker:
            g.drawRoundedRectangle(x(7), y(4), 7.f * scale, 12.f * scale, 2.f * scale, width);
            line(7,7,14,7); line(7,13,14,13);
            line(4,6,2,8); line(4,12,2,14); line(16,6,18,8); line(16,12,18,14);
            break;
    }
}
} // namespace opensampl_grid_labels
