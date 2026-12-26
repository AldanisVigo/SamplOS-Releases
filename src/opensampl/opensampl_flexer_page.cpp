// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/display_type.h"
#include "opensampl/flexer_patterns.h"
#include "opensampl/popup_style.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>
#include "opensampl/opensampl_page_frame.h"

using opensampl_flexer::flexerPatterns;

void OpenSamplApp::drawFlexerPage(juce::Graphics& g) {
    const int w = g.getClipBounds().getWidth(), h = g.getClipBounds().getHeight();
    const juce::Colour purple(0xffc849f7), pale(0xfff5e4ff);
    g.fillAll(juce::Colour(0xff110b1a));
    // Compact one-line status leaves room for the Arranger's real FLEXER clips.
    g.setColour(pale);
    g.setFont(juce::Font(opensampl_display::type(10.f).withStyle("Bold")));
    const juce::String source = flexerSampleMode.load(std::memory_order_acquire) ?
        ("SAMPLE P" + juce::String(flexerScratchSourcePad + 1)) : "MASTER";
    const juce::String status = "FLEXER  " +
        juce::String::charToString(juce::juce_wchar('A' + flexerBank)) +
        "  |  " + source + (flexerPerformanceRecording ? "  |  REC" : "");
    const bool bypassed = flexerBypassed.load(std::memory_order_acquire);
    g.drawFittedText(status, 8, 3, w-16, 19, juce::Justification::centredLeft, 1);
    g.setColour(bypassed ? juce::Colour(0xffffcf7c) : purple);
    g.drawText(bypassed ? "BYPASSED" : "ACTIVE", w - 90, 3, 82, 19,
               juce::Justification::centredRight);

    if (!flexerPatternEditor) {
        g.setColour(pale);
        g.drawText(flexerQuantize.load() ? "QUANT ON" : "QUANT OFF",
                   w/2 - 12, 3, 72, 19, juce::Justification::centred);
    }
    const std::array<juce::String, 6> controls = flexerPatternEditor
        ? std::array<juce::String, 6> {"B1 LANE", "B2 INIT", "B3 CLEAR", "K1 STEP", "K2 VALUE", "WHEEL STEP"}
        : std::array<juce::String, 6> {"B1 BACK", bypassed ? "B2 ENABLE" : "B2 BYPASS", "B3 SOURCE",
                                      "SLIDER AMT", "PUSH QUANT",
                                      "+/- CLIPS"};
    const std::array<const char*, 6> shortcuts = flexerPatternEditor
        ? std::array<const char*, 6> {"", "S+B2 CLOSE", "", "PAD AUDITION", "SLIDER AMT", ""}
        : std::array<const char*, 6> {"S+B1 DELETE", "S+B2 EDIT", "S+ERASE COPY", "PAD BANK", "SEQ REC", "K1-3 OFF"};
    g.setColour(juce::Colour(0xff2a1936));
    g.fillRect(0, 23, w, 23);
    g.setFont(juce::Font(opensampl_display::type(8.f)));
    for (size_t i = 0; i < controls.size(); ++i) {
        const int left = int(i) * w / int(controls.size());
        const int width = int(i + 1) * w / int(controls.size()) - left;
        g.setColour(pale);
        g.drawFittedText(controls[i], left, 24, width, 10, juce::Justification::centred, 1);
        g.setColour(purple);
        g.drawFittedText(shortcuts[i], left, 35, width, 10, juce::Justification::centred, 1);
    }
    if (flexerPatternEditor) {
        const int index = flexerBank * 16 + flexerLastTouchedPad;
        const auto& slot = flexerPatterns.slot(size_t(index));
        const int left = 12, right = w - 12;
        const float width = float(right - left);
        g.setColour(pale);
        g.setFont(juce::Font(opensampl_display::type(11.f).withStyle("Bold")));
        g.drawText("EDIT " + juce::String::charToString(juce::juce_wchar('A'+flexerBank)) +
                   juce::String(flexerLastTouchedPad+1) + "  STEP " + juce::String(flexerEditStep+1) +
                   "  " + (flexerEditLane == 0 ? "PLATTER" : "FADER"), left, 47, right-left, 17,
                   juce::Justification::centredLeft);
        for (int lane=0; lane<2; ++lane) {
            const float top = lane == 0 ? 76.f : 148.f;
            g.setColour(juce::Colour(0xff2a1936));
            g.fillRoundedRectangle(float(left), top, width, 61.f, 3.f);
            g.setColour(lane == 0 ? pale : purple);
            juce::Path curve;
            for (int step=0; step<16; ++step) {
                const float value = lane == 0 ?
                    std::clamp(slot.platter[size_t(step)].load() / 2.2f, -1.f, 1.f) :
                    ((slot.fader.load() & (1u << unsigned(step))) ? 1.f : -1.f);
                const float x = float(left+8) + float(step) * (width-16.f)/15.f;
                const float y = top + 30.f - value * 25.f;
                if (step == 0) curve.startNewSubPath(x,y);
                else curve.lineTo(x,y);
                if (step == flexerEditStep) {
                    g.fillEllipse(x-3.f,y-3.f,6.f,6.f);
                    if (lane == flexerEditLane)
                        g.drawEllipse(x-5.f,y-5.f,10.f,10.f,1.2f);
                }
            }
            g.strokePath(curve,juce::PathStrokeType(1.7f));
        }
        return;
    }
    const int active = flexerPad.load();
    const int queued = flexerQueuedPad.load();
    const int gridTop = 50, gridBottom = h-55;
    // Reserve the left column for the live Flexer amount meter.
    const int amountLeft = 9, amountWidth = 27;
    const int gridLeft = 43;
    const int cellW = (w-gridLeft-9)/4, cellH = (gridBottom-gridTop)/4;
    const float wet = std::clamp(flexerWet.load(std::memory_order_acquire), 0.f, 1.f);
    const int meterTop = gridTop + 10, meterBottom = gridBottom - 10;
    const int meterHeight = std::max(1, meterBottom-meterTop);
    g.setColour(juce::Colour(0xff2a1936));
    g.fillRoundedRectangle(float(amountLeft),float(meterTop),float(amountWidth),
                           float(meterHeight),3.f);
    g.setColour(purple);
    g.drawRoundedRectangle(float(amountLeft)+.5f,float(meterTop)+.5f,
                           float(amountWidth)-1.f,float(meterHeight)-1.f,3.f,1.f);
    const float filled = wet*float(meterHeight-4);
    g.setColour(juce::Colour(0xffa32ad9));
    g.fillRoundedRectangle(float(amountLeft+3),float(meterBottom-2)-filled,
                           float(amountWidth-6),filled,2.f);
    g.setColour(pale);
    g.setFont(juce::Font(opensampl_display::type(8.f)));
    g.drawFittedText(juce::String(juce::roundToInt(wet*100.f))+"%",
                     amountLeft,meterTop-11,amountWidth,11,juce::Justification::centred,1);
    g.drawText("AMT",amountLeft,meterBottom+1,amountWidth,10,
               juce::Justification::centred);

    for (int i=0;i<16;++i) {
        // MPC pad layout: pads 1-4 on bottom row, pads 13-16 on top.
        const int x=gridLeft+(i%4)*cellW, y=gridTop+(3-i/4)*cellH;
        const bool selected=flexerBank*16+i==active;
        const bool waiting=flexerBank*16+i==queued;
        g.setColour(selected ? juce::Colour(0xff54216c) : juce::Colour(0xff24152d));
        g.fillRoundedRectangle(float(x),float(y),float(cellW-3),float(cellH-3),3.f);
        g.setColour(waiting ? juce::Colour(0xffffcf7c) : (selected ? pale : purple));
        g.drawRoundedRectangle(float(x)+.5f,float(y)+.5f,float(cellW-4),float(cellH-4),3.f,1.f);
        // Both mini-curves are generated from the exact same data as DSP.
        // Dashed white = platter velocity; solid purple = fader amplitude.
        const float curveLeft=float(x+5), curveRight=float(x+cellW-9);
        const float curveTop=float(y+6), curveHeight=float(std::max(8,cellH-26));
        const float curveWidth=curveRight-curveLeft;
        juce::Path faderCurve, platterCurve;
        constexpr int previewSamples=65;
        for (int sample=0; sample<previewSamples; ++sample) {
            const float pos=16.f*float(sample)/float(previewSamples-1);
            const float px=curveLeft+curveWidth*float(sample)/float(previewSamples-1);
            const float faderY=curveTop+curveHeight*(1.f-flexerPatterns.faderAt(flexerBank*16+i,pos));
            const float platterY=curveTop+curveHeight*(0.5f-0.21f*flexerPatterns.platterAt(flexerBank*16+i,pos));
            if (sample==0) {
                faderCurve.startNewSubPath(px,faderY);
                platterCurve.startNewSubPath(px,platterY);
            } else {
                faderCurve.lineTo(px,faderY);
                platterCurve.lineTo(px,platterY);
            }
        }
        g.setColour(purple);
        g.strokePath(faderCurve,juce::PathStrokeType(1.5f));
        g.setColour(pale);
        const float dashPattern[]={3.f,2.f};
        juce::Path dashedPlatter;
        juce::PathStrokeType(1.1f).createDashedStroke(dashedPlatter,platterCurve,
            dashPattern,2);
        g.fillPath(dashedPlatter);
        g.setColour(pale);
        g.setFont(juce::Font(opensampl_display::type(8.f)));
        static constexpr const char* names[16] = {"BABY", "CHIRP", "1-CLICK", "2-CLICK", "TRANS", "CRAB", "TEAR", "MILITARY", "STAB", "SCRIBBLE", "REV CHIRP", "FLARE", "SWING", "TRIPLET", "BATTLE", "FREESTYLE"};
        g.drawText(juce::String(i+1)+" "+(flexerPatterns.slot(size_t(flexerBank*16+i)).populated.load() ? (flexerBank < 4 ? juce::String(names[i]) : juce::String("USER")) : juce::String("EMPTY")),x+3,y+cellH-16,
            cellW-9,12,juce::Justification::centred,true);
    }
    if (flexerCopySource != -1) {
        opensampl_popup::card(g, {float(w / 2 - 139), float(h / 2 - 39), 278.f, 78.f});
        g.setColour(opensampl_popup::ink);
        g.setFont(juce::Font(opensampl_display::type(12.f).withStyle("Bold")));
        const juce::String message = flexerCopySource == -2 ?
            "COPY PATTERN - TAP DESTINATION PAD" :
            "COPY TO " + juce::String::charToString(juce::juce_wchar('A' + flexerCopyDestination/16)) +
                juce::String(flexerCopyDestination%16+1) + "? OVERWRITE?";
        g.drawFittedText(message,w/2-132,h/2-31,264,28,juce::Justification::centred,2);
        g.setFont(juce::Font(opensampl_display::type(10.f)));
        g.drawText(flexerCopySource == -2 ? "PAD BANK: CHANGE BANK   B3: CANCEL" :
            "B1: YES                         B3: NO",w/2-132,h/2+5,264,17,juce::Justification::centred);
    }
    // Mini Arranger: render the same FLEXER takes as the dedicated Arranger
    // lane, using absolute transport ticks. No duplicate clip state.
    const int timelineTop = h - 50;
    const int timelineBottom = h - 8;
    const int timelineLeft = 43, timelineRight = w - 9;
    const int timelineWidth = std::max(1, timelineRight - timelineLeft);
    const int64_t nowTick = midiAbsoluteTick.load(std::memory_order_acquire);
    const int64_t ticksPerBar = projectBarTicks();
    constexpr int64_t visibleBars = 4;
    int64_t startTick = (std::max<int64_t>(0, nowTick) / ticksPerBar) * ticksPerBar;
    if (flexerSelectedTake >= 0 && flexerSelectedTake < int(flexerTakes.size())) {
        const auto& selected = flexerTakes[size_t(flexerSelectedTake)];
        if (selected.end <= startTick || selected.start >= startTick + visibleBars * ticksPerBar)
            startTick = (selected.start / ticksPerBar) * ticksPerBar;
    }
    const int64_t endTick = startTick + visibleBars * ticksPerBar;
    g.setColour(juce::Colour(0xff24122f));
    g.fillRoundedRectangle(float(timelineLeft), float(timelineTop),
                           float(timelineWidth), float(timelineBottom-timelineTop), 2.f);
    g.setColour(pale);
    g.setFont(juce::Font(opensampl_display::type(8.f).withStyle("Bold")));
    g.drawText("CLIPS", 8, timelineTop+11, 33, 12, juce::Justification::centredLeft);
    for (int bar=0; bar<=int(visibleBars); ++bar) {
        const float x = float(timelineLeft) + float(bar)*float(timelineWidth)/float(visibleBars);
        g.setColour(juce::Colour(0xff624475));
        g.drawVerticalLine(juce::roundToInt(x), float(timelineTop+12), float(timelineBottom));
        if (bar < int(visibleBars)) {
            g.setColour(juce::Colour(0xffcbb3da));
            g.setFont(juce::Font(opensampl_display::type(7.f)));
            g.drawText(juce::String(startTick/ticksPerBar+bar+1),
                       juce::roundToInt(x)+2, timelineTop+1, 26, 10,
                       juce::Justification::centredLeft);
        }
    }
    for (size_t i=0; i<flexerTakes.size(); ++i) {
        const auto& take = flexerTakes[i];
        if (take.end <= startTick || take.start >= endTick) continue;
        const float x0 = float(timelineLeft) +
            float(std::max(take.start,startTick)-startTick)*float(timelineWidth)/float(endTick-startTick);
        const float x1 = float(timelineLeft) +
            float(std::min(take.end,endTick)-startTick)*float(timelineWidth)/float(endTick-startTick);
        const bool selected = int(i) == flexerSelectedTake;
        const float y = float(timelineTop + 15 + int(i%2)*11);
        const float clipWidth = std::max(2.f,x1-x0);
        g.setColour(selected ? juce::Colour(0xff7535b0) : juce::Colour(0xff4c206d));
        g.fillRoundedRectangle(x0,y,clipWidth,9.f,1.f);
        g.setColour(selected ? juce::Colour(0xff65efff) : purple);
        g.drawRoundedRectangle(x0,y,clipWidth,9.f,1.f,1.f);
    }
    if (playing.load(std::memory_order_acquire) && nowTick >= startTick && nowTick < endTick) {
        const float x = float(timelineLeft) +
            float(nowTick-startTick)*float(timelineWidth)/float(endTick-startTick);
        g.setColour(juce::Colour(0xffffd37e));
        g.drawVerticalLine(juce::roundToInt(x),float(timelineTop),float(timelineBottom));
    }
    if (flexerClipDeleteConfirm) {
        opensampl_popup::card(g, {float(w / 2 - 125), float(h / 2 - 28), 250.f, 58.f});
        g.setColour(opensampl_popup::ink);
        g.setFont(juce::Font(opensampl_display::type(11.f).withStyle("Bold")));
        g.drawText("DELETE SELECTED FLEXER CLIP?",w/2-120,h/2-22,240,19,
                   juce::Justification::centred);
        g.setFont(juce::Font(opensampl_display::type(9.f)));
        g.drawText("B1: DELETE       B2/B3: CANCEL",w/2-120,h/2+2,240,17,
                   juce::Justification::centred);
    }
}

void OpenSamplApp::visitFlexerEditControls(
    const std::function<void(std::atomic<unsigned>&)>& integer,
    const std::function<void(std::atomic<float>&)>& parameter,
    const std::function<void(std::atomic<bool>&)>& toggle) {
    for (size_t i = 0; i < opensampl_flexer::PatternBank::size; ++i) {
        auto& pattern = flexerPatterns.slot(i);
        integer(pattern.fader);
        toggle(pattern.populated);
        for (auto& point : pattern.platter) parameter(point);
    }
}
