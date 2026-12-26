// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/display_type.h"
#include "opensampl/shared_arranger_fx_parameters.h"
#include "opensampl/popup_style.h"
#include "opensampl/remote_protocol.h"
#include "opensampl/shared_fx_catalog.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>
#include "opensampl/opensampl_page_frame.h"

using opensampl_routing::flexerMixerChannel;
namespace routing = opensampl_routing;
constexpr int inputSlotCount = int(opensampl_input_fx::inputSlots);

void OpenSamplApp::drawSequencePadGrid(const opensampl_display::PagePainter& paint, int bank, bool labelPads) const {
    const auto bankName = juce::String::charToString(juce::juce_wchar('A' + bank));
    for (int pad = 0; pad < 16; ++pad) {
        const int seq = bank * 16 + pad;
        const int x = sequenceGridX + (pad % 4) * sequenceGridDX;
        const int y = sequenceGridY + (3 - pad / 4) * sequenceGridDY;
        const bool selected = activePattern.load() == seq;
        const bool created = sequenceCreated[size_t(seq)].load();
        const auto number = "SEQ " + juce::String(seq + 1);
        const auto title = labelPads ? bankName + juce::String(pad + 1) : number;
        const auto status = labelPads && (selected || created) ? number :
            juce::String(selected ? "ACTIVE" : created ? "READY" : "EMPTY");
        const auto textColour = selected || created ? paint.fg : paint.dim;
        paint.box(x, y, sequenceGridW, sequenceGridH, selected ? juce::Colour(0xffb52b38) :
            created ? juce::Colour(0xff205aaf) : paint.panel, selected);
        paint.text(title, x, y + 2, sequenceGridW, 16, 11, textColour, juce::Justification::centred);
        paint.text(status, x, y + 16, sequenceGridW, 11, 8, textColour, juce::Justification::centred);
    }
}

void OpenSamplApp::drawTransportStrip(juce::Graphics& g, int pg, int y, int height) {
    const int pattern = std::clamp(activePattern.load(), 0, 127);
    int64_t totalMicro = std::max(1, sequenceLengthTicks(pattern));
    int64_t position = std::max(0, midiTick.load(std::memory_order_relaxed));
    if (pg == 3 && usesArrangerPlayback(pg)) {
        position = std::max<int64_t>(0, midiAbsoluteTick.load(std::memory_order_relaxed));
        const auto arrangement = publishedPlaylist();
        const int ticksPerBar = projectBarTicks();
        totalMicro = int64_t(ticksPerBar) * (arrangerLoopEnabled.load() ? arrangerLoopBars.load() : 1);
        if (!arrangerLoopEnabled.load() && arrangement)
            for (const auto& clip : *arrangement)
                totalMicro = std::max(totalMicro, clip.position + clip.length);
    }
    const int x = std::clamp(int(319.0 * double(std::min(position,totalMicro)) / double(totalMicro)), 0, 319);
    g.setColour(juce::Colour(0xff4b2026)); g.fillRect(0, y, 320, height);
    g.setColour(opensampl_popup::red); g.fillRect(0, y, x, height);
    g.setColour(opensampl_popup::accent); g.fillRect(x, y, std::min(2,320-x), height);
}

