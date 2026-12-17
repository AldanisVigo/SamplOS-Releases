#include "opensampl/analog_insert_panel.h"
#include "opensampl/display_type.h"
#include "opensampl/arranger_advanced_parameters.h"
#include "opensampl/shared_fx_dynamics.h"
#include <algorithm>
#include <cmath>
#include <complex>
#include <chrono>
#include <samplos-fx-faceplates.h>
#include <amp-cabinets-art.h>
#include "opensampl/tape_reel_clock.h"

namespace opensampl_fx {
namespace {
constexpr float pi = juce::MathConstants<float>::pi;
const auto brass = juce::Colour(0xffdfb076);
const auto red = juce::Colour(0xffd94b40);
const auto panel = juce::Colour(0xff191510);
const auto ink = juce::Colour(0xfff4e1c4);

void label(juce::Graphics& g, const juce::String& value, int x, int y, int w, int h,
           juce::Colour colour = ink) {
    g.setColour(colour);
    g.setFont(juce::Font(opensampl_display::type(8.f, float(h))));
    g.drawFittedText(value, x, y, w, h, juce::Justification::centred, 1);
}

float decibels(float linear) {
    return 20.f * std::log10(std::max(linear, 1.e-5f));
}

void needleMeter(juce::Graphics& g, float x, float width, float normalized,
                 const juce::String& name, bool reduction) {
    const juce::Rectangle<float> bounds(x, 92.f, width, 58.f);
    g.setColour(juce::Colour(0xff090809));
    g.fillRoundedRectangle(bounds, 5.f);
    const auto window = bounds.reduced(4.f);
    g.setGradientFill({juce::Colour(0xffffd99c), window.getX(), window.getY(),
                       juce::Colour(0xffac6629), window.getRight(), window.getBottom(), false});
    g.fillRoundedRectangle(window, 3.f);
    g.setColour(brass);
    g.drawRoundedRectangle(window, 3.f, 1.f);
    const float cx = bounds.getCentreX(), cy = bounds.getBottom() + 7.f;
    const float rx = width * .42f, ry = 47.f;
    const auto point = [&](float fraction, float radius) {
        const float a = (fraction - .5f) * 1.58f;
        return juce::Point<float>(cx + std::sin(a) * rx * radius, cy - std::cos(a) * ry * radius);
    };
    for (int tick = 0; tick <= 12; ++tick) {
        const float fraction = float(tick) / 12.f;
        const auto outer = point(fraction, 1.f);
        const auto inner = point(fraction, tick % 3 == 0 ? .82f : .91f);
        g.setColour(tick >= 10 ? juce::Colour(0xff9e1f1a) : juce::Colour(0xff382018));
        g.drawLine({outer, inner}, tick % 3 == 0 ? 1.4f : .75f);
    }
    const auto dark = juce::Colour(0xff372119);
    if (width < 90.f) {
        label(g, "-24", int(x + 5.f), 117, 17, 10, dark);
        label(g, "-12", int(cx - 8.f), 105, 16, 10, dark);
        label(g, "0", int(x + width - 20.f), 117, 15, 10, dark);
    } else {
        label(g, reduction ? "0" : "-24", int(x + 8.f), 117, 25, 11, dark);
        label(g, reduction ? "6" : "-12", int(cx - 12.f), 105, 24, 11, dark);
        label(g, reduction ? "12" : "0", int(x + width - 32.f), 117, 24, 11, dark);
    }
    label(g, name, int(cx - 32.f), 132, 64, 12, dark);
    const auto tip = point(std::clamp(normalized, 0.f, 1.f), .95f);
    const auto base = point(std::clamp(normalized, 0.f, 1.f), .17f);
    juce::Graphics::ScopedSaveState clip(g);
    g.reduceClipRegion(window.toNearestInt());
    g.setColour(juce::Colour(0xff401b12));
    g.drawLine({base, tip}, 1.6f);
}

void strip(juce::Graphics& g, float x, float y, float width, float fraction, juce::Colour active) {
    for (int segment = 0; segment < 15; ++segment) {
        g.setColour(float(segment + 1) / 15.f <= fraction ? active : juce::Colour(0xff3d3027));
        g.fillRoundedRectangle(x + segment * width / 15.f, y, width / 15.f - 1.f, 5.f, 1.f);
    }
}
const juce::Image& referenceArtwork() {
    static const auto image = juce::ImageFileFormat::loadFrom(samplosFxFaceplates, sizeof samplosFxFaceplates);
    return image;
}

void art(juce::Graphics& g, juce::Rectangle<int> dest, juce::Rectangle<int> source) {
    g.drawImage(referenceArtwork(), dest.getX(), dest.getY(), dest.getWidth(), dest.getHeight(),
                source.getX(), source.getY(), source.getWidth(), source.getHeight());
}

// The front faces rotate in the plane of the deck. The projected silhouette,
// hub, tape pack and cast shadow are stationary across the filmstrip.
const juce::Image& delayReelFilmstrip() {
    static constexpr int frameCount = TapeReelClock::framesPerTurn, frameWidth = 100, frameHeight = 52;
    static const auto stripImage = [] {
        juce::Image sheet(juce::Image::ARGB, frameWidth * frameCount, frameHeight, true);
        for (int frame = 0; frame < frameCount; ++frame) {
            juce::Graphics g(sheet);
            g.reduceClipRegion(frame * frameWidth, 0, frameWidth, frameHeight);
            g.addTransform(juce::AffineTransform::translation(float(frame * frameWidth), 0.f));
            const juce::Rectangle<float> front(1.f, 2.f, 98.f, 47.f);
            g.setColour(juce::Colour(0xff30271e));
            g.fillEllipse(0.f, 1.f, 100.f, 49.f);
            g.setGradientFill({juce::Colour(0xffd8ccad), 18.f, 8.f,
                               juce::Colour(0xff574e40), 79.f, 45.f, false});
            g.fillEllipse(front);
            {
                juce::Graphics::ScopedSaveState clippedMetal(g);
                juce::Path face;
                face.addEllipse(front);
                g.reduceClipRegion(face);
                // Concentric machining marks and specular falloff stay aligned
                // to the reel and the deck's fixed overhead lighting.
                for (int radius = 17; radius <= 48; ++radius) {
                    const float r = float(radius);
                    const float alpha = radius % 6 == 0 ? .35f : .10f;
                    g.setColour(juce::Colours::white.withAlpha(alpha));
                    g.drawEllipse(50.f - r, 26.f - .47f * r, 2.f * r, .94f * r, .45f);
                }
                juce::ColourGradient sheen(juce::Colours::transparentWhite, 11.f, 4.f,
                                            juce::Colours::transparentWhite, 90.f, 44.f, false);
                sheen.addColour(.38, juce::Colour(0x63f8ecd4));
                sheen.addColour(.48, juce::Colour(0x06ffffff));
                sheen.addColour(.78, juce::Colour(0x53080502));
                g.setGradientFill(sheen);
                g.fillEllipse(front);
            }
            juce::Path openings;
            for (int hole = 0; hole < 4; ++hole) {
                const float angle = float(frame) * 2.f * pi / frameCount + float(hole) * pi / 2.f;
                juce::Path cutout;
                cutout.startNewSubPath(17.f, -7.f);
                cutout.quadraticTo(37.f, -14.f, 39.f, -9.f);
                cutout.quadraticTo(42.f, 0.f, 39.f, 9.f);
                cutout.quadraticTo(37.f, 14.f, 17.f, 7.f);
                cutout.closeSubPath();
                cutout.applyTransform(juce::AffineTransform::rotation(angle)
                    .scaled(1.f, .47f).translated(50.f, 26.f));
                openings.addPath(cutout);
            }
            g.setGradientFill({juce::Colour(0xff16100b), 23.f, 16.f,
                               juce::Colour(0xff36261c), 78.f, 40.f, false});
            g.fillPath(openings);
            g.setColour(juce::Colour(0xffdcc9a8).withAlpha(.7f));
            g.strokePath(openings, juce::PathStrokeType(.8f));
            {
                juce::Graphics::ScopedSaveState pocket(g);
                g.reduceClipRegion(openings);
                g.setColour(juce::Colour(0xff0f0b08));
                g.strokePath(openings, juce::PathStrokeType(2.2f), juce::AffineTransform::translation(0.f, 1.8f));
            }
            g.setColour(juce::Colour(0xffd2c4ac));
            g.drawEllipse(front.reduced(.65f), .9f);
            g.setColour(juce::Colour(0xff574a3b));
            g.drawEllipse(4.f, 5.f, 92.f, 42.f, .75f);
            g.setGradientFill({juce::Colour(0xffc0a985), 48.f, 16.f,
                               juce::Colour(0xff44372a), 53.f, 34.f, false});
            g.fillEllipse(36.f, 18.f, 28.f, 16.f);
            g.setColour(juce::Colour(0xffe3c9a2));
            g.drawEllipse(40.f, 20.f, 20.f, 12.f, .8f);
            g.setColour(juce::Colour(0xff261c13));
            g.fillEllipse(45.f, 23.f, 10.f, 6.f);
            g.setColour(juce::Colour(0xffbcab92));
            g.fillEllipse(47.f, 23.f, 5.f, 2.f);
        }
        return sheet;
    }();
    return stripImage;
}

void drawDelayReel(juce::Graphics& g, int left, int top, int frame, int width = 100) {
    const auto& strip = delayReelFilmstrip();
    const int count = strip.getWidth() / 100;
    const int index = (frame % count + count) % count;
    g.drawImage(strip, left, top, width, 52, 100 * index, 0, 100, 52);
}

void drawValveFrame(juce::Graphics& g, juce::Rectangle<int> source, int frame) {
    constexpr int count = 16, width = 42, height = 95;
    static const auto tubeSheet = [] {
        juce::Image frames(juce::Image::ARGB, width * count, height * 2, true);
        juce::Image::BitmapData out(frames, juce::Image::BitmapData::writeOnly);
        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < count; ++i)
                for (int y = 0; y < height; ++y)
                    for (int x = 0; x < width; ++x) {
                        const auto pixel = referenceArtwork().getPixelAt((channel ? 621 : 362) + x, 69 + y);
                        const float hot = std::clamp((float(pixel.getRed()) - pixel.getBlue() - 25.f) / 105.f, 0.f, 1.f);
                        const float brightness = 1.f - hot * (.78f - .78f * float(i) / (count - 1));
                        out.setPixelColour(i * width + x, channel * height + y, pixel.withMultipliedBrightness(brightness));
                    }
        return frames;
    }();
    const int row = source.getX() > 500 ? 1 : 0;
    g.drawImage(tubeSheet, source.getX(), source.getY(), width, height,
                std::clamp(frame, 0, count - 1) * width, row * height, width, height);
}

float animationTime() {
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    return float(ms % 120000) * .001f;
}

void drawRackStatus(juce::Graphics& g, int x, int centerY, int width, const AnalogReadout& state) {
    const int left = x + juce::roundToInt(width * .298f);
    const int right = x + juce::roundToInt(width * .756f);
    const int top = centerY - 10;
    const int half = (right - left) / 2;
    g.setGradientFill({juce::Colour(0xff101010), float(left), float(top),
                       juce::Colour(0xff171310), float(left), float(top + 21), false});
    g.fillRect(left, top, right - left, 21);
    const auto tempo = (state.tempo > 0 ? juce::String(state.tempo, std::lround(state.tempo * 100.f) % 100 == 0 ? 0 : 2) : juce::String("--")) + " BPM";
    g.setFont(juce::Font(opensampl_display::type(11.f)));
    g.setColour(ink);
    g.drawFittedText(tempo, left, top + 1, half, 19, juce::Justification::centred, 1);
    const auto bank = juce::String::charToString(juce::juce_wchar('A' + std::clamp(state.bank, 0, 7)));
    g.setColour(red);
    g.drawFittedText("BANK " + bank, left + half, top + 1, right - left - half, 19,
                     juce::Justification::centred, 1);
}

void drawRackChassis(juce::Graphics& g, const char* name, uint32_t finish, const AnalogReadout& meter,
                     bool enabled, bool compactTitle = false) {
    g.fillAll(juce::Colour(0xff100d0b));
    const juce::Rectangle<float> plate(3.f, 3.f, 314.f, 234.f);
    g.setGradientFill({juce::Colour(finish), 0.f, 3.f,
                       juce::Colour(0xff24201d), 0.f, 237.f, false});
    g.fillRoundedRectangle(plate, 8.f);
    g.setColour(juce::Colour(0xffa18767));
    g.drawRoundedRectangle(plate, 8.f, 1.f);
    g.setColour(juce::Colour(0xff151311));
    g.fillRoundedRectangle(12.f, 12.f, 296.f, 29.f, 4.f);
    label(g, "SamplOS", 17, 15, 77, 22);
    drawRackStatus(g, 0, 26, 320, meter);
    g.setColour(enabled ? juce::Colour(0xff88d486) : juce::Colour(0xff534841));
    g.fillEllipse(254.f, 22.f, 7.f, 7.f);
    label(g, enabled ? "ON" : "OFF", 264, 15, 38, 22);
    g.setFont(juce::Font(opensampl_display::type(compactTitle ? 13.f : 15.f)));
    g.setColour(ink);
    g.drawFittedText(name, 36, compactTitle ? 42 : 44, 248, compactTitle ? 19 : 23,
                     juce::Justification::centred, 1);

    for (float x : {11.f, 301.f})
        for (float y : {51.f, 222.f}) {
            g.setColour(juce::Colour(0xff18130f));
            g.fillEllipse(x, y, 8.f, 8.f);
            g.setColour(juce::Colour(0xffb1a08a));
            g.drawLine(x + 2.f, y + 6.f, x + 6.f, y + 2.f, 1.f);
        }

}

void drawPhaserFaceplate(juce::Graphics& g, const AnalogReadout& meter, float depth, float rate, bool enabled) {
    drawRackChassis(g, "PHASER", 0xff633f30, meter, enabled);

    const juce::Rectangle<float> bezel(26.f, 69.f, 268.f, 86.f);
    g.setColour(juce::Colour(0xff2a1711));
    g.fillRoundedRectangle(bezel, 6.f);
    g.setColour(juce::Colour(0xffc88a5c));
    g.drawRoundedRectangle(bezel, 6.f, 1.f);
    const auto screen = bezel.reduced(5.f);
    g.setColour(juce::Colour(0xff16110d));
    g.fillRoundedRectangle(screen, 3.f);

    const float hz = modulationRate(rate);
    label(g, "MODULATION", 40, 77, 90, 12, brass);
    label(g, juce::String(hz, 2) + " Hz", 209, 77, 70, 12, brass);
    const juce::Rectangle<float> graph(42.f, 94.f, 236.f, 49.f);
    juce::Graphics::ScopedSaveState clip(g);
    g.reduceClipRegion(graph.toNearestInt());
    g.setColour(brass.withAlpha(.19f));
    for (int i = 0; i <= 8; ++i)
        g.drawVerticalLine(int(graph.getX() + graph.getWidth() * i / 8.f), graph.getY(), graph.getBottom());
    for (int i = 0; i <= 4; ++i)
        g.drawHorizontalLine(int(graph.getY() + graph.getHeight() * i / 4.f), graph.getX(), graph.getRight());

    juce::Path waveform;
    const float phase = enabled ? animationTime() * hz : 0.f;
    const float amplitude = enabled ? std::clamp(depth, 0.f, 1.f) * 20.f : 0.f;
    for (int i = 0; i < int(graph.getWidth()); ++i) {
        const float position = float(i) * 2.f / graph.getWidth() - phase;
        const float cycle = position - std::floor(position);
        const float triangle = 1.f - 4.f * std::abs(cycle - .5f);
        const float x = graph.getX() + float(i);
        const float y = graph.getCentreY() - triangle * amplitude;
        if (i == 0) waveform.startNewSubPath(x, y);
        else waveform.lineTo(x, y);
    }
    g.setColour(brass.withAlpha(.24f));
    g.strokePath(waveform, juce::PathStrokeType(4.f));
    g.setColour(enabled ? juce::Colour(0xffffc267) : brass.withAlpha(.5f));
    g.strokePath(waveform, juce::PathStrokeType(1.5f));
}

enum class RackDisplay { Spectrum, Modulation, Signal, StereoDelay };

struct RackDesign {
    int type;
    const char* name;
    uint32_t finish;
    RackDisplay display;
};

const RackDesign* rackDesign(int type) {
    static constexpr RackDesign designs[] = {
        {1, "HIGH PASS", 0xff38464a, RackDisplay::Spectrum},
        {padLowPassPanel, "LOW PASS", 0xff38464a, RackDisplay::Spectrum},
        {padTiltPanel, "TILT EQ", 0xff44413a, RackDisplay::Spectrum},
        {4, "GATE", 0xff494039, RackDisplay::Signal},
        {arrangerNotchEffect, "NOTCH", 0xff49413a, RackDisplay::Spectrum},
        {arrangerFlangerEffect, "FLANGER", 0xff554050, RackDisplay::Modulation},
        {arrangerChorusEffect, "CHORUS", 0xff304654, RackDisplay::Modulation},
        {arrangerTremoloEffect, "TREMOLO", 0xff374b40, RackDisplay::Modulation},
        {arrangerUtilityEffect, "UTILITY", 0xff3b4246, RackDisplay::Signal},
        {arrangerExpanderEffect, "EXPANDER", 0xff504337, RackDisplay::Signal},
        {arrangerBandPassEffect, "BAND PASS", 0xff33465b, RackDisplay::Spectrum},
        {arrangerAutoFilterEffect, "AUTO FILTER", 0xff404e43, RackDisplay::Spectrum},
        {arrangerRingModEffect, "RING MOD", 0xff4b4253, RackDisplay::Modulation},
        {arrangerVibratoEffect, "VIBRATO", 0xff514638, RackDisplay::Modulation},
        {arrangerPingPongEffect, "PING-PONG DELAY", 0xff484338, RackDisplay::StereoDelay},
        {arrangerTransientEffect, "TRANSIENT", 0xff4d413b, RackDisplay::Signal},
        {arrangerDoublerEffect, "DOUBLER", 0xff424653, RackDisplay::Signal},
        {arrangerVolumeShapeEffect, "VOLUME SHAPER", 0xff4a3d46, RackDisplay::Signal},
        {arrangerPitchShiftEffect, "PITCH SHIFTER", 0xff424650, RackDisplay::Signal},
        {arrangerHarmonizerEffect, "HARMONIZER", 0xff4c3f4f, RackDisplay::Signal},
        {arrangerBeatRepeatEffect, "BEAT REPEAT", 0xff514735, RackDisplay::Signal},
        {arrangerConvolutionEffect, "CONVOLUTION", 0xff374649, RackDisplay::Signal},
        {arrangerSidechainEffect, "SIDECHAIN COMP", 0xff503e38, RackDisplay::Signal}
    };
    const auto found = std::find_if(std::begin(designs), std::end(designs),
                                    [type](const RackDesign& design) { return design.type == type; });
    return found == std::end(designs) ? nullptr : found;
}

float responseDb(int type, const AnalogReadout& reading, float hz, float cutoff,
                 float amount, float q) {
    const float sampleRate = reading.filterSampleRate;
    const float angle = 2.f * pi * std::min(hz, sampleRate * .499f) / sampleRate;
    std::complex<float> response;
    if (type == 1 || type == padLowPassPanel || type == padTiltPanel) {
        const float ratio = 2.f * pi * cutoff / sampleRate;
        const float coefficient = type == padLowPassPanel ? 1.f - .98f * amount :
            type == padTiltPanel ? std::min(1.f, 1256.637f / sampleRate) :
            reading.padFilter ? 1.f - std::exp(-ratio) : ratio / (1.f + ratio);
        const std::complex<float> pole = coefficient / (1.f - (1.f - coefficient) * std::polar(1.f, -angle));
        if (type == 1) response = 1.f - pole;
        else if (type == padLowPassPanel) response = pole;
        else {
            const float tilt = (amount - .5f) * 1.5f;
            response = (1.f - tilt) * pole + (1.f + tilt) * (1.f - pole);
        }
    } else {
        const float w = std::tan(angle * .5f) / std::tan(pi * std::min(cutoff, sampleRate * .44f) / sampleRate);
        const float damping = 1.f / (.35f + 7.65f * q);
        const std::complex<float> denom(1.f - w * w, damping * w);
        if (type == arrangerNotchEffect) response = (1.f - w * w) / denom;
        else if (type == arrangerBandPassEffect) response = std::complex<float>(0.f, damping * w) / denom;
        else response = 1.f / denom;
    }
    const float mix = std::clamp(reading.filterMix, 0.f, 1.f);
    return decibels(std::abs((1.f - mix) + response * mix));
}

void drawFittedRackFaceplate(juce::Graphics& g, const RackDesign& design, const AnalogReadout& meter,
                            float amount, float rate, bool enabled) {
    drawRackChassis(g, design.name, design.finish, meter, enabled);
    const juce::Rectangle<float> bezel(23.f, 71.f, 274.f, 83.f);
    g.setColour(juce::Colour(0xff121411));
    g.fillRoundedRectangle(bezel, 5.f);
    g.setColour(juce::Colour(0xff96816a));
    g.drawRoundedRectangle(bezel, 5.f, 1.f);
    if (design.display == RackDisplay::Spectrum) {
        const float frequency = meter.frequencyOverride > 0.f ? meter.frequencyOverride :
            design.type == 1 ? 40.f + amount * 460.f : design.type == padTiltPanel ? 200.f :
            design.type == padLowPassPanel ? 0.f : filterFrequency(amount);
        const juce::Rectangle<int> plot(33, 81, 254, 52);
        const auto graphY = [&](float db) { return float(plot.getY()) + (12.f - std::clamp(db, -30.f, 12.f)) *
                                                       float(plot.getHeight() - 1) / 42.f; };
        {
            juce::Graphics::ScopedSaveState clip(g);
            g.reduceClipRegion(plot);
            g.setColour(brass.withAlpha(.23f));
            for (float db : {12.f, 0.f, -12.f, -24.f})
                g.drawHorizontalLine(int(graphY(db)), float(plot.getX()), float(plot.getRight()));
            const float binWidth = float(plot.getWidth()) / float(meter.spectrum.size());
            g.setColour(brass.withAlpha(.42f));
            for (size_t bin = 0; bin < meter.spectrum.size(); ++bin) {
                const float height = meter.spectrum[bin] * float(plot.getHeight());
                g.fillRect(float(plot.getX()) + float(bin) * binWidth, float(plot.getBottom()) - height,
                           binWidth - 1.f, height);
            }
            juce::Path curve;
            for (int x = 0; x < plot.getWidth(); ++x) {
                const float hz = 40.f * std::pow(400.f, float(x) / float(plot.getWidth() - 1));
                const float db = enabled ? responseDb(design.type, meter, hz, frequency, amount, rate) : 0.f;
                if (x == 0) curve.startNewSubPath(float(plot.getX()), graphY(db));
                else curve.lineTo(float(plot.getX() + x), graphY(db));
            }
            g.setColour(enabled ? juce::Colour(0xffffdba5) : brass.withAlpha(.55f));
            g.strokePath(curve, juce::PathStrokeType(1.7f));
        }
        label(g, "40 Hz", 32, 135, 44, 14);
        label(g, frequency > 0.f ? juce::String(juce::roundToInt(frequency)) + " Hz" :
              juce::String("RESPONSE"), 115, 135, 90, 14, brass);
        label(g, "16 kHz", 243, 135, 45, 14);
    } else if (design.display == RackDisplay::Modulation) {
        const float hz = design.type == arrangerRingModEffect ? ringFrequency(amount) : modulationRate(rate);
        const float phase = animationTime() * std::min(hz, 5.f);
        const float amplitude = enabled ? (design.type == arrangerRingModEffect ? 1.f : amount) * 19.f : 0.f;
        g.setColour(brass.withAlpha(.2f));
        for (int y : {88, 108, 128}) g.drawHorizontalLine(y, 34.f, 286.f);
        juce::Path wave;
        for (int i = 0; i <= 250; ++i) {
            const float cycle = i / 90.f - phase;
            const float mod = design.type == arrangerRingModEffect ? std::sin(2.f * pi * cycle) :
                              1.f - 4.f * std::abs(cycle - std::floor(cycle) - .5f);
            const float y = 108.f - amplitude * mod;
            if (i == 0) wave.startNewSubPath(35.f, y);
            else wave.lineTo(35.f + i, y);
        }
        g.setColour(brass);
        g.strokePath(wave, juce::PathStrokeType(1.5f));
        label(g, juce::String(hz, 2) + " Hz", 120, 134, 80, 15, brass);
    } else {
        const auto level = [](float sample) { return std::clamp((decibels(sample) + 48.f) / 48.f, 0.f, 1.f); };
        const bool dynamics = design.type == 4 || design.type == arrangerExpanderEffect ||
                              design.type == arrangerSidechainEffect;
        label(g, design.display == RackDisplay::StereoDelay ? "INPUT" : "IN", 34, 84, 68, 16);
        label(g, dynamics ? "REDUCTION" : design.display == RackDisplay::StereoDelay ? "ECHO" : "OUT",
              34, 106, 68, 16);
        strip(g, 106.f, 91.f, 174.f, level(meter.input), brass);
        const float second = dynamics ? std::clamp(-decibels(1.f - meter.reduction) / 18.f, 0.f, 1.f) : level(meter.wet);
        strip(g, 106.f, 113.f, 174.f, second, dynamics ? red : brass);
        if (design.display == RackDisplay::StereoDelay)
            label(g, meter.digitalValue, 108, 131, 170, 16, brass);
    }
    g.setColour(juce::Colour(0xff786654));
    g.drawHorizontalLine(159, 24.f, 296.f);
}

void drawRackRecess(juce::Graphics& g, juce::Colour metal, float top = 70.f) {
    const juce::Rectangle<float> frame(20.f, top, 280.f, 87.f);
    g.setGradientFill({metal.brighter(.35f), 20.f, top, metal.darker(.65f), 20.f, frame.getBottom(), false});
    g.fillRoundedRectangle(frame, 6.f);
    g.setColour(brass.withAlpha(.58f));
    g.drawRoundedRectangle(frame, 6.f, 1.f);
    g.setColour(juce::Colour(0xff14110e));
    g.fillRoundedRectangle(frame.reduced(4.f), 4.f);
}

void drawTapeDeck(juce::Graphics& g, const AnalogReadout& meter, bool vocal, bool enabled) {
    drawRackChassis(g, vocal ? "VOCAL DELAY" : "DELAY", vocal ? 0xff504037 : 0xff554537, meter, enabled);
    drawRackRecess(g, juce::Colour(0xff5e5143));
    g.setGradientFill({juce::Colour(0xff8e7e68), 28.f, 75.f,
                       juce::Colour(0xff483b2f), 28.f, 149.f, false});
    g.fillRoundedRectangle(28.f, 77.f, 264.f, 72.f, 3.f);
    const float energy = std::clamp(std::max(meter.input, meter.wet), 0.f, 1.f);
    const int frame = meter.tapeReelFrame;
    // Both reels draw from the same transport phase. The offset identifies
    // the two faces without reversing the take-up reel.
    juce::Path tape;
    tape.startNewSubPath(73.f, 125.f);
    tape.lineTo(125.f, 140.f);
    tape.lineTo(195.f, 140.f);
    tape.lineTo(247.f, 125.f);
    g.setColour(juce::Colour(0xff211710));
    g.strokePath(tape, juce::PathStrokeType(3.2f));
    g.setColour(juce::Colour(0xff9b6d46));
    g.strokePath(tape, juce::PathStrokeType(.75f));
    for (const int left : {37, 193}) {
        g.setGradientFill({juce::Colour(0xff574032), float(left), 118.f,
                           juce::Colour(0xff100b08), float(left), 143.f, false});
        g.fillEllipse(float(left), 91.f, 90.f, 49.f);
        for (int lip = 0; lip < 4; ++lip) {
            g.setColour(juce::Colour(0xffa47951).withAlpha(.24f));
            g.drawEllipse(float(left + 2), 92.f + lip * 2.f, 86.f, 45.f, .6f);
        }
        drawDelayReel(g, left, 82, frame + (left == 37 ? 0 : 6), 90);
    }
    for (float x : {124.f, 195.f}) {
        g.setColour(juce::Colour(0xffbba786));
        g.fillEllipse(x - 3.f, 137.f, 6.f, 6.f);
        g.setColour(juce::Colour(0xff312820));
        g.fillEllipse(x - 1.f, 139.f, 2.f, 2.f);
    }
    g.setColour(juce::Colour(0xff1a0e07));
    g.fillRoundedRectangle(133.f, 98.f, 54.f, 23.f, 3.f);
    label(g, meter.digitalValue, 133, 100, 54, 19, juce::Colour(0xffffbc63));
    for (float x : {141.f, 173.f}) {
        g.setColour(juce::Colour(0xffffa552).withAlpha(.2f + energy * .8f));
        g.fillEllipse(x, 130.f, 6.f, 6.f);
    }
}

void drawReverbRoom(juce::Graphics& g, const AnalogReadout& meter, float depth, bool spring, bool enabled) {
    const juce::Graphics::ScopedSaveState state(g);
    drawRackChassis(g, spring ? "SPRING REVERB" : "REVERB", spring ? 0xff504133 : 0xff3b454a, meter, enabled);
    drawRackRecess(g, juce::Colour(0xff605242));
    const float energy = enabled ? std::clamp(meter.wet * 5.f, 0.f, 1.f) : 0.f;
    const float time = animationTime();
    if (spring) {
        for (int row = 0; row < 3; ++row) {
            const float y = 91.f + row * 21.f;
            const float width = 192.f + 28.f * depth;
            const float left = 160.f - width / 2.f;
            g.setColour(brass.withAlpha(.5f));
            g.drawLine(33.f, y, 287.f, y, 1.f);
            g.fillEllipse(left - 5.f, y - 3.f, 6.f, 6.f);
            g.fillEllipse(left + width, y - 3.f, 6.f, 6.f);
            juce::Path coil;
            for (int i = 0; i <= 210; ++i) {
                const float u = float(i) / 210.f;
                const float lift = 2.7f * std::sin(u * pi) * energy * std::sin(time * 22.f + u * 10.f + row);
                const float py = y + 3.3f * std::sin(u * 174.f) + lift;
                if (i == 0) coil.startNewSubPath(left, py);
                else coil.lineTo(left + u * width, py);
            }
            g.setColour(brass.withAlpha(.62f + .38f * energy));
            g.strokePath(coil, juce::PathStrokeType(1.4f));
        }
    } else {
        const float width = 90.f + 53.f * depth;
        const juce::Rectangle<float> wall(160.f - width * .5f, 98.f, width, 31.f);
        g.setColour(juce::Colour(0xff2a2018));
        g.fillRect(wall);
        g.setColour(brass.withAlpha(.48f));
        g.drawRect(wall, 1.f);
        for (float x : {wall.getX(), wall.getRight()}) {
            const float edge = x < 160.f ? 33.f : 287.f;
            g.drawLine(x, wall.getY(), edge, 81.f);
            g.drawLine(x, wall.getBottom(), edge, 146.f);
        }
        for (int i = 0; i < 3 && energy > .001f; ++i) {
            const float phase = std::fmod(time * (1.65f - .75f * depth) + i / 3.f, 1.f);
            g.setColour(brass.withAlpha(energy * (1.f - phase)));
            g.drawEllipse(160.f - phase * 109.f, 114.f - phase * 25.f,
                          218.f * phase, 50.f * phase, 1.2f);
        }
    }
}

void drawSaturationFaceplate(juce::Graphics& g, const AnalogReadout& meter, bool enabled) {
    drawRackChassis(g, "SATURATION", 0xff49403a, meter, enabled);
    drawRackRecess(g, juce::Colour(0xff685044));
    juce::Graphics::ScopedSaveState state(g);
    g.reduceClipRegion(24, 74, 272, 79);
    g.addTransform(juce::AffineTransform::translation(-362.f, -69.f)
        .scaled(272.f / 301.f, 79.f / 95.f).translated(24.f, 74.f));
    const float applied = std::clamp(meter.reduction, 0.f, 1.f);
    const int tubeFrame = juce::roundToInt(15.f * std::sqrt(applied));
    drawValveFrame(g, {362, 69, 42, 95}, tubeFrame);
    drawValveFrame(g, {621, 69, 42, 95}, tubeFrame);
    const juce::Rectangle<int> glass(432, 71, 164, 50);
    g.setGradientFill({juce::Colour(0xffc18b4c), 432.f, 71.f, juce::Colour(0xffffd28c), 514.f, 119.f, false});
    g.fillRect(glass);
    const auto meterPoint = [](float position, float radius) {
        const float angle = (position - .5f) * 1.8f;
        return juce::Point<float>(514.f + 90.f * std::sin(angle) * radius,
                                  108.f - 24.f * std::cos(angle) * radius);
    };
    juce::Path arc;
    for (int i = 0; i <= 20; ++i) {
        const auto point = meterPoint(.7f + .3f * float(i) / 20.f, 1.f);
        if (i == 0) arc.startNewSubPath(point);
        else arc.lineTo(point);
    }
    g.setColour(juce::Colour(0xffa52013));
    g.strokePath(arc, juce::PathStrokeType(2.4f));
    for (int tick = 0; tick <= 10; ++tick) {
        const auto point = meterPoint(tick / 10.f, 1.f);
        g.setColour(tick >= 7 ? juce::Colour(0xffa52013) : panel);
        g.drawLine({point, meterPoint(tick / 10.f, tick % 2 == 0 ? .79f : .9f)}, 1.f);
        if (tick % 2 == 0)
            label(g, juce::String(tick * 10), int(point.x) - 9, int(point.y) - 11, 18, 10, panel);
    }
    g.setColour(panel);
    g.drawLine({{514.f, 108.f}, meterPoint(applied, .97f)}, 1.5f);
    label(g, "SATURATION %", 432, 109, 164, 11, panel);
}

void drawLimiterFaceplate(juce::Graphics& g, const AnalogReadout& meter, bool enabled) {
    drawRackChassis(g, "LIMITER", 0xff514638, meter, enabled);
    const float reductionDb = enabled ? std::max(0.f, -decibels(1.f - meter.reduction)) : 0.f;
    const juce::Rectangle<float> bezel(39.f, 69.f, 152.f, 88.f);
    g.setGradientFill({juce::Colour(0xffad967a), 39.f, 69.f,
                       juce::Colour(0xff2c231b), 191.f, 157.f, false});
    g.fillRoundedRectangle(bezel, 7.f);
    g.setColour(juce::Colour(0xff211915));
    g.fillRoundedRectangle(bezel.reduced(3.f), 5.f);
    const auto glass = bezel.reduced(7.f);
    const juce::Colour scaleInk(0xff432a1b);
    const juce::Colour warning(0xffa22e20);
    {
        juce::Graphics::ScopedSaveState clippedGlass(g);
        juce::Path glassOutline;
        glassOutline.addRoundedRectangle(glass, 3.f);
        g.reduceClipRegion(glassOutline);
        juce::ColourGradient lamp(juce::Colour(0xffffdda0), 114.f, 101.f,
                                  juce::Colour(0xffa86c33), 53.f, 156.f, true);
        lamp.addColour(.62, juce::Colour(0xffeab876));
        g.setGradientFill(lamp);
        g.fillRect(glass);
        const auto point = [](float db, float radius) {
            const float angle = (db / 18.f - .5f) * 2.10f;
            return juce::Point<float>(115.f + radius * std::sin(angle), 145.f - radius * std::cos(angle));
        };
        juce::Path scale;
        juce::Path redZone;
        for (int i = 0; i <= 72; ++i) {
            const auto at = point(float(i) / 4.f, 54.f);
            if (i == 0) scale.startNewSubPath(at);
            else scale.lineTo(at);
            if (i == 48) redZone.startNewSubPath(at);
            else if (i > 48) redZone.lineTo(at);
        }
        g.setColour(scaleInk);
        g.strokePath(scale, juce::PathStrokeType(1.f));
        g.setColour(warning);
        g.strokePath(redZone, juce::PathStrokeType(2.1f));
        for (int tick = 0; tick <= 18; ++tick) {
            const bool major = tick % 3 == 0;
            g.setColour(tick >= 12 ? warning : scaleInk);
            g.drawLine({point(float(tick), 54.f), point(float(tick), major ? 48.f : 51.f)}, major ? 1.15f : .6f);
            if (major) {
                const auto number = point(float(tick), 63.f);
                label(g, juce::String(tick), int(number.x) - 7, int(number.y) - 5, 14, 10, scaleInk);
            }
        }
        label(g, "GR", 103, 103, 24, 13, scaleInk);
        const auto tip = point(std::min(reductionDb, 18.f), 52.f);
        g.setColour(juce::Colour(0xff4b1a11));
        g.drawLine({{115.f, 145.f}, tip}, 1.4f);
        g.setColour(scaleInk);
        g.fillEllipse(112.f, 142.f, 6.f, 6.f);
        g.setColour(juce::Colours::white.withAlpha(.22f));
        g.drawHorizontalLine(int(glass.getY()) + 1, glass.getX() + 5.f, glass.getRight() - 5.f);
    }
    label(g, "GAIN REDUCTION", 198, 85, 94, 16, brass);
    g.setColour(juce::Colour(0xff1b140e));
    g.fillRoundedRectangle(203.f, 105.f, 84.f, 28.f, 4.f);
    const juce::String reading = juce::String(reductionDb, 1) + " dB";
    label(g, reading, 203, 108, 84, 21, reductionDb >= 12.f ? red : ink);
}

void tube(juce::Graphics& g, float x) {
    art(g, {int(x), 97, 22, 49}, {365, 73, 36, 88});
}
}

