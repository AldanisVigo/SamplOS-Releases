// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/analog_insert_panel.h"
#include "opensampl/opensampl_fx_presets.h"
#include "opensampl/opensampl_app.h"
#include "opensampl/display_type.h"
#include "opensampl/shared_arranger_fx_parameters.h"
#include "opensampl/shared_fx_time.h"
#include "opensampl/shared_fx_limiter.h"
#include "opensampl/opensampl_fx_presets.h"
#include "opensampl/popup_style.h"
#include "opensampl/remote_protocol.h"
#include "opensampl/shared_fx_catalog.h"
#include "runtime/screen.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>
#include "opensampl/opensampl_page_frame.h"

using opensampl_fx::fxParameterDisplay;
using opensampl_scales::selectableLevelScales;
constexpr int inputSlotCount = int(opensampl_input_fx::inputSlots);

void OpenSamplApp::draw(juce::Graphics& g) {
    drawContent(g);
    drawUsbMouse(g);
}

void OpenSamplApp::drawContent(juce::Graphics& g) {
    const juce::ScopedValueSetter<bool> textMode(opensampl_display::largeText, largeDisplayText.load());
    if (recoveryPrompt.load()) {
        opensampl_popup::screen(g);
        opensampl_popup::card(g, {10.f, 48.f, 300.f, 144.f});
        g.setColour(opensampl_popup::ink);
        g.setFont(juce::Font(opensampl_display::type(19.f)));
        g.drawText("Recover unsaved work?", 15, 69, 290, 28, juce::Justification::centred);
        g.setColour(opensampl_popup::muted);
        g.setFont(juce::Font(opensampl_display::type(12.f)));
        g.drawText("Open the last recovery snapshot as a new project.", 15, 110, 290, 22,
                   juce::Justification::centred);
        g.setColour(opensampl_popup::accent);
        g.drawText("B1 RECOVER", 22, 155, 126, 22, juce::Justification::centred);
        g.setColour(opensampl_popup::ink);
        g.drawText("B3 DISCARD", 174, 155, 126, 22, juce::Justification::centred);
        return;
    }
    using namespace opensampl_remote;
    {
        std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
        if (arrangerInputSourceChoice >= 0) {
            drawingLayout = DisplayLayout::Overlay;
            drawInputSourcePicker(g);
            return;
        }
    }
    if (looperOpen.load(std::memory_order_acquire)) {
        std::lock_guard<std::recursive_mutex> lock(insertAutomationMutex);
        drawLooper(g);
        return;
    }
    const bool fromStudio = studioMode.load();
    const bool fullScreenInsert = !fromStudio && page.load() == 3 &&
        ((mixerInsertEditorOpen() && arrangerFxDetailOpen.load()) ||
         (!arrangerMixerOpen.load() && mixerInserts.load() && insertDetail.load()));
    const auto frameTime = opensampl_fx::TapeReelClock::Clock::now();
    if (!fullScreenInsert) tapeReelClock.update(frameTime, false);
    if (fullScreenInsert) {
        std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
        int artworkType = 0, meterType = -1;
        float rate = 0.f, depth = 0.f, delaySeconds = 0.f;
        bool enabled = false;
        opensampl_fx::AnalogReadout readout;
        struct Dial { juce::String name, display; float value = 0.f; };
        std::array<Dial, 3> dials;
        int selected = 0;
        juce::String pitchScale, pitchStatus, pitchRightAction;
        const bool shifted = shiftHeld.load();
        if (mixerInsertEditorOpen() && arrangerFxDetailOpen.load()) {
            const int channel = mixerInsertEditorChannel();
            const bool input = channel == 32;
            const size_t index = input ? 33 : mixerInsertEditorIndex(channel);
            const size_t slot = size_t(std::clamp(
                (input ? arrangerInputFxSlot : arrangerChannelFxSlot).load(), 0, inputSlotCount - 1));
            artworkType = input ? arrangerInputFxType[slot].load() : arrangerChannelFxType[index][slot].load();
            enabled = input ? !arrangerInputFxBypass[slot].load() : !arrangerChannelFxBypass[index][slot].load();
            depth = input ? arrangerInputFxAmount[slot].load() : arrangerChannelFxAmount[index][slot].load();
            rate = artworkType == 5 ? arrangerTimeFxParams[index][slot][0].load() :
                arrangerAdvancedParams[index][slot][0].load();
            if (enabled) {
                readout = analogReadout(artworkType);
                if (artworkType == opensampl_fx::arrangerPitchEffect) {
                    const auto& processor = input ? arrangerInputFx.states[slot].pitch :
                        channel == instrumentFxChannel ? instrumentFxDisplayState(slot).pitch : arrangerChannelFx[index].states[slot].pitch;
                    const auto pitch = processor.meter();
                    readout.note = pitch.inputNote;
                    readout.targetNote = pitch.targetNote;
                    readout.correctionCents = pitch.cents;
                }
            }
            readout.filterMix = input ? arrangerInputFxMix[slot].load() : arrangerChannelFxMix[index][slot].load();
            if (artworkType == opensampl_fx::arrangerAmpEffect)
                readout.ampCabinetIndex = opensampl_fx::ampCabinet(rate);
            if (enabled && artworkType == opensampl_fx::arrangerNoiseSuppressorEffect) {
                const auto& processor = input ? arrangerInputFx.states[slot].advanced :
                    channel == instrumentFxChannel ? instrumentFxDisplayState(slot).advanced : arrangerChannelFx[index].states[slot].advanced;
                const float ratio = processor.noiseGainRatio();
                if (ratio > 0.f)
                    readout.noiseReductionDb = -20.f * std::log10(std::max(.06f, 1.f - readout.filterMix * (1.f - ratio)));
            }
            readout.bitcrusherSampleRate = juce::roundToInt(float(audio_rate) / opensampl_fx::bitcrusherHold(rate));
            if (opensampl_fx::isAdvancedDelay(artworkType)) {
                const bool sync = arrangerAdvancedParams[index][slot][1].load() >= .5f;
                readout.digitalValue = opensampl_fx::advancedValueLabel(artworkType, 0, depth, sync);
                const float tempo = (playlistMode.load() || sequenceArrangerMonitoring()) ? bpm.load() : tempoForSequence(audibleSequence());
                delaySeconds = sync ? opensampl_fx::delayDivision(depth).quarterNotes * 60.f / float(std::max(30.f, tempo)) :
                    opensampl_fx::freeDelaySeconds(depth);
            }
            using namespace opensampl_fx;
            const int count = arrangerParameterCount(artworkType);
            selected = std::clamp(arrangerFxParameter.load(), 0, count - 1);
            const int first = selected / 3 * 3;
            if (artworkType == arrangerPitchEffect) {
                using namespace opensampl_pitch;
                const auto& params = arrangerPitchParams[index][slot];
                static constexpr const char* keys[] = {"C", "C#", "D", "D#", "E", "F",
                                                       "F#", "G", "G#", "A", "A#", "B"};
                const auto root = keys[key(params[0].load())];
                const auto scaleName = scaleDefinition(params[1].load()).name;
                const float formant = formantSemitones(params[3].load());
                const std::array<juce::String, 6> values {{
                    juce::String(juce::roundToInt(depth * 100.f)) + "%",
                    juce::String(juce::roundToInt(readout.filterMix * 100.f)) + "%",
                    root, scaleName, juce::String(speedMs(params[2].load()), 1) + " ms",
                    formant == 0.f ? juce::String("Live") : juce::String(formant, 1) + " st"
                }};
                for (size_t knob = 0; knob < dials.size(); ++knob) {
                    const int param = panelParameters[knob + (shifted ? 3 : 0)];
                    const float value = param == 0 ? depth : param == 1 ? readout.filterMix : param == 3 ?
                        (float(scale(params[1].load())) + .5f) / opensampl_scales::selectableLevelScales.size() :
                        params[size_t(param - 2)].load();
                    const auto label = juce::String(shifted ? "S+K" : "K") + juce::String(int(knob) + 1) +
                        " " + arrangerParameterLabel(artworkType, param);
                    dials[knob] = {label, values[size_t(param)], value};
                }
                pitchScale = juce::String(root) + " " + scaleName;
                if (pitchKeyChannel == channel && pitchKeySlot == int(slot) &&
                    (channel != instrumentFxChannel || activePattern.load() == pitchKeyInstrumentSequence))
                    pitchStatus = pitchKeyMessage;
                pitchRightAction = input ? (arrangerInputMonitor.load() ? "B3 MON ON" : "B3 MON OFF") :
                    (enabled ? "B3 BYPASS" : "B3 ENABLE");
            } else for (int i = 0; i < 3 && first + i < count; ++i) {
                const int param = first + i;
                const float value = param == 0 ? depth :
                    param == 1 ? (input ? arrangerInputFxMix[slot].load() : arrangerChannelFxMix[index][slot].load()) :
                    isAdvancedArrangerEffect(artworkType) ? arrangerAdvancedParams[index][slot][size_t(param - 2)].load() :
                    arrangerTimeFxParams[index][slot][size_t(param - 2)].load();
                const auto display = artworkType == 8 && param == 0 ?
                    juce::String(opensampl_input_fx::limiterCeilingDb(value), 1) + " dB" :
                    isAdvancedArrangerEffect(artworkType) ? opensampl_fx::advancedValueLabel(artworkType, param, value,
                        arrangerAdvancedParams[index][slot][1].load() >= .5f) :
                    juce::String(juce::roundToInt(value * 100.f)) + "%";
                dials[size_t(i)] = {arrangerParameterLabel(artworkType, param), display, value};
            }
        } else if (!arrangerMixerOpen.load() && mixerInserts.load() && insertDetail.load()) {
            const size_t pad = size_t(std::clamp(selectedPad.load(), 0, 127));
            const size_t slot = size_t(std::clamp(insertSlot.load(), 0, padInsertSlots - 1));
            const int type = insertType[pad][slot].load();
            const auto canonical = opensampl_fx::Effect(type);
            if (opensampl_fx::extendedPadEffect(type)) {
                drawingTab = 3;
                drawingLayout = DisplayLayout::Main;
                drawPage(g, fromStudio);
                displayLayout.store(DisplayLayout::Main, std::memory_order_release);
                return;
            }
            for (int i = 1; i <= 9; ++i)
                if (opensampl_fx::arrangerCanonicalEffect(i) == canonical) { artworkType = i; break; }
            if (canonical == opensampl_fx::Effect::LowPass) artworkType = opensampl_fx::padLowPassPanel;
            if (canonical == opensampl_fx::Effect::TiltEq) artworkType = opensampl_fx::padTiltPanel;
            meterType = 100 + type;
            enabled = insertEnabled[pad][slot].load();
            if (enabled) readout = analogReadout(artworkType, meterType);
            depth = insertAmount[pad][slot].load();
            rate = insertExtra[pad][slot][0].load();
            readout.padFilter = true;
            readout.filterMix = insertMix[pad][slot].load();
            if (artworkType == 1) readout.frequencyOverride = 30.f * std::pow(250.f, depth);
            const int count = opensampl_fx::padParameterCount(type);
            selected = std::clamp(insertParameter.load(), 0, count - 1);
            const int first = selected / 3 * 3;
            for (int i = 0; i < 3 && first + i < count; ++i) {
                const int param = first + i;
                const float value = param == 0 ? depth : param == 1 ? insertMix[pad][slot].load()
                    : insertExtra[pad][slot][size_t(param - 2)].load();
                dials[size_t(i)] = {opensampl_fx::padParameterLabel(type, param), fxParameterDisplay(type, param, value), value};
            }
        }
        if (artworkType == 6) {
            delaySeconds = .020f + depth * .320f;
            readout.digitalValue = juce::String(juce::roundToInt(delaySeconds * 1000.f)) + " ms";
        }
        const bool animateReels = enabled && playing.load(std::memory_order_relaxed) &&
            (artworkType == 6 || artworkType == opensampl_fx::arrangerVocalDelayEffect);
        readout.tapeReelFrame = tapeReelClock.update(frameTime, animateReels, delaySeconds);
        readout.filterSampleRate = float(audio_rate);
        readout.tempo = usesArrangerPlayback(3) ? bpm.load() : tempoForSequence(audibleSequence());
        readout.bank = activeBank.load();
        if (artworkType > 0 && opensampl_fx::drawOriginalFxPanel(g, artworkType,
                readout, depth, rate, enabled)) {
            const auto brass = juce::Colour(0xffdfb076);
            if (!opensampl_fx::hasDedicatedRackFaceplate(artworkType))
                opensampl_fx::drawRackControls(g);
            const bool pitchRack = artworkType == opensampl_fx::arrangerPitchEffect;
            for (size_t i = 0; i < dials.size(); ++i) {
                const auto& dial = dials[i];
                if (dial.name.isEmpty()) continue;
                const bool twoKnobs = artworkType == 3 && dials[1].name.isNotEmpty() && dials[2].name.isEmpty();
                const int x = twoKnobs ? 99 + int(i) * 122 : 57 + int(i) * 103;
                const bool active = pitchRack ?
                    opensampl_pitch::panelParameters[i + (shifted ? 3 : 0)] == selected : int(i) == selected % 3;
                opensampl_fx::drawReferenceKnob(g, float(x), pitchRack ? 193.f : 197.f, dial.value, active, artworkType == 3 ? int(i) : -1);
                g.setColour(active ? juce::Colours::white : brass);
                g.setFont(juce::Font(opensampl_display::type(10.f)));
                g.drawFittedText(dial.name, x - 49, pitchRack ? 164 : 166, 98, 13, juce::Justification::centred, 1);
                g.drawFittedText(dial.display, x - 49, pitchRack ? 209 : 215,
                                 98, 16, juce::Justification::centred, 1);
            }
            if (pitchRack) {
                g.setColour(brass);
                g.setFont(juce::Font(opensampl_display::type(9.f)));
                g.drawFittedText(pitchScale, 21, 152, pitchStatus.isEmpty() ? 278 : 133, 13,
                                 pitchStatus.isEmpty() ? juce::Justification::centred : juce::Justification::centredLeft, 1);
                if (pitchStatus.isNotEmpty())
                    g.drawFittedText(pitchStatus, 154, 152, 146, 13, juce::Justification::centredRight, 1);
                g.setFont(juce::Font(opensampl_display::type(8.f)));
                g.drawFittedText("B1 BACK", 26, 223, 63, 10, juce::Justification::centred, 1);
                g.drawFittedText(shifted ? "B2 PRESET" : "B2 AUTO KEY", 108, 223, 104, 10,
                                 juce::Justification::centred, 1);
                g.drawFittedText(pitchRightAction, 225, 223, 74, 10, juce::Justification::centred, 1);
            }
            displayLayout.store(DisplayLayout::Main, std::memory_order_release);
            return;
        }
    }
    if (pageFrame.isNull()) pageFrame = juce::Image(juce::Image::ARGB, 320, 240, true);
    const int pg = fromStudio ? studioPage() : std::clamp(page.load(), 0, 9);
    constexpr int tabs[] = {0, 0, 1, 3, 5, 5, 0, 2, 4, 0};
    drawingTab = pg == 9 && levelsFromArranger.load() ? 2 : tabs[pg];
    drawingLayout = DisplayLayout::Overlay;
    {
        juce::Graphics content(pageFrame);
        content.fillAll(juce::Colours::black);
        drawPage(content, fromStudio);
    }
    g.setImageResamplingQuality(juce::Graphics::mediumResamplingQuality);
    if (fullScreenInsert || (manualOpen && manualZoom)) {
        g.drawImageAt(pageFrame, 0, 0);
        displayLayout.store(DisplayLayout::Main, std::memory_order_release);
        return;
    }
    if (drawingLayout == DisplayLayout::Main) {
        g.drawImageAt(pageFrame, 0, 0);
    } else if (drawingLayout == DisplayLayout::Page) {
        g.drawImage(pageFrame, 0, 0, 320, 29, 0, 0, 320, 29);
        g.drawImage(pageFrame, 0, navigationBottom, 320, 240 - navigationBottom, 0, 29, 320, 211);
    } else {
        g.fillAll(juce::Colour(0xff08090d));
        g.setColour(juce::Colour(0xfffafbff));
        g.setFont(juce::Font(opensampl_display::type(17.f)));
        g.drawText("SamplOS", 9, 0, 103, 29, juce::Justification::centredLeft);
        g.setFont(juce::Font(opensampl_display::type(12.f)));
        g.drawText(tempoText((playlistMode.load() || sequenceArrangerMonitoring()) ? bpm.load() : tempoForSequence(audibleSequence())) + " BPM",
                   117, 0, 85, 29, juce::Justification::centred);
        g.drawImage(pageFrame, 0, navigationBottom, 320, 240 - navigationBottom, 0, 0, 320, 240);
    }
    drawNavigation(g, drawingTab);
    if (fromStudio) {
        g.setColour(juce::Colour(0xff111116));
        g.fillRect(236, 0, 84, 28);
        g.setColour(studioConnected.load() ? juce::Colour(0xffff5269) : juce::Colours::white);
        g.setFont(opensampl_display::type(9.f));
        g.drawText(studioConnected.load() ? "STUDIO   S+STOP" : "WAITING   S+STOP",
                   239, 1, 77, 26, juce::Justification::centredRight);
    }
    displayLayout.store(drawingLayout, std::memory_order_release);
}

