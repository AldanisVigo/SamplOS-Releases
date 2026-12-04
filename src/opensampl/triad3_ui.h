// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
// JUCE painter for 320x240 Triad-3 instrument pages. UI thread only.
// Caller supplies current patch and page; no audio-thread access.
#include "opensampl/triad3_engine.h"
#include <juce_graphics/juce_graphics.h>
#include <array>
#include <cmath>
namespace triad3_ui {
enum class Page { Osc, Filter, Env, Lfo, Mod, Fx, Presets };
inline void paint(juce::Graphics& g,juce::Rectangle<int> bounds,const triad3::Patch& patch,Page page,int focus=0) {
    const auto bg=juce::Colour(0xff101923),panel=juce::Colour(0xff1b2b3b);
    const auto gold=juce::Colour(0xffeab46d),cyan=juce::Colour(0xff74ddcf),violet=juce::Colour(0xffb39cf5);
    const std::array<juce::Colour,3> oscColors={gold,cyan,violet};
    g.setColour(bg);g.fillRect(bounds);
    auto label=[&](juce::String s,int x,int y,int w,int h,float size,juce::Colour c){
        g.setColour(c);g.setFont(size);g.drawFittedText(s,x,y,w,h,juce::Justification::centredLeft,1);
    };
    label("TRIAD-3",bounds.getX()+9,bounds.getY()+5,130,20,17.f,gold);
    const char* names[]={"OSC","FILTER","ENV","LFO","MOD","FX","PRESETS"};
    const int idx=std::clamp(int(page),0,6);
    label(names[idx],bounds.getRight()-100,bounds.getY()+6,90,18,11.f,cyan);
    const int x=bounds.getX()+9,y=bounds.getY()+31,w=bounds.getWidth()-18;
    g.setColour(panel);g.fillRoundedRectangle(float(x),float(y),float(w),float(bounds.getHeight()-69),7.f);
    if(page==Page::Osc) {
        for(int i=0;i<3;++i){
            const int sy=y+8+i*49;
            g.setColour(juce::Colour(0xff0b1724));g.fillRoundedRectangle(float(x+7),float(sy),float(w-14),44.f,4.f);
            label("OSC "+juce::String(i+1),x+14,sy+4,65,15,11.f,oscColors[size_t(i)]);
            juce::Path wave;
            for(int n=0;n<88;++n){
                const float phase=float(n)/22.f;const float p=phase-std::floor(phase);
                const auto& o=patch.osc[size_t(i)];
                float v=triad3::waveSample(o.wave,p,.01f,o.pulseWidth);
                const float px=float(x+90+n*std::max(1,(w-190)/88));
                const float py=float(sy+22)-v*13.f;
                if(n==0)wave.startNewSubPath(px,py);else wave.lineTo(px,py);
            }
            g.setColour(oscColors[size_t(i)]);g.strokePath(wave,juce::PathStrokeType(1.7f));
            label(juce::String(int(patch.osc[size_t(i)].level*100))+"%",x+w-61,sy+12,54,18,11.f,juce::Colours::white);
        }
    } else if(page==Page::Filter) {
        label("RESONANT LOW PASS",x+12,y+10,w-24,20,13.f,gold);
        const float norm=std::clamp(std::log2(std::max(30.f,patch.cutoff)/30.f)/9.4f,0.f,1.f);
        juce::Path response;
        for(int i=0;i<190;++i){
            const float xx=float(i)/189.f;
            const float drop=1.f/(1.f+std::exp(-(xx-norm)*34.f));
            const float resonance=patch.resonance*std::exp(-std::pow((xx-norm)*36.f,2.f))*24.f;
            const float py=float(y+115)+drop*42.f-resonance;
            if(i==0)response.startNewSubPath(float(x+16+i),py);else response.lineTo(float(x+16+i),py);
        }
        g.setColour(cyan);g.strokePath(response,juce::PathStrokeType(2.5f));
        label("CUTOFF  "+juce::String(int(patch.cutoff))+" Hz",x+13,y+55,w-26,18,12.f,juce::Colours::white);
        label("RESONANCE  "+juce::String(patch.resonance,2),x+13,y+78,w-26,18,12.f,gold);
    } else if(page==Page::Env) {
        label("AMPLITUDE ENVELOPE",x+12,y+8,w-24,18,12.f,gold);
        const auto& e=patch.amp;
        const float start=float(x+16),bottom=float(y+148),height=90.f;
        juce::Path p;p.startNewSubPath(start,bottom);
        p.lineTo(start+36,bottom-height);
        p.lineTo(start+88,bottom-height*e.sustain);
        p.lineTo(start+160,bottom-height*e.sustain);
        p.lineTo(start+225,bottom);
        g.setColour(cyan);g.strokePath(p,juce::PathStrokeType(2.5f));
        label("A "+juce::String(e.attack,2)+"  D "+juce::String(e.decay,2)+"  S "+juce::String(e.sustain,2)+"  R "+juce::String(e.release,2),x+10,y+27,w-20,17,10.f,juce::Colours::white);
    } else if(page==Page::Lfo) {
        label("LFO "+juce::String(std::clamp(focus,0,2)+1),x+12,y+8,w-24,18,13.f,gold);
        const auto& l=patch.lfo[size_t(std::clamp(focus,0,2))];
        juce::Path p;
        for(int i=0;i<240;++i){const float phase=float(i%80)/80.f;
            const float v=triad3::waveSample(l.wave,phase,.01f,.5f);
            const float xx=float(x+14+i),yy=float(y+86)-v*43.f;
            if(i==0)p.startNewSubPath(xx,yy);else p.lineTo(xx,yy);
        }
        g.setColour(violet);g.strokePath(p,juce::PathStrokeType(2.f));
        label("RATE "+juce::String(l.hz,2)+" Hz     DEPTH "+juce::String(l.depth,2),x+13,y+133,w-26,18,11.f,juce::Colours::white);
    } else {
        const char* titles[]={"MODULATION ROUTING","INSTRUMENT EFFECTS","FACTORY PATCHES"};
        label(titles[idx-4],x+13,y+14,w-26,20,13.f,gold);
        label(idx==4?"LFO / ENV DESTINATIONS":idx==5?"FX CHAIN - COMING NEXT":"BASS  /  LEAD  /  PAD  /  PLUCK",x+13,y+53,w-26,22,11.f,cyan);
        label("Engine integration pending",x+13,y+98,w-26,20,10.f,juce::Colours::lightgrey);
    }
    const int tabY=bounds.getBottom()-30,tabW=std::max(1,bounds.getWidth()/7);
    for(int i=0;i<7;++i){
        g.setColour(i==idx?juce::Colour(0xff93663b):juce::Colour(0xff253547));
        g.fillRoundedRectangle(float(bounds.getX()+i*tabW+1),float(tabY),float(tabW-2),23.f,3.f);
        label(names[i],bounds.getX()+i*tabW+3,tabY+3,tabW-5,16,8.f,juce::Colours::white);
    }
}
}
