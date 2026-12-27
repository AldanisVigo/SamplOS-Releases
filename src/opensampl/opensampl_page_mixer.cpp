// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/samplos_performance_api.h"
#include "opensampl/opensampl_app.h"
#include "opensampl/mixer_fader.h"
#include "opensampl/shared_arranger_fx_parameters.h"
#include "opensampl/shared_fx_selection.h"
#include "opensampl/shared_fx_time.h"
#include "opensampl/shared_fx_limiter.h"
#include "opensampl/opensampl_fx_presets.h"
#include "opensampl/popup_style.h"
#include "opensampl/harmony_progressions.h"
#include <rotary-cabinet-art.h>
#include <rotary-backplate-art.h>
#include "opensampl/opensampl_tape_deck.h"
#include "opensampl/insert_visualizer.h"
#include "opensampl/analog_insert_panel.h"
#include "opensampl/shared_fx_catalog.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>
#include "opensampl/opensampl_page_frame.h"

using opensampl_fx::fxParameterDisplay;
using opensampl_fx::eq6PresetName;
using opensampl_fx::factoryPreset;
using opensampl_fx::arrangerFactoryPreset;
namespace harmony = opensampl_harmony;
using opensampl_routing::flexerMixerChannel;
namespace routing = opensampl_routing;
constexpr int inputSlotCount = int(opensampl_input_fx::inputSlots);
constexpr int trackSlotCount = int(opensampl_input_fx::trackSlots);

namespace {
juce::String mixerBusName(int channel) {
    const int index = channel - routing::firstMixerBus;
    return index < routing::subs ? "SUB " + juce::String(index + 1) :
        "RET " + juce::String(index - routing::subs + 1);
}

} // namespace