int OpenSamplApp::displayContentY(int y) const {
    using namespace opensampl_remote;
    const auto layout = displayLayout.load(std::memory_order_acquire);
    if (layout == DisplayLayout::Main) return y;
    if (y < navigationBottom) return -1;
    const int start = layout == DisplayLayout::Page ? 29 : 0;
    return start + (2 * (y - navigationBottom) + 1) * (240 - start) / (2 * (240 - navigationBottom));
}

void OpenSamplApp::drawNavigation(juce::Graphics& g, int tab) {
    using namespace opensampl_remote;
    const auto mainWhite = juce::Colour(0xfffafbff);
    const auto mainGradient = [&](juce::Rectangle<float> rect, float radius, uint32_t top, uint32_t bottom) {
        g.setGradientFill(juce::ColourGradient(juce::Colour(top), rect.getX(), rect.getY(),
                                             juce::Colour(bottom), rect.getX(), rect.getBottom(), false));
        g.fillRoundedRectangle(rect, radius);
    };
    const auto drawFolder = [&](float x, float y) {
        g.drawRoundedRectangle(x, y + 2.f, 8.f, 5.5f, 1.f, .85f);
        g.drawLine(x, y + 2.f, x + 3.f, y, .85f);
        g.drawLine(x + 3.f, y, x + 5.f, y + 2.f, .85f);
    };
    const auto text = [&](const char* value, int x, int y, int w, int h, float size, juce::Colour colour) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(size, float(h))));
        g.drawText(value, x, y, w, h, juce::Justification::centredLeft);
    };
    int64_t length = std::max(1, sequenceLengthTicks(audibleSequence()));
    int64_t position = std::max(0, midiTick.load());
    if (studioMode.load()) {
        length = 4096;
        if (const auto clips = std::atomic_load(&studioClips))
            for (unsigned i = 0; i < clips->count; ++i)
                length = std::max(length, int64_t(clips->clips[i].position) + clips->clips[i].length);
        position = studioTick.load();
    } else if (playlistMode.load() || classicSongOpen.load()) {
        position = std::max(0, midiAbsoluteTick.load());
        if (classicSongOpen.load()) {
            const auto song = std::atomic_load(&classicSongPlayback);
            length = song && !song->empty() ? song->back().position + song->back().length : projectBarTicks();
        } else if (arrangerLoopEnabled.load()) {
            const auto start = arrangerLoopStartTick();
            length = arrangerLoopEndTick() - start;
            position -= start;
        } else {
            length = projectBarTicks();
            const auto clips = publishedPlaylist();
            for (const auto& clip : *clips) length = std::max(length, clip.position + clip.length);
        }
    }
    const auto cursor = std::clamp(position, int64_t(0), length);
    const int progress = int(cursor * 319 / std::max<int64_t>(1, length));
    g.setColour(juce::Colour(0xff631b28));
    g.fillRect(0, 29, 320, 2);
    g.setColour(juce::Colour(0xffff203b));
    g.fillRect(0, 29, progress, 2);
    g.setColour(juce::Colour(0xffff7582));
    g.fillRect(progress, 29, std::min(2, 320 - progress), 2);
    constexpr const char* pages[] = {"MAIN", "SEQ", "ARR", "MIX", "FX", "BROWSE", "SET"};
    mainGradient({0.f, 31.f, 320.f, 14.f}, 0.f, 0xff191920, 0xff07070a);
    juce::Path active;
    const float left = float(tab * 320 / navigationTabs);
    const float right = float((tab + 1) * 320 / navigationTabs);
    active.startNewSubPath(left + 3.f, 32.f);
    active.lineTo(right - 1.f, 32.f);
    active.lineTo(right - 6.f, 44.f);
    active.lineTo(left + 2.f, 44.f);
    active.closeSubPath();
    g.setGradientFill(juce::ColourGradient(juce::Colour(0xff380b15), 0.f, 31.f,
                                         juce::Colour(0xffc91532), 0.f, 44.f, false));
    g.fillPath(active);
    g.setColour(juce::Colour(0xffff7582));
    g.drawLine(left + 4.f, 43.5f, right - 7.f, 43.5f, 1.f);
    for (int i = 0; i < navigationTabs; ++i) {
        const int x = i * 320 / navigationTabs;
        const float cx = float(x + 9), cy = 38.f;
        if (i) {
            g.setColour(juce::Colour(0xff34323b));
            g.drawVerticalLine(x, 34.f, 42.f);
        }
        g.setColour(i == tab ? mainWhite : juce::Colour(0xffc4cad6));
        if (i < 2) {
            for (int r = 0; r < 2; ++r)
                for (int c = 0; c < 2; ++c) {
                    const juce::Rectangle<float> square(cx - 4 + c * 4.3f, cy - 4 + r * 4.3f, 3.f, 3.f);
                    if (i == 0) g.fillRoundedRectangle(square, .6f);
                    else g.drawRoundedRectangle(square, .6f, .8f);
                }
        } else if (i == 2 || i == 3) {
            for (int j = -1; j <= 1; ++j) {
                const float px = cx + j * 3.1f;
                g.drawLine(px, cy - 4.f, px, cy + 4.f, .85f);
                g.fillRect(px - 1.1f, cy + j * 1.7f - 1.f, 2.2f, 2.f);
            }
        } else if (i == 4) {
            juce::Path cube;
            cube.startNewSubPath(cx, cy - 4);
            cube.lineTo(cx + 4, cy - 2); cube.lineTo(cx + 4, cy + 2);
            cube.lineTo(cx, cy + 4); cube.lineTo(cx - 4, cy + 2); cube.lineTo(cx - 4, cy - 2);
            cube.closeSubPath();
            cube.startNewSubPath(cx - 4, cy - 2); cube.lineTo(cx, cy);
            cube.lineTo(cx + 4, cy - 2); cube.startNewSubPath(cx, cy); cube.lineTo(cx, cy + 4);
            g.strokePath(cube, juce::PathStrokeType(.85f));
        } else if (i == 5) drawFolder(cx - 4.f, cy - 4.f);
        else {
            for (int j = 0; j < 8; ++j) {
                const float angle = float(j) * juce::MathConstants<float>::pi / 4.f;
                g.drawLine(cx + 3.f * std::cos(angle), cy + 3.f * std::sin(angle),
                           cx + 4.1f * std::cos(angle), cy + 4.1f * std::sin(angle), 1.1f);
            }
            g.drawEllipse(cx - 3.1f, cy - 3.1f, 6.2f, 6.2f, 1.f);
            g.drawEllipse(cx - 1.1f, cy - 1.1f, 2.2f, 2.2f, .8f);
        }
        text(i == 5 && opensampl_display::largeText ? "FILES" : pages[i],
             x + 15, 31, (i + 1) * 320 / navigationTabs - x - 15, 13,
             i == 5 ? 7.f : 8.f, i == tab ? mainWhite : juce::Colour(0xffc4cad6));
    }

}