void drawAmpCabinet(juce::Graphics& g, int cabinet, juce::Rectangle<int> bounds) {
    static const auto cutouts = [] {
        const auto atlas = juce::ImageFileFormat::loadFrom(ampCabinetsArt, sizeof ampCabinetsArt);
        std::array<juce::Image, 4> result;
        if (atlas.isNull()) return result;
        const auto polygon = [](std::initializer_list<juce::Point<float>> points) {
            juce::Path path;
            auto point = points.begin();
            path.startNewSubPath(*point++);
            for (; point != points.end(); ++point) path.lineTo(*point);
            path.closeSubPath();
            return path;
        };
        const std::array bodies {
            polygon({{42,48},{47,41},{147,41},{152,47},{152,146},{147,153},{46,153},{41,147}}),
            polygon({{206,48},{211,40},{364,40},{370,45},{370,147},{365,154},{210,154},{205,148}}),
            polygon({{43,203},{48,200},{146,200},{151,203},{151,238},{156,242},{156,362},
                     {151,367},{42,367},{37,363},{37,243},{43,238}}),
            polygon({{209,247},{215,241},{360,241},{366,246},{367,346},{362,354},{344,354},
                     {338,345},{237,345},{229,354},{215,354},{210,349}})
        };
        const std::array handles {
            polygon({{72,39},{84,32},{94,29},{104,29},{116,33},{122,39},{119,41},{113,36},{103,33},{94,33},{83,36},{74,41}}),
            polygon({{262,39},{271,33},{281,29},{294,29},{306,33},{314,39},{312,41},{304,36},{293,32},{282,32},{272,36},{264,41}}),
            polygon({{81,201},{89,197},{104,196},{113,201},{109,201},{104,199},{89,199},{85,201}}),
            polygon({{263,241},{272,236},{283,234},{300,234},{311,236},{318,241},{314,242},{307,239},{298,237},{283,237},{274,239},{266,243}})
        };
        for (size_t i = 0; i < result.size(); ++i) {
            auto path = bodies[i];
            path.addPath(handles[i]);
            path.setUsingNonZeroWinding(true);
            const auto extent = path.getBounds().getSmallestIntegerContainer();
            result[i] = juce::Image(juce::Image::ARGB, extent.getWidth(), extent.getHeight(), true);
            juce::Graphics cabinetArt(result[i]);
            cabinetArt.addTransform(juce::AffineTransform::translation(float(-extent.getX()), float(-extent.getY())));
            cabinetArt.reduceClipRegion(path);
            cabinetArt.drawImageAt(atlas, 0, 0);
        }
        return result;
    }();
    const auto& image = cutouts[size_t(std::clamp(cabinet, 0, 3))];
    if (image.isValid())
        g.drawImageWithin(image, bounds.getX(), bounds.getY(), bounds.getWidth(), bounds.getHeight(),
                          juce::RectanglePlacement::centred);
}