bool OpenSamplApp::drawPageHeader(const PageFrame& frame) {
    const auto& paint = frame.paint;
    const auto& fromStudio = frame.fromStudio;
    const auto& pg = frame.pg;
    const auto& pad = frame.pad;
    const auto& bank = frame.bank;
    auto& g = paint.g;
    const auto bg = paint.bg;
    const auto line = paint.line;
    const auto fg = paint.fg;
    const auto dim = paint.dim;
    const auto accent = paint.accent;
    const auto mainRed = paint.mainRed;
    const auto mainWhite = paint.mainWhite;
    const bool referenceTheme = pg == 0 || pg == 7;
    static const char* titles[] = {"MAIN", "SAMPLE EDIT", "", "MIXER", "PROJECTS", "BROWSER", "SAMPLER", "ARRANGER", "PAD FX", "16 LEVELS"};
    g.fillAll(referenceTheme ? juce::Colour(0xff030305) : bg);
    if (arrangerRecordWarning.load(std::memory_order_acquire)) {
        opensampl_popup::screen(g);
        opensampl_popup::card(g, {12.f, 48.f, 296.f, 176.f});
        paint.text("HEADPHONES RECOMMENDED", 20, 66, 280, 30, 15, accent, juce::Justification::centred);
        const auto error = arrangerRecordError.load();
        paint.text(error ? error : "USE HEADPHONES TO AVOID FEEDBACK", 18, 113, 284, 24, 11,
             error ? accent : fg, juce::Justification::centred);
        paint.text(countInEnabled.load() ? "4-CLICK COUNT-IN" : "READY TO RECORD",
             20, 141, 280, 17, 10, fg, juce::Justification::centred);
        paint.text("B1 LYRICS", 20, 171, 93, 24, 12, fg, juce::Justification::centred);
        paint.text("B2 CANCEL", 113, 171, 94, 24, 12, fg, juce::Justification::centred);
        paint.text("B3 RECORD", 207, 171, 93, 24, 12, accent, juce::Justification::centred);
        return true;
    }
    if (referenceTheme) {
        paint.mainGradient({0.f, 0.f, 320.f, 29.f}, 5.f, 0xff191219, 0xff030305);
        g.setColour(juce::Colour(0xff39282e));
        g.drawVerticalLine(111, 6.f, 23.f);
        g.drawVerticalLine(190, 6.f, 23.f);
    } else {
        g.setColour(juce::Colour(0xff1d2228)); g.fillRect(0,0,320,28);
    }
    g.setColour(accent); g.fillRect(0,27,320,2);
    if (pg == 0 || pg == 9) {
        const int pattern = std::clamp(activePattern.load(), 0, 127);
        const int totalMicro = std::max(1, sequenceLengthTicks(pattern));
        const int position = std::clamp(midiTick.load(std::memory_order_relaxed), 0, totalMicro - 1);
        g.setColour(juce::Colour(0xff4b2026)); g.fillRect(0, 29, 320, 3);
        g.setColour(accent);
        g.fillRect(0, 29, std::clamp(int(320.0 * double(position) / double(totalMicro)), 0, 320), 3);
        g.fillRect(std::clamp(int(319.0 * double(position) / double(totalMicro)), 0, 319), 29, 2, 3);
    }
    if (pg == 3) drawTransportStrip(g, pg, 27, 2);
    if (referenceTheme) {
        g.setColour(mainRed);
        for (int i = 0; i < 7; ++i) {
            constexpr int heights[] = {3, 8, 14, 7, 12, 6, 3};
            const float height = float(heights[i]);
            g.fillRoundedRectangle(9.f + i * 2.3f, 14.f - height * .5f, 1.4f, height, .7f);
        }
        paint.text("Sampl", 30, 1, 54, 25, 19, mainWhite);
        paint.text("OS", 78, 1, 32, 25, 19, mainRed);
        g.setColour(mainRed.withAlpha(.85f));
        g.drawRoundedRectangle(260.f, 6.f, 52.f, 17.f, 4.f, 1.f);
    } else paint.text("SamplOS", 9, 2, 105, 23, 15, accent);
    paint.text(tempoText(fromStudio ? float(studioTempo.load()) : ((usesArrangerPlayback(pg) || sequenceArrangerMonitoring()) ? bpm.load() : tempoForSequence(audibleSequence()))) + " BPM", 117, 3, 73, 22, 12, referenceTheme ? mainWhite : dim, juce::Justification::centred);
    // Transport indicators occupy separate fixed slots: metronome 193-213,
    // count-in 214-221, transport 224-237, bank label 242-311.
    const bool isPlaying = playing.load();
    const bool isRecording = recording.load();
    opensampl_display::transportRhythm(g, metronomeEnabled.load(), isPlaying,
        countInEnabled.load(), countInRemaining.load(), bpm.load(), accent);
    if (isRecording) {
        g.setColour(juce::Colour(0xffed5754));
        g.fillEllipse(226.0f, 9.0f, 11.0f, 11.0f);
    } else if (isPlaying) {
        g.setColour(juce::Colour(0xff4bd475));
        juce::Path triangle;
        triangle.startNewSubPath(226.0f, 7.0f);
        triangle.lineTo(226.0f, 21.0f);
        triangle.lineTo(237.0f, 14.0f);
        triangle.closeSubPath();
        g.fillPath(triangle);
    }
    paint.text("BANK " + juce::String::charToString(juce::juce_wchar('A' + bank)), referenceTheme ? 260 : 242, 3, referenceTheme ? 52 : 69, 22, referenceTheme ? 10 : 12,
         referenceTheme ? mainRed : accent, referenceTheme ? juce::Justification::centred : juce::Justification::centredRight);
    // The mixer uses a slim context bar, freeing vertical space for editing.
    if (pg == 3 && !fromStudio && instrumentInsertsVisible()) {
        const int slot = std::clamp(arrangerChannelFxSlot.load(), 0, inputSlotCount - 1);
        const int type = arrangerChannelFxType[instrumentFxIndex][size_t(slot)].load();
        paint.text(arrangerFxDetailOpen.load() ? juce::String(opensampl_fx::arrangerEffectName(type)) :
             juce::String("INSERT EFFECTS"), 10, 29, 205, 15, 11, fg);
        paint.text("SEQ " + juce::String(activePattern.load() + 1) + "  FX " + juce::String(slot + 1),
             211, 29, 99, 15, 10, accent, juce::Justification::centredRight);
        g.setColour(line); g.fillRect(9,44,302,1);
    } else if (pg == 3) {
        const bool inserts = mixerInserts.load();
        const int fxSlot = std::clamp(insertSlot.load(), 0, padInsertSlots - 1);
        const int fxType = insertType[size_t(pad)][size_t(fxSlot)].load();
        const juce::String name = opensampl_knob_fx::externalInsertType(fxType) ? externalKnobFx.insertName(fxType) :
            juce::String(opensampl_fx::padEffectName(fxType));
        const bool padChannels = !fromStudio && !arrangerMixerOpen.load();
        paint.text(inserts ? (insertDetail.load() ? name + " PARAMETERS" : "INSERT EFFECTS") :
             (padChannels ? "PAD MIXER" : "MIXER"), 10, 29, 205, 15, 11, fg);
        const bool muteContext = !inserts && (mixerTab.load() == 2 || mixerControl.load() == 4);
        const juce::String padStatus = "PAD " + (padChannels ? pianoPadLabel(pad) : juce::String(pad % 16 + 1)) +
            (muteContext ? (slots[size_t(pad)].muted.load() ? "  MUTED" : "  UNMUTED") :
             (inserts ? "  FX " + juce::String(fxSlot+1) : ""));
        paint.text(padStatus, muteContext ? 169 : 211, 29, muteContext ? 141 : 99, 15, 10,
             muteContext && slots[size_t(pad)].muted.load() ? juce::Colour(0xffff9472) : accent,
             juce::Justification::centredRight);
        g.setColour(line); g.fillRect(9,44,302,1);
    } else if (pg == 2) {
        // Sequencer context occupies a single slim line; the grid gets the space.
        // Keep the active editing tool in the fixed header. The previous
        // bottom-right label could be clipped/covered by the grid footer.
        static const char* gridToolLabels[] = {
            "COPY", "PASTE", "STRUM UP", "STRUM DOWN", "FLIP X", "FLIP Y",
            "FLIP XY", "CHOP 1/64", "CHOP 1/32", "CHOP 1/16",
            "RANDOM", "DELETE", "SELECT REGION", "CUT AT PLAYHEAD", "DRAW", "HUMANIZE", "SELECT ALL", "SELECT RANGE", "VELOCITY", "LEGATO", "PAN", "NOTE LENGTH", "MOVE"
        };
        paint.text("TOOL: " + juce::String(gridToolLabels[std::clamp(gridTool.load(), 0, gridToolCount - 1)]),
             10, 27, 185, 17, 12, accent);
        if (!fromStudio && gridMode.load()) {
            std::lock_guard<std::mutex> lock(editMutex);
            const int count = int(pianoVisiblePads.count());
            const auto view = count == 0 ? juce::String("ALL PADS") :
                count == 1 ? "PAD " + pianoPadLabel(pianoTargetPad) :
                juce::String(count) + " PADS / " + pianoPadLabel(pianoTargetPad);
            paint.text(view, 190, 29, 120, 14, 10, count ? pianoPadColour(pianoTargetPad) : dim,
                 juce::Justification::centredRight);
        } else {
            paint.text("PAD " + juce::String(pad%16+1), 248, 29, 62, 14, 10, dim, juce::Justification::centredRight);
        }
    } else {
        if (pg == 0) {
            juce::Path footer;
            footer.startNewSubPath(1.f, 235.f);
            footer.lineTo(9.f, 224.f);
            footer.lineTo(142.f, 224.f);
            footer.lineTo(154.f, 230.f);
            footer.lineTo(308.f, 230.f);
            footer.lineTo(319.f, 238.f);
            auto footerFill = footer;
            footerFill.lineTo(319.f, 240.f);
            footerFill.lineTo(1.f, 240.f);
            footerFill.closeSubPath();
            g.setGradientFill(juce::ColourGradient(juce::Colour(0xff231219), 0.f, 224.f,
                                                 juce::Colour(0xff050506), 0.f, 240.f, false));
            g.fillPath(footerFill);
            g.setGradientFill(juce::ColourGradient(juce::Colour(0xff7d101f), 0.f, 226.f,
                                                 juce::Colour(0xff570c1d), 320.f, 234.f, false));
            g.strokePath(footer, juce::PathStrokeType(2.2f, juce::PathStrokeType::curved));
            g.setColour(mainRed.withAlpha(.9f));
            g.drawLine(154.f, 230.f, 308.f, 230.f, .85f);
            g.setColour(juce::Colour(0xff493039));
            g.drawVerticalLine(53, 228.f, 238.f);
            paint.text("PAD " + juce::String(pad % 16 + 1), 9, 226, 47, 12, 9, mainWhite);
            paint.text("MAIN", 61, 226, 42, 12, 9, mainRed);
        } else if (pg == 7) {
            paint.mainGradient({0.f, 29.f, 320.f, 16.f}, 0.f, 0xff15151c, 0xff050507);
            juce::Path badge;
            badge.startNewSubPath(3.f, 30.f);
            badge.lineTo(105.f, 30.f);
            badge.lineTo(94.f, 44.f);
            badge.lineTo(3.f, 44.f);
            badge.closeSubPath();
            g.setGradientFill(juce::ColourGradient(juce::Colour(0xff25080f), 0.f, 29.f,
                                                 juce::Colour(0xff9f1027), 0.f, 44.f, false));
            g.fillPath(badge);
            g.setColour(mainRed);
            g.strokePath(badge, juce::PathStrokeType(.9f));
            g.setColour(mainWhite);
            for (int row = 0; row < 3; ++row)
                for (int column = 0; column < 3; ++column)
                    g.fillRoundedRectangle(12.f + column * 2.7f, 33.f + row * 2.7f, 1.8f, 1.8f, .4f);
            paint.text("ARRANGER", 23, 29, 76, 15, 11, mainWhite);
        } else paint.text(titles[pg], 10, 29, 220, 15, 12, fg);
        // MAIN notifications use the existing context row instead of floating
        // over the full-width transport strip or the waveform.
        if (pg == 0 && notice.load() != 0) {
            const int status = notice.load();
            const juce::String message = status == 1 ? "SAVED" :
                status == 4 ? "SLICES ON PADS" : status == 5 ? "PAD SAMPLE TRIMMED" :
                status == 6 ? "SET START / END FIRST" : "OPERATION FAILED";
            // The selected pad and waveform already show a successful assignment.
            if (status != 3 && !sequenceSelector.load())
                paint.text(message, 124, 226, 186, 12, 10,
                     status == 2 ? juce::Colour(0xffff7777) : accent,
                     juce::Justification::centredRight);
        } else if (pg != 0) {
            const auto padId = pg == 1 && !fromStudio && tuningChops() ? "CHOP " + juce::String(chopTuneSelected + 1) :
                "PAD " + (pg == 1 ? juce::String::charToString(juce::juce_wchar('A' + pad / 16)) : juce::String{}) +
                    juce::String(pad % 16 + 1);
            paint.text(padId, 240, 29, 70, 15, 10, dim, juce::Justification::centredRight);
        }
    }
    return false;
}

