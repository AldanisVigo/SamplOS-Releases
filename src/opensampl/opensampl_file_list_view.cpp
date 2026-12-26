// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/display_type.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>
#include "opensampl/opensampl_page_frame.h"

void OpenSamplApp::drawFileList(const opensampl_display::PagePainter& paint, bool soundBrowser,
    const std::vector<juce::File>& entries, int selectedIndex, const juce::String& location,
    const char* emptyText, const std::function<juce::String(const juce::File&)>& label) {
    auto& g = paint.g;
    const auto panel = paint.panel;
    const auto line = paint.line;
    const auto fg = paint.fg;
    const auto dim = paint.dim;
    const auto blue = paint.blue;
    const int visible = soundBrowser ? soundBrowserVisibleRows : browserVisibleRows;
    paint.box(9, browserPanelTop, 302, soundBrowser ? 169 : 143, panel);
    const int count = int(entries.size());
    const int chosen = count ? std::clamp(selectedIndex,0,count-1) : 0;
    // Folder glyph in the breadcrumb, with a compact position indicator.
    g.setColour(juce::Colour(0xffe9bb65));
    g.fillRoundedRectangle(17.0f,float(browserPanelTop + 9),12.0f,9.0f,1.5f);
    g.fillRect(18,browserPanelTop + 7,6,3);
    paint.text(location,35,browserPanelTop + 5,205,18,11,fg);
    paint.text(juce::String(count ? chosen+1 : 0)+"/"+juce::String(count),244,browserPanelTop + 5,56,18,10,dim,juce::Justification::centredRight);
    g.setColour(line); g.fillRect(17,browserRowsTop - 3,285,1);
    const int first = std::clamp(chosen-visible/2,0,std::max(0,count-visible));
    for (int row=0;row<visible && first+row<count;++row) {
        const int index=first+row;
        const auto& file=entries[size_t(index)];
        const bool selected=index==chosen;
        const int y=browserRowsTop + row * browserRowHeight;
        if(selected) {
            g.setColour(juce::Colour(0xff374956));
            g.fillRoundedRectangle(15.0f,float(y),288.0f,22.0f,2.0f);
            g.setColour(blue); g.fillRect(15,y,3,22);
        }
        const bool folder=file.isDirectory();
        if(folder) {
            g.setColour(juce::Colour(0xffe9bb65));
            g.fillRoundedRectangle(23.0f,float(y+7),16.0f,11.0f,2.0f);
            g.fillRect(25,y+5,8,4);
        } else {
            g.setColour(juce::Colour(0xff89c9dc));
            g.fillRoundedRectangle(25.0f,float(y+4),12.0f,15.0f,1.0f);
            g.setColour(panel);
            g.drawLine(28.0f,float(y+11),34.0f,float(y+11),1.0f);
            g.drawLine(28.0f,float(y+14),33.0f,float(y+14),1.0f);
        }
        juce::String name = label(file);
        // Long filenames move horizontally instead of being truncated.
        // Character-based marquee avoids allocations of image buffers.
        constexpr int maxChars=30;
        if(name.length()>maxChars && selected) {
            const juce::String cycle=name+"     ";
            const int offset=int((juce::Time::getMillisecondCounter()/240u)%unsigned(cycle.length()));
            name=(cycle+cycle).substring(offset,offset+maxChars);
        }
        paint.text(name,46,y+2,247,18,11,selected?fg:dim);
    }
    if(!count) paint.text(emptyText,22,browserRowsTop + 22,265,20,12,dim);
    if(count>visible) {
        const float railHeight = float(visible * browserRowHeight - 2);
        const float railTop = float(browserRowsTop + 1);
        g.setColour(juce::Colour(0xff333b44));
        g.fillRoundedRectangle(305.f, railTop, 3.f, railHeight, 1.f);
        g.setColour(blue);
        g.fillRoundedRectangle(305.f, railTop + float(chosen) * (railHeight - 22.f) / float(count - 1),
                               3.f, 22.f, 1.f);
    }
}