bool hasDedicatedRackFaceplate(int type) {
    return type == arrangerPhaserEffect || rackDesign(type) != nullptr ||
           type == 3 || type == 5 || type == 6 || type == 7 || type == 8 || type == arrangerPitchEffect ||
           type == arrangerBitcrusherEffect || type == arrangerVocalDelayEffect ||
           type == arrangerMultibandEffect || type == arrangerAmpEffect ||
           type == arrangerNoiseSuppressorEffect || type == arrangerSpringReverbEffect;
}

bool drawOriginalFxPanel(juce::Graphics& g, int arrangerType, const AnalogReadout& meter,
                         float depth, float rate, bool enabled) {
    if (arrangerType == 6 || arrangerType == arrangerVocalDelayEffect) {
        drawTapeDeck(g, meter, arrangerType == arrangerVocalDelayEffect, enabled);
        return true;
    }
    if (arrangerType == 7 || arrangerType == arrangerSpringReverbEffect) {
        drawReverbRoom(g, meter, depth, arrangerType == arrangerSpringReverbEffect, enabled);
        return true;
    }
    if (arrangerType == 8) {
        drawLimiterFaceplate(g, meter, enabled);
        return true;
    }
    if (arrangerType == 3) {
        drawSaturationFaceplate(g, meter, enabled);
        return true;
    }
    if (arrangerType == arrangerPhaserEffect) {
        drawPhaserFaceplate(g, meter, depth, rate, enabled);
        return true;
    }
    if (const auto* design = rackDesign(arrangerType)) {
        drawFittedRackFaceplate(g, *design, meter, depth, rate, enabled);
        return true;
    }
    if (arrangerType == arrangerAmpEffect || arrangerType == arrangerNoiseSuppressorEffect) {
        const bool amp = arrangerType == arrangerAmpEffect;
        drawRackChassis(g, amp ? "AMP SIM" : "NOISE SUPPRESSOR", amp ? 0xff554333 : 0xff354044, meter, enabled);
        g.setColour(juce::Colour(0xff191511));
        if (amp) g.fillRoundedRectangle(132.f, 79.f, 159.f, 72.f, 5.f);
        else g.fillRoundedRectangle(22.f, 70.f, 276.f, 87.f, 5.f);
        if (amp) {
            const int cabinet = std::clamp(meter.ampCabinetIndex, 0, 3);
            drawAmpCabinet(g, cabinet, {41, 74, 84, 76});
            label(g, ampCabinetNames[size_t(cabinet)], 135, 88, 145, 20, brass);
            label(g, "OUTPUT", 135, 112, 145, 13);
            strip(g, 141.f, 131.f, 132.f, std::clamp((decibels(meter.wet) + 48.f) / 48.f, 0.f, 1.f), brass);
        } else {
            label(g, "NOISE REDUCTION", 32, 86, 256, 17, brass);
            label(g, juce::String(meter.noiseReductionDb, 1) + " dB", 32, 106, 256, 17);
            strip(g, 45.f, 132.f, 230.f, std::clamp(meter.noiseReductionDb / 24.f, 0.f, 1.f), brass);
        }
        return true;
    }
    if (arrangerType == arrangerBitcrusherEffect) {
        drawRackChassis(g, "BITCRUSHER", 0xff463e39, meter, enabled);
        const auto lcd = [&](int x, const char* name, int value) {
            label(g, name, x, 79, 122, 17, brass);
            const juce::Rectangle<float> housing(float(x), 101.f, 122.f, 39.f);
            g.setColour(juce::Colour(0xff15100d));
            g.fillRoundedRectangle(housing, 5.f);
            g.setColour(juce::Colour(0xff84644d));
            g.drawRoundedRectangle(housing, 5.f, 1.f);
            const auto glass = housing.reduced(4.f);
            g.setGradientFill({juce::Colour(0xff200d07), glass.getX(), glass.getY(),
                               juce::Colour(0xff36150b), glass.getX(), glass.getBottom(), false});
            g.fillRoundedRectangle(glass, 2.f);
            g.setColour(juce::Colour(0xffff5e37));
            g.setFont(juce::Font(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), 19.f, juce::Font::bold)));
            g.drawFittedText(juce::String(value), glass.toNearestInt(), juce::Justification::centred, 1);
        };
        lcd(29, "BITS", bitcrusherBits(depth));
        lcd(169, "SAMPLE RATE (Hz)", meter.bitcrusherSampleRate);
        return true;
    }
    if (arrangerType == arrangerMultibandEffect) {
        drawRackChassis(g, "MULTIBAND COMP", 0xff45483e, meter, enabled);
        static constexpr const char* bands[] = {"LOW", "LOW MID", "HIGH MID", "HIGH"};
        for (size_t band = 0; band < multibandBandCount; ++band) {
            const int left = 24 + int(band) * 69;
            const float input = std::clamp((decibels(meter.bandInput[band]) + 24.f) / 24.f, 0.f, 1.f);
            const float reduction = std::clamp(-decibels(1.f - meter.bandReduction[band]) / 18.f, 0.f, 1.f);
            label(g, bands[band], left, 74, 65, 15, brass);
            needleMeter(g, float(left), 65.f, input, "IN", false);
            strip(g, float(left + 3), 151.f, 59.f, reduction, red);
        }
        return true;
    }
    juce::Graphics::ScopedSaveState state(g);
    g.setImageResamplingQuality(juce::Graphics::highResamplingQuality);
    {
        struct InsertWindow { int type; const char* name; uint32_t finish; juce::Rectangle<int> source; };
        static const InsertWindow displays[] = {
            {5, "DE-ESSER", 0xff46433d, {68, 266, 233, 61}},
            {arrangerPitchEffect, "PITCH CORRECT", 0xff493f37, {368, 483, 291, 70}},
        };
        const auto display = std::find_if(std::begin(displays), std::end(displays),
            [arrangerType](const InsertWindow& candidate) { return candidate.type == arrangerType; });
        if (display == std::end(displays)) return false;
        const bool pitch = arrangerType == arrangerPitchEffect;
        drawRackChassis(g, display->name, display->finish, meter, enabled, pitch);
        const auto source = display->source;
        if (pitch) {
            constexpr int meterTop = 62;
            drawRackRecess(g, juce::Colour(0xff55473e), float(meterTop));
            g.reduceClipRegion(30, meterTop + 9, 260, 69);
            g.addTransform(juce::AffineTransform::translation(-float(source.getX()), -float(source.getY()))
                .scaled(260.f / source.getWidth(), 69.f / source.getHeight()).translated(30.f, float(meterTop + 9)));
        } else {
            g.reduceClipRegion(23, 70, 274, 84);
            g.addTransform(juce::AffineTransform::translation(-float(source.getX()), -float(source.getY()))
                .scaled(274.f / source.getWidth(), 84.f / source.getHeight()).translated(23.f, 70.f));
            art(g, source, source);
        }
    }

    const auto level = [](float sample) { return std::clamp((decibels(sample) + 48.f) / 48.f, 0.f, 1.f); };
    const auto reduction = [&](float value) { return std::clamp(-decibels(1.f - value) / 18.f, 0.f, 1.f); };
    const auto window = [&](juce::Rectangle<int> bounds) {
        g.setColour(juce::Colour(0xff120e09));
        g.fillRect(bounds);
    };
    if (arrangerType == arrangerPitchEffect) {
        window({370, 484, 285, 68});
        const auto noteName = [](int note) {
            static constexpr const char* names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
            return note < 0 ? juce::String("--") : juce::String(names[note % 12]) + juce::String(note / 12 - 1);
        };
        if (meter.note >= 0 && meter.targetNote >= 0) {
            label(g, noteName(meter.note) + "  >  " + noteName(meter.targetNote), 380, 486, 158, 18);
            label(g, juce::String(meter.correctionCents) + " cents", 539, 486, 105, 18, brass);
        } else {
            label(g, enabled ? "WAITING FOR PITCH" : "BYPASSED", 381, 486, 260, 18);
        }
        const float center = 512.f;
        g.setColour(juce::Colour(0xff553d21));
        g.fillRoundedRectangle(399.f, 509.f, 226.f, 7.f, 2.f);
        if (meter.note >= 0) {
            const float end = center + 113.f * float(std::clamp(meter.correctionCents, -100, 100)) / 100.f;
            g.setColour(brass);
            g.fillRect(std::min(center, end), 509.f, std::abs(end - center), 7.f);
            g.fillEllipse(end - 2.f, 508.f, 4.f, 9.f);
        }
        g.setColour(ink);
        g.drawVerticalLine(int(center), 507.f, 518.f);
        label(g, "-100", 384, 519, 48, 11);
        label(g, "+100", 591, 519, 48, 11);
        label(g, "IN", 380, 531, 32, 9);
        label(g, "OUT", 380, 541, 32, 9);
        strip(g, 415.f, 533.f, 226.f, level(meter.input), brass);
        strip(g, 415.f, 543.f, 226.f, level(meter.wet), brass);
    } else if (arrangerType == 5) {
        const juce::Rectangle<int> bounds{75, 271, 219, 49};
        window(bounds);
        const bool deEss = arrangerType == 5;
        const int base = bounds.getBottom() - (deEss ? 8 : 0);
        const float step = float(bounds.getWidth()) / meter.spectrum.size();
        g.setColour(brass);
        for (size_t bin = 0; bin < meter.spectrum.size(); ++bin) {
            const float h = meter.spectrum[bin] * float(base - bounds.getY() - 2);
            g.fillRect(bounds.getX() + step * float(bin), base - h, step - 1.f, h);
        }
        if (deEss) {
            const auto marker = bounds.getX() + int(bounds.getWidth() *
                std::clamp(std::log(deEsserFrequency(rate) / 40.f) / std::log(400.f), 0.f, 1.f));
            g.setColour(red);
            g.drawVerticalLine(marker, float(bounds.getY() + 1), float(base));
            strip(g, float(bounds.getX() + 2), float(base + 2), float(bounds.getWidth() - 4),
                  reduction(meter.reduction), red);
        }
    }
    return true;
}

