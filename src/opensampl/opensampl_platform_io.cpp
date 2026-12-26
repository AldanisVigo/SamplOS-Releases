// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/display_type.h"
#include "opensampl/popup_style.h"
#include "drivers/mixer.h"
#include "drivers/jacks.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>

void OpenSamplApp::openInputSourcePicker() {
    const int pending = arrangerInputSourceRequest.load(std::memory_order_acquire);
    const auto source = pending >= 0 ? ArrangerInputSource(pending) : arrangerInputSource.load();
    const auto choice = std::find(arrangerInputChoices.begin(), arrangerInputChoices.end(), source);
    arrangerInputSourceChoice = choice == arrangerInputChoices.end() ? 0 :
        int(choice - arrangerInputChoices.begin());
}

void OpenSamplApp::drawInputSourcePicker(juce::Graphics& g) {
    using namespace opensampl_popup;
    const auto text = [&](const juce::String& value, int x, int y, int w, int h, float size, juce::Colour colour) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(size, float(h))));
        g.drawFittedText(value, x, y, w, h, juce::Justification::centredLeft, 1);
    };
    opensampl_popup::screen(g);
    opensampl_popup::card(g, {12.f, 22.f, 296.f, 196.f});
    text("IN TRACK  /  INPUT SOURCE", 24, 31, 272, 22, 15, accent);
    for (int i = 0; i < int(arrangerInputChoices.size()); ++i) {
        const bool selected = i == arrangerInputSourceChoice;
        const int y = 56 + i * 19;
        if (selected) {
            g.setColour(accent.withAlpha(.18f));
            g.fillRoundedRectangle(22.f, float(y), 276.f, 18.f, 4.f);
        }
        text(arrangerInputLabels[size_t(arrangerInputChoices[size_t(i)])], 29, y, 261, 18, 12, selected ? accent : ink);
    }
    text(captureState.load() == 0 ? "B1 CANCEL    WHEEL SELECT    B3 / PUSH APPLY" :
         "STOP CAPTURE TO CHANGE INPUT", 24, 191, 272, 19, 10, muted);
}
void OpenSamplApp::jack(const JackEvent& event, Hardware& hardware) {
    if (event.jack == Jack::Headphones)
        hardware.mixer.speaker(!event.plugged);
}
void OpenSamplApp::serviceInputSource(Hardware& hardware) {
    if (!arrangerInputSourceInitialized) {
        arrangerInputSourceInitialized = true;
        if (hardware.mixer.switch_value("Builtin Microphone Switch") == 1)
            arrangerInputSource.store(ArrangerInputSource::Mic, std::memory_order_release);
        else if (hardware.mixer.switch_value("TRS Switch") != 1)
            arrangerInputSource.store(ArrangerInputSource::Off, std::memory_order_release);
    }

    if (captureState.load(std::memory_order_acquire) != 0) return;
    if (arrangerInputSourceRequest.load(std::memory_order_relaxed) < 0) return;
    const auto loop = std::atomic_load(&looperTake);
    if (loop) {
        const auto state = loop->state.load(std::memory_order_acquire);
        if (state == LooperState::CountIn || state == LooperState::Recording ||
            state == LooperState::Overdub || state == LooperState::ManualOverdub) return;
    }
    const int request = arrangerInputSourceRequest.exchange(-1, std::memory_order_acq_rel);
    if (request < 0) return;
    const auto source = ArrangerInputSource(request);
    const auto previous = arrangerInputSource.load(std::memory_order_relaxed);
    if (previous == source && !arrangerInputRouteFailed.load()) return;

    arrangerInputSource.store(ArrangerInputSource::Off, std::memory_order_release);
    if (previous == ArrangerInputSource::Usb || previous == ArrangerInputSource::Interface) arrangerUsbInput.stop();
    const bool line = source == ArrangerInputSource::Line || source == ArrangerInputSource::LineLeft ||
        source == ArrangerInputSource::LineRight;
    const char* profile = line ? "line" : source == ArrangerInputSource::Mic ? "mic" : "off";
    const bool usb = source == ArrangerInputSource::Usb || source == ArrangerInputSource::Interface;
    const bool routed = (usb && !hardware.mixer.available()) ||
        hardware.mixer.input(profile);
    arrangerInputRouteFailed.store(!routed);
    if (!routed) return;
    if (usb) {
        arrangerUsbInput.set_device_rate(audio_rate);
        arrangerUsbInput.start(source == ArrangerInputSource::Interface ? "usb-interface" : "usb-c");
    }
    if (source == ArrangerInputSource::Mic)
        arrangerInputMonitor.store(false, std::memory_order_relaxed);
    arrangerInputSource.store(source, std::memory_order_release);
}

void OpenSamplApp::serviceUsbInterfaceOutput(Hardware& hardware) {
    bool requested = false;
    {
        std::lock_guard<std::recursive_mutex> lock(insertAutomationMutex);
        requested = usbInterfaceOutputEnabled.load() && usbHost.phase() == UsbHostSession::Phase::Active;
    }
    if (requested != usbInterfaceOutputApplied) {
        usbInterfaceOutputApplied = requested;
        if (requested) {
            previousUsbOutput = hardware.usb_output.requested();
            hardware.usb_output.start("usb-interface");
        } else if (previousUsbOutput.empty() || previousUsbOutput == "off") {
            hardware.usb_output.stop();
        } else {
            hardware.usb_output.start(previousUsbOutput);
        }
    }
    const auto state = requested ? hardware.usb_output.state() : UsbStreamState::Stopped;
    if (usbInterfaceOutputStatus.exchange(state) != state) settingsDisplayRefresh.store(true);
}

void OpenSamplApp::sampleMainStatus(const Platform& platform) {
    const auto now = Clock::now();
    if (now < nextMainStatus) return;
    nextMainStatus = now + std::chrono::seconds(1);
    const auto times = platform.cpu_times();
    if (!times.empty()) {
        if (previousMainCpu.total && times.front().total > previousMainCpu.total)
            mainCpuPercent.store(int(std::lround(100.0 * cpu_load(previousMainCpu, times.front()))),
                                 std::memory_order_relaxed);
        previousMainCpu = times.front();
    } else {
        previousMainCpu = {};
        mainCpuPercent.store(-1, std::memory_order_relaxed);
    }
    const auto memory = platform.memory();
    const double used = memory.total_kb ? double(memory.total_kb - std::min(memory.total_kb, memory.available_kb)) /
        double(memory.total_kb) : -1.0;
    mainMemoryPercent.store(used < 0.0 ? -1 : int(std::lround(100.0 * used)), std::memory_order_relaxed);

}
