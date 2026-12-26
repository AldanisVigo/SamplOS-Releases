// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/display_type.h"
#include "opensampl/popup_style.h"
#include "opensampl/remote_protocol.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>
#include "opensampl/opensampl_page_frame.h"

void OpenSamplApp::drawArrangerPage(const PageFrame& frame) {
    const auto& paint = frame.paint;
    const auto& fromStudio = frame.fromStudio;
    const auto& studioArrangement = frame.studioArrangement;
    const auto& studioId = frame.studioId;
    auto& g = paint.g;
    const auto dim = paint.dim;
    const auto accent = paint.accent;
    const auto mainRed = paint.mainRed;
    const auto mainWhite = paint.mainWhite;
    juce::Graphics::ScopedSaveState timelineDrawing(g);
    g.addTransform(juce::AffineTransform::translation(0.f, -float(opensampl_remote::arrangerTimelineLift)));
    const auto meter = meters[size_t(fromStudio ? studioMeter.load() : unsigned(projectMeter.load()))];
    const int ticksPerBar = fromStudio ? 4096 * meter.beats / meter.unit : projectBarTicks();
    const int focusedTrack = fromStudio ? studioCursorTrack.load() : playlistTrack.load();
    const int64_t playTick = fromStudio ? studioTick.load()
        : std::max<int64_t>(0, midiAbsoluteTick.load(std::memory_order_relaxed));
    const bool transportRunning = fromStudio ? studioConnected.load() && studioPlaying.load()
        : playing.load(std::memory_order_relaxed);
    const int cursorBar = fromStudio ? studioCursorBar.load() : playlistCursorBar.load();
    paint.mainGradient({5.f, 69.f, 310.f, 170.f}, 5.f, 0xff15171f, 0xff040507);
    g.setColour(mainRed.withAlpha(.28f));
    g.drawRoundedRectangle(4.5f, 68.5f, 311.f, 170.5f, 5.f, 2.f);
    g.setColour(mainRed);
    g.drawRoundedRectangle(5.5f, 69.5f, 309.f, 169.f, 5.f, 1.f);
    paint.mainGradient({7.f, 71.f, 306.f, 17.f}, 3.f, 0xff1b1d25, 0xff08090c);
    const int loopStart = arrangerLoopStartBar.load();
    const int loopEnd = arrangerLoopBars.load();
    const bool editLoop = !fromStudio && arrangerLoopEditing.load();
    const auto startLabel = "START " + juce::String(loopStart + 1);
    const auto endLabel = "END " + juce::String(loopEnd);
    const auto loopLabel = editLoop
        ? (arrangerLoopSelectEnd ? startLabel + "  [" + endLabel + "]" : "[" + startLabel + "]  " + endLabel)
            + "  PUSH"
        : juce::String("LOOP ") + (arrangerLoopEnabled.load() ? "ON" : "OFF") +
            "  " + juce::String(loopStart + 1) + "-" + juce::String(loopEnd) + " BARS";
    const auto* selectedClip = fromStudio ? nullptr : playlist.find(playlistSelected.load());
    const bool clipFocused = selectedClip && selectedClip->track == focusedTrack &&
        !flexerLaneSelected && !knobFxLaneSelected;
    const auto timelineLabel = !fromStudio && arrangerMultiCopyOpen ?
        (arrangerMultiCopyStatus.isNotEmpty() ? arrangerMultiCopyStatus :
         "MULTI SELECT  |  " + juce::String(int(arrangerMultiCopyClips.size())) + " SELECTED") :
        playlistTrackTypeEditing.load() ? juce::String("B1 UP  /  B3 DOWN") :
        arrangerCutTool ? (cutStatus.isEmpty() ? juce::String("PUSH CUT B3 EXPLODE B2 FOLD") : cutStatus) :
        loopLabel + (clipFocused ? (selectedClip->muted ? " | UNMUTE CLIP" : " | MUTE CLIP")
                                 : (arrangerStretchTool ? " | S+P15 TRIM" : " | S+P15 RATE"));
    g.setColour(mainRed);
    g.drawRoundedRectangle(11.f, 76.f, 9.f, 6.f, 2.5f, 1.f);
    g.drawLine(17.f, 74.f, 20.f, 76.f, 1.f);
    g.drawLine(14.f, 84.f, 11.f, 82.f, 1.f);
    juce::String clipSelectionLabel;
    if (!fromStudio && arrangerAudioSelection) {
        const auto ids = audioClipsInCursorBar();
        const auto selected = std::find(ids.begin(), ids.end(), playlistSelected.load());
        if (selected != ids.end())
            clipSelectionLabel = "AUDIO " + juce::String(int(selected - ids.begin()) + 1) +
                "/" + juce::String(int(ids.size())) + " | S+PUSH MOVE";
    }
    const bool showTrackDelete = shiftHeld.load() && !arrangerMultiCopyOpen && playlistTrack.load() < arrangerTrackCount &&
        !flexerLaneSelected && !knobFxLaneSelected && !playlistTrackTypeEditing.load();
    const int countLeft = countInRemaining.load();
    const auto recordLabel = captureState.load() == 1 && arrangerCapture.load() ?
        (countLeft > 0 ? "COUNT-IN  " + juce::String(countLeft) : juce::String("RECORDING AUDIO")) : juce::String{};
    paint.text(fromStudio ? juce::String(studioGrabbedClip.load() ? "MOVE CLIP  |  B2 DROP" : "STUDIO SESSION") :
         recordLabel.isNotEmpty() ? recordLabel : showTrackDelete ? juce::String("S+ERASE DELETE TRACK") :
         clipSelectionLabel.isEmpty() ? timelineLabel : clipSelectionLabel,25,72,173,16,9,mainRed);
    const char* typeNames[] = {"Drm", "Ins", "Aud", "Mix"};
    const int trackType = fromStudio ? flexibleTrack : arrangerTrackType(focusedTrack);
    const auto selectedTrackLabel = trackType >= 0 ? "T" + juce::String(playlistTrack.load()+1) + " " + typeNames[trackType] :
        juce::String(playlistTrack.load() == 32 ? "IN" : "MSTR");
    paint.text(fromStudio ? "BAR " + juce::String(cursorBar + 1) + "  T" + juce::String(focusedTrack + 1) : playlistTrackTypeEditing.load() ? juce::String("PUSH ") + typeNames[std::clamp(playlistTypeChoice.load(),0,3)] : juce::String("BAR ") + juce::String(playing.load() && !arrangerMultiCopyOpen ? midiAbsoluteTick.load()/ticksPerBar+1 : playlistCursorBar.load()+1) + (knobFxLaneSelected ? "  KNOB FX" : flexerLaneSelected ? "  FLEXER" : "  " + selectedTrackLabel),177,72,130,16,9,mainWhite,juce::Justification::centredRight);
    // LOOP toggles arranger loop; SHIFT+LOOP enters/exits bar-length editing.
    auto arrangement = publishedPlaylist();
    if (fromStudio) {
        auto remote = std::make_shared<std::vector<opensampl_playlist::Clip>>();
        if (studioArrangement) {
            remote->reserve(studioArrangement->count);
            for (unsigned i = 0; i < studioArrangement->count; ++i) {
                const auto& item = studioArrangement->clips[i];
                opensampl_playlist::Clip clip;
                clip.id = i + 1;
                clip.track = item.track;
                clip.kind = opensampl_playlist::Kind(item.kind);
                clip.position = item.position;
                clip.length = clip.sourceLength = clip.loopLength = item.length;
                remote->push_back(std::move(clip));
            }
        }
        arrangement = std::move(remote);
    }
    const auto midiNotes = std::atomic_load(&midiPlayback);
    // Follow the audio transport only when arrangement playback is enabled.
    // In sequencer mode, keep the playlist edit viewport stationary and hide its playhead.
    // The Arranger must show the active playhead even when the transport
    // was started before Playlist Mode was explicitly enabled.
    const int playBar = int(playTick / ticksPerBar);
    const int barPixels = std::clamp(fromStudio ? studioPixelsPerBar.load() : playlistPixelsPerBar.load(), 16, 66);
    const int shownBars = std::max(1, (264 + barPixels - 1) / barPixels);
    const int firstBar = (!fromStudio && !arrangerMultiCopyOpen && transportRunning && arrangerFollowPlayhead.load())
        ? std::max(0, playBar - 2) : std::max(0, cursorBar - 2);
    // Keep the four visible track rows unique at the first and last track.
    const auto trackRows = arrangerTimelineRows(fromStudio);
    const int visibleTracks = std::min(int(trackRows.size()),
        std::clamp(fromStudio ? studioVisibleTracks.load() : playlistVisibleTracks.load(), 2, 8));
    const bool showFlexerLane = !flexerTakes.empty() || !flexerEvents.empty() ||
        flexerPerformanceRecording || flexerLaneSelected;
    const bool drawFlexerLane = !fromStudio && showFlexerLane;
    const auto knobTakes = std::atomic_load(&knobFxPlayback);
    const bool showKnobLane = !fromStudio && (knobFxOpen.load() || !knobTakes->empty());
    const int rowHeight = (133 - (drawFlexerLane ? 22 : 0) - (showKnobLane ? 20 : 0)) / visibleTracks;
    paint.mainGradient({43.f, 89.f, 264.f, 16.f}, 0.f, 0xff191c25, 0xff090b10);
    g.setColour(juce::Colour(0xff3d424c));
    g.drawHorizontalLine(105, 8.f, 307.f);
    paint.text("S+P5", 10, 89, 32, 15, 8, dim);
    auto firstMarker = arrangerMarkers.upper_bound(firstBar);
    if (firstMarker != arrangerMarkers.begin()) --firstMarker;
    for (auto marker = firstMarker;
         !fromStudio && marker != arrangerMarkers.end() && marker->first < firstBar + shownBars; ++marker) {
        const int x = 43 + std::max(0, marker->first - firstBar) * barPixels;
        const auto next = std::next(marker);
        const int right = next == arrangerMarkers.end() ? 307 :
            std::min(307, 43 + (next->first - firstBar) * barPixels);
        if (right - x < 5) continue;
        paint.mainGradient({float(x), 89.f, float(right - x - 1), 9.f}, 0.f, 0xff632433, 0xff31121d);
        g.setColour(mainRed.withAlpha(.8f));
        g.fillRect(x, 89, 1, 9);
        paint.text(juce::String::fromUTF8(marker->second.c_str()), x + 4, 89, right - x - 4, 9, 7, mainWhite);
    }
    for (int b = 0; b < shownBars; ++b) {
        const int x = 43 + b * barPixels;
        if (x + 5 >= 307) break;
        paint.text(juce::String(firstBar + b + 1), x + 3, 98, std::min(barPixels - 4, 304 - x), 7, 6.5f, mainWhite);
        g.setColour(juce::Colour(0xff858895));
        g.drawVerticalLine(x, 101.f, 105.f);
    }
    const int beatsPerBar = meter.beats;
    const int cursorRow = arrangerTimelineRowIndex(trackRows, focusedTrack);
    const int firstTrack = std::clamp(cursorRow - (visibleTracks - 1), 0, int(trackRows.size()) - visibleTracks);
    const bool showLoop = !fromStudio && (arrangerLoopEnabled.load() || editLoop);
    const int loopLeft = std::clamp((loopStart - firstBar) * barPixels, 0, 264);
    const int loopRight = std::clamp((loopEnd - firstBar) * barPixels, 0, 264);
    const int64_t firstTick = int64_t(firstBar) * ticksPerBar;
    const int64_t displayedTicks = int64_t(shownBars) * ticksPerBar;
    const auto clipPixels = [&](const opensampl_playlist::Clip& clip) {
        const auto pixel = [&](int64_t tick) {
            const auto delta = std::clamp(tick - firstTick, int64_t(0), displayedTicks);
            return 43 + std::min(264, int(delta * barPixels / ticksPerBar));
        };
        const auto end = clip.position + std::min(clip.length, INT64_MAX - clip.position);
        return std::pair {pixel(clip.position), pixel(end)};
    };
    for (int row=0;row<visibleTracks;++row) {
        const int track = trackRows[size_t(firstTrack + row)];
        const int y=106+row*rowHeight;
        const int laneHeight = rowHeight - 2;
        // Draw compact, font-independent track-type pictograms beside the
        // requested three-letter labels. Icons remain visible at 8-track zoom.
        const int laneType = fromStudio ? flexibleTrack : std::clamp(arrangerTrackType(track) < 0 ? flexibleTrack : arrangerTrackType(track), 0, 3);
        const bool trackMuted = fromStudio ? (track < 32 && (studioMixer[size_t(track)].load() & (1u << 14))) : track < arrangerTrackCount ? arrangerMuted[size_t(track)].load() : track == 32 && arrangerInputMute.load();
        const juce::Colour typeColour = trackMuted ? juce::Colour(0xff777b82) : laneType == 0 ? juce::Colour(0xffd99b5c) :
                                        laneType == 1 ? juce::Colour(0xff79baff) :
                                        laneType == 2 ? juce::Colour(0xff79d6a6) : juce::Colour(0xffc8a2f4);
        paint.mainGradient({8.f, float(y), 34.f, float(laneHeight)}, 1.f,
                     trackMuted ? 0xff18191e : 0xff24262f, 0xff0a0c10);
        g.setColour(typeColour);
        g.fillRoundedRectangle(8.f, float(y + 2), 2.f, float(std::max(2, laneHeight - 4)), .8f);
        const float iy = float(y + std::max(1, (laneHeight - 11) / 2));
        g.setColour(typeColour);
        if (laneType == 0) { // drum with rim and two sticks
            g.drawEllipse(11.0f, iy+4.0f, 10.0f, 5.0f, 1.0f);
            g.drawLine(11.0f, iy+6.5f, 11.0f, iy+9.5f, 1.0f);
            g.drawLine(21.0f, iy+6.5f, 21.0f, iy+9.5f, 1.0f);
            g.drawLine(12.0f, iy+1.0f, 17.0f, iy+5.0f, 1.0f);
            g.drawLine(20.0f, iy+1.0f, 15.0f, iy+5.0f, 1.0f);
        } else if (laneType == 1) { // miniature piano keyboard
            g.drawRect(11.0f, iy+1.0f, 11.0f, 9.0f, 1.0f);
            g.drawVerticalLine(15, iy+5.0f, iy+10.0f);
            g.drawVerticalLine(19, iy+5.0f, iy+10.0f);
            g.fillRect(14.0f, iy+1.0f, 2.0f, 4.0f);
            g.fillRect(18.0f, iy+1.0f, 2.0f, 4.0f);
        } else if (laneType == 2) { // waveform
            juce::Path wave;
            wave.startNewSubPath(11.0f, iy+5.5f);
            wave.lineTo(13.0f, iy+5.5f); wave.lineTo(14.0f, iy+2.0f);
            wave.lineTo(16.0f, iy+9.0f); wave.lineTo(18.0f, iy+3.0f);
            wave.lineTo(20.0f, iy+5.5f); wave.lineTo(22.0f, iy+5.5f);
            g.strokePath(wave, juce::PathStrokeType(1.1f));
        } else { // automation graph with connecting points
            g.drawLine(11.0f, iy+9.0f, 11.0f, iy+1.0f, 1.0f);
            g.drawLine(11.0f, iy+9.0f, 22.0f, iy+9.0f, 1.0f);
            juce::Path graph;
            graph.startNewSubPath(12.0f, iy+7.0f);
            graph.lineTo(16.0f, iy+5.0f); graph.lineTo(19.0f, iy+6.0f);
            graph.lineTo(22.0f, iy+2.0f);
            g.strokePath(graph, juce::PathStrokeType(1.1f));
        }
        static const char* laneLabels[] = {"Drm", "Ins", "Aud", "Mix"};
        const int folder = !fromStudio && track < arrangerTrackCount ? arrangerFolderGroups[size_t(track)].load() : 0;
        const bool folderAnchor = folder && arrangerFolderAnchor(track) == track;
        const bool folded = folderAnchor && arrangerFolderCollapsed[size_t(folder - 1)].load();
        const juce::String laneLabel = folderAnchor ? (folded ? "F+" : "F-") :
            track == 32 ? "IN" : track == 33 ? "MSTR" : laneLabels[laneType];
        paint.text(laneLabel,22,y,20,laneHeight,8,(!trackMuted && track==focusedTrack && !flexerLaneSelected && !knobFxLaneSelected)?accent:typeColour);
        paint.mainGradient({42.f, float(y), 265.f, float(laneHeight)}, 0.f,
                     trackMuted ? 0xff151519 : 0xff12151d, 0xff080a0e);
        g.setColour(juce::Colour(0xff313541));
        g.drawHorizontalLine(y + laneHeight, 8.f, 307.f);
        if (showLoop && loopRight > loopLeft) {
            g.setColour(mainRed.withAlpha(0.11f));
            g.fillRect(43 + loopLeft, y, loopRight - loopLeft, laneHeight);
        }
        for (int b=0;b<shownBars;++b) {
            const int x=43+b*barPixels;
            if (x >= 307) break;
            g.setColour(juce::Colour(0xff343845));
            g.drawVerticalLine(x, float(y), float(y + laneHeight));
            g.setColour(juce::Colour(0xff191d26));
            for (int beat = 1; beat < beatsPerBar; ++beat) {
                const int sub = x + beat * barPixels / beatsPerBar;
                if (sub < 307) g.drawVerticalLine(sub, float(y), float(y + laneHeight));
            }
            if (firstBar + b == cursorBar) {
                g.setColour(mainRed.withAlpha(.18f));
                g.fillRect(x, y, std::min(barPixels, 307 - x), laneHeight);
            }
        }
        // Automation is NOT a mixer track. Its lanes are child rows of the
        // source track, keyed by the recorded insert slot and parameter.
        // Draw them after the parent MIDI/audio clip so the two never overlap.
        std::vector<std::pair<int,int>> automationKeys;
        for (const auto& region : insertAutomationClips) {
            if (fromStudio || region.channel != track) continue;
            const std::pair<int,int> key{region.slot,region.parameter};
            if (std::find(automationKeys.begin(),automationKeys.end(),key)==automationKeys.end())
                automationKeys.push_back(key);
        }
        // The MPC Sample display is only 320x240. Show one or two compact
        // child lanes depending on vertical zoom; do not create audio buses.
        const auto selectedAutomation = std::find_if(insertAutomationClips.begin(), insertAutomationClips.end(),
            [&](const auto& region) { return region.channel == track && region.id == selectedInsertAutomationClip; });
        if (selectedAutomation != insertAutomationClips.end()) {
            const auto key = std::make_pair(int(selectedAutomation->slot), int(selectedAutomation->parameter));
            const auto found = std::find(automationKeys.begin(), automationKeys.end(), key);
            if (found != automationKeys.end()) std::rotate(automationKeys.begin(), found, std::next(found));
        }
        const int laneCount = std::min(int(automationKeys.size()), rowHeight >= 32 ? 2 : 1);
        const int childHeight = laneCount ? std::max(7, std::min(12,(rowHeight-10)/(laneCount+1))) : 0;
        const int parentHeight = std::max(7,laneHeight-laneCount*childHeight);
        if (folded) {
            // Use the full clip lane for hidden tracks, behind the anchor's
            // editable clips. Merge overlaps without bridging empty sections.
            std::vector<std::pair<int, int>> spans;
            for (const auto& c : *arrangement) {
                if (c.track == track || c.track < 0 || c.track >= arrangerTrackCount ||
                    arrangerFolderGroups[size_t(c.track)].load() != folder) continue;
                const auto [left, right] = clipPixels(c);
                if (right > left) spans.emplace_back(left, right);
            }
            std::sort(spans.begin(), spans.end());
            for (auto span = spans.begin(); span != spans.end();) {
                auto [left, right] = *span++;
                while (span != spans.end() && span->first < right) {
                    right = std::max(right, span->second);
                    ++span;
                }
                const juce::Rectangle<float> body {float(left + 1), float(y + 2),
                    float(std::max(1, right - left - 2)), float(std::max(7, parentHeight - 4))};
                paint.mainGradient(body, 2.5f, typeColour.darker(.52f).getARGB(), typeColour.darker(1.f).getARGB());
                g.setColour(typeColour.withAlpha(.8f));
                g.drawRoundedRectangle(body.reduced(.35f), 2.5f, .75f);
            }
        }
        for (const auto& c:*arrangement) {
            if (c.track!=track) continue;
            const auto [x0, x1] = clipPixels(c);
            if (x1<=x0) continue;
            const bool groupSelected = !fromStudio && arrangerMultiCopyOpen &&
                std::find(arrangerMultiCopyClips.begin(), arrangerMultiCopyClips.end(), c.id) != arrangerMultiCopyClips.end();
            const bool focused = !fromStudio && arrangerMultiCopyOpen && c.id == arrangerMultiCopyFocus;
            const bool isSelected = groupSelected || c.id == (fromStudio ? studioId : playlistSelected.load());
            const bool isDragging = isSelected && (fromStudio ? studioGrabbedClip.load() == c.id : playlistMoving.load());
            static constexpr uint32_t trackPalette[] = {
                0xff287e73, 0xff3182ce, 0xffa05bd4, 0xffd35b70,
                0xffd68b3d, 0xffb5a448, 0xff3e9c9a, 0xff5d73c7,
                0xffb765a5, 0xffad754a, 0xff5e9e60, 0xffa6a6b3};
            const auto trackColour = juce::Colour(trackPalette[size_t(std::clamp(
                fromStudio ? track % 12 : playlistTrackColors[size_t(track)].load(), 0, 11))]);
            const bool clipDimmed = trackMuted || c.muted;
            const auto clipColour = clipDimmed ? juce::Colour(isSelected ? 0xff686c72 : 0xff494c51) : isDragging ? juce::Colour(0xffffb347)
                                             : (isSelected ? trackColour.brighter(0.35f) : trackColour);
            const float clipX = float(x0 + 1);
            const float clipY = float(y + 2);
            const float clipH = float(std::max(7, parentHeight - 4));
            const float clipW = float(x1 - x0 - 2);
            if (clipW > 0.f) {
                const juce::Rectangle<float> body {clipX, clipY, clipW, clipH};
                paint.mainGradient(body, 2.5f, clipColour.brighter(.32f).getARGB(), clipColour.darker(.36f).getARGB());
                g.setColour(clipColour.brighter(.48f).withAlpha(.9f));
                g.drawRoundedRectangle(body.reduced(.35f), 2.5f, .75f);
                if (groupSelected || focused) {
                    g.setColour(focused ? juce::Colours::white : mainWhite.withAlpha(.8f));
                    g.drawRoundedRectangle(body.reduced(.6f), 2.5f, focused ? 1.6f : 1.f);
                }
            }
            bool audioWaveDrawn = false;
            const bool stackAudioLabel = clipH >= 20.f && clipW >= 48.f;
            if (!fromStudio && c.kind == opensampl_playlist::Kind::Audio && clipW >= 3.0f && clipH >= 6.0f) {
                const auto previews = std::atomic_load(&waveformPreviews);
                const auto found = previews->find(c.source);
                if (found != previews->end() && found->second.frames > 0) {
                    const auto& preview = found->second;
                    audioWaveDrawn = true;
                    const float labelSpace = stackAudioLabel ? 9.f : 0.f;
                    const float center = clipY + labelSpace + (clipH - labelSpace) * .5f;
                    const float scale = std::max(1.f, (clipH - labelSpace - 4.f) * .48f);
                    const float pxPerTick = float(barPixels)/float(ticksPerBar);
                    const float timelineX = 43.0f + float(c.position-int64_t(firstBar)*ticksPerBar)*pxPerTick;
                    const int columns = std::max(1,int(clipW));
                    for (int col=0;col<columns;++col) {
                        const float x=clipX+float(col)+0.5f;
                        const int64_t localTick=int64_t((x-timelineX)/pxPerTick);
                        const double source=opensampl_playlist::audioSourceTick(c,double(localTick));
                        if (source<0) continue;
                        const double seconds=double(source)*60.0/(1024.0*double(std::max(1.f,bpm.load())));
                        const double frame=seconds*double(preview.sampleRate);
                        if (frame<0 || frame>=double(preview.frames)) continue;
                        const size_t index=std::min(preview.peaks.size()-1,
                            size_t(frame/double(preview.frames)*double(preview.peaks.size())));
                        const float amplitude=preview.peaks[index];
                        // A bright, level-sensitive gradient against the track tint.
                        const auto waveColour=amplitude>0.72f ? juce::Colour(0xffffd78a) :
                                              amplitude>0.36f ? juce::Colour(0xff8cdbf5) :
                                                                juce::Colour(0xff61b4dc);
                        g.setColour((clipDimmed ? juce::Colour(0xffa2a5aa) : waveColour).withAlpha(isSelected?1.0f:0.92f));
                        g.drawVerticalLine(int(x),center-amplitude*scale,center+amplitude*scale);
                    }
                }
            }

            if (isSelected) {
                // Bright outline and edge grips make selection visible even
                // on displays with limited colour fidelity.
                g.setColour(juce::Colour(clipDimmed ? 0xffaeb0b4 : 0xff79f1ff).withAlpha(.65f));
                if (clipW > 0.f) g.drawRoundedRectangle(clipX, clipY, clipW, clipH, 2.f, 1.f);
                g.fillRect(x0 + 2, y + 4, 2, std::max(3, parentHeight - 8));
                g.fillRect(x1 - 4, y + 4, 2, std::max(3, parentHeight - 8));

            }
            // Draw the non-destructive fade envelope directly on the clip.
            // Clip edges can be outside the viewport, so derive endpoints
            // from the actual timeline positions and clip fade lengths.
            if (clipW >= 3.0f && clipH >= 7.0f) {
                const float timelineLeft = 43.0f + float(c.position - int64_t(firstBar)*ticksPerBar) * (float(barPixels) / float(ticksPerBar));
                const float timelineRight = timelineLeft + float(c.length) * (float(barPixels) / float(ticksPerBar));
                const float top = clipY + 2.0f;
                const float bottom = clipY + clipH - 2.0f;
                const float leftEdge = std::max(clipX + 1.0f, timelineLeft);
                const float rightEdge = std::min(clipX + clipW - 1.0f, timelineRight);
                g.setColour(juce::Colours::white.withAlpha(0.92f));
                if (c.fadeIn > 0) {
                    const float fadeEnd = timelineLeft + float(c.fadeIn) * (float(barPixels) / float(ticksPerBar));
                    const float a = std::max(leftEdge, timelineLeft);
                    const float b = std::min(rightEdge, fadeEnd);
                    if (b > a) {
                        const float ya = bottom - (a - timelineLeft) / std::max(1.0f, fadeEnd - timelineLeft) * (bottom - top);
                        const float yb = bottom - (b - timelineLeft) / std::max(1.0f, fadeEnd - timelineLeft) * (bottom - top);
                        g.drawLine(a, ya, b, yb, 1.4f);
                    }
                }
                if (c.fadeOut > 0) {
                    const float fadeStart = timelineRight - float(c.fadeOut) * (float(barPixels) / float(ticksPerBar));
                    const float a = std::max(leftEdge, fadeStart);
                    const float b = std::min(rightEdge, timelineRight);
                    if (b > a) {
                        const float ya = top + (a - fadeStart) / std::max(1.0f, timelineRight - fadeStart) * (bottom - top);
                        const float yb = top + (b - fadeStart) / std::max(1.0f, timelineRight - fadeStart) * (bottom - top);
                        g.drawLine(a, ya, b, yb, 1.4f);
                    }
                }
            }
            // Draw real note positions from the same immutable MIDI snapshot used
            // by sequencer playback. Never generate decorative/fake notes.
            if (c.kind == opensampl_playlist::Kind::Pattern && clipW >= 7 && clipH >= 8) {
                const int patternIndex = opensampl_playlist::sequenceIndex(c.source);
                if (patternIndex >= 0) {
                    const int64_t barMicroticks = int64_t(midi_grid::ticks_per_bar) * 16;
                    const int64_t sourcePeriod = c.loop ? std::max<int64_t>(1,c.loopLength) : barMicroticks;
                    const float pixelsPerTick = float(barPixels) / float(ticksPerBar);
                    const bool padNotes = !fromStudio &&
                        !std::atomic_load(&sequenceInstruments[size_t(patternIndex)]);
                    const float minimumWidth = padNotes
                        ? std::max(2.f, float(midi_grid::Editor::grid(32) * 16) * pixelsPerTick) : 1.f;
                    g.setColour(clipDimmed ? juce::Colour(0xffadb0b4) :
                        isDragging ? juce::Colours::black.withAlpha(0.8f) : juce::Colours::white.withAlpha(0.85f));
                    for (const auto& note : midiNotes->notes) {
                        if (note.pattern != patternIndex) continue;
                        const int64_t noteStart = int64_t(note.start)*16 + note.fine;
                        const int64_t noteDuration = note.durationMicro > 0 ? note.durationMicro : int64_t(note.length)*16;
                        if (noteDuration <= 0) continue;
                        // A looping clip may repeat the pattern within the same bar.
                        const int64_t repetitions = c.loop ? std::min<int64_t>(128, (c.length + sourcePeriod - 1)/sourcePeriod + 1) : 1;
                        for (int64_t repeat=0;repeat<repetitions;++repeat) {
                            const int64_t local = repeat*sourcePeriod + noteStart - c.sourceOffset;
                            if (local >= c.length || local+noteDuration <= 0) continue;
                            const float left = float(c.position + local - int64_t(firstBar)*ticksPerBar)*pixelsPerTick + 43.0f;
                            const float clippedLeft = std::max(clipX + 2.f, left);
                            const float actualRight = left + float(noteDuration) * pixelsPerTick;
                            // A downbeat falls under the clip border. Anchor
                            // its glyph to the inside edge before widening it.
                            const float right = padNotes ? std::max(actualRight, clippedLeft + minimumWidth) : actualRight;
                            const float clippedRight = std::min(clipX + clipW - 2.f, right);
                            if (actualRight <= float(x0) || clippedRight <= clippedLeft) continue;
                            const float pitchFraction = float(std::clamp(note.pitch,0,127))/127.0f;
                            const float noteY = clipY + 2.0f + (1.0f-pitchFraction)*std::max(1.0f,clipH-6.0f);
                            g.fillRect(clippedLeft,noteY,std::max(1.0f,clippedRight-clippedLeft),1.5f);
                        }
                    }
                }
            } else if (!audioWaveDrawn || stackAudioLabel) {
                paint.text(fromStudio ? "CLIP " + juce::String(c.id) : (c.kind == opensampl_playlist::Kind::Audio ? "A:" : "P") + juce::String(c.source),
                     x0 + 5, y + 2, std::max(0, x1 - x0 - 9),
                     audioWaveDrawn ? 9 : std::max(7, parentHeight - 4), audioWaveDrawn ? 7 : 9,
                     isDragging ? juce::Colours::black : mainWhite);
            }
            if (c.muted && clipW >= 15.f && clipH >= 9.f) {
                const int x = x1 - 12;
                g.setColour(juce::Colour(0xff17191c));
                g.fillRoundedRectangle(float(x), clipY + 1.f, 10.f, 9.f, 2.f);
                paint.text("M", x, int(clipY + 1.f), 10, 9, 7, mainWhite, juce::Justification::centred);
            }
            // Selection reticle is the FINAL clip overlay: waveform, fades,
            // MIDI notes and labels must never paint over the corner brackets.
            if (isSelected && clipW >= 5.0f && clipH >= 7.0f) {
                const float phase = float(juce::Time::getMillisecondCounter() % 1400u) / 1400.0f;
                const float pulse = 0.5f + 0.5f * std::sin(phase * 6.2831853f);
                const float inset = 0.6f + 0.7f * pulse;
                const float l = clipX + inset, r = clipX + clipW - inset;
                const float t = clipY + inset, b = clipY + clipH - inset;
                const float arm = std::max(1.5f, std::min(7.0f, std::min((r-l)*0.35f, (b-t)*0.45f)));
                const auto cyan = juce::Colour(clipDimmed ? 0xffafb2b7 : 0xff65efff).withAlpha(0.82f + 0.18f*pulse);
                const auto drawCorners = [&](float width) {
                    g.drawLine(l,t,l+arm,t,width); g.drawLine(l,t,l,t+arm,width);
                    g.drawLine(r-arm,t,r,t,width); g.drawLine(r,t,r,t+arm,width);
                    g.drawLine(l,b-arm,l,b,width); g.drawLine(l,b,l+arm,b,width);
                    g.drawLine(r-arm,b,r,b,width); g.drawLine(r,b-arm,r,b,width);
                };
                g.setColour(juce::Colours::black.withAlpha(0.75f));
                drawCorners(3.3f);
                g.setColour(cyan);
                drawCorners(1.9f);
            }
        }
        // Separate automation child lanes. They control their parent's FX
        // parameters and never appear in playlistTrackTypes or the mixer.
        for (int lane=0; lane<laneCount; ++lane) {
            const auto key = automationKeys[size_t(lane)];
            const int childY = y + parentHeight + lane*childHeight;
            const bool focusedLane = std::any_of(insertAutomationClips.begin(), insertAutomationClips.end(),
                [&](const InsertAutomationClip& c) { return c.id == selectedInsertAutomationClip &&
                    c.channel == track && c.slot == key.first && c.parameter == key.second; });
            g.setColour(juce::Colour(trackMuted ? 0xff26282b : focusedLane ? 0xff493665 : 0xff242033));
            g.fillRect(42,childY,264,childHeight);
            g.setColour(juce::Colour(0xffb9a2da));
            static constexpr const char* mixerLabels[] = {"VOL", "PAN", "MUTE", "SOLO"};
            paint.text(key.first == mixerAutomationSlot ? juce::String(mixerLabels[key.second]) :
                 "A" + juce::String(key.first+1) + ":" + juce::String(key.second+1),
                 11,childY,29,childHeight,7,juce::Colour(trackMuted ? 0xff777b82 : 0xffc8a2f4));
            const int64_t visibleStart = int64_t(firstBar)*ticksPerBar;
            const int64_t visibleEnd = visibleStart + int64_t(shownBars)*ticksPerBar;
            for (const auto& region : insertAutomationClips) {
                if (region.channel != track || region.slot != key.first ||
                    region.parameter != key.second || region.end <= visibleStart ||
                    region.start >= visibleEnd) continue;
                const float x0 = 43.f + float(std::max(region.start,visibleStart)-visibleStart)*barPixels/float(ticksPerBar);
                const float x1 = 43.f + float(std::min(region.end,visibleEnd)-visibleStart)*barPixels/float(ticksPerBar);
                const bool selected = region.id == selectedInsertAutomationClip;
                g.setColour(juce::Colour(trackMuted ? 0xff8b8e93 : 0xffa77ad7).withAlpha(selected ? 0.55f : 0.32f));
                g.fillRoundedRectangle(x0,float(childY+1),std::max(2.f,x1-x0),float(std::max(2,childHeight-2)),2.f);
                juce::Path curve;
                bool firstPoint=true;
                for (const auto& point : insertAutomationPoints) {
                    if (point.channel != region.channel || point.slot != region.slot ||
                        point.parameter != region.parameter || point.tick < region.start ||
                        point.tick >= region.end || point.tick < visibleStart || point.tick > visibleEnd) continue;
                    const float px=43.f+float(point.tick-visibleStart)*barPixels/float(ticksPerBar);
                    const float py=float(childY+2)+(1.f-point.value)*float(std::max(1,childHeight-5));
                    if (firstPoint) { curve.startNewSubPath(px,py); firstPoint=false; }
                    else curve.lineTo(px,py);
                    if (selected && point.tick == selectedAutomationPointTick) {
                        g.setColour(juce::Colours::white);
                        g.fillEllipse(px-2.5f,py-2.5f,5.f,5.f);
                    }
                }
                g.setColour(trackMuted ? juce::Colour(0xffaeb0b4) :
                            selected ? juce::Colours::white : juce::Colour(0xffc8a2f4));
                g.strokePath(curve,juce::PathStrokeType(1.2f));
                if (selected) g.drawRoundedRectangle(x0,float(childY+1),std::max(2.f,x1-x0),float(std::max(2,childHeight-2)),2.f,1.f);
            }
        }
    }
    if (showKnobLane) {
        const int y = drawFlexerLane ? 198 : 218;
        paint.box(10, y, 298, 19, juce::Colour(0xff391f22), knobFxEditing.load() || knobFxLaneSelected);
        paint.text("KNOB FX", 11, y, 32, 19, 7, accent);
        const int64_t begin = int64_t(firstBar) * ticksPerBar;
        const int64_t end = begin + int64_t(shownBars) * ticksPerBar;
        const auto drawTake = [&](const opensampl_knob_fx::Take& take, bool selected, bool recordingTake) {
            if (take.end <= begin || take.start >= end) return;
            const int x = 43 + int(std::max<int64_t>(0, take.start - begin) * barPixels / ticksPerBar);
            const int right = 43 + int((std::min(end, take.end) - begin) * barPixels / ticksPerBar);
            const int width = std::min(307 - x, std::max(2, right - x));
            if (width <= 0) return;
            paint.box(x, y + 3, width, 13, juce::Colour(recordingTake ? 0xffd34643 : 0xffa05257), selected);
        };
        for (size_t i = 0; i < knobTakes->size(); ++i)
            drawTake((*knobTakes)[i], (knobFxEditing.load() || knobFxLaneSelected) && int(i) == knobFxTake, false);
        if (knobFxRecording) {
            for (const auto& take : knobFxStaged) drawTake(take, false, false);
            if (!knobFxPending.points.empty()) drawTake(knobFxPending, true, true);
        }
    }
    // Dedicated master FX performance lane, outside the ordinary track list.
    if (!fromStudio) if (showFlexerLane) {
        const int laneY = 218;
        g.setColour(juce::Colour(0xff24122f));
        g.fillRect(10,laneY,298,20);
        if (flexerLaneSelected) {
            g.setColour(juce::Colour(0xffd58aff));
            g.drawRect(10,laneY,298,20,1);
            // The selected clip is highlighted below; no bar reticle on FLEXER.
        }
        g.setColour(juce::Colour(0xffd58aff));
        g.setFont(juce::Font(opensampl_display::type(8.f)));
        g.drawText(flexerBypassed.load() ? "FX OFF" : "FLEXER",
                   11, laneY+2, 31, 15, juce::Justification::centredLeft);
        const int64_t visibleStart = int64_t(firstBar) * ticksPerBar;
        const int64_t visibleEnd = visibleStart + int64_t(shownBars) * ticksPerBar;
        // Separate overlapping takes into two visible rows, with a gap,
        // contrasting outlines and take numbers. Keep their real timeline positions.
        for (size_t takeIndex = 0; takeIndex < flexerTakes.size(); ++takeIndex) {
            const auto& take = flexerTakes[takeIndex];
            const int64_t displayEnd = std::max(take.end, take.start + 1);
            if (displayEnd <= visibleStart || take.start >= visibleEnd) continue;
            const float rawX0 = 43.f + float(std::max(take.start, visibleStart)-visibleStart)*float(barPixels)/float(ticksPerBar);
            const float rawX1 = 43.f + float(std::min(displayEnd, visibleEnd)-visibleStart)*float(barPixels)/float(ticksPerBar);
            const float x0 = rawX0 + 1.f;
            const float width = std::max(4.f, rawX1 - rawX0 - 2.f);
            const float y = float(laneY + 2 + int(takeIndex % 2) * 9);
            const bool selected = flexerLaneSelected && int(takeIndex) == flexerSelectedTake;
            g.setColour(selected ? juce::Colour(0xff7535b0) : juce::Colour(0xff4c206d));
            g.fillRoundedRectangle(x0, y, width, 8.f, 1.f);
            g.setColour(selected ? juce::Colour(0xff65efff) : juce::Colour(0xffd58aff));
            g.drawRoundedRectangle(x0, y, width, 8.f, 1.f, selected ? 1.5f : 0.8f);
            if (width >= 10.f) {
                g.setFont(juce::Font(opensampl_display::type(7.f)));
                g.drawText(juce::String(int(takeIndex) + 1),
                           juce::Rectangle<float>(x0 + 2.f, y, width - 3.f, 8.f),
                           juce::Justification::centredLeft, true);
            }
        }
    }
    if (flexerDeleteAllConfirm) {
        opensampl_popup::card(g, {34.f, 86.f, 252.f, 63.f});
        g.setColour(opensampl_popup::ink);
        g.setFont(juce::Font(opensampl_display::type(11.f)));
        g.drawText("DELETE ALL FLEXER TAKES?",42,94,236,20,juce::Justification::centred);
        g.setFont(juce::Font(opensampl_display::type(9.f)));
        g.drawText("B1 YES        B2 CANCEL",42,120,236,18,juce::Justification::centred);
    }
    // Persistent edit-cell reticle at the cursor bar / active track intersection.
    // Unlike the clip reticle, this remains visible on an empty cell and
    // follows encoder navigation even when no clip is selected.
    {
        if ((fromStudio || (!flexerLaneSelected && !knobFxLaneSelected)) &&
            cursorBar >= firstBar && cursorBar < firstBar + shownBars &&
            cursorRow >= firstTrack && cursorRow < firstTrack + visibleTracks) {
            const float left = 43.0f + float(cursorBar - firstBar) * float(barPixels) + 1.5f;
            const float right = std::min(305.0f, left + float(barPixels) - 3.0f);
            const float top = 108.0f + float(cursorRow - firstTrack) * float(rowHeight);
            const float bottom = top + float(rowHeight - 6);
            if (right > left + 4.0f && bottom > top + 4.0f) {
                const float phase = float(juce::Time::getMillisecondCounter() % 1400u) / 1400.0f;
                const float pulse = 0.5f + 0.5f * std::sin(phase * 6.2831853f);
                const float arm = std::min(7.0f, std::min((right-left)*0.35f, (bottom-top)*0.45f));
                const auto corners = [&](float width) {
                    g.drawLine(left,top,left+arm,top,width); g.drawLine(left,top,left,top+arm,width);
                    g.drawLine(right-arm,top,right,top,width); g.drawLine(right,top,right,top+arm,width);
                    g.drawLine(left,bottom-arm,left,bottom,width); g.drawLine(left,bottom,left+arm,bottom,width);
                    g.drawLine(right-arm,bottom,right,bottom,width); g.drawLine(right,bottom-arm,right,bottom,width);
                };
                g.setColour(juce::Colours::black.withAlpha(0.85f));
                corners(3.2f);
                g.setColour(juce::Colour(0xff65efff).withAlpha(0.78f + 0.22f*pulse));
                corners(1.8f);
            }
        }
    }
    if (showLoop) {
        for (const int boundary : {loopStart, loopEnd}) {
            const int x = (boundary - firstBar) * barPixels;
            if (x < 0 || x > 264) continue;
            const bool focused = editLoop && (boundary == loopEnd) == arrangerLoopSelectEnd;
            g.setColour(focused ? mainWhite : mainRed);
            g.fillRect(43 + std::clamp(x, 0, 262), 104, 2, 135);
        }
    }
    // Draw above the clips so the playback position is always visible.
    // The playhead and clips share the project bar scale.
    {
        const int64_t visibleStart = int64_t(firstBar) * ticksPerBar;
        const int64_t visibleEnd = visibleStart + int64_t(shownBars) * ticksPerBar;
        const int64_t indicatorTick = transportRunning ? playTick : int64_t(cursorBar) * ticksPerBar +
            (!fromStudio && arrangerCutTool ? playlistFineOffset.load() : 0);
        if (indicatorTick >= visibleStart && indicatorTick < visibleEnd) {
            const float px = 43.0f + float(double(indicatorTick - visibleStart) * double(barPixels) / double(ticksPerBar));
            g.setColour(juce::Colour(0xffffe26b));
            g.fillRect(px - 1.0f, 104.0f, 2.0f, 135.0f);
            juce::Path triangle;
            triangle.addTriangle(px - 5.0f, 104.0f, px + 5.0f, 104.0f, px, 110.0f);
            g.fillPath(triangle);
        }
    }
}