void OpenSamplApp::drawPageLegend(PageFrame& frame) {
    const auto& paint = frame.paint;
    const auto& fromStudio = frame.fromStudio;
    const auto& pg = frame.pg;
    const auto& pad = frame.pad;
    auto& g = paint.g;
    const auto line = paint.line;
    const auto fg = paint.fg;
    const auto dim = paint.dim;
    const auto accent = paint.accent;
    const auto mainRed = paint.mainRed;
    const auto mainWhite = paint.mainWhite;
    const bool referenceTheme = pg == 0 || pg == 7;
    // On-screen hardware legend. A dash means that the control is not mapped
    // on this page; do not advertise unimplemented K3 or SHIFT functions.
    juce::String controls[6] = {"K1 -", "K2 -", "K3 -", "B1 -", "B2 -", "B3 -"};
    juce::String shifted[6] = {"", "", "", "", "", ""};
    if (pg == 2) {
        controls[0] = gridTool.load() == gridPanTool ? "K1 PAN" : "K1 NUDGE";
        shifted[0] = "S: TOOLS";
        controls[1] = sequenceArrangerMonitoring() ? "K2 SEQ BPM" : "K2 TEMPO"; controls[2] = "K3 LENGTH";
        shifted[2] = gridMode.load() && !fromStudio ? "S+FX PADS" : "S+P5 DUCK";
        controls[3] = gridTool.load() == gridHumanizeTool ? "B1 HUMANIZE" :
            gridTool.load() == gridSelectAllTool ? "B1 SELECT ALL" :
            gridTool.load() == gridMoveTool || gridTool.load() == gridLengthTool ? "B1 CLEAR" :
            gridTool.load() == gridPanTool ? "B1 PAN EDIT" :
            gridTool.load() == gridCutTool ? "B1 CUT" :
            gridTool.load() == gridDrawTool && gridMode.load() ? "B1 DRAW" : "B1 APPLY";
        controls[4] = "B2 ZOOM"; controls[5] = "B3 QUANT";
        shifted[3] = gridMode.load() ? "S: DRUM" : "S: PIANO";
        shifted[1] = gridMode.load() && gridTool.load() == gridCutTool ? "S+P13 DRAW" : "S+P13 CUT";
        shifted[5] = "S: REC Q";
        shifted[4] = "S: LANES";
    } else if (pg == 3) {
        if (arrangerMixerOpen.load() || instrumentInsertsVisible()) {
            const bool fx = mixerInsertEditorOpen();
            const int selected = mixerInsertEditorChannel();
            const bool input = selected == 32;
            controls[0] = fx ? "K1 -" : "K1 VOL";
            controls[1] = fx ? "K2 MIX" : "K2 PAN";
            controls[2] = fx ? "K3 FX" : "K3 -";
            controls[3] = "B1 BACK";
            controls[4] = fx ? "B2 -" : "B2 MUTE";
            controls[5] = fx ? "B3 -" : "B3 SOLO";
            if (input) {
                if (!fx) {
                    controls[2] = "K3 SOURCE";
                    shifted[4] = "S: SOURCE";
                }
                controls[4] = arrangerInputMute.load() ? "B2 UNMUTE" : "B2 MUTE";
                controls[5] = arrangerInputMonitor.load() ? "B3 MON ON" : "B3 MON OFF";
                shifted[5] = arrangerRecordWet.load() ? "S: REC WET" : "S: REC DRY";
            }
            shifted[3] = "S: INSERTS";
            if (!fx && selected < arrangerTrackCount) shifted[4] = "S: BOUNCE";
            if (!fx && routing::hasSends(selected)) shifted[5] = "S: ROUTING";
            if (fx && !arrangerFxDetailOpen.load()) {
                controls[4] = arrangerInsertMoving ? "B2 DONE" : "B2 MOVE";
                shifted[5] = "S: BYPASS";
            }
            shifted[1] = fx ? "S: MIX" : "";
            shifted[2] = fx ? "S: AMT" : "";
            if (selected == flexerMixerChannel) {
                controls[0] = "K1 MIX";
                controls[1] = "K2 -";
                controls[4] = "B2 -";
                controls[5] = "B3 -";
                shifted[3] = "";
            } else if (fx && arrangerFxDetailOpen.load()) {
                const size_t slot = size_t(std::clamp((input ? arrangerInputFxSlot : arrangerChannelFxSlot).load(), 0, inputSlotCount - 1));
                const int type = input ? arrangerInputFxType[slot].load() :
                    arrangerChannelFxType[mixerInsertEditorIndex(selected)][slot].load();
                if (type != 0 && type != opensampl_fx::arrangerTapeEffect) shifted[4] = "S: PRESET";
                if (input && type != 0) {
                    shifted[3] = arrangerInputFxBypass[slot].load() ? "S+PUSH ENABLE" : "S+PUSH BYPASS";
                } else if (type != 0) {
                    const auto channel = mixerInsertEditorIndex(selected);
                    controls[5] = arrangerChannelFxBypass[channel][slot].load() ? "B3 ENABLE" : "B3 BYPASS";
                }
                if (opensampl_knob_fx::externalInsertType(type)) {
                    controls[0] = "";
                    controls[1] = "K2 MIX";
                    controls[2] = "";
                    shifted[1] = shifted[2] = shifted[4] = "";
                } else if (type == int(opensampl_input_fx::Type::Eq6)) {
                    controls[0] = "K1 FREQ";
                    controls[1] = "K2 GAIN";
                    controls[2] = "K3 Q";
                    shifted[1] = "S: MIX";
                    shifted[2] = "S: EDGE TYPE";
                } else if (opensampl_fx::isAdvancedArrangerEffect(type)) {
                    const int count = opensampl_fx::arrangerParameterCount(type);
                    const int first = std::clamp(arrangerFxParameter.load(), 0, count - 1) / 3 * 3;
                    for (int knob = 0; knob < 3; ++knob) {
                        const int index = first + knob;
                        controls[size_t(knob)] = "K" + juce::String(knob + 1) + " " +
                            (index < count ? opensampl_fx::arrangerParameterLabel(type, index) : "-");
                    }
                    if (opensampl_fx::isAdvancedDelay(type))
                        controls[4] = arrangerAdvancedParams[input ? 33 : mixerInsertEditorIndex(selected)][slot][1].load() >= .5f ?
                            "B2 SYNC ON" : "B2 SYNC OFF";
                    shifted[1] = "";
                    shifted[2] = "";
                    if (type == opensampl_fx::arrangerTapeEffect) shifted[2] = "S: PRESET";
                    if (input && type == opensampl_fx::arrangerTapeEffect) {
                        controls[4] = arrangerInputFxBypass[slot].load() ? "B2 ENABLE" : "B2 BYPASS";
                        shifted[4] = "S: MUTE";
                    }
                } else if (type == 1 || (type >= 3 && type <= 8)) {
                    const int count = opensampl_fx::arrangerParameterCount(type);
                    const int first = arrangerFxParameter.load() / 3 * 3;
                    for (int knob = 0; knob < 3; ++knob) {
                        const int parameter = first + knob;
                        controls[size_t(knob)] = "K" + juce::String(knob + 1) + " " +
                            (parameter < count ? opensampl_fx::arrangerParameterLabel(type, parameter) : "-");
                    }
                } else if (type == opensampl_fx::arrangerPitchEffect) {
                    controls[4] = "B2 AUTO KEY";
                    controls[0] = "K1 KEY";
                    controls[1] = "K2 SPEED";
                    controls[2] = "K3 FORMANT";
                    shifted[0] = "S: SCALE";
                    shifted[1] = "S: MIX";
                    shifted[2] = "S: STRENGTH";
                }
            }
        } else {
        controls[0] = mixerInserts.load() ? "" : "K1 VOL";
        controls[1] = mixerInserts.load() ? "" : "K2 PAN";
        if (mixerInserts.load() && insertDetail.load()) {
            const int fx = std::clamp(insertSlot.load(), 0, padInsertSlots - 1);
            const int type = insertType[size_t(pad)][size_t(fx)].load();
            controls[0] = type == 15 ? "K1 FREQ" : type == 11 ? "K1 CEILING" : "K1 AMOUNT";
            controls[1] = type == 15 ? "K2 GAIN" : "K2 MIX";
            if (type == 15) shifted[1] = "S: MIX";
            controls[2] = opensampl_fx::extendedPadEffect(type) ? "K3 PARAM" : "K3 PRESET";
            if (opensampl_knob_fx::externalInsertType(type)) {
                controls[0] = controls[2] = "";
                controls[1] = "K2 MIX";
            }
        }
        controls[3] = mixerInserts.load() ? "B1 BACK" : "B1 PAD";
        controls[4] = mixerInserts.load() ? "B2 -" : "B2 MUTE";
        controls[5] = mixerInserts.load() ? "B3 BYPASS" : "B3 SOLO";
        shifted[3] = "S: INSERTS";
        }
    } else if (pg == 1) {
        if (editTab.load() == 9) {
            controls[3] = "B1 PREV"; controls[4] = "B2 NEXT";
            controls[5] = stemTask.valid() ? "B3 CANCEL" : "B3 SEPARATE";
        } else if (editTab.load() == 1) {
            controls[0] = thresholdChopMode ? "" : "K1 LEFT";
            controls[1] = thresholdChopMode ? "K2 SENS" : "K2 ZOOM";
            if (thresholdChopMode) shifted[1] = "S: ZOOM";
            shifted[0] = shifted[2] = "S: FINE";
            controls[2] = thresholdChopMode ? "" : "K3 RIGHT";
            controls[3] = "B1 PREV";
            shifted[3] = manualChopMode.load() ? "S: CLEAR" : "";
            controls[4] = "B2 NEXT";
            controls[5] = "B3 ASSIGN";
            shifted[4] = "S: MODE";
            shifted[5] = thresholdChopMode || manualChopMode.load() ? "" : "S: MERGE";
        } else {
            controls[3] = "B1 PREV"; controls[4] = "B2 NEXT";
            controls[5] = editTab.load() == 0 ? "B3 NORMALIZE" : editTab.load() == 3 ? "B3 RENDER PITCH" : "";
            if (editTab.load() == 3) {
                if (tuningChops()) controls[5] = "B3 CHOP";
                shifted[5] = "S: ANALYZE";
            }
            if (editTab.load() == 0) {
                controls[0] = "K1 START";
                controls[1] = "K2 ZOOM";
                controls[2] = "K3 END";
                shifted[0] = shifted[2] = "S: FRAME";
                shifted[5] = "S: CROP";
            }
            if (editTab.load() == 6) controls[5] = sampleLfoTiming ? "B3 LFO" : "B3 TIMING";
            if (editTab.load() == 2) {
                controls[0] = "K1 FADE IN";
                controls[1] = "K2 FADE OUT";
                controls[2] = "K3 COLOR";
                shifted[2] = "S: GLIDE";
                controls[5] = "B3 MUTE TARGETS";
                shifted[5] = "S: LAYERS";
            }
            if (editTab.load() >= 10) {
                controls[3] = "B1 TOOLS";
                controls[4] = "";
                controls[5] = editTab.load() == 12 ? "" : "B3 APPLY";
            }
            if (editTab.load() == 7) {
                shifted[4] = "S: MODE";
                if (sampleStretchMode == SampleStretchMode::Encoder) controls[0] = "K1 LENGTH";
                if (sampleStretchMode != SampleStretchMode::Varispeed) {
                    controls[5] = "B3 RENDER";
                    shifted[5] = "S: ANALYZE";
                }
            }
        }
    } else if (pg == 0) {
        controls[0] = "K1 START"; controls[1] = "K2 END";
        controls[2] = "K3 SWING";
        shifted[2] = juce::String(swingPercent.load()) + "%";
        const auto& trim = slots[size_t(pad)];
        const auto audio = std::atomic_load(&trim.sample);
        const double seconds = audio && audio->rate > 0.0 ? double(audio->frames()) / audio->rate : 0.0;
        shifted[0] = shiftHeld.load() ? juce::String("S: FINE IN") : juce::String(seconds * trim.start.load(), 3) + "s";
        shifted[1] = shiftHeld.load() ? juce::String("S: FINE OUT") : juce::String(seconds * trim.end.load(), 3) + "s";
        shifted[4] = "S+P13 TRIM";
        controls[4] = "B2 PROJECTS";
        controls[5] = "B3 FILES";
    } else if (pg == 4) {
        controls[0] = projectPreviewEnabled.load() ? "K1 PREV ON" : "K1 PREV OFF";
        controls[2] = "K3 PREV VOL"; controls[3] = "B1 BACK"; controls[4] = "B2 OPEN"; controls[5] = "B3 SAVE";
        shifted[3] = "COLLECT"; shifted[4] = "NEW"; shifted[5] = "SAVE AS";
        if (projectNaming.load()) { shifted[4] = "CLEAR NAME"; shifted[5] = "NAME PRESETS"; }
    } else if (pg == 5) {
        controls[0] = browserAutoPreview.load() ? "K1 PREV ON" : "K1 PREV OFF";
        controls[1] = "K2 -";
        controls[2] = "K3 PREV VOL";
        shifted[0] = "AUTO AUDITION";
        shifted[1] = browserForAudioTrack.load() ? "PAD 8 ORIGINAL" : "S+PAD PITCH";
        shifted[2] = browserAutoPreview.load() ? "AUTO PREVIEW" : "PREVIEW OFF";
        controls[3] = browserDirectory == juce::File() ? "B1 EXIT" : "B1 BACK";
        const bool inserting = browserForAudioTrack.load();
        controls[4] = inserting ? "B2 PICK" : "B2 OPEN";
        controls[5] = inserting ? "B3 INSERT" : "B3 LOAD";
    } else if (pg == 9) {
        // Advertise the actual knob mappings for the selected mode.
        controls[0] = "K1 ROOT";
        const bool arpScreen = levelsMode.load() == levelsArpMode;
        const bool scaleControls = levelsMode.load() == 0 || levelsMode.load() == 3 || arpScreen;
        controls[1] = scaleControls ? "K2 SCALE" : (levelsMode.load() == 5 ? "K2 GENRE" : "K2 MAJ/MIN");
        controls[2] = (levelsMode.load(std::memory_order_relaxed) == 0 || levelsMode.load(std::memory_order_relaxed) == 3 || levelsMode.load(std::memory_order_relaxed) == 4 || levelsMode.load(std::memory_order_relaxed) == 5 || arpScreen) ? "K3 OCTAVE" : "K3 -";
        controls[3] = levelsMode.load() == 5 ? "B1 STRUM" : "B1 BACK";
        controls[4] = "B2 -";
        controls[5] = "B3 -";
        shifted[0] = "KEY";
        shifted[1] = scaleControls ? "19 SCALES" : (levelsMode.load() == 5 ? "16 GENRES" : "TONALITY");
        shifted[2] = (levelsMode.load(std::memory_order_relaxed) == 0 || levelsMode.load(std::memory_order_relaxed) == 3 || levelsMode.load(std::memory_order_relaxed) == 4 || levelsMode.load(std::memory_order_relaxed) == 5 || arpScreen) ? "OCT " + juce::String(levelsOctave.load() >= 0 ? "+" : "") + juce::String(levelsOctave.load()) : "UNASSIGNED";
        shifted[3] = levelsMode.load() == 5 ? "S: BACK" : "";
        shifted[4] = "";
        shifted[5] = "";
    } else if (pg == 7) {
        controls[1] = arrangerFollowPlayhead.load() ? "K2 FOLLOW ON" : "K2 FOLLOW OFF";
        shifted[1] = "S: TRACK COLOR";
        const auto* activeClip = playlist.find(playlistSelected.load());
        const bool stretch = activeClip && activeClip->kind == opensampl_playlist::Kind::Audio && arrangerStretchTool;
        controls[2] = activeClip ? (stretch ? "K3 STRETCH END" : "K3 TRIM END") : "K3 -";
        controls[0] = "K1 FADE IN"; shifted[0] = "S: FADE OUT";
        shifted[2] = stretch ? "S: STRETCH START" : "S: TRIM START";
        controls[3] = "B1 ADD"; controls[4] = "B2 MOVE"; controls[5] = "B3 COPY"; shifted[3] = "S: DELETE"; shifted[4] = playlistLoopEditing.load() ? "S: LOOP EDIT" : "S: LOOP"; shifted[5] = "S: EXPORT";
        if (arrangerAudioSelection && !playlistMoving.load() && !playlistLoopEditing.load()) {
            const auto ids = audioClipsInCursorBar();
            if (std::find(ids.begin(), ids.end(), playlistSelected.load()) != ids.end()) {
                controls[3] = "B1 PREV"; controls[4] = "B2 NEXT";
            }
        }
        if (selectedInsertAutomationClip) {
            controls[0] = "K1 MOVE"; shifted[0].clear();
            controls[1] = "K2 POINT"; shifted[1] = "S: DELETE PT";
            controls[2] = "K3 TRIM END";
            // Automation focus changes the knobs and Shift+B2. A selected
            // parent clip still owns the unshifted Move and Copy buttons.
            controls[3] = allowsPattern(arrangerTrackType(playlistTrack.load())) ? "B1 ADD" : "B1 -";
            controls[4] = activeClip ? (playlistMoving.load() ? "B2 DROP" : "B2 MOVE") : "B2 -";
            controls[5] = activeClip ? "B3 COPY" : "B3 -";
            shifted[4] = "S: NEXT AUTO";
        } else if (playlistTrack.load() >= arrangerTrackCount && !knobFxLaneSelected && !flexerLaneSelected) {
            controls[0] = "K1 -"; shifted[0].clear();
            controls[2] = "K3 -"; shifted[2].clear();
            controls[3] = "B1 -"; controls[4] = "B2 -"; controls[5] = "B3 -";
        }
        if (knobFxLaneSelected) {
            controls[3] = "B1 -";
            controls[4] = "B2 EDIT";
            controls[5] = "B3 -";
        }
        if (!activeClip && !selectedInsertAutomationClip && !flexerLaneSelected && !knobFxLaneSelected)
            shifted[4] = "S: RIPPLE";
        if (arrangerMultiCopyOpen) {
            const bool hasClips = !arrangerMultiCopyClips.empty();
            controls[0] = hasClips ? "K1 FADE IN" : "";
            controls[1] = "PUSH SELECT";
            controls[2] = hasClips ? "K3 TRIM END" : "";
            controls[3] = "B1 BACK";
            controls[4] = "B2 NEXT CLIP";
            controls[5] = "B3 COPY";
            for (auto& label : shifted) label.clear();
            shifted[0] = hasClips ? "S: FADE OUT" : "";
            shifted[1] = "S+WHEEL TRACK";
            shifted[2] = hasClips ? "S: TRIM START" : "";
            shifted[4] = "S: RIPPLE";
        }
    }
    const int repeatSelection = frame.repeatSelection = noteRepeatDivision.load(std::memory_order_relaxed);
    const int repeatButtonRate = shiftHeld.load() ? repeatTripletRate(repeatSelection) : repeatSelection;
    if (noteRepeatActive()) {
        const bool triplets = repeatIsTriplet(repeatButtonRate);
        for (int i=0; i<3; ++i) {
            const int division = repeatButtonDivision(i, repeatButtonRate);
            controls[i+3] = "B" + juce::String(i+1) + " 1/" + juce::String(triplets ? division * 2 / 3 : division) + (triplets ? "T" : "");
            shifted[i+3] = noteRepeatDivision.load() == division ? "SELECTED" : "TAP SELECT";
        }
    }
    const int stripY = pg == 7 ? opensampl_remote::arrangerControlsTop : 45;
    const float iconY = float(stripY - 45);
    const bool largeLegend = opensampl_display::largeText && !fromStudio;
    if (referenceTheme) {
        paint.mainGradient({4.f, float(stripY + (pg == 7 ? 0 : 2)), 312.f, pg == 7 ? 21.f : 19.f}, 4.f, 0xff18141b, 0xff040405);
        g.setColour(pg == 7 ? juce::Colour(0xff525661) : mainRed.withAlpha(.65f));
        g.drawRoundedRectangle(4.5f, float(stripY) + (pg == 7 ? .5f : 2.5f), 311.f, pg == 7 ? 20.f : 18.f, 4.f, 1.f);
    } else {
        g.setColour(juce::Colour(0xff1d2228));
        g.fillRect(0,45,320,21);
    }
    for (int i=0;i<6;++i) {
        const int x = i*53+2;
        if (i) { g.setColour(referenceTheme ? mainRed.withAlpha(.56f) : line.withAlpha(.65f)); g.fillRect(x-2,stripY + 3,1,pg == 7 ? 16 : 15); }
        const int iconWidth = !largeLegend && pg == 7 && i >= 3 && !noteRepeatActive() ? 10 : 0;
        if (iconWidth) {
            const float iconX = float(x + 4);
            g.setColour(mainRed);
            if (i == 3) {
                g.drawRoundedRectangle(iconX, iconY + 49.f, 6.f, 6.f, 1.f, .85f);
                g.drawLine(iconX + 3.f, iconY + 50.f, iconX + 3.f, iconY + 54.f, .85f);
                g.drawLine(iconX + 1.f, iconY + 52.f, iconX + 5.f, iconY + 52.f, .85f);
            } else if (i == 4) {
                g.drawLine(iconX, iconY + 52.f, iconX + 3.f, iconY + 49.f, .85f);
                g.drawLine(iconX + 3.f, iconY + 49.f, iconX + 6.f, iconY + 52.f, .85f);
                g.drawLine(iconX, iconY + 53.f, iconX + 3.f, iconY + 56.f, .85f);
                g.drawLine(iconX + 3.f, iconY + 56.f, iconX + 6.f, iconY + 53.f, .85f);
            } else {
                g.drawRoundedRectangle(iconX + 1.5f, iconY + 48.f, 5.5f, 5.5f, .8f, .75f);
                g.setColour(juce::Colour(0xff111019));
                g.fillRect(iconX, iconY + 50.f, 5.5f, 5.5f);
                g.setColour(mainRed);
                g.drawRoundedRectangle(iconX, iconY + 50.f, 5.5f, 5.5f, .8f, .85f);
            }
        }
        const auto primary = fromStudio ? juce::String((pg == 2 && i == 0) ? "K1 ROW" :
            (pg == 2 && i == 3) ? "PADS STEPS" :
            (pg == 3 && i == 0) ? "K1 VOL" : (pg == 3 && i == 1) ? "K2 PAN" :
            (pg == 3 && i == 4) ? "B2 MUTE" : (pg == 3 && i == 5) ? "B3 SOLO" :
            (pg == 7 && i == 3) ? "PUSH SELECT" : (pg == 7 && i == 4) ? "B2 MOVE" :
            (pg == 7 && i == 5) ? "S+FADER ZOOM" : "") : pg == 7 && !largeLegend ? controls[i].replace("FOLLOW ", "FOL ") : controls[i];
        const bool selectedRate = noteRepeatActive() && i >= 3 &&
            noteRepeatDivision.load() == repeatButtonDivision(i - 3, repeatButtonRate);
        const auto actionColour = selectedRate ? juce::Colours::yellow :
            i >= 3 ? (opensampl_display::largeText ? opensampl_popup::accent :
            referenceTheme ? mainRed : accent) : (referenceTheme ? mainWhite : fg);
        const auto secondary = fromStudio ? juce::String{} : shifted[i];
        if (largeLegend) {
            const auto key = juce::String(i < 3 ? "K" : "B") + juce::String(i % 3 + 1);
            const auto action = primary.startsWith(key + " ") ? primary.substring(3) : primary;
            const bool shiftedAction = shiftHeld.load() && secondary.isNotEmpty() &&
                !selectedRate && !(noteRepeatActive() && i >= 3) &&
                !(pg == 0 && i == 2) && !(pg == 5 || (pg == 9 && i < 3));
            auto activeLabel = shiftedAction ? secondary : action;
            auto hint = shiftedAction ? key + " SHIFT" : secondary;
            if (shiftedAction && secondary.startsWith("S: ")) activeLabel = secondary.substring(3);
            if (shiftedAction && secondary.startsWith("S+")) hint = "SHIFT";
            if (!shiftedAction && hint.isNotEmpty() && action.isNotEmpty() && action != "-") {
                const bool shortcut = hint.startsWith("S:") || hint.startsWith("S+") ||
                    (i >= 4 && pg == 4);
                hint = key + (shortcut ? " SHIFT" : " " + hint);
            }
            if (hint.isEmpty()) hint = action.isNotEmpty() && action != "-" ? key : "";
            if (pg == 7 && i >= 3 && !shiftedAction && !noteRepeatActive() &&
                action.isNotEmpty() && action != "-") hint = key;
            if (pg == 5 && !noteRepeatActive()) {
                if (i == 0 || i == 2) hint = key; // The action row conveys preview state.
                if (i == 1) hint = browserForAudioTrack.load() ? "PAD 8 ROOT" : "S+PAD PITCH";
            }
            if (activeLabel == "-") activeLabel.clear();
            if (activeLabel == "MUTE TARGETS") activeLabel = "TARGETS";
            else if (activeLabel == "RENDER PITCH") activeLabel = "RENDER";
            else if (activeLabel == "PIANO/DRUM") activeLabel = "GRID TYPE";
            else if (activeLabel == "S: TRACK COLOR" || activeLabel == "TRACK COLOR") activeLabel = "COLOR";
            const int width = 51;
            g.setColour(actionColour);
            g.setFont(juce::Font(juce::FontOptions(font).withHeight(11.f)));
            g.drawFittedText(activeLabel, x, stripY + 1, width, 11, juce::Justification::centred, 1, .78f);
            paint.text(hint, x, stripY + 12, width, 9, 8.f, dim, juce::Justification::centred);
        } else {
            paint.text(primary, x + iconWidth, stripY + 1, 51 - iconWidth, 10, pg == 7 ? 8.5f : 7.f,
                 actionColour, juce::Justification::centred);
            paint.text(secondary.isNotEmpty() ? secondary : juce::String("S: -"),
                 x, stripY + 11, 51, 9, pg == 7 ? 8.f : 7.f, dim, juce::Justification::centred);
        }
    }
}