void drawCompressorRackPlate(juce::Graphics& g) {
    const juce::Rectangle<float> enclosure(8.f, 72.f, 304.f, 160.f);
    g.setGradientFill({juce::Colour(0xff373b3d), 8.f, 72.f,
                       juce::Colour(0xff13191b), 312.f, 232.f, false});
    g.fillRoundedRectangle(enclosure, 6.f);
    g.setColour(juce::Colour(0xff748184));
    g.drawRoundedRectangle(enclosure, 6.f, 1.f);
    g.setColour(juce::Colour(0xff111c23));
    g.fillRoundedRectangle(20.f, 79.f, 184.f, 108.f, 6.f);
    g.fillRoundedRectangle(209.f, 79.f, 92.f, 108.f, 6.f);
    g.setColour(juce::Colour(0xff667476));
    g.drawHorizontalLine(188, 19.f, 301.f);
    for (float x : {11.f, 301.f}) {
        for (float y : {75.f, 221.f}) {
            g.setColour(juce::Colour(0xff8b9799));
            g.fillEllipse(x, y, 6.f, 6.f);
            g.setColour(juce::Colour(0xff293139));
            g.drawLine(x + 1.f, y + 4.f, x + 5.f, y + 2.f, 1.f);
        }
    }
}

void drawEq6RackPlate(juce::Graphics& g) {
    const juce::Rectangle<float> rack(8.f, 73.f, 304.f, 156.f);
    g.setGradientFill({juce::Colour(0xff36474a), 8.f, 73.f, juce::Colour(0xff111b1e), 306.f, 226.f, false});
    g.fillRoundedRectangle(rack, 6.f);
    g.setColour(juce::Colour(0xff738f91));
    g.drawRoundedRectangle(rack, 6.f, 1.f);
    g.setColour(juce::Colour(0xff050d10));
    g.fillRoundedRectangle(20.f, 81.f, 278.f, 99.f, 6.f);
    for (int x : {13, 301})
        for (int y : {79, 218}) {
            g.setColour(juce::Colour(0xffa8b4b2));
            g.fillEllipse(float(x), float(y), 6.f, 6.f);
            g.setColour(juce::Colour(0xff243337));
            g.drawLine(float(x + 1), float(y + 4), float(x + 5), float(y + 2), 1.f);
        }
}

