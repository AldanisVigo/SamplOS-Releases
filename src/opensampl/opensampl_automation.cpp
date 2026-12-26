// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/shared_fx_catalog.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>

constexpr int inputSlotCount = int(opensampl_input_fx::inputSlots);

bool OpenSamplApp::validAutomationTarget(int channel, int slot, int parameter) {
    if (channel < 0 || channel >= timelineTrackCount || parameter < 0) return false;
    if (slot != mixerAutomationSlot)
        return slot >= 0 && slot < inputSlotCount && parameter < 20;
    if (channel == 33) return parameter == Volume;
    if (channel == 32) return parameter <= Mute;
    return parameter <= Solo;
}

void OpenSamplApp::setMixerAutomation(int channel, int parameter, float value, bool capture) {
    if (!validAutomationTarget(channel, mixerAutomationSlot, parameter)) return;
    const auto track = size_t(channel);
    const float normalized = std::clamp(value, 0.f, 1.f);
    if (channel < arrangerTrackCount) {
        if (parameter == Volume) arrangerGain[track].store(2.f * normalized);
        else if (parameter == Pan) arrangerPan[track].store(2.f * normalized - 1.f);
        else if (parameter == Mute) arrangerMuted[track].store(normalized >= .5f);
        else if (parameter == Solo) arrangerSolo[track].store(normalized >= .5f);
    } else if (channel == 32) {
        if (parameter == Volume) arrangerInputGain.store(2.f * normalized);
        else if (parameter == Pan) arrangerInputPan.store(2.f * normalized - 1.f);
        else if (parameter == Mute) arrangerInputMute.store(normalized >= .5f);
    } else arrangerMasterGain.store(2.f * normalized);
    if (capture) captureInsertAutomation(channel, mixerAutomationSlot, parameter, normalized);
}

void OpenSamplApp::captureInsertAutomation(int channel, int slot, int parameter, float value) {
    // Insert gestures are independent of MIDI note capture. When REC is
    // engaged while the transport is already running (or before its first
    // audio callback), sequenceRecordReady can still be false. Only an
    // actual enabled count-in should defer automation until beat one.
    const bool waitingForCountIn = countInEnabled.load(std::memory_order_acquire) &&
        !sequenceRecordReady.load(std::memory_order_acquire);
    if (!insertAutomationArmed || !recording.load() || !playing.load() ||
        waitingForCountIn || !validAutomationTarget(channel, slot, parameter)) return;
    const int64_t tick = midiAbsoluteTick.load(std::memory_order_relaxed);
    if (tick < 0) return;
    const InsertAutomationPoint point {tick, static_cast<uint8_t>(channel),
        static_cast<uint8_t>(slot), static_cast<uint8_t>(parameter), std::clamp(value, 0.f, 1.f)};
    // Overdub replaces only points for this parameter at the same tick.
    auto existing = std::find_if(insertAutomationPoints.begin(), insertAutomationPoints.end(),
        [&](const InsertAutomationPoint& p) { return p.tick == tick && p.channel == point.channel &&
            p.slot == point.slot && p.parameter == point.parameter; });
    if (existing != insertAutomationPoints.end()) *existing = point;
    else if (insertAutomationPoints.size() < 65536) insertAutomationPoints.push_back(point);
    // One region per parameter/take. The region starts at the actual first
    // captured point and grows as the slider is moved during the take.
    auto region = std::find_if(insertAutomationClips.begin(), insertAutomationClips.end(),
        [&](const InsertAutomationClip& c) {
            return c.channel == point.channel && c.slot == point.slot &&
                c.parameter == point.parameter && c.id >= automationTakeFirstClipId;
        });
    if (region == insertAutomationClips.end()) {
        if (insertAutomationClips.size() >= 65536) return;
        insertAutomationClips.push_back({nextInsertAutomationClipId++, tick, tick + 1,
            point.channel, point.slot, point.parameter});
        selectedInsertAutomationClip = insertAutomationClips.back().id;
    } else {
        region->start = std::min(region->start, tick);
        region->end = std::max(region->end, tick + 1);
    }
}

