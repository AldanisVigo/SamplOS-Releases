// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include "opensampl/arranger_input_fx.h"
#include "drivers/usb_audio.h"
#include <cstdint>

namespace opensampl {

struct InputMixerState {
    UsbAudioInput arrangerUsbInput;
    // Keep existing numeric IDs stable for saved projects.
    enum class ArrangerInputSource { Off, Line, Mic, Usb, Interface, LineLeft, LineRight };
    static constexpr std::array arrangerInputChoices {
        ArrangerInputSource::Off, ArrangerInputSource::Line, ArrangerInputSource::LineLeft,
        ArrangerInputSource::LineRight, ArrangerInputSource::Mic, ArrangerInputSource::Usb,
        ArrangerInputSource::Interface
    };
    static constexpr const char* arrangerInputNames[] {
        "off", "line", "mic", "usb", "interface", "line-left", "line-right"
    };
    static constexpr const char* arrangerInputLabels[] {
        "Off", "Rear Line 1/L + 2/R (Stereo)", "Built-in Mic", "USB-C from Computer",
        "USB Audio Interface", "Rear Line 1/L (Mono)", "Rear Line 2/R (Mono)"
    };
    std::atomic<ArrangerInputSource> arrangerInputSource {ArrangerInputSource::Line};
    std::atomic<int> arrangerInputSourceRequest {-1};
    int arrangerInputSourceChoice = -1; // UI thread; -1 closes the picker.
    bool arrangerInputSourceInitialized = false; // Service thread.
    std::atomic<bool> arrangerInputRouteFailed {false};

    std::atomic<float> arrangerInputGain {1.f}, arrangerInputPan {0.f}, arrangerMasterGain {1.f};
    std::atomic<bool> arrangerInputMonitor {false}, arrangerInputMute {false}, arrangerRecordWet {true};
    std::atomic<float> arrangerInputPeakL {0.f}, arrangerInputPeakR {0.f};
    opensampl_input_fx::InputChain arrangerInputFx {}; // DSP state is audio-thread-owned

    std::array<std::atomic<int>,opensampl_input_fx::inputSlots> arrangerInputFxType {};
    std::array<std::atomic<float>,opensampl_input_fx::inputSlots> arrangerInputFxAmount {};
    std::array<std::atomic<float>,opensampl_input_fx::inputSlots> arrangerInputFxMix {};
    std::array<std::atomic<bool>,opensampl_input_fx::inputSlots> arrangerInputFxBypass {};
};

} // namespace opensampl