void drawRackFaceplate(juce::Graphics& g, juce::Colour accent) {
    // Use the pixels of the supplied SamplOS artwork. The center uses a strip
    // of bare panel so the pictured knobs and legends never compete with live ones.
    art(g, {8, 72, 304, 160}, {27, 68, 13, 101});
    g.setColour(juce::Colour(0xff120d09).withAlpha(.25f));
    g.fillRect(8, 72, 304, 160);
    g.setColour(accent.withAlpha(.13f));
    g.fillRect(13, 73, 294, 156);
    art(g, {3, 72, 15, 160}, {1, 38, 23, 163});
    art(g, {302, 72, 15, 160}, {315, 38, 23, 163});
    art(g, {18, 72, 284, 5}, {44, 36, 248, 7});
    art(g, {18, 227, 284, 5}, {44, 36, 248, 7});
    art(g, {24, 76, 272, 15}, {63, 43, 35, 14});
    g.setColour(juce::Colour(0xff8e785e).withAlpha(.8f));
    g.drawRoundedRectangle(24.f, 76.f, 272.f, 15.f, 2.f, .7f);
}

void drawRackControls(juce::Graphics& g) {
    // The wooden lower bay uses the same grain, lip and side rails as the deck.
    art(g, {0, 162, 320, 7}, {343, 337, 343, 7});
    art(g, {0, 232, 320, 8}, {343, 414, 343, 12});
    art(g, {0, 169, 29, 63}, {343, 344, 32, 69});
    art(g, {291, 169, 29, 63}, {654, 344, 32, 69});
    art(g, {29, 169, 262, 63}, {454, 344, 27, 69});
}