// Continuously overwrite the elapsed playhead interval, rather than erasing
// between fader events. A stationary fader therefore records a held value,
// while each physical fader event is written at its exact transport tick.
void OpenSamplApp::writeAutomationEditorReplacePoint(int64_t tick, float value) {
    if (!automationEditorOpen || !automationEditorReplaceRecording ||
        !recording.load(std::memory_order_acquire) ||
        !playing.load(std::memory_order_acquire) || automationEditorFader < 0) return;
    const auto clip = std::find_if(insertAutomationClips.begin(), insertAutomationClips.end(),
        [&](const InsertAutomationClip& c) { return c.id == selectedInsertAutomationClip; });
    if (clip == insertAutomationClips.end() || tick < clip->start || tick >= clip->end) return;
    const int64_t previous = automationEditorLastWriteTick;
    // A loop or transport seek begins a new overwrite segment; do not erase
    // points across the discontinuity.
    const bool forward = previous >= 0 && tick >= previous;
    const int64_t from = forward ? previous : tick;
    // Only clear original points once per transport tick; newly recorded
    // points must survive subsequent service/fader events at that same tick.
    if (tick != previous) {
        insertAutomationPoints.erase(std::remove_if(insertAutomationPoints.begin(),
            insertAutomationPoints.end(), [&](const InsertAutomationPoint& p) {
                return p.channel == clip->channel && p.slot == clip->slot &&
                    p.parameter == clip->parameter &&
                    (forward && tick > previous ? p.tick > previous : p.tick >= from) &&
                    p.tick <= tick;
            }), insertAutomationPoints.end());
    }
    // Replace the point at this tick rather than accumulating duplicates.
    insertAutomationPoints.erase(std::remove_if(insertAutomationPoints.begin(),
        insertAutomationPoints.end(), [&](const InsertAutomationPoint& p) {
            return p.channel == clip->channel && p.slot == clip->slot &&
                p.parameter == clip->parameter && p.tick == tick;
        }), insertAutomationPoints.end());
    if (insertAutomationPoints.size() < 65536)
        insertAutomationPoints.push_back({tick, clip->channel, clip->slot,
            clip->parameter, std::clamp(value, 0.f, 1.f)});
    automationEditorLastWriteTick = tick;
    automationEditorLastWriteValue = value;
    selectedAutomationPointTick = tick;
}

void OpenSamplApp::extendMixerAutomationTake(int64_t tick) {
    if (!insertAutomationArmed || !recording.load() || automationEditorReplaceRecording) return;
    for (auto& clip : insertAutomationClips)
        if (clip.id >= automationTakeFirstClipId && clip.slot == mixerAutomationSlot)
            clip.end = std::max(clip.end, tick + 1);
}