void OpenSamplApp::drawPageOverlays(const PageFrame& frame) {
    const auto& paint = frame.paint;
    const auto& pg = frame.pg;
    auto& g = paint.g;
    const auto panel = paint.panel;
    const auto line = paint.line;
    const auto fg = paint.fg;
    const auto dim = paint.dim;
    const auto accent = paint.accent;
    // Modal stays within the 320x240 screen; wrap destination list on rows.
    if (padCopyActive && pg == 0) {
        g.setColour(juce::Colour(0xe90d141b)); g.fillRoundedRectangle(12.0f,75.0f,296.0f,138.0f,7.0f);
        g.setColour(accent); g.drawRoundedRectangle(12.0f,75.0f,296.0f,138.0f,7.0f,1.0f);
        paint.text("COPY PAD " + juce::String(padCopySource%16+1) + " (BANK " +
            juce::String::charToString(juce::juce_wchar('A'+padCopySource/16)) + ")",20,81,280,19,13,fg);
        paint.text("TAP DESTINATION PADS",20,102,280,16,10,accent);
        juce::String destinations;
        for (int i=0;i<128;++i) if (padCopyDestinations[size_t(i)]) {
            if (destinations.isNotEmpty()) destinations += ", ";
            destinations += juce::String::charToString(juce::juce_wchar('A'+i/16)) +
                juce::String(i%16+1);
        }
        if (destinations.isEmpty()) destinations = "NONE SELECTED";
        // Fixed-width columns prevent long lists from overlapping the dialog.
        juce::StringArray entries;
        entries.addTokens(destinations, ",", "");
        for (int row=0;row<4;++row) {
            juce::String lineText;
            for (int col=0;col<8;++col) {
                const int index=row*8+col;
                if (index >= entries.size()) break;
                if (lineText.isNotEmpty()) lineText += ", ";
                lineText += entries[index].trim();
            }
            if (lineText.isNotEmpty()) paint.text(lineText,20,122+row*16,280,15,10,fg);
        }
        if (entries.size()>32) paint.text("+"+juce::String(entries.size()-32)+" MORE",222,184,77,13,9,accent,juce::Justification::centredRight);
        paint.text("RELEASE SHIFT / ERASE TO COPY",20,195,280,14,9,dim);
    }
    if (pg == 1 && editTab.load() == 1 && manualChopClearConfirm.load()) {
        opensampl_popup::card(g, {12.f, 73.f, 296.f, 137.f});
        paint.text("CLEAR ALL SLICES?",22,91,276,26,19,fg,juce::Justification::centred);
        paint.text("THIS REMOVES ALL MANUAL CHOPS",22,127,276,20,11,dim,juce::Justification::centred);
        paint.text("B1: YES",24,171,124,21,15,accent,juce::Justification::centred);
        paint.text("B3: CANCEL",164,171,131,21,15,fg,juce::Justification::centred);
    }
    if (pg == 0 && clearPadConfirm.load() >= 0) {
        const int target = clearPadConfirm.load();
        opensampl_popup::card(g, {12.f, 73.f, 296.f, 137.f});
        const juce::String padLabel = juce::String::charToString(juce::juce_wchar('A' + target/16)) + juce::String(target%16+1);
        paint.text("CLEAR PAD " + padLabel + "?",22,91,276,26,19,fg,juce::Justification::centred);
        paint.text("REMOVE SAMPLE ASSIGNMENT",22,127,276,20,11,dim,juce::Justification::centred);
        paint.text("B1: YES",24,171,124,21,15,accent,juce::Justification::centred);
        paint.text("B2: CANCEL",164,171,131,21,15,fg,juce::Justification::centred);
    }
    if (sequenceSelector.load()) {
        opensampl_popup::card(g, {3.f, 44.f, 314.f, 183.f});
        paint.text("SEQUENCES " + juce::String(sequenceSelectorBank.load()*16+1) + "-" + juce::String(sequenceSelectorBank.load()*16+16), 12, 54, 296, 22, 16, fg);
        paint.text(sequenceCopyConfirm.load() >= 0 ? "REPLACE SEQUENCE? B1 YES / B3 NO" :
             sequenceCopySource.load() == -2 ? "COPY: SELECT LIT SOURCE PAD" :
             sequenceCopySource.load() >= 0 ? "COPY: SELECT DESTINATION PAD" :
             sequenceEraseArmed ? "ERASE: SELECT A LIT SEQUENCE PAD" :
             "WHEEL: BANK   ERASE: DELETE   SHIFT+ERASE: COPY", 12, 78, 296, 18, 9, dim);
        drawSequencePadGrid(paint, sequenceSelectorBank.load(), false);
    }
    if (sequenceSelector.load() && sequenceDeleteTarget >= 0) {
        const auto number = std::to_string(sequenceDeleteTarget + 1);
        const auto& clips = playlist.clips();
        const int count = int(std::count_if(clips.begin(), clips.end(), [&](const auto& clip) {
            return clipUsesSequence(clip, number);
        }));
        opensampl_popup::card(g, {8.f, 80.f, 304.f, 108.f});
        paint.text("DELETE SEQUENCE " + juce::String(number) + "?", 20, 91, 280, 23, 15, accent);
        paint.text(juce::String(count) + (count == 1 ? " linked Arranger clip will be removed."
                                              : " linked Arranger clips will be removed."),
             20, 121, 280, 17, 11, fg);
        paint.text(editTakeActive() ? "STOP RECORDING TO DELETE" : "B1 DELETE      B2/B3 CANCEL",
             20, 153, 280, 18, 11, fg);
    }
    const int footerTop = 227;
    const int footerHeight = 240 - footerTop;
    // The MAIN, Sample Edit, Piano Roll and Drum Grid already show their
    // control state in the upper hardware legend and page indicators.
    // Do not draw the redundant bottom soft-key strip over those screens.
    // The mixer, arranger and project browser also use their top legend.
    // Sequence Selector is modal over MAIN and must not inherit its footer.
    // Project progress/results must be drawn BEFORE the page-specific footer
    // returns. In v334 the Projects page (pg == 4) returned first, so the
    // dialog was never drawn on the actual MPC display.
    if (knobFxOpen.load()) drawKnobFx(g);
    if (const int track = arrangerTrackDeleteTarget; track >= 0) {
        opensampl_popup::screen(g);
        opensampl_popup::card(g, {12.f, 64.f, 296.f, 124.f});
        paint.text("DELETE TRACK " + juce::String(track + 1) + "?", 22, 76, 276, 22, 15, accent, juce::Justification::centred);
        paint.text("Remove its clips, automation and mixer settings.", 22, 114, 276, 18, 11, fg, juce::Justification::centred);
        paint.text(canDeleteArrangerTrack() ? "B1 DELETE" : "STOP TRANSPORT",
             24, 151, 132, 18, 11, dim, juce::Justification::centred);
        paint.text("B2/B3 CANCEL", 164, 151, 132, 18, 11, dim, juce::Justification::centred);
        return;
    }
    if (const int track = bounceConfirmTrack.load(); track >= 0) {
        opensampl_popup::screen(g);
        opensampl_popup::card(g, {12.f, 46.f, 296.f, 158.f});
        const uint32_t sources = bounceSelection.load();
        paint.text("BOUNCE TRACKS  /  " + juce::String(__builtin_popcount(sources)) + " SELECTED",
             22, 55, 276, 23, 14, accent, juce::Justification::centred);
        paint.text("TRACK " + juce::String(track + 1) +
             ((sources & (uint32_t(1) << track)) ? "   SELECTED" : "   UNSELECTED"), 25, 82, 270, 18, 12, fg);
        paint.text("WHEEL SELECT   /   PUSH TO TOGGLE", 25, 102, 270, 18, 10, dim);
        paint.text("B2  BOUNCE & MUTE ORIGINALS", 25, 129, 270, 18, 11, fg);
        paint.text("B3  BOUNCE & REMOVE ORIGINALS", 25, 151, 270, 18, 11, fg);
        paint.text("B1  CANCEL", 25, 176, 270, 18, 11, dim);
        return;
    }
    if (exportOptionsOpen.load()) {
        opensampl_popup::card(g, {12.f, 68.f, 296.f, 124.f});
        paint.text("EXPORT ARRANGEMENT", 23, 78, 274, 20, 15, accent, juce::Justification::centred);
        paint.text("B1 STEREO MIX", 24, 114, 128, 18, 11, fg, juce::Justification::centred);
        paint.text("B2 ALIGNED TRACKS", 157, 114, 139, 18, 11, fg, juce::Justification::centred);
        paint.text("B3 CANCEL", 23, 154, 274, 18, 11, dim, juce::Justification::centred);
        return;
    }
    if (mixExportActive.load(std::memory_order_acquire)) {
        opensampl_popup::card(g, {12.f, 72.f, 296.f, 119.f});
        const bool bouncing = mixExportTrack.load() >= 0;
        const bool aligned = alignedExport.load();
        paint.text(bouncing ? "BOUNCING TRACK" : aligned ? "EXPORTING ALIGNED TRACKS" : "EXPORTING WAV + MP3",
             22, 85, 276, 24, 15, accent, juce::Justification::centred);
        paint.text(bouncing ? "Printing track inserts to WAV" : aligned ? "Writing tracks, returns and reference mix" :
             "Recording the Arranger mix to the SD card", 22, 116, 276, 20, 10, fg,
             juce::Justification::centred);
        paint.text("STOP: CANCEL", 22, 151, 276, 19, 11, dim, juce::Justification::centred);
    } else if (projectLoading.load(std::memory_order_acquire)) {
        const int pct = std::clamp(projectLoadPercent.load(std::memory_order_acquire), 0, 100);
        const auto stage = std::atomic_load(&projectLoadStage);
        opensampl_popup::card(g, {12.f, 72.f, 296.f, 145.f});
        paint.text("OPENING PROJECT", 22, 82, 276, 22, 15, accent, juce::Justification::centred);
        paint.text(projectLoadTarget.getFileName(), 22, 109, 276, 19, 11, fg, juce::Justification::centred);
        g.setColour(juce::Colour(0xff344451)); g.fillRoundedRectangle(24.0f, 139.0f, 272.0f, 12.0f, 3.0f);
        g.setColour(accent); g.fillRoundedRectangle(24.0f, 139.0f, 272.0f * float(pct) / 100.0f, 12.0f, 3.0f);
        paint.text(juce::String(pct) + "%", 245, 156, 50, 17, 11, accent, juce::Justification::centredRight);
        paint.text(stage ? *stage : juce::String("Preparing project"), 22, 177, 276, 24, 11, fg, juce::Justification::centred);
    } else if (projectOperationVisible.load(std::memory_order_acquire)) {
        const auto message = std::atomic_load(&projectOperationMessage);
        const juce::String msg = message ? *message : juce::String("Unknown project operation result");
        const bool failed = msg.containsIgnoreCase("FAILED");
        // This is a blocking, persistent on-device modal, drawn last over the
        // project browser and all other page content. Only B1 dismisses it.
        opensampl_popup::screen(g);
        opensampl_popup::card(g, {8.f, 45.f, 304.f, 171.f});
        if (msg == "New project created") {
            g.setColour(accent.withAlpha(.15f));
            g.fillEllipse(130.f, 60.f, 60.f, 60.f);
            g.setColour(accent);
            g.drawRoundedRectangle(142.f, 81.f, 36.f, 23.f, 3.f, 2.f);
            juce::Path tab;
            tab.startNewSubPath(143.f, 82.f);
            tab.lineTo(143.f, 76.f);
            tab.lineTo(154.f, 76.f);
            tab.lineTo(160.f, 81.f);
            g.strokePath(tab, juce::PathStrokeType(2.f));
            g.drawLine(155.f, 92.f, 165.f, 92.f, 2.f);
            g.drawLine(160.f, 87.f, 160.f, 97.f, 2.f);
            paint.text(msg, 18, 126, 284, 30, 19, fg, juce::Justification::centred);
            paint.text("B1 DISMISS", 24, 188, 272, 18, 12, accent, juce::Justification::centred);
            return;
        }
        const bool isSaveResult = msg.startsWithIgnoreCase("SAVE");
        const bool isBounceResult = msg.startsWithIgnoreCase("BOUNCE");
        const bool isExportResult = msg.startsWithIgnoreCase("EXPORT");
        paint.text(isBounceResult ? "TRACK BOUNCE" :
             isExportResult ? "AUDIO EXPORT" :
             isSaveResult ? (msg.startsWithIgnoreCase("SAVED") ? "PROJECT SAVED" : "PROJECT SAVE FAILED") :
             (failed ? "PROJECT LOADING FAILED" : "PROJECT OPERATION COMPLETE"),
             16, 59, 288, 26, 15,
             failed ? juce::Colour(0xffff7777) : accent,
             juce::Justification::centred);
        if (!isSaveResult && !isBounceResult && !isExportResult)
            paint.text(projectLoadTarget.getFileName(), 18, 91, 284, 18, 10, fg,
                 juce::Justification::centred);
        paint.text(msg, 18, 115, 284, 65, 12, fg, juce::Justification::centred);
        paint.text("B1: DISMISS", 24, 188, 272, 18, 12, accent,
             juce::Justification::centred);
    }

    if (pg == 0 || pg == 1 || pg == 2 || sequenceSelector.load()) return;
    if (pg == 7 || pg == 4 || pg == 3) return;
    if (pg == 5) return; // Sound Browser uses the full screen below its control legend.
    g.setColour(juce::Colour(0xff1d2228));g.fillRect(0,footerTop,320,footerHeight);
    g.setColour(line);g.fillRect(0,footerTop,320,1);
    const char* left="-", *middle="-", *right="-";
    if (pg == 0 && clearPadConfirm.load() >= 0) { left="YES"; middle="CANCEL"; right="-"; }
    if (sequenceSelector.load()) { left="BACK"; middle="CLOSE"; right="-"; }
    if (pg == 2 && !sequenceSelector.load()) { left="APPLY"; middle="ZOOM"; right="QUANT"; }
    if(pg==1) {
        if (editTab.load()==1 && shiftHeld.load()) {
            left="CLEAR"; middle="MODE"; right="MERGE";
        } else {
            left="PREV"; middle="NEXT"; right=editTab.load()==1 ? "CHOP" : "SAVE";
        }
    }
    else if(pg==0) right="FILES";
    else if(pg==6) right="RECORD";
    else if(pg==7) right="ARRANGER ON/OFF";
    if (pg == 3) { left = mixerInserts.load() ? "BACK" : (shiftHeld.load() ? "INSERTS" : "PAD"); middle = mixerInserts.load() ? "-" : "MUTE"; right = mixerInserts.load() ? "BYPASS" : "SOLO"; }
    paint.text(left,6,footerTop+1,99,11,9,fg,juce::Justification::centred);
    paint.text(middle,110,footerTop+1,100,11,9,fg,juce::Justification::centred);
    paint.text(right,215,footerTop+1,99,11,9,accent,juce::Justification::centred);
    // Notifications on Sample Edit belong in the header, never over the
    // START/END/ZOOM/ACTION values at the bottom of the screen.
    // Show the outcome of SAVE / LOAD / ASSIGN instead of silently consuming the action.
    // Keep save/load/assign notices off the Sequencer (piano roll and drum grid),
    // Arranger and modal Sequence Selector: their bottom rows are editing UI.
    if (pg == 1 && !sequenceSelector.load() && notice.load() != 0) {
        const int status = notice.load();
        const juce::String message = status == 1 ? "SAVED" : status == 3 ? "LOADED / ASSIGNED" : status == 4 ? "SLICES ON PADS" : "OPERATION FAILED";
        const int noticeY = (pg == 1 || pg == 0) ? 28 : footerTop - 17;
        const int noticeX = (pg == 1 || pg == 0) ? 120 : 106;
        const int noticeW = (pg == 1 || pg == 0) ? 190 : 205;
        g.setColour(juce::Colour(0xff1d2228)); g.fillRect(noticeX,noticeY,noticeW,16);
        paint.text(message,noticeX+2,noticeY,noticeW-4,16,10,status == 2 ? juce::Colour(0xffff7777) : accent,juce::Justification::centredRight);
    }
    g.setColour(line);g.fillRect(106,footerTop+1,1,12);g.fillRect(213,footerTop+1,1,12);
}
