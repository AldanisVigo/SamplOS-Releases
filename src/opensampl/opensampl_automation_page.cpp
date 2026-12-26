// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/display_type.h"
#include "opensampl/shared_fx_selection.h"
#include "opensampl/shared_fx_catalog.h"
#include "opensampl/shared_fx_parameters.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>
#include "opensampl/opensampl_page_frame.h"

namespace routing = opensampl_routing;
constexpr int inputSlotCount = int(opensampl_input_fx::inputSlots);

bool OpenSamplApp::drawAutomationPage(juce::Graphics& g) {
    const auto clip = std::find_if(insertAutomationClips.begin(), insertAutomationClips.end(),
        [&](const InsertAutomationClip& c) { return c.id == selectedInsertAutomationClip; });
    if (clip != insertAutomationClips.end()) {
        const float width = float(g.getClipBounds().getWidth());
        const float height = float(g.getClipBounds().getHeight());
        g.fillAll(juce::Colour(0xff101723));
        g.setColour(juce::Colours::white);
        g.setFont(juce::Font(opensampl_display::type(13.0f).withStyle("Bold")));
        g.drawText(automationEditorReplaceRecording ? "AUTOMATION EDITOR  [REPLACE REC]" :
                   "AUTOMATION EDITOR",8,2,int(width)-16,20,juce::Justification::centredLeft);
        g.setFont(juce::Font(opensampl_display::type(10.0f)));
        g.setColour(juce::Colour(0xffc5a4ff));
        const auto owner = clip->channel == 32 ? juce::String("IN") :
            clip->channel == 33 ? juce::String("MSTR") : "TRACK " + juce::String(int(clip->channel) + 1);
        g.drawText(clip->slot == mixerAutomationSlot ? owner + "  MIXER" :
                   owner + "  FX " + juce::String(int(clip->slot)+1) +
                   "  PARAM " + juce::String(int(clip->parameter)+1),
                   8,23,int(width)-16,15,juce::Justification::centredLeft);
        // Resolve the same legacy-to-canonical FX and parameter metadata used
        // by the Arranger Mixer; never guess labels from numeric IDs.
        const int channel = int(clip->channel);
        const int slot = std::clamp(int(clip->slot), 0, inputSlotCount - 1);
        const int fxType = opensampl_fx::normalizeArrangerEffect(channel == 32 ? arrangerInputFxType[size_t(slot)].load() :
            arrangerChannelFxType[routing::fxIndex(channel)][size_t(slot)].load());
        const int param = int(clip->parameter);
        const juce::String effectLabel = opensampl_fx::arrangerEffectName(fxType);
        const juce::String parameterLabel = param >= 0 && param < opensampl_fx::arrangerParameterCount(fxType)
            ? juce::String(opensampl_fx::arrangerAutomationParameterName(fxType, param))
            : juce::String("Unknown parameter");
        g.setColour(juce::Colour(0xffe5e9f4));
        g.setFont(juce::Font(opensampl_display::type(11.0f)));
        static constexpr const char* mixerLabels[] = {"Volume", "Pan", "Mute", "Solo"};
        g.drawFittedText(clip->slot == mixerAutomationSlot ? juce::String(mixerLabels[clip->parameter]) :
            effectLabel + "  -  " + parameterLabel, 8, 37,
            int(width)-16, 16, juce::Justification::centredLeft, 1);
        const float x0=27.f, y0=60.f, w=std::max(20.f,width-38.f), h=std::max(30.f,height-99.f);
        g.setColour(juce::Colour(0xff1c2637)); g.fillRect(x0,y0,w,h);
        for (int i=0;i<=4;++i) {
            g.setColour(juce::Colour(0xff384354));
            g.drawHorizontalLine(int(y0+h*i/4),x0,x0+w);
            g.drawVerticalLine(int(x0+w*i/4),y0,y0+h);
        }
        std::vector<const InsertAutomationPoint*> points;
        for (const auto& p : insertAutomationPoints)
            if (p.channel == clip->channel && p.slot == clip->slot &&
                p.parameter == clip->parameter && p.tick >= clip->start && p.tick < clip->end)
                points.push_back(&p);
        std::sort(points.begin(),points.end(),[](auto* a,auto* b){return a->tick<b->tick;});
        const int64_t span=std::max<int64_t>(1,clip->end-clip->start);
        const int64_t selected=selectedAutomationPointTick >= 0 ? selectedAutomationPointTick : clip->start;
        const int64_t transportTick=midiAbsoluteTick.load(std::memory_order_acquire);
        const bool transportPlaying=playing.load(std::memory_order_acquire);
        const int64_t visible=std::max<int64_t>(1,span >> automationEditorZoom);
        // Follow playback only when the playhead leaves the currently visible range.
        // Keep the manually selected point unchanged so fine edits remain possible.
        const int64_t viewFocus=transportPlaying && transportTick >= clip->start &&
            transportTick < clip->end ? transportTick : selected;
        const int64_t viewStart=std::clamp<int64_t>(viewFocus-visible/2,clip->start,
            std::max(clip->start,clip->end-visible));
        const auto pointX=[&](int64_t tick){return x0+w*float(tick-viewStart)/float(visible);};
        // Top timeline ruler and song playhead are independent of point selection.
        const float rulerY=y0-8.f;
        g.setColour(juce::Colour(0xff788ba6));
        g.drawHorizontalLine(int(rulerY),x0,x0+w);
        for (int i=0;i<=4;++i) {
            const float rulerX=x0+w*float(i)/4.f;
            g.drawVerticalLine(int(rulerX),rulerY-3.f,rulerY+2.f);
        }
        if (transportTick >= viewStart && transportTick <= viewStart+visible) {
            const float px=pointX(transportTick);
            g.setColour(juce::Colour(0xffffbd55));
            g.drawVerticalLine(int(px),rulerY-4.f,y0+h);
            juce::Path marker;
            marker.addTriangle(px-4.f,rulerY-5.f,px+4.f,rulerY-5.f,px,rulerY+1.f);
            g.fillPath(marker);
        }
        juce::Path curve;
        bool first=true;
        for (const auto* p : points) {
            if (p->tick < viewStart || p->tick > viewStart+visible) continue;
            const float x=pointX(p->tick), y=y0+h*(1.f-p->value);
            if (first) {curve.startNewSubPath(x,y);first=false;} else curve.lineTo(x,y);
        }
        g.setColour(juce::Colour(0xffb78cff));g.strokePath(curve,juce::PathStrokeType(2.f));
        // Active playback point = latest recorded point at or before the playhead.
        // This is distinct from the white, manually selected editing point.
        const InsertAutomationPoint* activePlaybackPoint=nullptr;
        if (transportPlaying && transportTick >= clip->start && transportTick < clip->end) {
            for (const auto* p : points) {
                if (p->tick <= transportTick) {
                    activePlaybackPoint = p;
                } else {
                    break;
                }
            }
        }
        for (const auto* p : points) {
            if (p->tick < viewStart || p->tick > viewStart+visible) continue;
            const float x=pointX(p->tick),y=y0+h*(1.f-p->value);
            const bool focused=p->tick==selectedAutomationPointTick;
            g.setColour(focused ? juce::Colours::white : juce::Colour(0xffb78cff));
            g.fillEllipse(x-(focused?4.f:2.f),y-(focused?4.f:2.f),focused?8.f:4.f,focused?8.f:4.f);
            if (p == activePlaybackPoint) {
                g.setColour(juce::Colour(0xffffbd55));
                g.drawEllipse(x-6.f,y-6.f,12.f,12.f,1.5f);
            }
            if (focused) {
                g.setColour(juce::Colour(0xfff5e5ff));
                g.drawText(juce::String(p->value*100.f,2)+"%  T:"+juce::String(p->tick-clip->start),
                    7,int(height)-37,int(width)-14,14,juce::Justification::centredLeft);
            }
        }
        g.setColour(juce::Colour(0xffc8c8d2));g.setFont(juce::Font(opensampl_display::type(9.f)));
        g.drawText("PLAY/STOP TRANSPORT  B1 EXIT  WHEEL POINT",7,int(height)-21,int(width)-14,11,
            juce::Justification::centredLeft);
        g.drawText("SLIDER VALUE  SHIFT+SLIDER FINE  SHIFT+B3 DEL",7,int(height)-10,int(width)-14,10,
            juce::Justification::centredLeft);
        return true;
    }
    return false;
}