void OpenSamplApp::drawPage(juce::Graphics& g, bool fromStudio) {
    // Draw from atomics before taking the UI lock. Save serialization can hold it.
    const int saving = projectSaveProgress.load(std::memory_order_acquire);
    if (!fromStudio && (saving >= 0 || saveRequested.load())) {
        drawProjectSaveProgress(g, std::max(5, saving));
        return;
    }
    std::lock_guard<std::recursive_mutex> automationGuard(insertAutomationMutex);
    if (!fromStudio && drawDeviceOverlay(g)) return;

    const auto files = std::atomic_load(&browserFiles);
    if (!font) font = load_typeface();
    const int pg = fromStudio ? studioPage() : std::clamp(page.load(), 0, 9);
    const auto studioArrangement = fromStudio && studioConnected.load() ? std::atomic_load(&studioClips) : nullptr;
    const auto studioNoteData = fromStudio && studioConnected.load() ? std::atomic_load(&studioNotes) : nullptr;
    const auto studioId = fromStudio ? studioSelection.load() : 0;
    drawingLayout = pg == 0 ? DisplayLayout::Main : DisplayLayout::Page;
    if (!fromStudio && pg == 3 && (arrangerMixerOpen.load() ? arrangerInputInsertsOpen.load() : mixerInserts.load()))
        drawingTab = 4;
    if (!fromStudio && knobFxOpen.load()) drawingTab = 4;
    const bool showManualChop = !fromStudio && pg == 1 && editTab.load() == 1 && manualChopMode.load();
    const int pad = std::clamp(showManualChop ? manualChopSource.load() : selectedPad.load(), 0, 127);
    const int bank = std::clamp(activeBank.load(), 0, 7);
    const opensampl_display::PagePainter paint(g, font);
    PageFrame frame {paint, fromStudio, pg, pad, bank, files, studioArrangement, studioNoteData, studioId};
    if (drawPageHeader(frame)) return;
    drawPageLegend(frame);
    const bool sliceTune = !fromStudio && tuningChops();
    const auto& slot = sliceTune ? chopTuneSlots[size_t(chopTuneSelected)] : slots[size_t(pad)];
    const auto selectedSample = std::atomic_load(&slot.sample);
    const juce::String sample = selectedSample
        ? (sliceTune ? "CHOP " + juce::String(chopTuneSelected + 1) + "  " : juce::String{}) + selectedSample->name
        : juce::String("EMPTY PAD");
    switch (pg) {
        case 9: drawLevelsPage(frame); break;
        case 0: drawMainPage(frame, slot, sample, selectedSample); break;
        case 1: if (drawSampleEditPage(frame, slot, sample, selectedSample, sliceTune)) return; break;
        case 2: drawSequencerPage(frame); break;
        case 3: if (drawMixerPage(frame, slot)) return; break;
        case 5: drawBrowserPage(frame); break;
        case 6: drawSamplerPage(frame); break;
        case 7: drawArrangerPage(frame); break;
        case 8: drawPadFxPage(frame); break;
        case 4: drawProjectsPage(frame); break;
    }
    drawPageOverlays(frame);
}