void OpenSamplApp::applyInsertAutomation() {
    if (!playing.load() || insertAutomationPoints.empty()) return;
    const int64_t tick = midiAbsoluteTick.load(std::memory_order_relaxed);
    // Interpolate between neighboring points within each automation clip.
    // Do not overwrite a parameter being edited during recording.
    constexpr size_t mixerOffset = timelineTrackCount * inputSlotCount * 20;
    std::array<int, mixerOffset + timelineTrackCount * 4> latest {}, next {};
    latest.fill(-1); next.fill(-1);
    for (size_t i = 0; i < insertAutomationPoints.size(); ++i) {
        const auto& point = insertAutomationPoints[i];
        // Clip boundaries control whether a recorded point is active.
        const auto region = std::find_if(insertAutomationClips.begin(), insertAutomationClips.end(),
            [&](const InsertAutomationClip& c) { return c.channel == point.channel &&
                c.slot == point.slot && c.parameter == point.parameter &&
                point.tick >= c.start && point.tick < c.end && tick >= c.start && tick < c.end; });
        if (region == insertAutomationClips.end()) continue;
        const size_t key = point.slot == mixerAutomationSlot
            ? mixerOffset + size_t(point.channel) * 4 + point.parameter
            : (size_t(point.channel) * inputSlotCount + point.slot) * 20 + point.parameter;
        if (point.tick <= tick) {
            if (latest[key] < 0 || insertAutomationPoints[size_t(latest[key])].tick <= point.tick)
                latest[key] = int(i);
        } else if (next[key] < 0 || insertAutomationPoints[size_t(next[key])].tick > point.tick)
            next[key] = int(i);
    }
    for (size_t key = 0; key < latest.size(); ++key) {
        const int pointIndex = latest[key];
        if (pointIndex < 0) continue;
        const auto& point = insertAutomationPoints[size_t(pointIndex)];
        if (point.slot == mixerAutomationSlot) {
            if (!playlistMode.load() && !sequenceArrangerMonitoring()) continue;
            float value = point.value;
            if (point.parameter < Mute && next[key] >= 0) {
                const auto& following = insertAutomationPoints[size_t(next[key])];
                const float fraction = float(tick - point.tick) / float(following.tick - point.tick);
                value += (following.value - value) * std::clamp(fraction, 0.f, 1.f);
            }
            setMixerAutomation(point.channel, point.parameter, value, false);
            continue;
        }
        // During live replace, the newest recorded point must be applied to the
        // effect immediately. Skipping this key would mute audible fader changes
        // until recording stops. The service thread writes the held value before
        // calling applyInsertAutomation(), under insertAutomationMutex.
        // Protect the live slider only while its editor is actually open.
        // Otherwise playback automation must continue on the track, even
        // during a recording pass that has navigated away from the editor.
        if (insertAutomationArmed && recording.load() &&
            arrangerMixerOpen.load() && arrangerInputInsertsOpen.load() &&
            arrangerFxDetailOpen.load() &&
            point.channel == std::clamp(arrangerMixerChannel.load(), 0, 33) &&
            point.slot == std::clamp((point.channel == 32 ? arrangerInputFxSlot : arrangerChannelFxSlot).load(), 0, inputSlotCount - 1) &&
            point.parameter == arrangerFxParameter.load()) continue;
        const size_t channel = point.channel == 32 ? 33 : point.channel == 33 ? 32 : point.channel;
        const size_t slot = point.slot;
        const int type = point.channel == 32 ? arrangerInputFxType[slot].load() :
            arrangerChannelFxType[point.channel == 33 ? 32 : point.channel][slot].load();
        std::atomic<float>* target = nullptr;
        if (type == 9 && point.parameter < 20) target = &arrangerEq6Params[point.channel == 32 ? 33 : channel][slot][point.parameter];
        else if (point.parameter == 0) target = point.channel == 32 ? &arrangerInputFxAmount[slot] :
            &arrangerChannelFxAmount[point.channel == 33 ? 32 : point.channel][slot];
        else if (point.parameter == 1) target = point.channel == 32 ? &arrangerInputFxMix[slot] :
            &arrangerChannelFxMix[point.channel == 33 ? 32 : point.channel][slot];
        else if (opensampl_fx::isAdvancedArrangerEffect(type) && point.parameter >= 2 &&
                 point.parameter < opensampl_fx::arrangerParameterCount(type))
            target = &arrangerAdvancedParams[channel][slot][point.parameter - 2];
        else if (type == 2 && point.parameter >= 2 && point.parameter < 7)
            target = &arrangerCompressorParams[channel][slot][point.parameter - 2];
        else if (type == opensampl_fx::arrangerPitchEffect && point.parameter >= 2 && point.parameter < 6)
            target = &arrangerPitchParams[point.channel == 32 ? 33 : point.channel == 33 ? 32 : channel]
                                         [slot][point.parameter - 2];
        else if ((type == 5 || type == 6 || type == 7) && point.parameter >= 2 && point.parameter < 5)
            target = &arrangerTimeFxParams[channel][slot][point.parameter - 2];
        if (target) {
            float value = point.value;
            if (next[key] >= 0 && !(type == opensampl_fx::arrangerPitchEffect && point.parameter == 3)) {
                const auto& following = insertAutomationPoints[size_t(next[key])];
                if (following.tick > point.tick) {
                    const float fraction = float(tick - point.tick) / float(following.tick - point.tick);
                    value += (following.value - value) * std::clamp(fraction, 0.f, 1.f);
                }
            }
            target->store(value, std::memory_order_relaxed);
        }
    }
}