void drawReferenceKnob(juce::Graphics& g, float x, float y, float value, bool selected, int saturationDial) {
    juce::Graphics::ScopedSaveState saved(g);
    g.setOpacity(1.f);
    g.addTransform(juce::AffineTransform::scale(.80f).translated(x, y));
    // Sample the actual knob from the active faceplate.
    const int sourceX = saturationDial < 0 ? 420 : saturationDial == 1 ? 579 : 446;
    const int sourceY = saturationDial < 0 ? 369 : 149;
    const int capRadius = saturationDial < 0 ? 18 : 14;
    juce::Path silhouette;
    silhouette.addEllipse(-24.f, -24.f, 48.f, 48.f);
    g.reduceClipRegion(silhouette);
    art(g, {-27, -27, 54, 54}, {sourceX - 27, sourceY - 27, 54, 54});
    {
        juce::Graphics::ScopedSaveState capState(g);
        juce::Path mask;
        const float radius = float(capRadius) - .3f;
        mask.addEllipse(-radius, -radius, radius * 2.f, radius * 2.f);
        g.reduceClipRegion(mask);
        const float angle = (std::clamp(value, 0.f, 1.f) - .5f) * 1.5f * pi;
        g.addTransform(juce::AffineTransform::rotation(angle));
        art(g, {-capRadius, -capRadius, capRadius * 2, capRadius * 2},
            {sourceX - capRadius, sourceY - capRadius, capRadius * 2, capRadius * 2});
    }
    if (selected) {
        g.setColour(brass);
        g.fillEllipse(-2.f, 20.f, 4.f, 2.f);
    }
}

