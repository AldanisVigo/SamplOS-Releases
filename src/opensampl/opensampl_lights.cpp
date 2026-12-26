// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/pad_colours.h"
#include "opensampl/opensampl_app.h"
#include "opensampl/pad_colours.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>

namespace routing = opensampl_routing;

namespace {
int64_t padLightTimeMs(std::chrono::steady_clock::time_point now) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
}
} // namespace

void OpenSamplApp::lights(SurfaceLights& lights, Clock::time_point now) {
    // The five-segment physical stereo meter follows the currently selected
    // mixer channel; outside the mixer it shows the final master output.
    float levelL = hardwareMasterPeakL.load(std::memory_order_relaxed);
    float levelR = hardwareMasterPeakR.load(std::memory_order_relaxed);
    if (page.load(std::memory_order_relaxed) == 3) {
        if (arrangerMixerOpen.load(std::memory_order_relaxed)) {
            const int channel = arrangerMixerChannel.load(std::memory_order_relaxed);
            if (channel >= 0 && channel < arrangerTrackCount) {
                levelL = arrangerPeakL[size_t(channel)].load(std::memory_order_relaxed);
                levelR = arrangerPeakR[size_t(channel)].load(std::memory_order_relaxed);
            } else if (routing::isBus(channel)) {
                const size_t bus = size_t(channel - routing::firstMixerBus);
                levelL = arrangerBusPeakL[bus].load(std::memory_order_relaxed);
                levelR = arrangerBusPeakR[bus].load(std::memory_order_relaxed);
            } else if (channel == 32) {
                levelL = arrangerInputPeakL.load(std::memory_order_relaxed);
                levelR = arrangerInputPeakR.load(std::memory_order_relaxed);
            }
            // Channel 33 (master) and no selection use the final output.
        } else if (std::atomic_load(&sequenceInstruments[size_t(activePattern.load())])) {
            levelL = instrumentMixerPeakL.load(std::memory_order_relaxed);
            levelR = instrumentMixerPeakR.load(std::memory_order_relaxed);
        } else if (mixerTab.load(std::memory_order_relaxed) == 1 ||
                   mixerTab.load(std::memory_order_relaxed) == 2) {
            const int pad = selectedPad.load(std::memory_order_relaxed);
            if (pad >= 0 && pad < 128) {
                levelL = meterPeakL[size_t(pad)].load(std::memory_order_relaxed);
                levelR = meterPeakR[size_t(pad)].load(std::memory_order_relaxed);
            }
        }
    }
    const auto segments = [](float peak) -> uint8_t {
        // Five fixed hardware LEDs: three green, yellow, then red.
        constexpr float thresholds[] = {0.01585f, 0.05012f, 0.15849f, 0.50119f, 0.89125f};
        uint8_t mask = 0;
        for (unsigned i = 0; i < 5; ++i)
            if (peak >= thresholds[i]) mask |= uint8_t(1u << i);
        return mask;
    };
    lights.meter(0, segments(levelL));
    lights.meter(1, segments(levelR));
    const int screen = page.load();
    const bool piano = screen == 2 && gridMode.load();
    const bool sequenceBank = sequenceSelector.load();
    const bool songPicker = screen == 7 && classicSongOpen.load() && classicSongView == SongView::Picker;
    const int pickerBank = songPicker ? classicSongBank.load() : sequenceSelectorBank.load();
    const bool pickingPianoPads = piano && !sequenceBank && pianoPadPickerOpen.load();
    // Both selectors browse banks independently of the performance pads.
    // The Piano Roll picker sets its bank together with its pad lights below.
    if (!pickingPianoPads) {
        const int indicatedBank = std::clamp((sequenceBank || songPicker) ? pickerBank : activeBank.load(), 0, 7);
        for (unsigned i = 0; i < 8; ++i)
            lights.bank(i, int(i) == indicatedBank);
    }
    // Explicitly drive both record LEDs, including OFF, so inherited stock
    // LED states cannot leave them illuminated while idle.
    const int capture = captureState.load(std::memory_order_relaxed);
    lights.button(SurfaceButton::SampleRecord,
                  (capture == 1 || capture == 2) ? ButtonLight::Bright : ButtonLight::Off);
    lights.button(SurfaceButton::SeqRecord,
                  (recording.load(std::memory_order_relaxed) || knobFxRecording.load(std::memory_order_relaxed))
                      ? ButtonLight::Bright : ButtonLight::Off);
    lights.button(SurfaceButton::KnobFx, knobFxOpen.load() ? ButtonLight::Bright : ButtonLight::Off);
    if (page.load() == 5) {
        if (browserSearchController.editing() ||
            expansionSearchOpen.load(std::memory_order_relaxed)) {
            lightPhoneKeypad(lights);
            return;
        }
        if (const auto preview = std::atomic_load(&expansionPadKit)) {
            const unsigned bank = unsigned(expansionPreviewBank.load());
            for (unsigned i = 0; i < 8; ++i) lights.bank(i, i == bank);
            const auto heldPads = session().held.load();
            for (unsigned pad = 0; pad < 16; ++pad) {
                const auto& sound = (*preview->sounds)[bank * 16 + pad];
                const auto colour = heldPads & (1u << pad) ? Rgb{0, 90, 127} : Rgb{0, 12, 30};
                lights.pad(pad, sound.sample && !sound.muted ? colour : Rgb{});
            }
            return;
        }
    }
    if (padMuteTargetsOpen.load()) {
        const int source = std::clamp(selectedPad.load(), 0, 127);
        const int bank = padMuteTargetBank.load();
        for (unsigned i = 0; i < 8; ++i) lights.bank(i, int(i) == bank);
        for (unsigned pad = 0; pad < 16; ++pad) {
            const int id = bank * 16 + int(pad);
            const bool enabled = slots[size_t(source)].muteTargets[size_t(id / 64)].load() &
                (uint64_t(1) << (id % 64));
            lights.pad(pad, id == source ? Rgb {100, 63, 0} : enabled ? Rgb {100, 20, 18} : Rgb {});
        }
        return;
    }
    if (const int count = smartKitController.padLightCount(); count >= 0) {
        for (int pad = 0; pad < count; ++pad) lights.pad(unsigned(pad), Rgb {105, 30, 23});
        return;
    }
    if (sampleEditToolsOpen.load()) {
        const auto& tools = sampleEditTools(shiftHeld.load());
        for (unsigned pad = 0; pad < tools.size(); ++pad)
            lights.pad(pad, tools[pad] >= 0 ? Rgb {100, 20, 18} : Rgb {});
        return;
    }
    if (rollingCapture.lights(lights)) return;
    if (generateController.promptOpen() || timingEditor == TimingEditor::Marker ||
        (lyricsOpen.load(std::memory_order_relaxed) && !lyricsReadMode.load(std::memory_order_relaxed)) ||
        mixerPresetsController.naming() ||
        instrumentPage.load(std::memory_order_relaxed) == 6 ||
        (page.load() == 4 && projectNaming.load() && !projectNameClearConfirm.load() && !projectNamePresetsOpen.load())) {
        lightPhoneKeypad(lights);
        return;
    }
    if (page.load() == 3 && arrangerMixerOpen.load()) {
        const int bank = activeBank.load() % 2;
        for (unsigned i = 0; i < 8; ++i) lights.bank(i, int(i) == bank);
        std::array<bool, 32> populated {};
        const auto clips = publishedPlaylist();
        if (clips) for (const auto& clip : *clips)
            if (clip.track >= 0 && clip.track < 32) populated[size_t(clip.track)] = true;
        const int selected = arrangerMixerChannel.load();
        for (unsigned pad = 0; pad < 16; ++pad) {
            const int track = bank * 16 + int(pad);
            const bool occupied = populated[size_t(track)];
            lights.pad(pad, track == selected ? Rgb {0, 110, 127} :
                occupied ? Rgb {0, 0, 75} : Rgb {});
        }
        return;
    }
    if (sequenceBank || songPicker) {
        for (unsigned pad = 0; pad < 16; ++pad) {
            const int seq = pickerBank * 16 + int(pad);
            const bool existing = sequenceCreated[size_t(seq)].load();
            const bool selected = seq == activePattern.load();
            lights.pad(pad, selected ? Rgb {127, 0, 0} : existing ? Rgb {0, 0, 110} : Rgb {});
        }
        return;
    }
    lights.button(SurfaceButton::SixteenLevels, page.load() == 9 ? ButtonLight::Bright : ButtonLight::Off);
    lights.button(SurfaceButton::Mute, page.load() == 3 && !mixerInserts.load() && mixerTab.load() == 2 ? ButtonLight::Bright : ButtonLight::Off);
    if (page.load() == 3 && !mixerInserts.load() && mixerTab.load() == 2) {
        for (unsigned physical = 0; physical < 16; ++physical) {
            const unsigned index = unsigned(activeBank.load()) * 16u + physical;
            lights.pad(physical, slots[index].muted.load() ? Rgb {127, 0, 0} : Rgb {0, 0, 110});
        }
        return;
    }
    if (page.load() == 1 && editTab.load() == 1) {
        const std::unique_lock<std::recursive_mutex> lock(insertAutomationMutex, std::try_to_lock);
        if (!lock.owns_lock()) return;
        const bool manual = manualChopMode.load();
        const auto sourcePad = unsigned(std::clamp(manual ? manualChopSource.load() : selectedPad.load(), 0, 127));
        const auto& slot = slots[sourcePad];
        const auto source = manual ? manualSourceSample : std::atomic_load(&slot.sample);
        std::array<size_t, 17> edges {};
        const int count = !source ? 0 : manual ? manualSliceCount.load() :
            automaticChopFrames(sourcePad, *source, thresholdChopMode ? &thresholdBoundaries : nullptr, edges);
        const int selected = chopMarkerSelected.load() ? slot.chopMarker.load() : -1;
        const bool canCapture = source && manual && !recording.load() && (count == 0 || manualChopRunning.load());
        for (unsigned pad = 0; pad < 16; ++pad) {
            const int slice = int(pad);
            lights.pad(pad, slice < count ? (slice == selected ? Rgb {85, 120, 127} : Rgb {0, 100, 127})
                                         : slice == count && canCapture ? Rgb {42, 20, 0} : Rgb {});
        }
        return;
    }
    if (page.load() == 9) {
        for (unsigned pad = 0; pad < 16; ++pad)
            lights.pad(pad, int(pad) == levelsLastPad.load() ? Rgb {127, 0, 0} : Rgb {0, 0, 55});
        return;
    }
    const uint32_t active = session().held.load();
    unsigned bankStart = unsigned(activeBank.load()) * 16;
    std::bitset<128> shownPianoPads;
    if (piano) {
        const std::unique_lock<std::mutex> lock(editMutex, std::try_to_lock);
        if (!lock.owns_lock()) return;
        shownPianoPads = pickingPianoPads ? pianoPadDraft : pianoVisiblePads;
        if (pickingPianoPads) {
            bankStart = unsigned(pianoDraftBank) * 16;
            for (unsigned i = 0; i < 8; ++i) lights.bank(i, i == bankStart / 16);
        }
    }
    const bool showPlayback = (screen == 0 || screen == 2 || screen == 7) && playing.load();
    // Main can keep the whole timeline audible, but its pad LEDs describe the
    // selected sequence. Arranger shows hits from all playing sequences.
    const auto& flashDeadlines = screen == 7 ? arrangementPadFlashUntilMs :
        sequencePadFlashUntilMs[size_t(activePattern.load())];
    const auto timeMs = padLightTimeMs(now);
    for (unsigned pad = 0; pad < 16; ++pad) {
        const unsigned index = bankStart + pad;
        const bool flashing = showPlayback &&
            flashDeadlines[index].load(std::memory_order_relaxed) > timeMs;
        const bool pressedOrPlaying = (active & (1u << pad)) || flashing;
        if (piano) {
            const bool shown = shownPianoPads.none() || shownPianoPads[index];
            const bool emphasize = !pickingPianoPads && pressedOrPlaying;
            const int level = !shown ? 22 : emphasize ? 127 : 72;
            const auto colour = pianoPadColour(int(index));
            const auto channel = [level](uint8_t value) { return uint8_t((value * level + 127) / 255); };
            lights.pad(pad, {channel(colour.getRed()), channel(colour.getGreen()), channel(colour.getBlue())});
            continue;
        }
        const auto& slot = slots[index];
        const int colour = slot.padColour.load();
        const Rgb bright = opensampl::padColours[size_t(colour)].bright;
        Rgb light {};
        if (pressedOrPlaying) light = bright;
        else if (colour) light = {uint8_t(bright.r / 6), uint8_t(bright.g / 6), uint8_t(bright.b / 6)};
        else if (std::atomic_load(&slot.sample)) light = {0, 12, 22};
        lights.pad(pad, light);
    }
}
