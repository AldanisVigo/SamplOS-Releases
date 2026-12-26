// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/display_type.h"
#include "opensampl/sequencer_row_labels.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>
#include "opensampl/opensampl_page_frame.h"

void OpenSamplApp::drawSequencerPage(const PageFrame& frame) {
    const auto& paint = frame.paint;
    const auto& fromStudio = frame.fromStudio;
    const auto& studioNoteData = frame.studioNoteData;
    auto& g = paint.g;
    const auto panel = paint.panel;
    const auto fg = paint.fg;
    const auto dim = paint.dim;
    const auto accent = paint.accent;
    const bool piano = fromStudio ? studioView.load() == 3 : gridMode.load() != 0;
    paint.box(9,68,302,15,panel);
    paint.text(piano ? "PIANO ROLL" : "DRUM GRID",12,68,110,15,10,accent);
    // The edit cursor can scroll independently of the transport. Always show its bar.
    const int editTick = fromStudio ? 0 : std::max(0, gridCursor.load());
    const auto meter = meters[size_t(fromStudio ? studioMeter.load() : unsigned(sequenceMeter[size_t(activePattern.load())].load()))];
    const int ticksPerBar = fromStudio ? std::max(16u, studioPatternLength.load() / 16) : sequenceBarTicks(activePattern.load()) / 16;
    const int editBar = editTick / ticksPerBar + 1;
    const int editBeat = (editTick % ticksPerBar) / (256 / meter.unit) + 1;
    // Keep sequence length in its own wide, explicit field. The global header
    // already displays BPM; combining both in a 77px slot hid the bar count.
    paint.text(juce::String(editBar) + ":" + juce::String(editBeat) + "   " +
         juce::String(meter.beats) + "/" + juce::String(meter.unit),119,68,79,15,9,accent,juce::Justification::centred);
    const int patternBars = fromStudio ? 1 : sequenceBars[size_t(activePattern.load())].load();
    paint.text("LEN " + juce::String(patternBars) + (patternBars == 1 ? " BAR" : " BARS"),192,68,115,15,10,fg,juce::Justification::centredRight);
    // Always-visible recording quantization status and division.
    int q = 16;
    { std::lock_guard<std::mutex> lock(editMutex); q = midiEditor.quantizeTicks; }
    const juce::String quantLabel = "REC " + juce::String(recordQuantizeEnabled.load() ? "ON" : "OFF")
        + (q ? "  TC 1/" + juce::String(midi_grid::divisionLabel(q)) + (q < 0 ? "T" : "") :
               juce::String("  TC OFF"));
    paint.text(quantLabel,10,215,145,10,8,recordQuantizeEnabled.load()?accent:dim);
    const auto tool = gridTool.load();
    const char* gesture = tool == gridCutTool ? "PUSH CUT  |  SHIFT+TURN ROW" :
        piano && tool == gridDrawTool ? "PUSH DRAW  |  HOLD+TURN LENGTH" :
        tool == gridMoveTool ? "TURN MOVE   |   SHIFT+TURN FINE   |   B1 CLEAR" :
        tool == gridLengthTool ? "SHIFT+TURN LENGTH   |   B1 CLEAR" :
        tool == gridPanTool ? "K1 / TURN PAN   |   SHIFT+TURN ROW" :
        "PUSH SELECT  |  SHIFT+PUSH MULTI  |  SHIFT+ERASE CLEAR";
    if (opensampl_display::largeText) {
        g.setColour(juce::Colour(0xff1d2228));
        g.fillRect(0, 227, 320, 13);
        paint.text(gesture, 10, 227, 300, 13, 9, fg);
    } else {
        paint.text(gesture, 10, 225, 300, 10, 8, dim);
    }
    const int left=53,top=85,cellW=16;
    const int visibleRows=fromStudio ? 8 : gridVisibleRows.load();
    const int cellH=128/visibleRows;
    const int pattern=activePattern.load();
    const int bankStart=activeBank.load()*16;
    const int zoom=fromStudio ? std::max(1, ticksPerBar / 16) : gridZoom.load();
    const int visibleTicks=16*zoom;
    const int startTick=fromStudio ? 0 : (gridCursor.load()/visibleTicks)*visibleTicks;
    const int focusRow=fromStudio ? int(studioNoteRow.load()) : gridRow.load();
    const bool padNotes = fromStudio ? !piano :
        !std::atomic_load(&sequenceInstruments[size_t(pattern)]);
    const auto labelsKit = std::atomic_load(&playbackSoundKits[size_t(pattern)]);
    std::lock_guard<std::mutex> gridDrawLock(editMutex);
    if (!fromStudio && tool == gridPanTool) {
        const auto selected = [pattern](const midi_grid::Note& note) { return note.pattern == pattern && note.selected; };
        const auto& notes = midiEditor.notes;
        const auto first = std::find_if(notes.begin(), notes.end(), selected);
        if (first != notes.end()) {
            const bool mixed = std::any_of(first, notes.end(), [&](const auto& note) {
                return selected(note) && note.pan != first->pan;
            });
            const juce::String value = mixed ? "MIXED" : first->pan == 0 ? "CENTER" :
                juce::String(first->pan < 0 ? "L " : "R ") + juce::String(std::abs(first->pan));
            paint.text(value, 205, opensampl_display::largeText ? 214 : 225, 102, 11, 9,
                 accent, juce::Justification::centredRight);
        }
    }
    std::vector<midi_grid::Note> studioDisplayNotes;
    int highest = piano ? 60 : 0;
    if (studioNoteData) {
        for (unsigned i = 0; i < studioNoteData->count; ++i) {
            const auto& item = studioNoteData->clips[i];
            highest = std::max(highest, int(piano ? item.kind : item.track));
            if (item.position >= studioPatternLength.load()) continue;
            midi_grid::Note note;
            note.pattern = pattern;
            note.lane = item.track;
            note.pitch = item.kind;
            note.start = int(item.position / 16);
            note.fine = int(item.position % 16);
            note.durationMicro = int(item.length);
            note.velocity = item.velocity;
            studioDisplayNotes.push_back(note);
        }
    }
    // Split coincident pitches into coloured strips for the pads that actually
    // have notes on that row. A single pad gets the full row.
    const bool colourByPad = piano && !fromStudio;
    const int pitchTop = gridPitchTop.load();
    std::array<std::bitset<128>, 16> rowPads {};
    if (colourByPad) {
        for (const auto& note : midiEditor.notes) {
            const int row = pitchTop - note.pitch;
            if (row < 0 || row >= visibleRows || note.pattern != pattern || !gridShowsPad(note.lane)) continue;
            const int start = note.start * 16 + note.fine;
            const int length = note.durationMicro > 0 ? note.durationMicro : std::max(1, note.length) * 16;
            if (start < (startTick + visibleTicks) * 16 && start + length > startTick * 16)
                rowPads[size_t(row)].set(size_t(note.lane));
        }
    }
    const int lowest = std::max(0, highest - 7);
    for(int row=0;row<visibleRows;++row) {
        const int lane=fromStudio ? lowest + row : gridLanePage.load()*8+row;
        const int pitch=fromStudio ? lowest + 7 - row : pitchTop - row;
        const int y=top+row*cellH;
        if (!fromStudio && !piano && lane >= 16) continue;
        const bool focused = row == focusRow;
        const bool accidental = piano && opensampl_grid_labels::blackKey(pitch);
        if (piano) {
            opensampl_grid_labels::drawPianoKey(g, {9, y, 42, cellH - 1}, pitch, focused);
        } else {
            using Icon = opensampl_grid_labels::DrumIcon;
            const size_t rowPad = size_t(fromStudio ? lane : bankStart + lane);
            const int icon = fromStudio ? int(Icon::Auto) : labelsKit ? (*labelsKit)[rowPad].drumIcon : slots[rowPad].drumIcon.load();
            const bool hasSound = fromStudio ? false : labelsKit ? bool((*labelsKit)[rowPad].sample) :
                bool(std::atomic_load(&slots[rowPad].sample));
            paint.box(9, y, 42, cellH - 1, focused ? juce::Colour(0xff43505e) : panel);
            paint.text("P" + juce::String(lane + 1), 11, y, 22, cellH - 1, visibleRows == 16 ? 7 : 10,
                 focused ? accent : fg);
            if (icon != int(Icon::Auto) || hasSound)
                opensampl_grid_labels::drawDrumIcon(g, icon != int(Icon::Auto) ? Icon(icon) : Icon::Sample,
                    {31.f, float(y), 17.f, float(cellH - 1)}, focused ? accent : fg);
        }
        for(int col=0;col<16;++col) {
            const int x=left+col*cellW;
            const int columnTick = startTick + col * zoom;
            const bool barBoundary = (columnTick % ticksPerBar) == 0;
            const auto shade = barBoundary ? juce::Colour(0xff3e4857) : (col % 4 == 0 ? juce::Colour(0xff303844) : panel);
            paint.box(x, y, cellW - 1, cellH - 1, accidental ? shade.darker(.18f) : shade);
            if(barBoundary) { g.setColour(accent.withAlpha(0.7f)); g.fillRect(x,y,2,cellH-1); }
        }
        // Render musical time continuously, including the 1/16-tick microtiming
        // offset. Grid squares are guides, not snapping boundaries. At 1/256
        // zoom each fine step occupies one physical pixel on the 320px display.
        const float pixelsPerTick = float(cellW) / float(zoom);
        const float viewportLeft = float(left);
        const float viewportRight = float(left + 16 * cellW);
        const int noteHeight = cellH - 4;
        const int bandCount = colourByPad ? std::clamp(int(rowPads[size_t(row)].count()), 1, noteHeight) : 1;
        std::array<int, 128> padBands {};
        if (bandCount > 1) {
            int band = 0;
            for (size_t pad = 0; pad < padBands.size(); ++pad)
                if (rowPads[size_t(row)][pad]) padBands[pad] = band++ % bandCount;
        }
        for (const auto& n : (fromStudio ? studioDisplayNotes : midiEditor.notes)) {
            if (n.pattern != pattern || (piano ? n.pitch != pitch : n.lane != (fromStudio ? lane : bankStart + lane)) ||
                (colourByPad && !gridShowsPad(n.lane))) continue;
            const float start = float(n.start) + float(n.fine) / 16.0f;
            const float end = start + (n.durationMicro > 0 ? float(n.durationMicro) / 16.0f : float(std::max(1, n.length)));
            if (end <= float(startTick) || start >= float(startTick + visibleTicks)) continue;
            const float rawX0 = viewportLeft + (start - float(startTick)) * pixelsPerTick;
            const float rawX1 = viewportLeft + (end - float(startTick)) * pixelsPerTick;
            const float x0 = std::max(viewportLeft, rawX0);
            // Keep dense repeats proportional to their duration. A fixed
            // 1/32 minimum makes adjacent short hits overlap at any zoom.
            const float x1 = std::min(viewportRight, padNotes ? std::max(rawX1, x0 + 1.f) : rawX1);
            if (x1 <= x0) continue;
            const float noteWidth = x1 - x0;
            // Cool blue for quiet hits, through cyan/yellow to hot red.
            const float heat = float(std::clamp(n.velocity, 1, 127) - 1) / 126.0f;
            const juce::Colour cold(0xff247acb), mid(0xff39d8c3), warm(0xffffd45a), hot(0xfff04b43);
            const juce::Colour velocityColour = heat < 0.35f
                ? cold.interpolatedWith(mid, heat / 0.35f)
                : heat < 0.72f ? mid.interpolatedWith(warm, (heat - 0.35f) / 0.37f)
                               : warm.interpolatedWith(hot, (heat - 0.72f) / 0.28f);
            const int band = colourByPad ? padBands[size_t(n.lane)] : 0;
            const int noteY = y + 2 + band * noteHeight / bandCount;
            const int height = y + 2 + (band + 1) * noteHeight / bandCount - noteY;
            const auto fill = colourByPad ? pianoPadColour(n.lane) : velocityColour;
            g.setColour(fill);
            g.fillRect(x0, float(noteY), noteWidth, float(height));
            if (colourByPad && height >= 6 && noteWidth >= 14.0f) {
                paint.text(pianoPadLabel(n.lane), int(std::ceil(x0)) + 1, noteY, int(noteWidth) - 3, height,
                     7, fill.contrasting());
            }
            if (!fromStudio && (n.selected || n.id == gridDrawNoteId)) {
                g.setColour(juce::Colours::white);
                g.drawRect(x0, float(noteY), noteWidth, float(height), 1.0f);
            }
            if (noteWidth >= 3.0f && height > 2) {
                g.setColour(juce::Colours::black.withAlpha(0.5f));
                g.fillRect(x1 - 1.0f, float(noteY + 1), 1.0f, float(height - 2));
            }
        }
        if(row==focusRow) {
            const int cx=fromStudio ? left : left+(gridCursor.load()-startTick)*cellW/zoom;
            g.setColour(juce::Colours::white);
            g.drawRect(cx,y,cellW,cellH-1,1);
        }
    }
    if(!fromStudio && gridSelecting.load()) {
        const int a=gridSelectAnchorTick.load(), b=gridCursor.load();
        const int r0=gridSelectAnchorRow.load();
        const int r1=piano?gridPitchTop.load()-gridRow.load():gridLanePage.load()*8+gridRow.load();
        const int t0=std::max(startTick,std::min(a,b));
        const int t1=std::min(startTick+visibleTicks,std::max(a,b)+zoom);
        const int x0=left+(t0-startTick)*cellW/zoom;
        const int x1=left+(t1-startTick)*cellW/zoom;
        for(int row=0;row<visibleRows;++row) {
            const int value=piano?gridPitchTop.load()-row:gridLanePage.load()*8+row;
            if(value<std::min(r0,r1)||value>std::max(r0,r1)||x1<=x0) continue;
            g.setColour(juce::Colours::white.withAlpha(0.18f));
            g.fillRect(x0,top+row*cellH,x1-x0,cellH);
            g.setColour(juce::Colours::white);
            g.drawRect(x0,top+row*cellH,x1-x0,cellH,1);
        }
    }
    if(!fromStudio && playing.load()) {
        const float playTick = float(midiTick.load()) / 16.0f;
        if(playTick>=startTick && playTick<startTick+visibleTicks) {
            g.setColour(juce::Colours::green.withAlpha(0.85f));
            g.fillRect(float(left) + (playTick - startTick) * cellW / zoom,
                       float(top), 1.0f, float(visibleRows * cellH));
        }
    }
    // The SEQ ONLY | S+PLAY label previously overlapped the QUANT button.
    // Move it to the right of the QUANT button (which is positioned at 215).
    // A 10‑pixel margin keeps the two labels separate.
    // Place SEQ label to the right of the FADER text (which ends at 172+139 = 311).
    const int seqX = 312; // 1‑pixel gap after FADER
    if (!fromStudio) paint.text(sequenceArrangerMonitoring() ? "SEQ + ARR  |  S+PLAY" : "SEQ ONLY  |  S+PLAY",
         seqX, 214, 160, 11, 9, sequenceArrangerMonitoring() ? accent : dim);
    paint.text("FADER " + juce::String(gridVisibleRows.load()) + " ROWS | Z 1/" + juce::String(256/gridZoom.load()),
         172,214,139,11,8,dim,juce::Justification::centredRight);
}
