// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/display_type.h"
#include "opensampl/pad_colours.h"
#include "opensampl/sample_pad_playback.h"
#include "opensampl/sample_trim.h"
#include "opensampl/popup_style.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>
#include "opensampl/opensampl_page_frame.h"

using opensampl::trimMarkerRange;

bool OpenSamplApp::drawSampleEditPage(const PageFrame& frame, const Slot& pageSlot, const juce::String& sampleName, const std::shared_ptr<const Sample>& selectedSample, bool sliceTune) {
    const auto& paint = frame.paint;
    const auto& fromStudio = frame.fromStudio;
    const auto& pad = frame.pad;
    auto& g = paint.g;
    const auto panel = paint.panel;
    const auto line = paint.line;
    const auto fg = paint.fg;
    const auto dim = paint.dim;
    const auto accent = paint.accent;
    const bool largeLegend = opensampl_display::largeText && !fromStudio;
    const auto& slot = pageSlot;
    const auto& sample = sampleName;
    const char* tabs[] = {"TRIM","CHOP","PAD","TUNE","ENV","EQ","LFO","STRETCH","LOOP","STEMS"};
    const int tab = editTab.load(), ctl = editControl.load();
    if (tab >= 10) {
        const bool bits = tab == 10;
        paint.text(bits ? "Bit Reduce" : tab == 11 ? "Channels" : "Articulations", 13, 74, 294, 25, 20, fg);
        paint.text(sample, 13, 104, 294, 18, 11, dim);
        if (tab == 12) {
            static constexpr const char* modes[] = {"Off", "Retrigger", "Hold Stutter", "Velocity Repeat"};
            const juce::String labels[] = {"MODE", "HITS / BEAT", "MAX HITS"};
            const juce::String values[] = {modes[slot.articulation.load()],
                juce::String(opensampl_sample_pad::repeatsPerBeat[size_t(slot.articulationRate.load())]),
                juce::String(slot.articulationHits.load())};
            for (int i = 0; i < 3; ++i) {
                const int x = 11 + i * 100;
                paint.box(x, 140, 97, 58, ctl == i ? opensampl_popup::selected : panel);
                paint.text(labels[i], x + 3, 145, 91, 14, 9, ctl == i ? accent : dim, juce::Justification::centred);
                paint.text(values[i], x + 3, 164, 91, 23, 13, fg, juce::Justification::centred);
            }
            paint.text("WHEEL SELECT  /  FADER OR SHIFT+WHEEL SET", 11, 214, 299, 18, 9, dim, juce::Justification::centred);
        } else {
            const char* channels[] = {"Sum L + R", "Left Only", "Right Only"};
            paint.box(12, 133, 296, 58, panel);
            paint.text(bits ? juce::String(sampleBitDepth) + " bit" : juce::String(channels[sampleChannelMode]),
                 17, 140, 286, 43, 23, accent, juce::Justification::centred);
            const auto status = sampleEditStatusFor(bits ? SampleEditAction::BitDepth : SampleEditAction::Channels);
            paint.text(status.isNotEmpty() ? status : "WHEEL OR FADER SET  /  B3 APPLY",
                 15, 209, 290, 21, 10, dim, juce::Justification::centred);
        }
        return true;
    }
    constexpr int largeTabWidths[] = {30, 32, 27, 31, 27, 24, 29, 46, 31, 33};
    int tabX = 5;
    for (int i=0;i<10;++i) {
        const int width = (largeLegend ? largeTabWidths[i] : 31) - 1;
        paint.box(tabX, 69, width, 14, i == tab ? (largeLegend ? opensampl_popup::selected : accent) : panel);
        paint.text(tabs[i], tabX, 70, width, 12, i == 7 && !largeLegend ? 6.8f : 8.2f,
             fg, juce::Justification::centred);
        tabX += width + 1;
    }
    if (tab == 9) {
        drawStems(g, sample);
        return true;
    }
    if (tab == 5) {
        std::array<std::atomic<float>, 20> parameters;
        const auto values = sampleEq6Parameters(unsigned(pad));
        for (size_t i = 0; i < values.size(); ++i) parameters[i].store(values[i]);
        drawEq6Editor(paint, parameters, sampleEq6Parameter, accent, true);
        paint.text("FADER: VALUE", 20, 211, 284, 12, 9, dim, juce::Justification::centred);
        return true;
    }
    paint.text(sample, 10, 84, tab == 1 ? 134 : 300, 19, 11, selectedSample ? fg : dim);
    if (tab == 1) {
        static constexpr const char* modes[] = {"MANUAL", "REGIONS", "THRESHOLD"};
        const int activeMode = thresholdChopMode ? 2 : manualChopMode.load() ? 0 : 1;
        for (int mode = 0; mode < 3; ++mode) {
            const int x = 148 + mode * 54;
            if (mode == activeMode)
                paint.box(x, 87, 51, 14, opensampl_popup::selected, true);
            paint.text(modes[mode], x, 87, 51, 14, 8, mode == activeMode ? fg : dim,
                 juce::Justification::centred);
        }
    }
    const bool chopManual = tab == 1 && manualChopMode.load();
    const bool chopThreshold = tab == 1 && thresholdChopMode;
    std::array<size_t, 17> displayedChopFrames {};
    const int playableChopSlices = tab != 1 || !selectedSample ? 0 : chopManual ? manualSliceCount.load() :
        automaticChopFrames(unsigned(pad), *selectedSample, chopThreshold ? &thresholdBoundaries : nullptr,
                            displayedChopFrames);
    paint.box(8,105,304,87,panel);
    if (selectedSample && selectedSample->frames()>0) {
        using opensampl_sample_edit::waveformColumns;
        const size_t frames = selectedSample->frames();
        const float zoom = tab <= 1 ? std::clamp(slot.zoom.load(), 1.f, 16.f) : 1.f;
        double start = slot.start.load(), end = slot.end.load();
        if (tab == 0) {
            const auto [first, last] = trimMarkerRange(float(start), float(end), int(frames));
            start = double(first) / frames;
            end = double(last) / frames;
        }
        const double centre = tab == 0 ? (trimFocusEnd.load() ? end : start) : (start + end) * .5;
        const float span = 1.f / zoom;
        const double viewStart = tab == 1 ? chopViewStart(unsigned(pad), span) :
            std::clamp(centre - span * .5, 0., 1. - span);
        const double viewEnd = std::min(1., viewStart + span);
        const opensampl_sample_edit::WaveformView view {viewStart, viewEnd};
        const auto& peaks = sampleEditWaveform(selectedSample, view);
        constexpr int waveX = 13, waveRight = waveX + waveformColumns - 1;
        const auto marker = [&](double at) { return waveX + view.column(at); };
        const int beginX = marker(start), endX = marker(end);
        g.setColour(line);
        g.drawHorizontalLine(149, waveX, waveRight + 1);
        for (int x = 0; x < waveformColumns; ++x) {
            const float peak = peaks[size_t(x)];
            const float hue = std::clamp(.66f - .60f * peak, .04f, .66f);
            const double position = viewStart + (viewEnd - viewStart) * (x + .5) / waveformColumns;
            const bool inTrim = tab != 0 || (position >= start && position < end);
            g.setColour(inTrim ? juce::Colour::fromHSV(hue, .82f, .55f + .45f * peak, 1.f)
                               : dim.withAlpha(.55f));
            g.drawVerticalLine(waveX + x, 149.f - 38.f * peak, 149.f + 38.f * peak);
        }
        if (!(tab == 1 && manualChopMode.load())) {
            const auto drawTrimEdge = [&](int x, bool focus) {
                if (x < waveX || x > waveRight) return;
                g.setColour(focus ? accent : fg);
                g.fillRect(x, 108, focus ? 2 : 1, 81);
            };
            drawTrimEdge(beginX, tab == 0 && ctl == 0);
            drawTrimEdge(endX, tab == 0 && ctl == 1);
        }
        if (tab == 4 && !std::atomic_load(&slot.keygroup)) {
            // Draw the pad envelope over the playable region in source-frame
            // coordinates. Tuning and varispeed change how fast it is heard.
            const auto [first, last] = trimMarkerRange(float(start), float(end), int(frames));
            const bool reverse = slot.reverse.load();
            const double speed = selectedSample->rate * slot.stretch.load() *
                std::exp2((slot.pitch.load() + slot.fineTune.load() / 100.) / 12.);
            const float attack = slot.attack.load(), decay = slot.decay.load(), sustain = slot.sustain.load();
            const float release = slot.release.load();
            const bool loop = slot.loop.load();
            const int x0 = marker(double(first) / frames);
            const int x1 = marker(double(last) / frames);
            juce::Path envelope;
            const int points = std::max(2, x1 - x0);
            for (int i = 0; i <= points; ++i) {
                const double t = double(i) / points;
                const double at = first + (reverse ? 1. - t : t) * (last - first);
                const double played = t * (last - first);
                const float level = opensampl_sample_pad::envelopeLevel(played / speed, attack, decay, sustain) *
                    opensampl_sample_pad::releaseTail(last - first - played, speed, 1., release, loop);
                const float x = float(waveX + at / frames * (waveformColumns - 1));
                const float y = 187.f - 76.f * level;
                if (i == 0) envelope.startNewSubPath(x, y);
                else envelope.lineTo(x, y);
            }
            g.setColour(juce::Colour(0xffffd45a));
            g.strokePath(envelope, juce::PathStrokeType(2.f));
        }
        if (chopManual) {
            const int count = playableChopSlices;
            const int selected = chopMarkerSelected.load() ? slot.chopMarker.load() : -1;
            const bool right = chopFocusRight.load();
            const auto drawEdge = [&](float position, bool focused) {
                const int x = marker(position);
                g.setColour(focused ? juce::Colours::white : juce::Colour(0xfff4c0c0));
                if (x >= 13 && x <= 306) g.drawVerticalLine(x, 115, 185);
            };
            for (int i = 0; i < count; ++i) {
                const float start = manualSliceStarts[size_t(i)].load();
                const float end = manualSliceEnds[size_t(i)].load();
                const bool sharedStart = i > 0 && start == manualSliceEnds[size_t(i - 1)].load();
                drawEdge(start, (!right && selected == i) || (right && sharedStart && selected == i - 1));
                if (i + 1 == count || end != manualSliceStarts[size_t(i + 1)].load())
                    drawEdge(end, right && selected == i);
            }
        } else if (tab == 1 && playableChopSlices > 0) {
            const int focus = chopMarkerSelected.load() ? slot.chopMarker.load() + int(chopFocusRight.load()) : -1;
            for (int i = 0; i <= playableChopSlices; ++i) {
                if (i != focus && (i == 0 || i == playableChopSlices)) continue;
                const int x = marker(float(double(displayedChopFrames[size_t(i)]) / frames));
                g.setColour(i == focus ? juce::Colours::white :
                            juce::Colour(chopThreshold ? 0xffffa26f : 0xfff4c0c0));
                if (x >= 13 && x <= 306) g.drawVerticalLine(x, 115, 185);
            }
        }
        // Follow the audio engine's actual pad playback position in Sample Edit.
        // Respect the current TRIM zoom viewport; hide the cursor when offscreen.
        const float playback = tab == 1 ? chopPlaybackPosition() :
            padPlayhead[size_t(pad)].load(std::memory_order_relaxed);
        if (playback >= viewStart && playback <= viewEnd) {
            const int px = marker(playback);
            if (px >= 13 && px <= 306) {
                g.setColour(juce::Colours::white);
                g.fillRect(px - 1, 107, 2, 83);
                juce::Path playbackPointer;
                playbackPointer.addTriangle(float(px - 4), 107.0f,
                                            float(px + 4), 107.0f,
                                            float(px), 113.0f);
                g.fillPath(playbackPointer);
            }
        }
    } else paint.text("NO SAMPLE LOADED",18,120,284,44,12,dim,juce::Justification::centred);
    if (tab == 0) {
        const bool hasSample = selectedSample && selectedSample->frames() > 0;
        const auto [first, last] = hasSample ?
            trimMarkerRange(slot.start.load(), slot.end.load(), int(selectedSample->frames())) :
            std::pair{0, 0};
        static constexpr const char* labels[] = {"START", "END", "ZOOM"};
        for (int i = 0; i < 3; ++i) {
            const int x = 8 + i * 102;
            const bool focused = ctl == i;
            const int frame = i == 0 ? first : last;
            paint.box(x, 193, 100, 33, focused ? opensampl_popup::selected : panel);
            paint.text(labels[i], x, 194, 100, 10, 8.5f, focused ? fg : dim,
                 juce::Justification::centred);
            const auto value = !hasSample ? juce::String("-") : i == 2 ?
                juce::String(slot.zoom.load(), 1) + "x" :
                juce::String(double(frame) / selectedSample->rate, 4) + " s";
            paint.text(value, x, 203, 100, 13, 11.f, fg, juce::Justification::centred);
            if (hasSample) {
                const auto detail = i != 2 ? "FRAME " + juce::String(frame) :
                    trimFocusEnd.load() ? juce::String("AT END") : juce::String("AT START");
                paint.text(detail, x, 215, 100, 10, 8.f, dim, juce::Justification::centred);
            }
        }
        auto status = sampleEditStatusFor(shiftHeld.load() ? SampleEditAction::Crop : SampleEditAction::Normalize);
        if (status.isEmpty()) status = sampleEditStatusFor(shiftHeld.load() ? SampleEditAction::Normalize : SampleEditAction::Crop);
        const auto guide = !hasSample ? juce::String("CHOOSE A PAD WITH A SAMPLE") :
            juce::String("WHEEL SELECT  /  FADER SET  /  SHIFT+TURN FINE");
        paint.text(status.isNotEmpty() ? status : guide, 9, 227, 302, 12, 9.f,
             status.isNotEmpty() ? accent : dim, juce::Justification::centred);
        return true;
    }
    juce::String labels[4], values[4];
    juce::String chopGuide;
    if(tab==1) {
        labels[0] = "START"; labels[1] = "END";
        labels[2] = chopThreshold ? "SENSITIVITY" : "SLICES";
        labels[3] = chopThreshold ? "SLICES" : "SLICE";
        const int slice = std::clamp(slot.chopMarker.load(), 0, std::max(0, playableChopSlices - 1));
        const bool manualSlice = chopManual && playableChopSlices > 0;
        if (selectedSample) {
            values[0] = juce::String((manualSlice ? manualSliceStarts[size_t(slice)].load() : slot.start.load()) * 100, 1) + "%";
            values[1] = juce::String((manualSlice ? manualSliceEnds[size_t(slice)].load() : slot.end.load()) * 100, 1) + "%";
        }
        values[2] = chopThreshold ? juce::String(thresholdSensitivity) + "%" :
            juce::String(chopManual ? playableChopSlices : slot.chopCount.load());
        values[3] = chopMarkerSelected.load() && playableChopSlices ?
            juce::String(slice + 1) + " / " + juce::String(playableChopSlices) :
            chopThreshold ? juce::String(playableChopSlices) : juce::String("NONE");
        if (!selectedSample) chopGuide = "CHOOSE A SAMPLE";
        else if (chopManual && playableChopSlices == 0) chopGuide = "PAD 1 STARTS";
        else if (chopThreshold && playableChopSlices == 1) chopGuide = "NO CUTS  /  RAISE SENS";
        else if (chopThreshold && !playableChopSlices) chopGuide = "CHECKING TRANSIENTS";
        else if (!playableChopSlices) chopGuide = "WIDEN TRIM OR USE FEWER SLICES";
        else if (notice.load() == 2) chopGuide = chopManual && manualChopAssignError ?
            manualChopAssignError : "COULD NOT ASSIGN";
        else if (chopManual && playableChopSlices < 16 && !recording.load())
            chopGuide = manualChopRunning.load() ? "PAD " + juce::String(playableChopSlices + 1) + " SETS CUT" :
                "PAD " + juce::String(playableChopSlices) + " RESUMES";
        else chopGuide = "PAD SELECT  /  B3 ASSIGN";
    } else if(tab==2) {
        labels[0]="PLAY MODE"; values[0]=slot.gated.load()?"PAD HOLD":"ONE SHOT";
        labels[1]="MUTE GROUP";
        const int group = slot.muteGroup.load();
        values[1]=group > 0 ? juce::String(group) : juce::String("OFF");
        labels[3] = "VOICE MODE"; values[3] = slot.mono.load() ? "MONO" : "POLY";
        labels[2] = "LINK TO";
        const int target = slot.linkedPad.load();
        values[2] = target < 0 ? juce::String("OFF") :
            juce::String::charToString(juce::juce_wchar('A' + target / 16)) + juce::String(target % 16 + 1);
    } else if(tab==3) {
        labels[0]="PITCH";labels[1]="REVERSE";labels[2]="FINE";
        values[0]=juce::String(slot.pitch.load())+" ST";
        values[1]=slot.reverse.load()?"ON":"OFF";
        values[2]=juce::String(slot.fineTune.load(),0)+"ct";
        labels[3] = "KEY / BPM";
        const bool matches = selectedSample && selectedSample == analyzedSample &&
            analyzedStart == slot.start.load() && analyzedEnd == slot.end.load();
        if (!matches) values[3] = "-";
        else if (tuneAnalysis.valid()) values[3] = "ANALYZING";
        else {
            static constexpr const char* notes[] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
            using Tonality = opensampl_sample_analysis::Result::Tonality;
            juce::String key = analyzedTune.root >= 0 ? notes[analyzedTune.root] : "?";
            if (analyzedTune.tonality == Tonality::Major) key += " Maj";
            if (analyzedTune.tonality == Tonality::Minor) key += " Min";
            values[3] = key + " / " + (analyzedTune.bpm > 0 ? juce::String(analyzedTune.bpm) : juce::String("?"));
        }
    } else if(tab==4) {
        labels[0]="ATTACK";labels[1]="DECAY";labels[2]="SUSTAIN";labels[3]="RELEASE";
        values[0]=juce::String(slot.attack.load(),2)+"s";values[1]=juce::String(slot.decay.load(),2)+"s";
        values[2]=juce::String(slot.sustain.load()*100,0)+"%";values[3]=juce::String(slot.release.load(),2)+"s";
    } else if (tab == 6 && sampleLfoTiming) {
        labels[0] = "RATE MODE"; labels[1] = "PHASE";
        values[0] = slot.modDivision.load() ? "SYNC" : "HZ";
        values[1] = slot.modFree.load() ? "FREE" : "RETRIGGER";
    } else if(tab==6) {
        constexpr const char* shapes[] = {"SINE", "TRIANGLE", "SQUARE"};
        constexpr const char* targets[] = {"PITCH", "LEVEL", "PAN", "CUTOFF"};
        const int target = slot.modTarget.load();
        labels[0] = "RATE"; labels[1] = "DEPTH"; labels[2] = "SHAPE"; labels[3] = "TARGET";
        const int division = slot.modDivision.load();
        values[0] = division ? juce::String(opensampl_sample_lfo::divisions[division - 1])
                             : juce::String(slot.modRate.load(), 1) + "Hz";
        const float depth = slot.modDepth.load();
        values[1] = target == opensampl_sample_lfo::Pitch ? juce::String(depth, 1) + "ST"
            : juce::String(depth * (100.f / 12.f), 0) + "%";
        values[2] = shapes[slot.modShape.load()];
        values[3] = targets[target];
    } else if(tab==7) {
        if (sampleStretchMode == SampleStretchMode::Varispeed) {
            labels[0]="SPEED"; values[0]=juce::String(slot.stretch.load(),2)+"x";
            labels[1]="MODE"; values[1]="VARISPEED";
        } else if (sampleStretchMode == SampleStretchMode::Encoder) {
            labels[0]="LENGTH"; values[0]=juce::String(sampleStretchPercent)+"%";
            labels[1]="MODE"; values[1]="LENGTH";
            if (selectedSample) {
                labels[2]="NEW LENGTH";
                const double duration = selectedSample->frames() / selectedSample->rate *
                    (slot.end.load() - slot.start.load()) * sampleStretchPercent / 100.0;
                values[2]=juce::String(duration, 2)+"s";
            }
        } else {
            static constexpr const char* keys[] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
            labels[0] = "FROM BPM"; labels[1] = "TO BPM"; labels[2] = "FROM KEY"; labels[3] = "TO KEY";
            const bool analyzed = selectedSample && selectedSample == analyzedSample &&
                analyzedStart == slot.start.load() && analyzedEnd == slot.end.load() && !tuneAnalysis.valid();
            const auto& v = slot.stretchValues;
            values[0] = v[0] ? juce::String(v[0]+29) :
                analyzed && analyzedTune.bpm ? "AUTO " + juce::String(analyzedTune.bpm) : "AUTO";
            values[1] = v[1] < 0 ? juce::String("KEEP") : v[1] ? juce::String(v[1]+29) : "PROJ " + tempoText(bpm.load());
            values[2] = v[2] >= 0 ? juce::String(keys[v[2]]) :
                analyzed && analyzedTune.root >= 0 ? "AUTO " + juce::String(keys[analyzedTune.root]) : "AUTO";
            values[3] = v[3] >= 0 ? juce::String(keys[v[3]]) :
                v[3] == -2 ? "SCALE " + juce::String(keys[std::clamp(levelsRoot.load(), 0, 11)]) : "KEEP";
        }
    } else {
        labels[0]="LOOP";values[0]=slot.loop.load()?"ON":"OFF";
    }
    for(int i=0;i<4;++i) {
        const int x=8+i*78;
        if(labels[i].isNotEmpty()) {
            paint.text(labels[i],x,195,75,13,9,i==ctl?accent:dim,juce::Justification::centred);
            paint.text(values[i],x,208,75,15,11,fg,juce::Justification::centred);
        }
    }
    if (tab == 1) {
        paint.text("S+ERASE  ZERO " + juce::String(chopZeroSnap ? "ON" : "OFF"), 148, 225, 88, 12, 8.5f,
             chopZeroSnap ? accent : dim, juce::Justification::centredRight);
        paint.text("ZOOM " + juce::String(slot.zoom.load(), 1) + "x", 238, 225, 72, 12, 8.5f,
             accent, juce::Justification::centredRight);
    }
    juce::String guide = "WHEEL SELECT  /  FADER SET";
    if (tab == 1) guide = chopGuide;
    else if (tab == 2) {
        guide = "IN " + juce::String(juce::roundToInt(slot.fadeIn.load() * 100.f)) + "%  /  OUT " +
            juce::String(juce::roundToInt(slot.fadeOut.load() * 100.f)) + "%  /  " +
            opensampl::padColours[size_t(slot.padColour.load())].name + "  /  GLIDE " +
            (slot.portamentoMs.load() ? juce::String(slot.portamentoMs.load()) + " ms" : juce::String("OFF"));
    } else if (tab == 3) {
        guide = sampleEditStatusFor(SampleEditAction::Pitch);
        if (guide.isEmpty()) guide = sliceTune ? "SLICE TUNING  /  B3 BACK TO CHOP" :
            "PAD TUNING  /  B3 RENDER PITCH";
    } else if (tab == 7) {
        guide = sampleEditStatusFor(SampleEditAction::Stretch);
        if (guide.isEmpty()) {
            const bool analyzing = tuneAnalysis.valid() && selectedSample && analyzedSample == selectedSample &&
                analyzedStart == slot.start.load() && analyzedEnd == slot.end.load();
            guide = analyzing ? "DETECTING KEY AND BPM..." :
                sampleStretchMode == SampleStretchMode::Encoder ? "TURN LENGTH  /  PUSH BPM MODE" :
                sampleStretchMode == SampleStretchMode::TempoKey ? "TURN FIELD  /  PUSH LENGTH MODE" :
                "PUSH LENGTH MODE  /  SHIFT+B2 MODE";
        }
    }
    paint.text(guide, 9, 225, tab == 1 ? 138 : 305, 12, 8.5f, dim);
    return false;
}
