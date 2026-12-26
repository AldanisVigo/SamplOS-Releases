// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/mixer_fader.h"
#include "opensampl/sample_trim.h"
#include "opensampl/remote_protocol.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>
#include "opensampl/opensampl_page_frame.h"

using opensampl::trimMarkerFrame;

void OpenSamplApp::drawMainPage(const PageFrame& frame, const Slot& pageSlot, const juce::String& sampleName, const std::shared_ptr<const Sample>& selectedSample) {
    const auto& paint = frame.paint;
    const auto& pad = frame.pad;
    const auto& bank = frame.bank;
    auto& g = paint.g;
    const auto line = paint.line;
    const auto fg = paint.fg;
    const auto dim = paint.dim;
    const auto accent = paint.accent;
    const auto blue = paint.blue;
    const auto mainRed = paint.mainRed;
    const auto mainWhite = paint.mainWhite;
    const auto& slot = pageSlot;
    const auto& sample = sampleName;
    // Selected pad overview: waveform, actual slice/trim boundaries, then filename.
    const juce::Rectangle<float> wavePanel(7.f, 70.f, 306.f, 77.f);
    g.setGradientFill(juce::ColourGradient(juce::Colour(0xff171b24), 160.f, 105.f,
                                         juce::Colour(0xff090a0f), 307.f, 140.f, true));
    g.fillRoundedRectangle(wavePanel, 7.f);
    g.setColour(mainRed.withAlpha(.26f));
    g.drawRoundedRectangle(wavePanel.expanded(1.3f), 8.f, 1.5f);
    g.setColour(mainRed);
    g.drawRoundedRectangle(wavePanel, 7.f, 1.2f);
    const auto instrument = std::atomic_load(&sequenceInstruments[size_t(activePattern.load())]);
    const bool showSample = !instrument && selectedSample && selectedSample->frames() > 0;
    constexpr int waveX = 43, waveW = 264;
    if (instrument) {
        paint.text(instrumentDisplayName(*instrument) + "  /  " +
                 opensampl_instruments::presetName(instrument->type, size_t(instrument->presetIndex)),
             18, 79, 284, 25, 17, fg, juce::Justification::centred);
        paint.text("SLIDER OUTPUT " + juce::String(juce::roundToInt(
                 instrument->controls[opensampl_instruments::outputControl] * 100.f)) + "%",
             16, 110, 288, 13, 10, accent, juce::Justification::centred);
        paint.text("SHIFT + SAMPLE SELECT  INSTRUMENTS", 16, 127, 288, 12, 9, dim,
             juce::Justification::centred);
    } else if (showSample) {
        const auto& pcm = selectedSample->stereo;
        const size_t frames = selectedSample->frames();
        const float padGain = std::clamp(slot.gain.load(), 0.f, 2.f);
        constexpr float faderTop = 78.f, faderBottom = 124.f;
        const float faderY = faderBottom - (faderBottom - faderTop) * opensampl_fader::position(padGain);
        const int unityY = int(faderBottom - (faderBottom - faderTop) * opensampl_fader::position(1.f));
        g.setColour(line);
        g.fillRoundedRectangle(23.f, faderTop, 4.f, faderBottom - faderTop, 2.f);
        g.drawHorizontalLine(unityY, 17.f, 33.f);
        g.setColour(accent);
        g.fillRoundedRectangle(23.f, faderY, 4.f, faderBottom - faderY, 2.f);
        g.setColour(fg);
        g.fillRoundedRectangle(17.f, faderY - 2.5f, 16.f, 5.f, 1.5f);
        paint.text(padGain <= 0.f ? "-INF" : juce::String(20.f * std::log10(padGain), 1) + "dB", 8, 130, 34, 13, 8, dim,
             juce::Justification::centred);
        constexpr float waveMid = 102.0f, waveHalf = 27.0f;
        g.setColour(line);
        g.drawHorizontalLine(int(waveMid),float(waveX),float(waveX+waveW));
        for (int x=0; x<waveW; ++x) {
            const size_t from = size_t((uint64_t(x)*frames)/waveW);
            const size_t to = std::max(from+1,size_t((uint64_t(x+1)*frames)/waveW));
            float peak = 0.0f;
            const size_t stride = std::max<size_t>(1,(to-from)/20);
            for (size_t f=from; f<std::min(to,frames); f+=stride)
                peak = std::max(peak,std::max(std::abs(pcm[2*f]),std::abs(pcm[2*f+1])));
            // Serato-inspired spectral-color presentation: bright transients
            // and a distinct gradient make the sample shape easier to read.
            const float hue = std::clamp(0.66f - 0.60f * peak, 0.04f, 0.66f);
            g.setColour(juce::Colour::fromHSV(hue, 0.82f, 0.55f + 0.45f * peak, 1.0f));
            g.drawVerticalLine(waveX+x,waveMid-waveHalf*peak,waveMid+waveHalf*peak);
        }
        const float start = slot.start.load(), end = slot.end.load();
        const auto markerX = [](float pos) { return waveX + int(std::clamp(pos, 0.f, 1.f) * (waveW - 1)); };
        const bool manualOverview = manualChopMode.load() && manualChopSource.load() >= 0 && manualSourceSample == selectedSample;
        // Manual mode has one shared boundary per chop, not additional
        // trim markers inside the user's slices.
        if (!manualOverview) {
            g.setColour(accent);
            g.drawVerticalLine(markerX(start),74,130);
            g.drawVerticalLine(markerX(end),74,130);
        }
        const int count = manualOverview ? manualSliceCount.load() : std::clamp(slot.chopCount.load(),2,16);
        if (manualOverview) {
            const int selected = slots[size_t(manualChopSource.load())].chopMarker.load();
            for (int i = 0; i < count; ++i) {
                g.setColour(i == selected ? juce::Colours::white : juce::Colour(0xfff4c0c0));
                g.drawVerticalLine(markerX(manualSliceStarts[size_t(i)].load()),79,125);
            }
        } else {
            bool customChops = count != 16;
            for (int i=1; i<count && !customChops; ++i)
                customChops = std::abs(slot.chopPositions[size_t(i)]-float(i)/16.0f)>0.0001f;
            if (customChops) for (int i=1;i<count;++i) {
                const float pos = start+(end-start)*slot.chopPositions[size_t(i)];
                g.setColour(i==slot.chopMarker.load()?juce::Colours::white:juce::Colour(0xfff4c0c0));
                g.drawVerticalLine(markerX(pos),79,125);
            }
        }
        // Position is updated by the audio thread each rendered block.
        const float playback = manualChopMode.load() ? chopPlaybackPosition()
            : padPlayhead[size_t(pad)].load(std::memory_order_relaxed);
        if (playback >= 0.0f) {
            const int px = markerX(playback);
            g.setColour(juce::Colours::white);
            g.fillRect(px - 1, 72, 2, 59);
            juce::Path playheadTriangle;
            playheadTriangle.addTriangle(float(px - 4), 72.0f, float(px + 4), 72.0f, float(px), 78.0f);
            g.fillPath(playheadTriangle);
        }
    } else {
        for (int x = 11; x < 309; ++x) {
            const float distance = std::abs(x - 160.f);
            if (distance < 58.f) continue;
            const float fade = std::min(1.f, (distance - 58.f) / 24.f) * std::min(1.f, (151.f - distance) / 16.f);
            const float height = fade * (2.f + 18.f * std::abs(std::sin(x * .13f) * std::cos(x * 1.83f)));
            g.setColour(juce::Colour(0xff304052).withAlpha(.20f + .35f * fade));
            g.drawVerticalLine(x, 108.f - height, 108.f + height);
        }
        g.setColour(juce::Colour(0xffadb7cc));
        paint.mainFolder(151.f, 81.f, 1.f);
        g.setColour(juce::Colour(0xffced5df));
        g.drawLine(129.f, 85.f, 129.f, 79.f, 1.f);
        g.drawLine(129.f, 79.f, 134.f, 79.f, 1.f);
        g.drawLine(191.f, 85.f, 191.f, 79.f, 1.f);
        g.drawLine(191.f, 79.f, 186.f, 79.f, 1.f);
        paint.text("NO SAMPLE LOADED", 55, 100, 210, 25, 14, mainWhite, juce::Justification::centred);
        g.setColour(juce::Colour(0xff291119));
        g.fillRoundedRectangle(127.f, 128.f, 66.f, 14.f, 4.f);
        g.setColour(mainRed.withAlpha(.8f));
        g.drawRoundedRectangle(127.f, 128.f, 66.f, 14.f, 4.f, 1.f);
    }
    const auto fineTrimLabel = [&] {
        const int frames = int(selectedSample->frames());
        const int first = trimMarkerFrame(std::clamp(slot.start.load(), 0.f, 1.f), frames, true);
        const int last = std::clamp(trimMarkerFrame(slot.end.load(), frames, false), first + 1, frames);
        return "IN " + juce::String(first) + "   OUT " + juce::String(last) + "   FRAMES";
    };
    if (!instrument)
        paint.text(showSample && shiftHeld.load() ? fineTrimLabel() : sample,
             showSample ? waveX : 13, showSample ? 131 : 128, showSample ? waveW : 294, 14, 9,
             selectedSample ? fg : dim, juce::Justification::centred);
    paint.mainGradient({7.f, 150.f, 306.f, 70.f}, 6.f, 0xff14151c, 0xff030305);
    g.setColour(juce::Colour(0xff282d36));
    g.drawRoundedRectangle(7.f, 150.f, 306.f, 70.f, 6.f, 1.f);
    g.setColour(mainRed.withAlpha(.6f));
    g.drawVerticalLine(120, 154.f, 216.f);
    g.drawVerticalLine(196, 154.f, 216.f);
    for (int i=0;i<16;++i) {
        // Four-by-four square pad matrix, centered on the 320px screen.
        // Keep its original 153..219 vertical bounds and the footer clear.
        using namespace opensampl_remote;
        const int x = homePadX + (i % 4) * padStride;
        const int y = homePadY + (3 - i / 4) * padStride;
        const bool loaded = bool(std::atomic_load(&slots[size_t(bank*16+i)].sample));
        const bool selected = i == pad % 16;
        const juce::Rectangle<float> key {float(x), float(y), float(padSide), float(padSide)};
        if (selected) {
            g.setColour(mainRed.withAlpha(.30f));
            g.fillRoundedRectangle(key.expanded(1.3f), 4.f);
        }
        paint.mainGradient(key, 3.f, selected ? 0xffe4314a : loaded ? 0xff303445 : 0xff21242c,
                     selected ? 0xff5c091b : 0xff08090c);
        g.setColour(selected ? juce::Colour(0xffff8795) : mainRed.withAlpha(loaded ? .95f : .65f));
        g.drawRoundedRectangle(key.reduced(.5f), 3.f, 1.f);
        paint.text(juce::String(i + 1), x, y, padSide, padSide, 9,
             selected || loaded ? fg : juce::Colour(0xffc0c7d5), juce::Justification::centred);
        if (loaded) {
            g.setColour(blue);
            g.fillEllipse(float(x + padSide - 4), float(y + 2), 2.0f, 2.0f);
        }
    }
    const auto percentText = [](int percent) {
        return percent < 0 ? juce::String("--%") : juce::String(percent) + "%";
    };
    const auto resourceBar = [&](const char* label, int percent, int y, juce::Colour colour) {
        constexpr int x = 204, width = 100, barHeight = 5;
        const bool cpuIcon = label[0] == 'C';
        const float chipX = float(x + 1), chipY = float(y + 3);
        const float chipW = cpuIcon ? 7.f : 9.f;
        g.setColour(mainWhite);
        g.drawRoundedRectangle(chipX, chipY, chipW, 6.f, .8f, .9f);
        for (int pin = 0; pin < 3; ++pin) {
            const float px = chipX + 1.5f + float(pin) * (chipW - 3.f) / 2.f;
            g.drawLine(px, chipY - 1.5f, px, chipY, .8f);
            g.drawLine(px, chipY + 6.f, px, chipY + 7.5f, .8f);
        }
        if (cpuIcon) g.drawRect(chipX + 2.f, chipY + 1.8f, 3.f, 2.4f, .75f);
        paint.text(label, x + 14, y, 34, 12, 9, mainWhite);
        paint.text(percentText(percent), x + 50, y, 50, 12, 10, fg, juce::Justification::centredRight);
        g.setColour(juce::Colour(0xff313b47));
        g.fillRoundedRectangle(float(x), float(y + 14), float(width), float(barHeight), 2.f);
        if (percent > 0) {
            g.setColour(colour);
            g.fillRoundedRectangle(float(x), float(y + 14), float(std::clamp(percent, 0, width)), float(barHeight), 2.f);
        }
    };
    const int cpu = mainCpuPercent.load(std::memory_order_relaxed);
    resourceBar("CPU", cpu, 163, cpu >= 85 ? juce::Colour(0xffed7b65) : juce::Colour(0xff75b9e9));
    resourceBar("MEM", mainMemoryPercent.load(std::memory_order_relaxed), 187, juce::Colour(0xff83d8a4));

    const auto meter = meters[size_t(sequenceMeter[size_t(activePattern.load())].load())];
    const auto green = juce::Colour(0xff83d8a4);
    const bool fullLevel = fullLevelEnabled.load(std::memory_order_relaxed);
    paint.text("TIME SIGNATURE", 16, 151, 69, 12, 8, dim);
    paint.text(juce::String(meter.beats) + "/" + juce::String(meter.unit), 16, 162, 65, 25, 22, fg);
    paint.mainGradient({12.f, 190.f, 68.f, 15.f}, 3.f, fullLevel ? 0xff224436 : 0xff2a2d38, 0xff0e1015);
    g.setColour(fullLevel ? green : mainWhite);
    g.drawEllipse(15.f, 194.f, 6.f, 6.f, .95f);
    g.drawLine(18.f, 197.f, 20.f, 195.f, .9f);
    paint.text(fullLevel ? "FULL LEVEL ON" : "FULL LEVEL OFF", 23, 190, 55, 15, 7.5f,
         fullLevel ? green : mainWhite, juce::Justification::centred);
    paint.text("SHIFT+PAD 5", 16, 207, 67, 11, 8, dim);
    const bool quantize = recordQuantizeEnabled.load(std::memory_order_relaxed);
    bool timeCorrection;
    {
        std::lock_guard<std::mutex> lock(editMutex);
        timeCorrection = midiEditor.quantizeTicks != 0;
    }
    const auto statusBadge = [&](const char* name, bool on, int y) {
        paint.mainGradient({83.f, float(y), 31.f, 15.f}, 3.f, on ? 0xff224436 : 0xff2a2d38, 0xff0e1015);
        g.setColour(on ? green : mainWhite);
        const float dy = float(y);
        g.drawEllipse(87.f, dy + 4.f, 7.f, 7.f, .95f);
        if (name[0] == 'T') {
            g.drawLine(90.5f, dy + 5.f, 90.5f, dy + 7.5f, 1.f);
            g.drawLine(90.5f, dy + 7.5f, 93.f, dy + 7.5f, 1.f);
        } else g.drawLine(91.5f, dy + 9.f, 94.f, dy + 11.5f, .9f);
        paint.text(name, 96, y, 16, 15, 9, on ? green : mainWhite, juce::Justification::centred);
    };
    statusBadge("Q", quantize, 171);
    statusBadge("TC", timeCorrection, 190);
}