void drawAnalogKnob(juce::Graphics& g, float x, float y, float value,
                    juce::Colour accent, bool selected, float scale) {
    juce::Graphics::ScopedSaveState restore(g);
    g.addTransform(juce::AffineTransform::scale(scale).translated(x, y));
    g.setColour(juce::Colour(0xff09080a));
    g.fillEllipse(-25.f, -24.f, 50.f, 50.f);
    for (int tick = 0; tick <= 10; ++tick) {
        const float angle = -.75f * pi + 1.5f * pi * float(tick) / 10.f;
        const auto point = [&](float r) { return juce::Point<float>(std::sin(angle) * r, -std::cos(angle) * r); };
        g.setColour(float(tick) / 10.f <= value ? (selected ? accent : brass) : juce::Colour(0xff655d56));
        g.drawLine({point(tick % 5 == 0 ? 20.f : 22.f), point(25.f)}, tick % 5 == 0 ? 1.7f : 1.f);
    }
    g.setGradientFill({juce::Colour(0xff786f66), -14.f, -16.f, juce::Colour(0xff151316), 14.f, 16.f, false});
    g.fillEllipse(-19.f, -19.f, 38.f, 38.f);
    for (int groove = 0; groove < 28; ++groove) {
        const float a = groove * 2.f * pi / 28.f;
        g.setColour(groove < 14 ? juce::Colour(0xff242124) : juce::Colour(0xffa19a8a));
        g.drawLine(16.f * std::cos(a), 16.f * std::sin(a), 18.f * std::cos(a), 18.f * std::sin(a), .9f);
    }
    {
        juce::Graphics::ScopedSaveState clip(g);
        juce::Path cap;
        cap.addEllipse(-14.f, -14.f, 28.f, 28.f);
        g.reduceClipRegion(cap);
        art(g, {-14, -14, 28, 28}, {99, 105, 48, 48});
    }
    g.setColour(juce::Colour(0xffdac9ac));
    g.drawEllipse(-13.8f, -13.8f, 27.6f, 27.6f, .7f);
    const float a = -.75f * pi + std::clamp(value, 0.f, 1.f) * 1.5f * pi;
    g.setColour(selected ? accent : ink);
    g.drawLine(6.f * std::sin(a), -6.f * std::cos(a), 15.f * std::sin(a), -15.f * std::cos(a), 2.3f);
    if (selected) g.drawEllipse(-26.f, -26.f, 52.f, 52.f, 1.f);
}