bool OpenSamplApp::drawMixerPage(const PageFrame& frame, const Slot& pageSlot) {
    const auto& paint = frame.paint;
    const auto& fromStudio = frame.fromStudio;
    const auto& pad = frame.pad;
    const auto& bank = frame.bank;
    auto& g = paint.g;
    const auto panel = paint.panel;
    const auto line = paint.line;
    const auto fg = paint.fg;
    const auto dim = paint.dim;
    const auto accent = paint.accent;
    const auto blue = paint.blue;
    const auto& slot = pageSlot;
    // Shared channel indicators for both mixers: labelled, high-contrast
    // buttons rather than tiny dots or punctuation below each fader.
    const auto drawMixerStatus = [&](int x, int y, bool muted, bool soloed) {
        const auto indicator = [&](int bx, const juce::String& label, bool active,
                                   juce::Colour activeColour) {
            g.setColour(active ? activeColour : juce::Colour(0xff343d49));
            g.fillRoundedRectangle(float(bx), float(y), 15.0f, 12.0f, 2.0f);
            paint.text(label, bx, y, 15, 12, 9,
                 active ? juce::Colours::white : juce::Colour(0xffc3ccd5),
                 juce::Justification::centred);
        };
        indicator(x+2, "M", muted, juce::Colour(0xffd34d58));
        indicator(x+20, "S", soloed, juce::Colour(0xffc78d26));
    };
    // Shared stereo meter: bottom green, upper yellow, red at 0 dBFS.
    // Clip markers hold for three seconds after either channel reaches full scale.
    const auto drawChannelMeters = [&](int x, int top, int bottom, float leftPeak,
                                       float rightPeak, bool muted, int identity) {
        static std::array<uint32_t, 2 * (128 + routing::lastMixerChannel + 1)> clipUntil {};
        const uint32_t now = juce::Time::getMillisecondCounter();
        const int height = bottom - top;
        const auto drawSide = [&](int offset, float peak, int index) {
            const float level = std::clamp(peak, 0.0f, 1.0f);
            const int filled = std::clamp(int(level * float(height)), 0, height);
            g.setColour(juce::Colour(0xff30343b));
            g.fillRect(x + offset, top, 7, height);
            if (!muted) {
                const int greenTop = top + height * 30 / 100;
                const int yellowTop = top + height * 8 / 100;
                const int fillTop = bottom - filled;
                const auto band = [&](int y0, int y1, juce::Colour colour) {
                    const int start = std::max(fillTop, y0);
                    if (start < y1) { g.setColour(colour); g.fillRect(x + offset, start, 7, y1 - start); }
                };
                band(greenTop, bottom, juce::Colour(0xff36c876));
                band(yellowTop, greenTop, juce::Colour(0xffefc849));
                band(top, yellowTop, juce::Colour(0xffed444e));
            }
            if (peak >= 1.0f) clipUntil[size_t(index)] = now + 3000u;
            if (int32_t(clipUntil[size_t(index)] - now) > 0) {
                g.setColour(juce::Colour(0xffff3545));
                g.fillRect(x + offset - 1, top - 2, 9, 2);
            }
        };
        drawSide(9, leftPeak, identity * 2);
        drawSide(20, rightPeak, identity * 2 + 1);
    };
    const int tab = mixerTab.load();
    const bool inserts = mixerInserts.load();
    // The six hardware legends at y=45..65 are the only soft-key strip
    // for Arranger Mixer. Do not draw BACK/MUTE/SOLO over those legends.
    if (!fromStudio && mixerInsertEditorOpen()) {
        // Four slots per page and canonical FX labels; legacy
        // arranger IDs remain explicitly mapped to the common catalog.
        const int selected = std::clamp(mixerInsertEditorChannel(), 0, instrumentFxChannel);
        const bool input = selected == 32;
        const size_t channel = mixerInsertEditorIndex(selected);
        const int focused = input ? std::clamp(arrangerInputFxSlot.load(), 0, inputSlotCount - 1)
                                  : std::clamp(arrangerChannelFxSlot.load(), 0, inputSlotCount - 1);
        const auto canonicalName = opensampl_fx::arrangerEffectName;
        const int firstSlot = focused / trackSlotCount * trackSlotCount;
        const bool instrumentFx = selected == instrumentFxChannel;
        const juce::String chain = instrumentFx ? "INSTRUMENT INSERTS" : input ? "INPUT INSERTS" : selected == 33 ? "MASTER INSERTS" :
            routing::isBus(selected) ? mixerBusName(selected) + " INSERTS" :
            "TRACK " + juce::String(selected+1) + " INSERTS";
        paint.text(chain + "  " + juce::String(firstSlot + 1) + "-" + juce::String(firstSlot + trackSlotCount) +
            " / " + juce::String(inputSlotCount), 12, 73, 296, 14, 12, accent);
        if (!arrangerFxDetailOpen.load()) for (int i = 0; i < trackSlotCount; ++i) {
            const size_t fx = size_t(firstSlot + i);
            const int raw = input ? arrangerInputFxType[fx].load() : arrangerChannelFxType[channel][fx].load();
            const bool external = (selected < arrangerTrackCount || selected == 33) && opensampl_knob_fx::externalInsertType(raw);
            const int type = external ? raw : opensampl_fx::normalizeArrangerEffect(raw);
            const bool bypass = input ? arrangerInputFxBypass[fx].load() :
                arrangerChannelFxBypass[channel][fx].load();
            const int y = 92 + i * 27;
            paint.box(12, y, 296, 24, panel, int(fx) == focused);
            const juce::String effect = external ? externalKnobFx.insertName(type) : juce::String(canonicalName(type));
            paint.text(juce::String(int(fx) + 1) + "   " + effect, 21, y+2, 216, 20, 13,
                 int(fx) == focused ? accent : fg);
            paint.text(type == 0 ? "OFF" : bypass ? "OFF" : "ON", 262, y+2, 37, 20, 11,
                 type != 0 && !bypass ? accent : dim, juce::Justification::centredRight);
        }
        const size_t fx = size_t(focused);
        const float amount = input ? arrangerInputFxAmount[fx].load() : arrangerChannelFxAmount[channel][fx].load();
        const float mix = input ? arrangerInputFxMix[fx].load() : arrangerChannelFxMix[channel][fx].load();
        if (arrangerFxDetailOpen.load()) {
            const int raw = input ? arrangerInputFxType[fx].load() : arrangerChannelFxType[channel][fx].load();
            if ((selected < arrangerTrackCount || selected == 33) && opensampl_knob_fx::externalInsertType(raw)) {
                const auto arrangement = performanceEditorFrame();
                const bool bypass = arrangerChannelFxBypass[channel][fx].load();
                if (externalKnobFx.drawInsertPanel(g, raw, mix, bpm.load(), bypass, selected == 33 ? opensampl_knob_fx::ExternalFx::rackCount : channel, fx, &arrangement) ||
                    externalKnobFx.drawMappedKnobs(g, raw, mix, bypass, shiftHeld.load(),
                        opensampl_knob_fx::ExternalFx::readInsertParameters(arrangerEq6Params[channel][fx]))) {
                    drawTransportStrip(g, frame.pg, 0, 2);
                    return true;
                }
                paint.text(externalKnobFx.insertName(raw), 21, 98, 270, 24, 16, fg);
                paint.text("MIX  " + juce::String(juce::roundToInt(mix * 100.f)) + "%", 21, 134, 270, 18, 13, accent);
                paint.text("K2: MIX    RIGHT: BYPASS", 21, 177, 270, 18, 11, dim);
                drawTransportStrip(g, frame.pg, 0, 2);
                return true;
            }
            const int type = opensampl_fx::normalizeArrangerEffect(raw);
            const float peak = instrumentFx ? std::max(instrumentMixerPeakL.load(), instrumentMixerPeakR.load()) : input ? std::max(arrangerInputPeakL.load(), arrangerInputPeakR.load()) :
                selected == 33 ? std::max(hardwareMasterPeakL.load(), hardwareMasterPeakR.load()) :
                routing::isBus(selected) ? std::max(
                    arrangerBusPeakL[size_t(selected - routing::firstMixerBus)].load(),
                    arrangerBusPeakR[size_t(selected - routing::firstMixerBus)].load()) :
                std::max(arrangerPeakL[channel].load(), arrangerPeakR[channel].load());
            const bool bypassed = input ? arrangerInputFxBypass[fx].load() : arrangerChannelFxBypass[channel][fx].load();
            const auto canonical = opensampl_fx::arrangerCanonicalEffect(type);
            const auto theme = opensampl_fx::insertVisualColour(canonical);
            const int presetTarget = (selected * inputSlotCount + focused) * opensampl_fx::arrangerEffectCount + type;
            const auto drawPreset = [&] {
                if (arrangerPresetTarget == presetTarget)
                    paint.drawInsertPresetLabel(type == 9 ? eq6PresetName(arrangerPresetIndex) :
                        arrangerFactoryPreset(type, arrangerPresetIndex).name, theme);
            };
            if (type == opensampl_fx::arrangerTapeEffect) {
                std::array<float, 9> values {amount, mix};
                for (size_t i = 2; i < values.size(); ++i)
                    values[i] = arrangerAdvancedParams[input ? 33 : channel][fx][i - 2].load();
                const auto& tape = input ? arrangerInputFx.states[fx].advanced : (instrumentFx ? instrumentFxDisplayState(fx) : arrangerChannelFx[channel].states[fx]).advanced;
                drawOpenSamplTapeDeck(g, values, arrangerFxParameter.load(), tape.tapeReelFrames(), float(audio_rate), peak, bypassed);
                drawTransportStrip(g, frame.pg, 0, 2);
                drawPreset();
                return true;
            }
            const auto time = [&](size_t i) { return arrangerTimeFxParams[input ? 33 : channel][fx][i].load(); };
            const auto advanced = [&](size_t i) { return arrangerAdvancedParams[input ? 33 : channel][fx][i].load(); };
            const auto drawHardwarePanel = [&] {
                const bool advancedDelay = opensampl_fx::isAdvancedDelay(type);
                const float delaySeconds = advancedDelay ? (advanced(1) >= .5f ?
                    opensampl_fx::delayDivision(amount).quarterNotes * 60.f / float(std::max(30.f, bpm.load())) :
                    opensampl_fx::freeDelaySeconds(amount)) : .020f + amount * .320f;
                const float setting = advancedDelay ? advanced(0) : type == 6 ? .05f + time(0) * .88f :
                    type >= opensampl_fx::arrangerNotchEffect && type <= opensampl_fx::arrangerAutoFilterEffect ? advanced(0) : time(0);
                return opensampl_fx::drawAnalogInsert(g, type, analogReadout(type), amount, mix, setting,
                    delaySeconds, bypassed);
            };
            if (type >= opensampl_fx::arrangerUtilityEffect && type <= opensampl_fx::arrangerSpringReverbEffect) {
                using namespace opensampl_fx;
                const auto accent = opensampl_popup::accent;
                const auto& extra = arrangerAdvancedParams[input ? 33 : channel][fx];
                const auto value = [&](int param) {
                    return param == 0 ? amount : param == 1 ? mix : extra[size_t(param - 2)].load();
                };
                paint.drawInsertEditorFrame(accent);
                paint.text(arrangerEffectName(type), 21, 78, 230, 15, 11, fg);
                paint.text(bypassed ? "BYPASS" : "ACTIVE", 233, 78, 65, 15, 9, bypassed ? dim : accent,
                     juce::Justification::centredRight);
                g.setColour(dim.withAlpha(.45f));
                g.drawHorizontalLine(118, 29.f, 291.f);
                g.setColour(bypassed ? dim : accent);
                if (drawHardwarePanel()) {
                    // The dedicated panel owns the instrument area.
                } else if (type == arrangerNoiseSuppressorEffect) {
                    const auto& processor = input ? arrangerInputFx.states[fx].advanced :
                        (instrumentFx ? instrumentFxDisplayState(fx) : arrangerChannelFx[channel].states[fx]).advanced;
                    const float ratio = processor.noiseGainRatio();
                    const float reduction = bypassed || ratio <= 0.f ? 0.f :
                        -20.f * std::log10(std::max(.06f, 1.f - mix * (1.f - ratio)));
                    paint.text("NOISE REDUCTION", 30, 95, 140, 15, 9, dim);
                    paint.text(juce::String(reduction, 1) + " dB", 205, 95, 85, 15, 12, fg,
                         juce::Justification::centredRight);
                    g.setColour(dim.withAlpha(.25f));
                    g.fillRoundedRectangle(30.f, 118.f, 260.f, 11.f, 3.f);
                    g.setColour(accent);
                    g.fillRoundedRectangle(30.f, 118.f, 260.f * std::clamp(reduction / 24.f, 0.f, 1.f), 11.f, 3.f);
                } else if (type == arrangerUtilityEffect) {
                    const auto polarity = opensampl_fx::advancedValueLabel(type, 2, value(2), false);
                    paint.text("POLARITY  " + polarity, 30, 94, 160, 16, 9, fg);
                    paint.text("MONO  " + opensampl_fx::advancedValueLabel(type, 3, value(3), false), 196, 94, 94, 16, 9, fg);
                    g.fillRect(29, 118, juce::roundToInt(std::clamp(peak, 0.f, 1.f) * 262.f), 3);
                    paint.text("OUTPUT", 29, 124, 56, 12, 8, dim);
                } else {
                    juce::Path curve;
                    for (int i = 0; i <= 128; ++i) {
                        const float u = float(i) / 128.f;
                        float y = 118.f;
                        if (type == arrangerExpanderEffect) {
                            const float t = 1.f - amount;
                            const float response = u - std::max(0.f, t - u) * value(2) * 2.f;
                            y = 140.f - 42.f * std::clamp(response, 0.f, 1.f);
                        } else if (type == arrangerRingModEffect || type == arrangerVibratoEffect) {
                            const float cycles = type == arrangerRingModEffect ? 3.f + 14.f * amount : 1.f + 3.f * value(2);
                            y -= (type == arrangerVibratoEffect ? 5.f + 12.f * amount : 15.f) *
                                std::sin(u * cycles * juce::MathConstants<float>::twoPi);
                        } else if (type == arrangerDoublerEffect) {
                            const float second = .25f + .5f * amount;
                            const float pulse = std::max(0.f, 1.f - 15.f * std::abs(u - .2f));
                            const float doubled = std::max(0.f, 1.f - 15.f * std::abs(u - second)) * mix;
                            y -= 23.f * std::max(pulse, doubled);
                        } else if (type == arrangerPingPongEffect) {
                            const int echo = std::min(7, int(u * 8.f));
                            const float pulse = std::max(0.f, 1.f - std::abs(u * 8.f - float(echo) - .5f) * 4.f);
                            y -= (echo % 2 ? -1.f : 1.f) * 19.f * pulse * std::pow(.40f + .56f * value(2), float(echo));
                        } else if (type == arrangerPitchShiftEffect || type == arrangerHarmonizerEffect) {
                            const bool harmony = type == arrangerHarmonizerEffect;
                            const float first = float(harmony ? harmonyInterval(amount) : pitchShiftInterval(amount));
                            const float second = harmony ? float(harmonyInterval(value(2))) : 0.f;
                            const float pos = (u < .5f ? first : second) / 24.f;
                            y -= 19.f * pos;
                        } else if (type == arrangerSidechainEffect) {
                            const float threshold = amount;
                            const float response = u - std::max(0.f, u - threshold) * (.2f + .75f * value(3));
                            y = 139.f - 40.f * response;
                        } else if (type == arrangerConvolutionEffect) {
                            const float count = 12.f + 4.f * float(convolutionRoom(amount));
                            y -= 19.f * std::exp(-4.f * u) * std::sin(u * count * juce::MathConstants<float>::twoPi);
                        } else if (type == arrangerBeatRepeatEffect) {
                            const float cell = u * 8.f - std::floor(u * 8.f);
                            y -= cell < .1f + .9f * value(2) ? (value(3) >= .5f ? 18.f : 7.f) : 0.f;
                        } else if (type == arrangerVolumeShapeEffect) {
                            const float phase = u + value(4) - std::floor(u + value(4));
                            const float ramp = phase * phase * (3.f - 2.f * phase);
                            const float shape = (1.f - value(3)) * phase + value(3) * ramp;
                            y = 101.f + 35.f * amount * (1.f - shape * std::min(1.f, (1.f - phase) * 48.f));
                        } else {
                            const float d = (u - (.08f + .84f * amount)) * (7.f + 17.f * value(2));
                            const float peakShape = 1.f / (1.f + d * d);
                            if (type == arrangerNotchEffect) y = 100.f + 38.f * peakShape;
                            else if (type == arrangerBandPassEffect) y = 139.f - 37.f * peakShape;
                            else y = 100.f + 39.f / (1.f + std::exp(-d));
                        }
                        const float x = 30.f + 260.f * u;
                        if (i == 0) curve.startNewSubPath(x, y);
                        else curve.lineTo(x, y);
                    }
                    g.strokePath(curve, juce::PathStrokeType(1.7f));
                }
                paint.drawInsertParameterBank(advancedParameterCount(type), arrangerFxParameter.load(), accent, value,
                    [&](int param) { return juce::String(advancedParameterLabel(type, param)); },
                    [&](int param, float v) { return opensampl_fx::advancedValueLabel(type, param, v, isAdvancedDelay(type) && value(3) >= .5f); }, 64);
                drawTransportStrip(g, frame.pg, 0, 2);
                drawPreset();
                return true;
            }
            if (type == opensampl_fx::arrangerAmpEffect || type == opensampl_fx::arrangerRotaryEffect) {
                using namespace opensampl_fx;
                const auto accent = opensampl_popup::accent;
                const bool rotary = type == arrangerRotaryEffect;
                const auto& extra = arrangerAdvancedParams[input ? 33 : channel][fx];
                const int parameter = arrangerFxParameter.load();
                const int count = advancedParameterCount(type);
                if (rotary) {
                    static const auto backplate = juce::ImageCache::getFromMemory(rotaryBackplateArt, sizeof(rotaryBackplateArt));
                    if (backplate.isValid())
                        g.drawImage(backplate, 5, 66, 310, 170, 0, 0, backplate.getWidth(), backplate.getHeight());
                    const auto lettering = juce::Colour(0xffead7b9);
                    paint.text("ROTARY", 26, 89, 72, 13, 11, lettering);
                    paint.text("SPEAKER", 26, 104, 72, 13, 11, lettering);
                    paint.text(bypassed ? "BYPASSED" : "ACTIVE", 220, 89, 74, 13, 9, lettering,
                         juce::Justification::centredRight);
                    juce::Graphics::ScopedSaveState cabinetTransform(g);
                    constexpr int cabinetSide = 88, cabinetX = 0, cabinetY = 0;
                    constexpr float renderedSide = 112.f;
                    g.addTransform(juce::AffineTransform::scale(renderedSide / cabinetSide)
                        .translated((320.f - renderedSide) * .5f, 74.f));
                    static const auto cabinet = [] {
                        const auto source = juce::ImageCache::getFromMemory(rotaryCabinetArt, sizeof(rotaryCabinetArt));
                        if (source.isNull()) return source;
                        // Trace the cabinet and open doors in the 256 px source artwork.
                        // The horn and drum crops remain inside this silhouette.
                        juce::Path silhouette;
                        silhouette.startNewSubPath(8.f, 36.f);
                        silhouette.lineTo(40.f, 46.f);
                        silhouette.lineTo(40.f, 36.f);
                        silhouette.lineTo(48.f, 28.f);
                        silhouette.lineTo(207.f, 28.f);
                        silhouette.lineTo(215.f, 36.f);
                        silhouette.lineTo(215.f, 46.f);
                        silhouette.lineTo(247.f, 36.f);
                        silhouette.lineTo(249.f, 220.f);
                        silhouette.lineTo(214.f, 211.f);
                        silhouette.lineTo(214.f, 238.f);
                        silhouette.lineTo(200.f, 239.f);
                        silhouette.lineTo(198.f, 235.f);
                        silhouette.lineTo(56.f, 235.f);
                        silhouette.lineTo(55.f, 239.f);
                        silhouette.lineTo(41.f, 238.f);
                        silhouette.lineTo(40.f, 211.f);
                        silhouette.lineTo(7.f, 220.f);
                        silhouette.closeSubPath();
                        juce::Image cutout(juce::Image::ARGB, source.getWidth(), source.getHeight(), true);
                        juce::Graphics artwork(cutout);
                        artwork.reduceClipRegion(silhouette);
                        artwork.drawImageAt(source, 0, 0);
                        return cutout;
                    }();
                    const auto& dsp = input ? arrangerInputFx.states[fx].advanced :
                        (instrumentFx ? instrumentFxDisplayState(fx) : arrangerChannelFx[channel].states[fx]).advanced;
                    const auto phases = dsp.rotaryPhases();
                    if (cabinet.isValid()) {
                        g.drawImage(cabinet, cabinetX, cabinetY, cabinetSide, cabinetSide,
                                    0, 0, cabinet.getWidth(), cabinet.getHeight());
                        if (!bypassed) {
                            constexpr float turn = juce::MathConstants<float>::twoPi;
                            const float angle = phases[0] * turn;
                            // Replace the horn with the same artwork, foreshortened and
                            // mirrored as it turns. The wood and motor stay fixed.
                            const int hornWidth = juce::roundToInt(34.f * (.22f + .78f * std::abs(std::cos(angle))));
                            const int hornX = cabinetX + 50;
                            g.setColour(juce::Colour(0xff211a15));
                            g.fillRect(cabinetX + 32, cabinetY + 17, 36, 14);
                            {
                                juce::Graphics::ScopedSaveState saved(g);
                                if (std::cos(angle) < 0.f)
                                    g.addTransform(juce::AffineTransform::scale(-1.f, 1.f, float(hornX), 0.f));
                                g.drawImage(cabinet, hornX - hornWidth / 2, cabinetY + 17, hornWidth, 14,
                                            97, 50, 100, 41);
                            }
                            // Slide the slotted drum texture inside the fixed rim.
                            constexpr int drumWidth = 41, drumHeight = 19;
                            const int offset = juce::roundToInt(phases[1] * drumWidth) % drumWidth;
                            const int drumX = cabinetX + 27, drumY = cabinetY + 41;
                            const int sourceOffset = offset * 119 / drumWidth;
                            g.drawImage(cabinet, drumX, drumY, drumWidth - offset, drumHeight,
                                        79 + sourceOffset, 119, 119 - sourceOffset, 55);
                            if (offset != 0)
                                g.drawImage(cabinet, drumX + drumWidth - offset, drumY, offset, drumHeight,
                                            79, 119, sourceOffset, 55);
                        }
                    }
                } else {
                    paint.drawInsertEditorFrame(accent);
                    paint.text("AMP SIM", 18, 76, 190, 15, 11, fg);
                    paint.text(bypassed ? "BYPASS" : "ACTIVE", 215, 76, 87, 15, 9, bypassed ? dim : accent,
                         juce::Justification::centredRight);
                    const int cab = ampCabinet(extra[0].load());
                    for (int index = 0; index < 4; ++index) {
                        const int x = 16 + 73 * index;
                        drawAmpCabinet(g, index, {x, 98, 68, 68});
                        g.setColour(cab == index ? accent : dim);
                        g.drawRect(x, 98, 68, 68, cab == index ? 2 : 1);
                        paint.text(ampCabinetNames[size_t(index)], x, 170, 68, 15, 8, cab == index ? accent : fg,
                             juce::Justification::centred);
                    }
                    g.setColour(dim);
                    g.fillRect(18, 190, 284, 3);
                    g.setColour(accent);
                    g.fillRect(18, 190, juce::roundToInt(std::clamp(peak, 0.f, 1.f) * 284.f), 3);
                }
                const int first = std::clamp(parameter / 3 * 3, 0, count - 1);
                for (int i = first; i < std::min(first + 3, count); ++i) {
                    const float value = i == 0 ? amount : i == 1 ? mix : extra[size_t(i - 2)].load();
                    const int x = 61 + (i - first) * 99;
                    if (rotary)
                        paint.drawInsertDial(float(x), 199.f, std::clamp(value, 0.f, 1.f),
                                       juce::Colour(0xffd5a66d), i == parameter, .44f);
                    paint.text(advancedParameterLabel(type, i), x - 45, rotary ? 209 : 200, 90, 12, 8,
                         (rotary && i == parameter) ? juce::Colour(0xffe2b778) : i == parameter ? accent : dim,
                         juce::Justification::centred);
                    paint.text(opensampl_fx::advancedValueLabel(type, i, value, false), x - 45, rotary ? 219 : 212, 90, 12, 9,
                         fg, juce::Justification::centred);
                }
                drawTransportStrip(g, frame.pg, 0, 2);
                drawPreset();
                return true;
            }
            if (type == opensampl_fx::arrangerPitchEffect) {
                using namespace opensampl_pitch;
                paint.drawInsertEditorFrame(theme);
                const auto& params = arrangerPitchParams[input ? 33 : channel][fx];
                static constexpr const char* roots[] = {"C", "C#", "D", "D#", "E", "F",
                                                        "F#", "G", "G#", "A", "A#", "B"};
                const float formant = formantSemitones(params[3].load());
                const std::array<juce::String, 6> values {{
                    juce::String(juce::roundToInt(amount * 100)) + "%",
                    juce::String(juce::roundToInt(mix * 100)) + "%",
                    roots[key(params[0].load())], scaleDefinition(params[1].load()).name,
                    juce::String(speedMs(params[2].load()), 1) + " ms",
                    formant == 0.f ? juce::String("Live") : juce::String(formant, 1) + " st"
                }};
                paint.text("PITCH CORRECTION", 20, 78, 280, 14, 12, theme, juce::Justification::centred);
                for (int cell = 0; cell < int(panelParameters.size()); ++cell) {
                    const int parameter = panelParameters[size_t(cell)];
                    const int x = 12 + cell % 3 * 99;
                    const int y = 95 + cell / 3 * 38;
                    const bool active = parameter == arrangerFxParameter.load();
                    const auto control = juce::String(cell >= 3 ? "S+K" : "K") + juce::String(cell % 3 + 1);
                    paint.text(control + " " + opensampl_fx::arrangerParameterLabel(type, parameter),
                         x, y, 98, 13, 9, active ? theme : dim, juce::Justification::centred);
                    paint.text(values[size_t(parameter)], x, y + 13, 98, 20, 13, fg, juce::Justification::centred);
                }
                const bool currentAnalysis = pitchKeyChannel == selected && pitchKeySlot == int(fx) &&
                    (!instrumentFx || activePattern.load() == pitchKeyInstrumentSequence);
                const auto hint = currentAnalysis && pitchKeyMessage.isNotEmpty() ? pitchKeyMessage :
                    juce::String("PLAY THE BACKING TRACK");
                paint.text("B2 AUTO KEY", 18, 174, 89, 14, 10, theme);
                paint.text(hint, 109, 174, 193, 14, 9, fg);
                const auto& pitch = input ? arrangerInputFx.states[fx].pitch :
                    (instrumentFx ? instrumentFxDisplayState(fx) : arrangerChannelFx[channel].states[fx]).pitch;
                paint.drawPitchCorrectionMeter(bypassed || mix <= 0.f ? MeterReading{} : pitch.meter(),
                                         bypassed, mix <= 0.f);
                drawPreset();
                return true;
            }
            if (type == 9) opensampl_fx::drawEq6RackPlate(g);
            else if (type == 2) opensampl_fx::drawCompressorRackPlate(g);
            else paint.drawInsertEditorFrame(theme);
            if (type != 9 && type != 2) {
                const auto title = juce::String(canonicalName(type)) + "  /  SLOT " + juce::String(focused + 1);
                paint.text(title, 20, 79, 280, 10, 9, fg, juce::Justification::centred);
            }
            if (type == 9) {
                const int selectedParam=std::clamp(arrangerFxParameter.load(),0,19);
                drawEq6Editor(paint, arrangerEq6Params[input ? 33 : channel][fx], selectedParam, juce::Colour(0xff55e8a5));
                const bool bypassed = input ? arrangerInputFxBypass[fx].load() :
                    arrangerChannelFxBypass[channel][fx].load();
                paint.text(bypassed ? juce::String("BYPASSED") : "MIX " +
                     juce::String(juce::roundToInt(mix * 100.f)) + "%",
                     20, 212, 280, 13, 10, bypassed ? dim : theme, juce::Justification::centred);
            } else if (type == 2) {
                const auto& cp=arrangerCompressorParams[input ? 33 : channel][fx];
                const int param=std::clamp(arrangerFxParameter.load(),0,6);
                const float values[]={amount,mix,cp[0].load(),cp[1].load(),cp[2].load(),cp[3].load(),cp[4].load()};
                const float makeupDb=cp[2].load()*24.f;
                paint.drawCompressorEditor(-48.f+amount*42.f,1.f+cp[0].load()*19.f,
                    cp[1].load()*18.f,makeupDb,
                    20.f*std::log10(std::max(arrangerCompInput[input ? 33 : channel][fx].load(),1.e-6f)),
                    20.f*std::log10(std::max(arrangerCompOutput[input ? 33 : channel][fx].load(),1.e-6f)),
                    arrangerCompReduction[input ? 33 : channel][fx].load(),juce::Colour(0xff61d5e9),
                    juce::String(opensampl_fx::arrangerParameterLabel(type,param))+": "+fxParameterDisplay(4, (param==3 ? 6 : param==4 ? 3 : param==5 ? 4 : param==6 ? 5 : param), values[param]));
            } else {
                const int selected = std::clamp(arrangerFxParameter.load(), 0, opensampl_fx::arrangerParameterCount(type)-1);
                // Use the same encoder-selected, three-control bank
                // presentation as Pad Inserts. Only live DSP parameters
                // are included in the arranger adapter's count.
                const int count = opensampl_fx::arrangerParameterCount(type);
                const bool hardware = drawHardwarePanel();
                if (!hardware)
                    opensampl_fx::drawInsertVisual(g, canonical, amount, mix, peak, bypassed);
                paint.drawInsertParameterBank(count, selected, theme,
                    [&](int i) -> float {
                        if (i == 0) return amount;
                        if (i == 1) return mix;
                        if (opensampl_fx::isAdvancedArrangerEffect(type))
                            return arrangerAdvancedParams[input ? 33 : channel][fx][size_t(i - 2)].load();
                        return arrangerTimeFxParams[input ? 33 : channel][fx][size_t(i-2)].load();
                    },
                    [&](int i) { return juce::String(opensampl_fx::arrangerParameterLabel(type,i)); },
                    [&](int i, float value) -> juce::String {
                        if (type == int(opensampl_input_fx::Type::Limiter) && i == 0)
                            return juce::String(opensampl_input_fx::limiterCeilingDb(value), 1) + " dB";
                        if (type == 5 && i == 2)
                            return juce::String(int(opensampl_fx::deEsserFrequency(value))) + " Hz";
                        if (opensampl_fx::isAdvancedArrangerEffect(type))
                            return opensampl_fx::advancedValueLabel(type, i, value,
                                arrangerAdvancedParams[input ? 33 : channel][fx][1].load() >= .5f);
                        return juce::String(int(value * 100)) + "%";
                    }, hardware ? 65 : 44);
            }
            drawPreset();
        } else {
            paint.text("AMT " + juce::String(int(amount*100)) + "%   MIX " +
                 juce::String(int(mix*100)) + "%", 13, 202, 294, 13, 10, dim);
            paint.text(playing.load() ? "STOP TO REORDER" : "SHIFT + / -: MOVE INSERT",
                 161, 202, 146, 13, 9, accent, juce::Justification::centredRight);
            paint.text(arrangerInsertMessage.isNotEmpty() ? arrangerInsertMessage :
                 "SHIFT+ERASE COPY  SHIFT+PUSH PASTE", 13, 215, 294, 12, 9, dim);
        }
    } else if (fromStudio || arrangerMixerOpen.load()) {
        const int selected = fromStudio ? int(studioMixerTrack.load()) : arrangerMixerChannel.load();
        const int pos = routing::position(selected);
        const int first = pos < 40 ? pos / 8 * 8 : pos < 44 ? 40 : 44;
        const int visible = first < 40 ? 8 : first == 40 ? 4 : 3;
        const juce::String title = first < 32 ? "ARRANGER MIXER  " + juce::String(first / 8 + 1) + "/4" :
            first == 32 ? "SUBMIXES" : first == 40 ? "FX RETURNS" : "INPUT / MASTER";
        paint.text(title, 12,73,296,12,10,accent);
        if (!fromStudio && selected < arrangerTrackCount) {
            const int destination = arrangerTrackOutput[size_t(selected)].load();
            paint.text("TO " + arrangerOutputLabel(destination),
                 214, 73, 94, 12, 9, dim, juce::Justification::centredRight);
        }
        if (!fromStudio && selected != flexerMixerChannel)
            paint.text("SHIFT + SAMPLE SELECT  CHANNEL PRESETS", 12, 229, 296, 10, 8, dim,
                 juce::Justification::centred);
        for(int i=0;i<visible;++i) {
            const int ch = routing::channelAt(first + i);
            const int x=first == 40 ? 28 + i * 76 : 9 + i * 38;
            const bool chosen=ch==selected;
            if (ch == flexerMixerChannel) {
                const float mix = arrangerFlexerMix.load();
                paint.text("FLEX", x, 89, 35, 12, 10, chosen ? accent : fg, juce::Justification::centred);
                g.setColour(panel);
                g.fillRoundedRectangle(float(x + 14), 103.f, 7.f, 92.f, 2.f);
                g.setColour(chosen ? fg : juce::Colour(0xffd0d3d6));
                g.fillRect(x + 7, 195 - juce::roundToInt(mix * 92.f), 22, 2);
                paint.text(juce::String(juce::roundToInt(mix * 100.f)) + "%", x, 201, 35, 12, 10,
                     chosen ? accent : fg, juce::Justification::centred);
                continue;
            }
            const bool bus = routing::isBus(ch);
            const size_t bi = bus ? size_t(ch - routing::firstMixerBus) : 0;
            const auto mix = fromStudio ? studioMixer[size_t(ch)].load() : 0u;
            const auto peak = fromStudio ? studioPeaks[size_t(ch)].load() : 0u;
            const float gain=fromStudio ? float(mix & 127) / 63.5f : bus?arrangerBusGain[bi].load():ch<32?arrangerGain[size_t(ch)].load():(ch==32?arrangerInputGain.load():arrangerMasterGain.load());
            const float pan=fromStudio ? float((mix >> 7) & 127) / 63.5f - 1.f : bus?arrangerBusPan[bi].load():ch<32?arrangerPan[size_t(ch)].load():(ch==32?arrangerInputPan.load():0.f);
            const float l=fromStudio ? float(peak & 127) / 127.f : bus?arrangerBusPeakL[bi].load():ch<32?arrangerPeakL[size_t(ch)].load():(ch==32?arrangerInputPeakL.load():hardwareMasterPeakL.load());
            const float r=fromStudio ? float((peak >> 7) & 127) / 127.f : bus?arrangerBusPeakR[bi].load():ch<32?arrangerPeakR[size_t(ch)].load():(ch==32?arrangerInputPeakR.load():hardwareMasterPeakR.load());
            const bool muted=fromStudio ? bool(mix & (1u << 14)) : bus?arrangerBusMute[bi].load():ch<32?arrangerMuted[size_t(ch)].load():(ch==32&&arrangerInputMute.load());
            const bool isSolo=fromStudio ? bool(mix & (1u << 15)) : bus?arrangerBusSolo[bi].load():ch<32?arrangerSolo[size_t(ch)].load():(ch==32&&arrangerInputMonitor.load());
            paint.text(bus ? mixerBusName(ch) : ch==32?"IN":ch==33?"MST":juce::String(ch+1),
                 x,89,35,12,9,chosen?accent:fg,juce::Justification::centred);
            // Same meter/fader geometry and status buttons as Pad Mixer.
            constexpr int meterTop = 103, meterBottom = 195;
            constexpr int meterHeight = meterBottom - meterTop;
            drawChannelMeters(x, meterTop, meterBottom, l, r, muted, 128 + ch);
            g.setColour(chosen?fg:juce::Colour(0xffd0d3d6));
            g.fillRect(x+7,meterBottom-int(float(meterHeight)*(fromStudio ? std::clamp(gain / 2.f, 0.f, 1.f) : opensampl_fader::position(gain))),22,2);
            g.setColour(line);g.fillRect(x+4,205,29,2);
            g.setColour(dim);g.fillRect(x+18,202,1,8);
            g.setColour(chosen?accent:fg);g.fillRect(x+16+int(pan*12.f),202,5,8);
            drawMixerStatus(x, 214, muted, isSolo);
        }
        if (selected == 32) {
            const auto source = arrangerInputSource.load();
            juce::String statusText(source == ArrangerInputSource::Line ? "LINE 1/L + 2/R" : arrangerInputLabels[size_t(source)]);
            if (arrangerInputRouteFailed.load()) statusText = "INPUT UNAVAILABLE";
            else if (source == ArrangerInputSource::Usb || source == ArrangerInputSource::Interface) {
                switch (arrangerUsbInput.state()) {
                    case UsbStreamState::Running: break;
                    case UsbStreamState::Failed: statusText += "  /  UNAVAILABLE"; break;
                    default: statusText += "  /  WAITING FOR AUDIO"; break;
                }
            }
            const auto fx = size_t(std::clamp(arrangerInputFxSlot.load(), 0, inputSlotCount - 1));
            const int type = opensampl_fx::normalizeArrangerEffect(arrangerInputFxType[fx].load());
            paint.text("INPUT FX " + juce::String(int(fx) + 1) + "  " + opensampl_fx::arrangerEffectName(type) +
                 (arrangerInputFxBypass[fx].load() ? " BYPASS" : "") +
                 "  MIX " + juce::String(juce::roundToInt(arrangerInputFxMix[fx].load() * 100.f)) + "%",
                 126, 198, 184, 12, 9, dim);
            paint.text(statusText + "    REC " + (arrangerRecordWet.load() ? "WET" : "DRY"),
                 126, 214, 184, 13, 9, accent);
        }
        // The hardware legend above the channels already shows these mappings.
    } else if (inserts) {
        const int slotIndex = std::clamp(insertSlot.load(), 0, padInsertSlots - 1);
        if (insertDetail.load()) {
            const int raw = insertType[size_t(pad)][size_t(slotIndex)].load();
            if (opensampl_knob_fx::externalInsertType(raw)) {
                const auto name = externalKnobFx.insertName(raw);
                const float mix = insertMix[size_t(pad)][size_t(slotIndex)].load();
                const bool bypass = !insertEnabled[size_t(pad)][size_t(slotIndex)].load();
                const auto arrangement = performanceEditorFrame();
                if (!externalKnobFx.drawInsertPanel(g, raw, mix, bpm.load(), bypass, opensampl_knob_fx::ExternalFx::firstPad + size_t(pad), size_t(slotIndex), &arrangement) &&
                    !externalKnobFx.drawMappedKnobs(g, raw, mix, bypass, shiftHeld.load(),
                        opensampl_knob_fx::ExternalFx::readInsertParameters(eq6Params[size_t(pad)][size_t(slotIndex)]))) {
                    paint.text(name, 21, 98, 270, 24, 16, fg);
                    paint.text("K2 MIX  " + juce::String(juce::roundToInt(mix * 100.f)) + "%", 21, 134, 270, 18, 13, accent);
                    paint.text(bypass ? "B3 ENABLE" : "B3 BYPASS", 21, 177, 270, 18, 11, dim);
                }
                return true;
            }
            if (opensampl_fx::extendedPadEffect(raw)) {
                const int effect = opensampl_fx::padArrangerEffect(raw);
                const auto value = [&](int param) {
                    return param == 0 ? insertAmount[size_t(pad)][size_t(slotIndex)].load() :
                        param == 1 ? insertMix[size_t(pad)][size_t(slotIndex)].load() :
                        eq6Params[size_t(pad)][size_t(slotIndex)][size_t(param - 2)].load();
                };
                const int count = opensampl_fx::padParameterCount(raw);
                const int selected = std::clamp(insertParameter.load(), 0, count - 1);
                const auto theme = opensampl_popup::accent;
                paint.drawInsertEditorFrame(theme);
                paint.text(opensampl_fx::padEffectName(raw), 21, 80, 270, 24, 15, fg);
                paint.text(insertEnabled[size_t(pad)][size_t(slotIndex)].load() ? "ACTIVE" : "BYPASS", 21, 113, 270, 16, 10, theme);
                paint.drawInsertParameterBank(count, selected, theme, value,
                    [&](int param) { return juce::String(opensampl_fx::padParameterLabel(raw, param)); },
                    [&](int param, float v) -> juce::String {
                        if (effect == opensampl_fx::arrangerPitchEffect) {
                            using namespace opensampl_pitch;
                            static constexpr const char* keys[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
                            if (param == 2) return keys[key(v)];
                            if (param == 3) return scaleDefinition(v).name;
                            if (param == 4) return juce::String(speedMs(v), 1) + " ms";
                            if (param == 5) return juce::String(formantSemitones(v), 1) + " st";
                        }
                        return opensampl_fx::advancedValueLabel(effect, param, v, opensampl_fx::isAdvancedDelay(effect) && value(3) >= .5f);
                    }, 44);
                paint.text("TURN PARAM  /  SHIFT+TURN VALUE  /  B1 BACK", 13, 217, 294, 10, 9, dim);
                return true;
            }
            const int type = std::clamp(raw, 0, 17);
            const int count = opensampl_fx::padParameterCount(type);
            const int selected = std::clamp(insertParameter.load(),0,count-1);
            const int presetIndex=insertPresetIndex[size_t(pad)][size_t(slotIndex)].load();
            const juce::String presetLabel=presetIndex>=0 ? (type==15 ? eq6PresetName(presetIndex) : factoryPreset(type,presetIndex).name) : "CUSTOM";
            const auto canonical = opensampl_fx::Effect(type);
            const auto theme = opensampl_fx::insertVisualColour(canonical);
            if (type == 15) opensampl_fx::drawEq6RackPlate(g);
            else if (type == 4) opensampl_fx::drawCompressorRackPlate(g);
            else paint.drawInsertEditorFrame(theme);
            if (type == 15) {
                drawEq6Editor(paint, eq6Params[size_t(pad)][size_t(slotIndex)], selected, theme);
            } else if (type == 4) {
                const auto& ex=insertExtra[size_t(pad)][size_t(slotIndex)];
                const float v=selected==0 ? insertAmount[size_t(pad)][size_t(slotIndex)].load() :
                    selected==1 ? insertMix[size_t(pad)][size_t(slotIndex)].load() : ex[size_t(selected-2)].load();
                paint.drawCompressorEditor(-48.f+insertAmount[size_t(pad)][size_t(slotIndex)].load()*42.f,
                    1.f+ex[0].load()*19.f, ex[4].load()*18.f, ex[1].load()*24.f,
                    compressorInputDb[size_t(pad)][size_t(slotIndex)].load()-100.f,
                    compressorOutputDb[size_t(pad)][size_t(slotIndex)].load()-100.f,
                    compressorReductionDb[size_t(pad)][size_t(slotIndex)].load(), theme,
                    juce::String(opensampl_fx::padParameterLabel(type,selected))+": "+fxParameterDisplay(type,selected,v));
            } else {
                const auto& amount = insertAmount[size_t(pad)][size_t(slotIndex)];
                const auto& mix = insertMix[size_t(pad)][size_t(slotIndex)];
                const float peak = std::max(meterPeakL[size_t(pad)].load(), meterPeakR[size_t(pad)].load());
                const bool bypassed = !insertEnabled[size_t(pad)][size_t(slotIndex)].load();
                int panelType = -1;
                for (int i = 1; i <= 9; ++i)
                    if (opensampl_fx::arrangerCanonicalEffect(i) == canonical) { panelType = i; break; }
                const float extra = insertExtra[size_t(pad)][size_t(slotIndex)][0].load();
                const bool panelDrawn = panelType > 0 && opensampl_fx::drawAnalogInsert(g, panelType,
                    analogReadout(panelType, 100 + type), amount.load(), mix.load(),
                    panelType == 6 ? .05f + .88f * extra : extra, .020f + amount.load() * .320f, bypassed,
                    panelType == 1 ? 30.f * std::pow(250.f, amount.load()) : 0.f);
                if (!panelDrawn) opensampl_fx::drawInsertVisual(g, canonical, amount.load(), mix.load(), peak, bypassed);
                paint.drawInsertParameterBank(count, selected, theme,
                    [&](int i) -> float {
                        return i==0 ? amount.load() : i==1 ? mix.load() :
                            insertExtra[size_t(pad)][size_t(slotIndex)][size_t(i-2)].load();
                    },
                    [&](int i) { return juce::String(opensampl_fx::padParameterLabel(type,i)); },
                    [&](int i, float value) { return fxParameterDisplay(type,i,value); }, panelDrawn ? 60 : 44);
                if (type == 11) {
                    const float reduction = std::clamp(padLimiterReduction.load(), 0.f, .999f);
                    const auto label = "REDUCTION " + juce::String(-20.f * std::log10(1.f - reduction), 1) + " dB";
                    paint.text(label, 168, 84, 135, 13, 9, theme, juce::Justification::centredRight);
                }
                if (!panelDrawn) paint.text("TURN PARAM   SHIFT+TURN VALUE   PUSH BACK", 13, 217, 294, 10, 9, dim);
            }
            paint.drawInsertPresetLabel(presetLabel, theme);
        } else {
            for (int i = 0; i < 4; ++i) {
                const int y = 81 + i * 27;
                const int type = insertType[size_t(pad)][size_t(slotIndex / 4 * 4 + i)].load();
                const juce::String name = opensampl_knob_fx::externalInsertType(type) ? externalKnobFx.insertName(type) :
                    juce::String(opensampl_fx::padEffectName(type));
                const bool on = insertEnabled[size_t(pad)][size_t(slotIndex / 4 * 4 + i)].load() && type != 0;
                paint.box(12, y, 296, 24, panel, i + slotIndex / 4 * 4 == slotIndex);
                paint.text(juce::String(i + slotIndex / 4 * 4 + 1) + "   " + name, 21, y+2, 227, 20, 13, i==slotIndex ? accent : fg);
                paint.text(on ? "ON" : "OFF", 262, y+2, 37, 20, 11, on ? accent : dim, juce::Justification::centredRight);
            }
            paint.text("TURN: SLOT    SHIFT+TURN: FX",13,193,294,14,10,dim);
            paint.text("PUSH: EDIT   RIGHT: BYPASS",13,207,150,13,9,dim);
            paint.text(playing.load() ? "STOP TO REORDER" : "SHIFT + / -: MOVE INSERT",
                 161,207,146,13,9,accent,juce::Justification::centredRight);
            paint.text("+/-: SELECT PAD    PAD BANK: NEXT BANK",13,222,294,12,9,dim);
        }
    } else if (tab == 1 || tab == 2) {
        // Eight channels per view. Show the selected pad's half of the bank.
        const int first = pad / 8 * 8;
        for (int i = 0; i < 8; ++i) {
            const int p = first + i;
            const int x = 9 + i * 38;
            const auto& ch = slots[size_t(p)];
            const bool chosen = p == pad;
            const float gain = opensampl_fader::position(ch.gain.load());
            const float panValue = std::clamp(ch.pan.load(),-1.0f,1.0f);
            paint.text(pianoPadLabel(p), x, 71, 35, 12, 10, chosen ? accent : fg,juce::Justification::centred);
            // Two live, independent post-pan channel meters, plus a thin gain marker.
            // Reclaim the former tab/footer rows for taller pad faders.
            constexpr int meterTop = 82, meterBottom = 195, meterHeight = meterBottom-meterTop;
            const bool muted = ch.muted.load();
            const float l = meterPeakL[size_t(p)].load(std::memory_order_relaxed);
            const float r = meterPeakR[size_t(p)].load(std::memory_order_relaxed);
            drawChannelMeters(x, meterTop, meterBottom, l, r, muted, p);
            g.setColour(chosen ? fg : juce::Colour(0xffd0d3d6));
            const int gainY = meterBottom - int(float(meterHeight)*gain);
            g.fillRect(x+7,gainY,22,2);

            // Pan track: centre marker and actual pan position.
            g.setColour(line); g.fillRect(x+4,205,29,2);
            g.setColour(dim); g.fillRect(x+18,202,1,8);
            g.setColour(chosen ? accent : fg);
            g.fillRect(x+16+int(panValue*12.0f),202,5,8);
            drawMixerStatus(x, 214, ch.muted.load(), solo[size_t(p)].load());
        }
        paint.text("TURN: SELECT PAD     PAD BANK: NEXT BANK", 12, 229, 296, 10, 9, dim, juce::Justification::centred);

    } else {
        paint.text("PAD " + juce::String(pad%16+1) + "  /  BANK " + juce::String::charToString(juce::juce_wchar('A'+bank)), 16, 103, 280, 22, 15, fg);
        paint.text("VOL " + juce::String(slot.gain.load(),2), 16, 130, 280, 19, 13, accent);
        paint.meter(16,152,285,slot.gain.load()/2.0f,blue);
        paint.text("K2 PAN " + juce::String(slot.pan.load(),2),16,168,280,20,13,fg);
        paint.text("K1 VOLUME  /  K2 PAN  /  SELECTED PAD",16,196,288,13,10,dim);
    }
    return false;
}
