// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/display_type.h"
#include "opensampl/opensampl_fx_presets.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>
#include "opensampl/opensampl_page_frame.h"

using opensampl_fx::eq6Frequency;
using opensampl_fx::eq6Gain;
using opensampl_fx::eq6Q;
using opensampl_fx::fxParameterDisplay;

void OpenSamplApp::drawEq6Editor(const opensampl_display::PagePainter& paint, const std::array<std::atomic<float>, 20>& parameters, int selected, juce::Colour theme, bool sampleEdit) {
    auto& g = paint.g;
    const auto fg = paint.fg;
    const int type = 15;
    const auto& analyzerAudio = sampleEdit ? sampleEqAnalyzerAudio : eqAnalyzerAudio;
    const auto& analyzerWrite = sampleEdit ? sampleEqAnalyzerWrite : eqAnalyzerWrite;
    auto& analyzerDisplay = sampleEdit ? sampleEqAnalyzerDisplay : eqAnalyzerDisplay;
                // Log-frequency response, six draggable-in-spirit encoder-selected nodes.
                const float x0=24.0f, xw=270.0f, y0=85.0f, yh=91.0f;
                g.setColour(juce::Colour(0xff101e2a));
                g.fillRoundedRectangle(x0,y0,xw,yh,5.0f);
                // Actual post-insert spectrum, calculated on the display
                // thread. The audio callback only writes a 2048-sample ring.
                // Hann-windowed radix-2 FFT; 48 kHz gives ~23 Hz/bin.
                constexpr unsigned N = eqAnalyzerSize;
                std::array<float,N> re {}, im {};
                const unsigned end = analyzerWrite.load(std::memory_order_acquire);
                if (end >= N) {
                    for (unsigned i=0;i<N;++i) {
                        const float sample=analyzerAudio[(end-N+i)&(N-1)].load(std::memory_order_relaxed);
                        const float window=0.5f-0.5f*std::cos(6.28318530718f*float(i)/float(N-1));
                        re[i]=sample*window;
                    }
                    for (unsigned i=1,j=0;i<N;++i) {
                        unsigned bit=N>>1;
                        for (;j&bit;bit>>=1) j^=bit;
                        j^=bit;
                        if (i<j) { std::swap(re[i],re[j]); std::swap(im[i],im[j]); }
                    }
                    for (unsigned len=2;len<=N;len<<=1) {
                        const float angle=-6.28318530718f/float(len);
                        const float wr=std::cos(angle), wi=std::sin(angle);
                        for (unsigned i=0;i<N;i+=len) {
                            float cr=1.0f, ci=0.0f;
                            for (unsigned j=0;j<len/2;++j) {
                                const unsigned a=i+j,b=a+len/2;
                                const float tr=cr*re[b]-ci*im[b],ti=cr*im[b]+ci*re[b];
                                re[b]=re[a]-tr; im[b]=im[a]-ti;
                                re[a]+=tr; im[a]+=ti;
                                const float nr=cr*wr-ci*wi;
                                ci=cr*wi+ci*wr; cr=nr;
                            }
                        }
                    }
                    for (size_t i=0;i<analyzerDisplay.size();++i) {
                        const float hz=30.0f*std::pow(600.0f,float(i)/float(analyzerDisplay.size()-1));
                        const float bin=hz*float(N)/float(audio_rate);
                        const int center=std::clamp(int(std::round(bin)),1,int(N/2)-2);
                        float magnitude=0.0f;
                        for (int j=std::max(1,center-1);j<=std::min(int(N/2)-1,center+1);++j)
                            magnitude=std::max(magnitude,std::hypot(re[size_t(j)],im[size_t(j)])*4.0f/float(N));
                        const float db=20.0f*std::log10(std::max(0.00001f,magnitude));
                        const float normalized=std::clamp((db+78.0f)/78.0f,0.0f,1.0f);
                        float& shown=analyzerDisplay[i];
                        shown=normalized>shown ? normalized*0.55f+shown*0.45f : normalized*0.16f+shown*0.84f;
                    }
                }
                if (sampleEdit && end < N)
                    for (auto& level : analyzerDisplay) level *= .6f;
                juce::Path spectrum;
                spectrum.startNewSubPath(x0,y0+yh);
                for (size_t i=0;i<analyzerDisplay.size();++i) {
                    const float x=x0+xw*float(i)/float(analyzerDisplay.size()-1);
                    const float y=y0+yh*(1.0f-analyzerDisplay[i]*0.90f);
                    spectrum.lineTo(x,y);
                }
                spectrum.lineTo(x0+xw,y0+yh);
                spectrum.closeSubPath();
                g.setColour(juce::Colour(0xff50b9ec).withAlpha(0.28f));
                g.fillPath(spectrum);
                g.setColour(juce::Colour(0xff73cfee).withAlpha(0.72f));
                g.strokePath(spectrum,juce::PathStrokeType(0.8f));
                for (int i=0;i<=6;++i) {
                    const float y=y0+float(i)*yh/6.0f;
                    g.setColour(juce::Colour(0xff37525b).withAlpha(i==3?0.9f:0.35f));
                    g.drawHorizontalLine(int(y),x0,x0+xw);
                }
                for (int i=0;i<=6;++i) {
                    const float x=x0+float(i)*xw/6.0f;
                    g.setColour(juce::Colour(0xff37525b).withAlpha(0.35f));
                    g.drawVerticalLine(int(x),y0,y0+yh);
                }
                const juce::Colour bandColors[]={juce::Colour(0xffffb85c),juce::Colour(0xffffd46c),juce::Colour(0xff8ee985),juce::Colour(0xff55d9c5),juce::Colour(0xff6eafff),juce::Colour(0xffd69aff)};
                juce::Path curve;
                for (int px=0;px<=270;px+=2) {
                    const float hz=30.0f*std::pow(600.0f,float(px)/xw);
                    float response=0.0f;
                    for (int b=0;b<6;++b) {
                        const auto& pars=parameters;
                        const float f=eq6Frequency(pars[size_t(b*3)].load());
                        const float gain=eq6Gain(pars[size_t(b*3+1)].load());
                        const float q=eq6Q(pars[size_t(b*3+2)].load());
                        const float distance=std::log2(hz/f)*q;
                        const int shape=(b==0 || b==5) ? std::clamp(int(pars[size_t(b==0?18:19)].load()*3.0f),0,2) : 0;
                        if (shape==1) {
                            const float slope=std::clamp(distance*2.0f,-40.0f,40.0f);
                            response+=gain*(b==0 ? 1.0f/(1.0f+std::exp(slope)) : 1.0f/(1.0f+std::exp(-slope)));
                        } else if (shape==2) {
                            const float ratio=hz/f;
                            const float q2=std::max(0.1f,q);
                            const float magnitude=(b==0 ? ratio*ratio : 1.0f)/std::sqrt(std::pow(1.0f-ratio*ratio,2.0f)+ratio*ratio/(q2*q2));
                            response+=20.0f*std::log10(std::max(0.00001f,magnitude));
                        } else response+=gain/(1.0f+distance*distance*4.0f);
                    }
                    const float y=y0+yh*0.5f-std::clamp(response,-18.0f,18.0f)*(yh/36.0f);
                    if (px==0) curve.startNewSubPath(x0,y); else curve.lineTo(x0+float(px),y);
                }
                g.setColour(theme.withAlpha(0.20f));
                juce::Path fillCurve(curve); fillCurve.lineTo(x0+xw,y0+yh*0.5f); fillCurve.lineTo(x0,y0+yh*0.5f); fillCurve.closeSubPath();
                g.fillPath(fillCurve);
                g.setColour(theme); g.strokePath(curve,juce::PathStrokeType(2.0f));
                for (int b=0;b<6;++b) {
                    const auto& pars=parameters;
                    const float freq=pars[size_t(b*3)].load();
                    const float gain=eq6Gain(pars[size_t(b*3+1)].load());
                    const float x=x0+freq*xw;
                    const float y=y0+yh*0.5f-gain*(yh/36.0f);
                    g.setColour(bandColors[b]); g.fillEllipse(x-4.5f,y-4.5f,9.0f,9.0f);
                    if ((selected==18 ? 0 : selected==19 ? 5 : selected/3)==b) { g.setColour(juce::Colours::white); g.drawEllipse(x-7.0f,y-7.0f,14.0f,14.0f,1.5f); }
                }
                const int band=selected==18 ? 0 : selected==19 ? 5 : selected/3;
                const float v=parameters[size_t(selected)].load();
                paint.text("B"+juce::String(band+1)+" "+opensampl_fx::padParameterLabel(type,selected)+": "+fxParameterDisplay(type,selected,v),20,181,284,15,11,bandColors[band],juce::Justification::centred);
                paint.text("WHEEL: PARAM   SHIFT+WHEEL: VALUE",20,197,284,12,9,fg,juce::Justification::centred);
}