bool drawAnalogInsert(juce::Graphics& g, int type, const AnalogReadout& meter,
                      float amount, float mix, float extra, float seconds, bool bypassed, float frequencyOverride) {
    const bool spectrum = type == 1 || type == 5 || type == arrangerNotchEffect ||
        type == arrangerBandPassEffect || type == arrangerAutoFilterEffect;
    const bool delay = type == 6 || type == arrangerVocalDelayEffect || type == arrangerPingPongEffect;
    const bool reverb = type == arrangerSpringReverbEffect;
    const bool dynamics = type == 4 || type == 8 || type == arrangerExpanderEffect ||
        type == arrangerSidechainEffect;
    const bool multi = type == arrangerMultibandEffect;
    const bool saturation = type == 3;
    const bool utility = type == arrangerUtilityEffect;
    if (!spectrum && !delay && !reverb && !dynamics && !multi && !saturation && !utility) return false;

    g.setColour(panel);
    g.fillRoundedRectangle(18.f, 91.f, 284.f, 61.f, 4.f);
    g.setColour(juce::Colour(0xff80674e));
    g.drawRoundedRectangle(18.f, 91.f, 284.f, 61.f, 4.f, 1.f);
    for (const float x : {23.f, 295.f}) {
        g.setColour(brass);
        g.fillEllipse(x, 94.f, 3.5f, 3.5f);
        g.setColour(panel);
        g.drawLine(x + .4f, 96.7f, x + 3.1f, 94.8f, .7f);
    }

    const auto level = [](float sample) { return std::clamp((decibels(sample) + 24.f) / 24.f, 0.f, 1.f); };
    const auto gr = [](float reduction) { return std::clamp(-decibels(1.f - reduction) / 12.f, 0.f, 1.f); };
    if (bypassed) {
        label(g, "BYPASS", 80, 105, 160, 28, brass);
    } else if (saturation) {
        tube(g, 25.f);
        tube(g, 276.f);
        needleMeter(g, 51.f, 218.f, level(meter.wet), "OUTPUT  /  VU", false);
    } else if (type == 8 || type == arrangerSidechainEffect) {
        needleMeter(g, 30.f, 126.f, level(meter.input), "INPUT", false);
        needleMeter(g, 164.f, 126.f, gr(meter.reduction), "GAIN REDUCTION", true);
    } else if (dynamics || utility) {
        label(g, "INPUT", 33, 98, 67, 12, brass);
        label(g, utility ? "OUTPUT" : "REDUCTION", 201, 98, 75, 12, brass);
        strip(g, 34.f, 115.f, 114.f, level(meter.input), brass);
        strip(g, 172.f, 115.f, 114.f, utility ? level(meter.wet) : gr(meter.reduction), red);
        const auto status = utility ? "SIGNAL" : type == arrangerExpanderEffect ? "RANGE" :
            meter.reduction > .25f ? "CLOSED" : meter.input > .005f ? "OPEN" : "IDLE";
        label(g, status, 113, 128, 94, 15, brass);
    } else if (multi) {
        static constexpr const char* bands[] = {"LOW", "LOW MID", "HIGH MID", "HIGH"};
        for (size_t band = 0; band < multibandBandCount; ++band) {
            const float x = 32.f + float(band) * 66.f;
            label(g, bands[band], int(x), 95, 60, 13, brass);
            strip(g, x, 114.f, 60.f, level(meter.bandInput[size_t(band)]), brass);
            strip(g, x, 125.f, 60.f, gr(meter.bandReduction[size_t(band)]), red);
        }
        label(g, "INPUT / GAIN REDUCTION", 68, 134, 184, 12, brass);
    } else if (spectrum) {
        const float hz = frequencyOverride > 0.f ? frequencyOverride : type == 5 ? deEsserFrequency(extra) :
            type == 1 ? 40.f + 460.f * amount : filterFrequency(amount);
        for (size_t bin = 0; bin < meter.spectrum.size(); ++bin) {
            const float height = std::clamp(meter.spectrum[bin], 0.f, 1.f) * 32.f;
            g.setColour(brass.withAlpha(.88f));
            g.fillRect(34.f + float(bin) * 7.f, 132.f - height, 5.f, height);
        }
        const float marker = 34.f + 248.f * std::clamp(std::log(hz / 40.f) / std::log(400.f), 0.f, 1.f);
        g.setColour(red);
        if (type == arrangerNotchEffect || type == arrangerBandPassEffect || type == arrangerAutoFilterEffect) {
            juce::Path response;
            for (int i = 0; i <= 96; ++i) {
                const float x = 34.f + i * 248.f / 96.f;
                const float d = (x - marker) / (8.f + 18.f * (1.f - extra));
                const float bell = 1.f / (1.f + d * d);
                const float curve = type == arrangerNotchEffect ? 1.f - bell :
                    type == arrangerBandPassEffect ? bell : 1.f / (1.f + std::exp(d));
                const float y = 130.f - 28.f * curve;
                if (i == 0) response.startNewSubPath(x, y);
                else response.lineTo(x, y);
            }
            g.strokePath(response, juce::PathStrokeType(1.5f));
        } else {
            g.drawVerticalLine(int(marker), 99.f, 135.f);
        }
        label(g, juce::String(int(hz)) + " Hz", 33, 136, 87, 12, brass);
        if (type == 5) {
            strip(g, 170.f, 139.f, 104.f, gr(meter.reduction), red);
            label(g, "GR", 143, 135, 23, 12, red);
        } else label(g, "40 Hz                    16 kHz", 115, 136, 169, 12, brass);
    } else if (delay) {
        const float feedback = std::clamp(extra, 0.f, .98f);
        drawDelayReel(g, 24, 93, meter.tapeReelFrame, 77);
        drawDelayReel(g, 221, 93, meter.tapeReelFrame + 6, 77);
        g.setColour(brass.withAlpha(.42f));
        g.drawHorizontalLine(132, 91.f, 230.f);
        const float horizon = std::max(.15f, std::exp2(std::ceil(std::log2(std::max(.02f, seconds) * 4.f))));
        for (int tap = 0; tap < 7; ++tap) {
            const float x = 92.f + 137.f * seconds * float(tap) / horizon;
            if (x > 230.f) break;
            const float strength = tap == 0 ? .8f : std::pow(feedback, float(tap - 1)) * mix;
            g.setColour((tap % 2 && type != 6 ? red : brass).withAlpha(.3f + .7f * level(tap ? meter.wet : meter.input)));
            g.drawLine(x, 132.f, x, 132.f - strength * 23.f, 2.f);
        }
        label(g, juce::String(seconds * 1000.f, 0) + " ms / REPEAT", 85, 135, 150, 12, brass);
    } else if (reverb) {
        const float energy = std::clamp(meter.wet * 5.f, 0.f, 1.f);
        const float time = energy > .001f ? animationTime() : 0.f;
        const int springWidth = 150 + int(63.f * amount);
        const int x = 142 - springWidth / 2;
        art(g, {x, 99, springWidth, 37}, {740, 272, 242, 48});
        for (int row = 0; row < 3; ++row) {
            const float vibration = 2.1f * energy * std::sin(time * (25.f + row * 7.f) + row);
            const int y = 106 + row * 8;
            art(g, {x + 10, y + int(std::round(vibration)), springWidth - 20, 5},
                {755, 281 + row * 10, 210, 6});
        }
        g.setColour(brass.withAlpha(.2f + .6f * energy));
        g.drawRoundedRectangle(float(x - 2), 97.f, float(springWidth + 4), 42.f, 3.f, 1.f);
        label(g, "DECAY", 251, 107, 43, 12, brass);
        label(g, juce::String(int(amount * 100.f)) + "%", 251, 121, 43, 12, ink);
    }
    return true;
}
}
