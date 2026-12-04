// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/display_type.h"
#include "opensampl/insert_visualizer.h"
#include <algorithm>
#include <chrono>
#include <cmath>

namespace opensampl_fx {
juce::Colour insertVisualColour(Effect type) {
    constexpr unsigned colors[] = {
        0x8a9fae, 0xff985e, 0x6fd4c2, 0xd1bd77, 0x61d5e9, 0xffae6d,
        0xff658f, 0xb89af4, 0x83d8b2, 0xa4b9ed, 0xd0a7fc, 0xffd36b, 0x7ee2cd,
        0xb69eff, 0x6bc8ff, 0x55e8a5, 0x8fdfba, 0xe6b3dd, 0xf282ab, 0x71dcef,
        0x82e7ae, 0xbc9aff, 0xe49afe, 0x79cef3, 0xf77d83
    };
    return juce::Colour(0xff000000u | colors[int(type)]);
}

void drawInsertVisual(juce::Graphics& g, Effect type, float amount, float mix, float peak, bool bypassed) {
    constexpr float left = 19.f, width = 219.f, top = 93.f, height = 38.f;
    constexpr float pi = juce::MathConstants<float>::pi;
    const auto accent = insertVisualColour(type);
    const auto colour = bypassed ? juce::Colour(0xff81909c) : accent;
    const auto elapsed = std::chrono::steady_clock::now().time_since_epoch();
    const float time = float(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count() % 60000) * .001f;
    const float phase = bypassed ? 0.f : time * (1.f + amount * 7.f);
    const float activity = std::clamp(peak, 0.f, 1.f);
    g.setGradientFill({juce::Colour(0xff534337), 14.f, 90.f,
                       juce::Colour(0xff181415), 14.f, 134.f, false});
    g.fillRoundedRectangle(14.f, 90.f, 292.f, 44.f, 5.f);
    g.setColour(juce::Colour(0xff17130f));
    g.fillRoundedRectangle(19.f, 93.f, 220.f, 38.f, 3.f);
    g.setColour(juce::Colour(0xffa38665));
    g.drawRoundedRectangle(14.5f, 90.5f, 291.f, 43.f, 5.f, 1.f);
    for (const float x : {16.f, 300.f}) {
        g.fillEllipse(x, 91.f, 3.f, 3.f);
        g.fillEllipse(x, 130.f, 3.f, 3.f);
    }
    g.setColour(colour.withAlpha(.17f));
    for (int i = 1; i < 8; ++i)
        g.drawVerticalLine(int(left + width * float(i) / 8.f), top, top + height);
    g.drawHorizontalLine(int(top + height / 2), left, left + width);

    const auto plot = [&](const auto& curve, float opacity = 1.f) {
        juce::Path path;
        for (int i = 0; i <= 72; ++i) {
            const float x = float(i) / 72.f;
            const float y = top + height * std::clamp(curve(x), .05f, .95f);
            if (!i) path.startNewSubPath(left, y);
            else path.lineTo(left + x * width, y);
        }
        g.setColour(colour.withAlpha(opacity));
        g.strokePath(path, juce::PathStrokeType(1.4f));
    };
    const auto dot = [&](float x, float y, float radius) {
        g.setColour(colour);
        g.fillEllipse(left + width*x-radius, top + height*y-radius, radius*2, radius*2);
    };
    const auto envelope = [&](float x) { return std::exp(-x * (5.f - 3.4f * amount)); };
    switch (type) {
    case Effect::Drive:
        plot([&](float x) { return .5f - .43f * std::tanh((x - .5f) * (2.f + amount*14.f)); });
        dot(.5f + .45f * activity, .5f - .43f * std::tanh(activity * (1.f + amount*7.f)), 2.f);
        break;
    case Effect::Saturation:
        plot([&](float x) { return .5f - .42f * std::tanh(std::sin(x*4*pi-phase) * (.7f + amount*4.f)); });
        break;
    case Effect::LowPass:
    case Effect::HighPass:
    case Effect::TiltEq: {
        const float cutoff = .15f + .7f*amount;
        plot([&](float x) {
            if (type == Effect::TiltEq) return .5f + (x - .5f) * (1.6f - 3.2f * amount);
            const float rolloff = .5f + .36f * std::tanh((x - cutoff) * 9.f);
            return type == Effect::LowPass ? rolloff : 1.f - rolloff;
        });
        break;
    }
    case Effect::Transient:
        plot([&](float x) { return .84f - (.25f + amount*.5f) * envelope(x) * (1.f - std::exp(-x*85.f)); });
        break;
    case Effect::Bitcrush:
        plot([&](float x) {
            const float steps = 24.f - 16.f*amount;
            return .5f + .35f*std::round(std::sin(std::floor(x*steps)/steps*4*pi-phase)*4.f)/4.f;
        });
        break;
    case Effect::StereoWidth:
    case Effect::AutoPan: {
        const float spread = type == Effect::AutoPan ? .35f * std::sin(phase) : .4f*amount;
        dot(.5f - spread, .32f, 3.f);
        dot(.5f + spread, .68f, 3.f);
        g.drawLine(left + width * (.5f-spread), top + height*.32f,
                   left + width * (.5f+spread), top + height*.68f);
        break;
    }
    case Effect::Gate:
    case Effect::Limiter: {
        const float threshold = .82f - .67f*amount;
        plot([&](float x) { return type == Effect::Gate ? (x < threshold ? .83f : .25f)
                                                      : std::max(threshold, .85f - x*.8f); });
        dot(activity, .44f, 2.f);
        break;
    }
    case Effect::DeEsser:
        plot([&](float x) { const float distance = (x-.73f)*9.f; return .31f + amount*.54f*std::exp(-distance*distance); });
        break;
    case Effect::Reverb:
        for (int i = 0; i < 33; ++i) {
            const float x = float(i)/32.f;
            const float y = .5f + .42f*envelope(x)*std::sin(float(i)*2.39f+phase);
            dot(x, y, 1.f + 1.3f*envelope(x));
        }
        break;
    case Effect::Delay:
    case Effect::VocalDelay:
        for (int tap = 0; tap < 7; ++tap) {
            const float x = .03f + tap*(.068f + .083f*amount);
            if (x > .98f) break;
            const float y = .9f - .72f*envelope(x);
            g.setColour(colour.withAlpha(.5f + .35f*std::sin(phase-tap)));
            const float baseline = type == Effect::VocalDelay && tap % 2 ? .55f : .93f;
            g.drawLine(left+width*x, top+height*(y*.6f), left+width*x, top+height*baseline, 2.f);
        }
        break;
    case Effect::Tremolo:
        plot([&](float x) { return .52f + (.08f + .29f*mix)*std::sin(x*4*pi-phase); });
        break;
    case Effect::Flanger:
        plot([&](float x) { return .24f + .55f*std::pow(.5f+.5f*std::cos(x*28.f+phase), 5.f); });
        break;
    case Effect::Chorus:
        for (int line = 0; line < 3; ++line)
            plot([&](float x) { return .5f + .27f*std::sin(x*10.f + phase + line*(.3f+amount)); }, 1.f-line*.23f);
        break;
    case Effect::Phaser:
        plot([&](float x) {
            return .24f + .55f*std::pow(.5f+.5f*std::cos(x*x*21.f + std::sin(phase)*2.f), 6.f);
        });
        break;
    case Effect::Multiband:
        for (int band = 0; band < 3; ++band) {
            const float x = left + band*73.f;
            g.setColour(colour.withAlpha(.2f));
            g.fillRoundedRectangle(x+3, top+13, 62, 10, 2);
            g.setColour(colour);
            g.fillRoundedRectangle(x+3, top+13, 62.f*mix, 10, 2);
        }
        break;
    default: break;
    }
    g.setFont(juce::Font(opensampl_display::type(8.f)));
    g.setColour(colour);
    g.drawText(bypassed ? "BYPASS" : "LEVEL", 249, 92, 48, 13, juce::Justification::centred);
    g.setColour(colour.withAlpha(.2f));
    g.fillRoundedRectangle(250.f, 111.f, 45.f, 7.f, 2.f);
    g.setColour(colour);
    if (activity > 0)
        g.fillRoundedRectangle(250.f, 111.f, 45.f*std::sqrt(activity), 7.f, 2.f);
}
}
