// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/flexer_patterns.h"
#include "opensampl/arranger_interaction.h"
#include "opensampl/mute_group.h"
#include "opensampl/mixer_fader.h"
#include "opensampl/opensampl_fx_presets.h"
#include "opensampl/pad_colours.h"
#include "opensampl/project_name_presets.h"
#include "opensampl/sample_browser_files.h"
#include "opensampl/sample_trim.h"
#include "opensampl/sequencer_row_labels.h"
#include "opensampl/shared_arranger_fx_parameters.h"
#include "opensampl/shared_fx_catalog.h"
#include "opensampl/shared_fx_parameters.h"
#include "opensampl/shared_fx_selection.h"
#include "opensampl/remote_protocol.h"

using opensampl::padColours;
using opensampl::trimMarkerFrame;
using opensampl::trimMarkerPosition;
using opensampl_browser::browserAudio;
using opensampl_browser::browserWithin;
using opensampl_fx::applyEq6Preset;
using opensampl_fx::factoryPreset;
using opensampl_project::projectPresetCategories;
using opensampl_project::projectPresetCategoryCount;
using opensampl_scales::selectableLevelScales;

namespace routing = opensampl_routing;
using routing::flexerMixerChannel;
using opensampl_flexer::flexerPatterns;

bool OpenSamplApp::surfaceArrangerControls(const SurfaceEvent& event) {
    // Full-screen automation editor owns its controls before Arranger handlers.
    if (page.load() == 7 && automationEditorOpen) {
        auto clip = std::find_if(insertAutomationClips.begin(), insertAutomationClips.end(),
            [&](const InsertAutomationClip& c) { return c.id == selectedInsertAutomationClip; });
        if (clip == insertAutomationClips.end()) { automationEditorOpen = false; return true; }
        auto matches = [&](const InsertAutomationPoint& p) {
            return p.channel == clip->channel && p.slot == clip->slot &&
                p.parameter == clip->parameter && p.tick >= clip->start && p.tick < clip->end;
        };
        std::vector<int64_t> ticks;
        for (const auto& p : insertAutomationPoints) if (matches(p)) ticks.push_back(p.tick);
        std::sort(ticks.begin(), ticks.end());
        ticks.erase(std::unique(ticks.begin(), ticks.end()), ticks.end());
        auto focus = std::find(ticks.begin(), ticks.end(), selectedAutomationPointTick);
        if (focus == ticks.end() && !ticks.empty()) selectedAutomationPointTick = ticks.front();
        if (event.input.kind == SurfaceInput::Kind::Button && !event.input.pressed) return true;
        // Replace-record is exclusive to the full-screen automation editor.
        // The Arranger Mixer EQ/Compressor editor retains its original
        // SeqRecord path, which arms insert automation and lights the REC LED.
        if (is_button(event.input, SurfaceButton::SeqRecord)) {
            const bool starting = !automationEditorReplaceRecording;
            automationEditorReplaceRecording = starting;
            recording.store(starting, std::memory_order_release);
            insertAutomationArmed = false; // Never create another automation clip or MIDI take.
            automationEditorLastWriteTick = -1;
            automationEditorFader = -1;
            if (starting && !playing.load(std::memory_order_acquire)) {
                playlistMode.store(true);
                midiAbsoluteTick.store(clip->start);
                midiTick.store(int(clip->start % projectBarTicks()));
                playing.store(true, std::memory_order_release);
            }
            return true;
        }
        // Transport remains accessible inside the full-screen automation editor.
        // Resume from the current song position rather than restarting the take.
        if (is_button(event.input, SurfaceButton::Play)) {
            if (playing.load(std::memory_order_acquire)) {
                playing.store(false, std::memory_order_release);
            } else {
                playing.store(true, std::memory_order_release);
            }
            return true;
        }
        if (is_button(event.input, SurfaceButton::Stop)) {
            playing.store(false, std::memory_order_release);
            recording.store(false, std::memory_order_release);
            insertAutomationArmed = false;
            automationEditorReplaceRecording = false;
            automationEditorLastWriteTick = -1;
            stopGeneration.fetch_add(1, std::memory_order_release);
            return true;
        }
        if (is_button(event.input, SurfaceButton::TopLeft) || is_button(event.input, SurfaceButton::Seq)) {
            automationEditorOpen = false;
            automationEditorReplaceRecording = false;
            recording.store(false, std::memory_order_release);
            return true;
        }
        if (is_button(event.input, SurfaceButton::TopRight) && shiftHeld.load()) {
            insertAutomationPoints.erase(std::remove_if(insertAutomationPoints.begin(), insertAutomationPoints.end(),
                [&](const InsertAutomationPoint& p) { return matches(p) && p.tick == selectedAutomationPointTick; }),
                insertAutomationPoints.end());
            selectedAutomationPointTick = -1; return true;
        }
        // Encoder is unbounded: one detent per point, not 127 absolute MIDI positions.
        if (is_control(event.input, SurfaceControl::Wheel) && !event.syncing && !ticks.empty()) {
            const auto it = std::find(ticks.begin(), ticks.end(), selectedAutomationPointTick);
            const int index = it == ticks.end() ? 0 : int(it - ticks.begin());
            selectedAutomationPointTick = ticks[size_t(std::clamp(index + event.input.delta, 0, int(ticks.size())-1))];
            return true;
        }
        if (is_button(event.input, SurfaceButton::WheelPush)) {
            // Add a point halfway between selected point and the next point.
            const auto it = std::find(ticks.begin(), ticks.end(), selectedAutomationPointTick);
            if (it != ticks.end() && std::next(it) != ticks.end()) {
                const int64_t next = *std::next(it), middle = *it + (next - *it)/2;
                if (middle > *it) {
                    const auto source = std::find_if(insertAutomationPoints.begin(), insertAutomationPoints.end(),
                        [&](const InsertAutomationPoint& p) { return matches(p) && p.tick == *it; });
                    if (source != insertAutomationPoints.end()) {
                        auto point = *source; point.tick = middle;
                        insertAutomationPoints.push_back(point); selectedAutomationPointTick = middle;
                    }
                }
            }
            return true;
        }
        if (!event.syncing && event.input.kind == SurfaceInput::Kind::Control) {
            const int value = std::clamp(int(event.input.value), 0, 127);
            if (is_control(event.input, SurfaceControl::K3)) {
                const int d = automationEditorK3 < 0 ? 0 : value-automationEditorK3;
                automationEditorK3=value;
                automationEditorZoom=std::clamp(automationEditorZoom+d,0,7); return true;
            }
            if (is_control(event.input, SurfaceControl::K2)) {
                const int d = automationEditorK2 < 0 ? 0 : value-automationEditorK2;
                automationEditorK2=value;
                if (!ticks.empty() && d) {
                    const auto it = std::find(ticks.begin(), ticks.end(), selectedAutomationPointTick);
                    const int index = it == ticks.end() ? 0 : int(it-ticks.begin());
                    selectedAutomationPointTick=ticks[size_t(std::clamp(index+d,0,int(ticks.size())-1))];
                }
                return true;
            }
            if (is_control(event.input, SurfaceControl::K1)) {
                const int d = automationEditorK1 < 0 ? 0 : value-automationEditorK1;
                automationEditorK1=value;
                if (d) {
                    const int64_t step = shiftHeld.load() ? 1 : 16;
                    for (auto& point : insertAutomationPoints) if (matches(point) && point.tick == selectedAutomationPointTick) {
                        const int64_t next = std::clamp<int64_t>(point.tick+int64_t(d)*step,clip->start,clip->end-1);
                        if (std::none_of(insertAutomationPoints.begin(),insertAutomationPoints.end(),
                            [&](const InsertAutomationPoint& other) { return &other != &point && matches(other) && other.tick == next; })) {
                            point.tick=next; selectedAutomationPointTick=next;
                        }
                        break;
                    }
                }
                return true;
            }
            if (is_control(event.input, SurfaceControl::Fader)) {
                const int d = automationEditorFader < 0 ? 0 : value-automationEditorFader;
                automationEditorFader=value;
                if (automationEditorReplaceRecording) {
                    writeAutomationEditorReplacePoint(midiAbsoluteTick.load(std::memory_order_acquire),
                        float(value) / 127.f);
                    return true;
                }
                for (auto& point : insertAutomationPoints) if (matches(point) && point.tick == selectedAutomationPointTick) {
                    // SHIFT+slider: fine relative adjustment, 0.1% per MIDI step.
                    point.value=shiftHeld.load() ? std::clamp(point.value+float(d)*0.001f,0.f,1.f)
                                                 : float(value)/127.f;
                    break;
                }
                return true;
            }
        }
        return true;
    }
    // Selected automation clip editor: K2 steps through points; SHIFT+K2
    // deletes the focused point. This takes precedence over track-color/follow.
    if (page.load() == 7 && selectedInsertAutomationClip && !event.syncing &&
        is_control(event.input, SurfaceControl::K2)) {
        const int value = std::clamp(int(event.input.value), 0, 127);
        const int delta = automationK2Last < 0 ? 0 : value - automationK2Last;
        automationK2Last = value;
        auto clip = std::find_if(insertAutomationClips.begin(), insertAutomationClips.end(),
            [&](const InsertAutomationClip& c) { return c.id == selectedInsertAutomationClip; });
        if (clip == insertAutomationClips.end()) return true;
        std::vector<int64_t> ticks;
        for (const auto& p : insertAutomationPoints)
            if (p.channel == clip->channel && p.slot == clip->slot &&
                p.parameter == clip->parameter && p.tick >= clip->start && p.tick < clip->end)
                ticks.push_back(p.tick);
        std::sort(ticks.begin(), ticks.end());
        ticks.erase(std::unique(ticks.begin(), ticks.end()), ticks.end());
        if (ticks.empty()) { selectedAutomationPointTick = -1; return true; }
        auto pos = std::find(ticks.begin(), ticks.end(), selectedAutomationPointTick);
        const int index = pos == ticks.end() ? 0 : int(pos - ticks.begin());
        selectedAutomationPointTick = ticks[size_t(std::clamp(index + (delta > 0 ? 1 : delta < 0 ? -1 : 0), 0, int(ticks.size()) - 1))];
        if (shiftHeld.load() && delta) {
            insertAutomationPoints.erase(std::remove_if(insertAutomationPoints.begin(), insertAutomationPoints.end(),
                [&](const InsertAutomationPoint& p) { return p.channel == clip->channel &&
                    p.slot == clip->slot && p.parameter == clip->parameter &&
                    p.tick == selectedAutomationPointTick; }), insertAutomationPoints.end());
            selectedAutomationPointTick = -1;
        }
        return true;
    }
    // K3 trims the right edge; SHIFT+K3 trims the left edge. Points outside
    // the region remain stored but are not played until the edge is restored.
    if (page.load() == 7 && selectedInsertAutomationClip && !event.syncing &&
        is_control(event.input, SurfaceControl::K3)) {
        const int value = std::clamp(int(event.input.value), 0, 127);
        const int delta = automationK3Last < 0 ? 0 : value - automationK3Last;
        automationK3Last = value;
        auto clip = std::find_if(insertAutomationClips.begin(), insertAutomationClips.end(),
            [&](const InsertAutomationClip& c) { return c.id == selectedInsertAutomationClip; });
        if (clip != insertAutomationClips.end() && delta) {
            constexpr int64_t step = 64;
            if (shiftHeld.load()) clip->start = std::clamp<int64_t>(clip->start + int64_t(delta)*step, 0, clip->end - 1);
            else clip->end = std::max<int64_t>(clip->start + 1, clip->end + int64_t(delta)*step);
        }
        return true;
    }
    // SHIFT+K2 cycles the selected Arranger track color without changing follow mode.
    if (page.load() == 7 && !event.syncing && shiftHeld.load() &&
        is_control(event.input, SurfaceControl::K2)) {
        const int value = std::clamp(int(event.input.value), 0, 127);
        if (arrangerFollowK2Last >= 0 && value != arrangerFollowK2Last) {
            const int track = playlistTrack.load();
            if (track >= arrangerTrackCount) return true;
            const int previous = playlistTrackColors[size_t(track)].load();
            playlistTrackColors[size_t(track)].store((previous + (value > arrangerFollowK2Last ? 1 : 11)) % 12);
        }
        arrangerFollowK2Last = value;
        return true;
    }
    // Clockwise enables follow. Counterclockwise disables it.
    // K2 reports absolute positions, so repeated values have no effect.
    if (page.load() == 7 && !event.syncing &&
        is_control(event.input, SurfaceControl::K2)) {
        const int value = std::clamp(int(event.input.value), 0, 127);
        if (arrangerFollowK2Last >= 0 && value != arrangerFollowK2Last) {
            const bool enabled = value > arrangerFollowK2Last;
            if (enabled == arrangerFollowPlayhead.load()) {
                arrangerFollowK2Last = value;
                return true;
            }
            arrangerFollowPlayhead.store(enabled);
            // Freeze the visible bar on disable, rather than jumping to the
            // edit cursor's previous position.
            if (!enabled && playing.load(std::memory_order_relaxed))
                playlistCursorBar.store(std::max(0, int(midiAbsoluteTick.load(std::memory_order_relaxed) / projectBarTicks())));
        }
        arrangerFollowK2Last = value;
        return true;
    }
    // A selected automation region uses K1 for horizontal movement. Its points
    // move with the region so audible playback follows the visible timeline.
    if (page.load() == 7 && selectedInsertAutomationClip && !event.syncing &&
        is_control(event.input, SurfaceControl::K1)) {
        const int value = std::clamp(int(event.input.value), 0, 127);
        const int delta = automationK1Last < 0 ? 0 : value - automationK1Last;
        automationK1Last = value;
        auto it = std::find_if(insertAutomationClips.begin(), insertAutomationClips.end(),
            [&](const InsertAutomationClip& c) { return c.id == selectedInsertAutomationClip; });
        if (it != insertAutomationClips.end() && delta) {
            constexpr int64_t step = 64;
            const int64_t offset = std::max<int64_t>(-it->start, int64_t(delta) * step);
            it->start += offset;
            it->end += offset;
            for (auto& point : insertAutomationPoints)
                if (point.channel == it->channel && point.slot == it->slot &&
                    point.parameter == it->parameter &&
                    point.tick >= it->start - offset && point.tick < it->end - offset)
                    point.tick += offset;
        }
        return true;
    }
    // Playlist clip controls: K1 fade, K3 right trim, SHIFT+K3 left trim.
    // Trim at 1/64-note resolution (64 ticks); never change pad/mixer gains.
    if (page.load() == 7 && !event.syncing &&
        (is_control(event.input, SurfaceControl::K1) ||
         is_control(event.input, SurfaceControl::K3))) {
        const auto selected = playlistSelected.load();
        if (const auto* existing = playlist.find(selected)) {
            auto c = *existing;
            const int64_t value = std::clamp<int64_t>(event.input.value, 0, 127);
            constexpr int64_t trimStep = 64; // 1/64 note at 4096 ticks/bar
            if (is_control(event.input, SurfaceControl::K1) && shiftHeld.load())
                c.fadeOut = value * c.length / 254;
            else if (is_control(event.input, SurfaceControl::K1))
                c.fadeIn = value * c.length / 254;
            else if (c.kind == opensampl_playlist::Kind::Audio && arrangerStretchTool) {
                using namespace opensampl_playlist;
                const double sourceDuration = double(c.length) * c.playbackRate;
                const bool anchorRight = shiftHeld.load();
                const int64_t shortest = std::max<int64_t>(1, int64_t(std::ceil(sourceDuration / maxAudioRate - 1e-9)));
                const int64_t longest = int64_t(std::floor(sourceDuration / minAudioRate + 1e-9));
                const int64_t limit = anchorRight ? std::min(longest, c.position + c.length) : longest;
                if (limit < shortest) return true;
                const double ratio = std::exp2(double(value - 64) / 32.0);
                const auto length = std::clamp<int64_t>(std::llround(sourceDuration * ratio), shortest, limit);
                if (!stretchAudioClip(c, length, anchorRight)) return true;
            } else if (c.kind == opensampl_playlist::Kind::Audio &&
                       (c.playbackRate != 1.0 || c.sourceFraction != 0.0)) {
                if (shiftHeld.load()) {
                    const auto before = c.loop ? c.length : int64_t(std::floor(
                        (double(c.sourceOffset) + c.sourceFraction) / c.playbackRate));
                    const auto earliest = std::max(-c.position, -before);
                    const auto delta = earliest + value * (c.length - 1 - earliest) / 127;
                    if (playlist.trimLeft(selected, delta)) publishPlaylist();
                } else {
                    const auto maxLength = c.loop ? std::max<int64_t>(c.length, 16 * projectBarTicks())
                        : int64_t(std::floor((double(c.sourceLength - c.sourceOffset) - c.sourceFraction) / c.playbackRate + 1e-6));
                    if (maxLength > 0 && playlist.resizeRight(selected, 1 + value * (maxLength - 1) / 127))
                        publishPlaylist();
                }
                return true;
            } else if (shiftHeld.load()) {
                // The right edge remains fixed; moving the left edge also
                // advances the source offset so copies retain the trimmed part.
                const int64_t right = c.position + c.length;
                const int64_t sourceEnd = c.sourceOffset + c.length;
                const int64_t maxOffset = std::max<int64_t>(0, sourceEnd - trimStep);
                const int64_t steps = maxOffset / trimStep;
                const int64_t newOffset = (value * steps / 127) * trimStep;
                const int64_t newLength = sourceEnd - newOffset;
                const int64_t newPosition = right - newLength;
                if (newPosition >= 0 && newOffset < c.sourceLength && newLength > 0 &&
                    (c.loop || newOffset + newLength <= c.sourceLength)) {
                    c.position = newPosition;
                    c.sourceOffset = newOffset;
                    c.length = newLength;
                }
            } else {
                const int64_t maxLength = c.loop ? std::max<int64_t>(c.sourceLength, 16 * projectBarTicks())
                                                 : c.sourceLength - c.sourceOffset;
                const int64_t steps = std::max<int64_t>(1, maxLength / trimStep);
                c.length = std::min<int64_t>(maxLength,
                    (1 + value * (steps - 1) / 127) * trimStep);
            }
            c.fadeIn = std::min(c.fadeIn, c.length);
            c.fadeOut = std::min(c.fadeOut, c.length - c.fadeIn);
            if (playlist.update(selected, c)) publishPlaylist();
        }
        return true;
    }
    return false;
}
