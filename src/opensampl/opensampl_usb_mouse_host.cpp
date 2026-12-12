// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/display_type.h"
#include "opensampl/opensampl_app.h"
#include "opensampl/popup_style.h"

bool OpenSamplApp::usbMouseHostSurface(const SurfaceEvent& event) {
    if (!settingsOpen || !usbMouseHostDialog) return false;
    if (is_button(event.input, SurfaceButton::Shift)) {
        shiftHeld.store(event.input.pressed);
        return true;
    }
    if (is_control(event.input, SurfaceControl::MainVolume) ||
        (event.pad >= 0 && ((event.midi.status & 0xf0) == 0x80 ||
                          ((event.midi.status & 0xf0) == 0x90 && !event.midi.value)))) return false;
    if (!event.input.pressed) return true;

    using Phase = UsbMouseHost::Phase;
    const auto phase = usbMouseHost.phase();
    if (is_button(event.input, SurfaceButton::TopLeft)) {
        if (phase == Phase::Waiting || phase == Phase::Testing) usbMouseHost.stop(Clock::now());
        else usbMouseHostDialog = false;
    } else if (is_button(event.input, SurfaceButton::Stop)) {
        usbMouseHost.stop(Clock::now());
    } else if (is_button(event.input, SurfaceButton::TopRight)) {
        if (usbMouseHost.busy()) {
            usbMouseHost.stop(Clock::now());
        } else if (!playing.load() && !editTakeActive() && !storageActivityInProgress() &&
                   !sdDiskPaused.load() && deviceDialog == DeviceDialog::None &&
                   !usbInterfaceOutputEnabled.load()) {
            usbMouseHost.arm(Clock::now());
            if (usbMouseHost.phase() == Phase::Waiting) remoteMode.store(0);
        }
    }
    settingsDisplayRefresh.store(true);
    return true;
}

void OpenSamplApp::serviceUsbMouseHost() {
    std::lock_guard<std::recursive_mutex> lock(insertAutomationMutex);
    const auto now = Clock::now();
    if (!usbMouseHost.busy() || now < usbMouseHostNextPoll) return;
    usbMouseHostNextPoll = now + std::chrono::milliseconds(150);
    const auto previous = usbMouseHost.phase();
    usbMouseHost.poll(now, usbMouseConnected);
    const auto current = usbMouseHost.phase();
    if (previous == current) return;
    if (current == UsbMouseHost::Phase::Active && usbMouseHostDialog) {
        usbMouseHostDialog = false;
        settingsOpen = false;
    }
    settingsDisplayRefresh.store(true);
}

void OpenSamplApp::drawUsbMouseHost(juce::Graphics& g) {
    using Phase = UsbMouseHost::Phase;
    const auto phase = usbMouseHost.phase();
    const bool canStart = !playing.load() && !editTakeActive() && !storageActivityInProgress() &&
                          !sdDiskPaused.load() && !usbInterfaceOutputEnabled.load();
    const auto text = [&](const juce::String& value, int x, int y, int w, int h, float size, juce::Colour color) {
        g.setColour(color);
        g.setFont(juce::Font(opensampl_display::type(size, float(h))));
        g.drawFittedText(value, x, y, w, h, juce::Justification::centred, 2);
    };
    opensampl_popup::screen(g);
    opensampl_popup::card(g, {12.f, 48.f, 296.f, 176.f});
    text("USB Mouse Mode", 18, 59, 284, 23, 18, opensampl_popup::ink);
    text(usbMouseHost.status(), 22, 93, 276, 36, 12, opensampl_popup::ink);
    if (phase == Phase::Idle && !usbMouseHost.busy()) {
        text(usbInterfaceOutputEnabled.load() ? "Turn off USB Interface Playback first." :
             canStart ? "Host mode pauses the USB link to the computer." : "Stop transport and USB operations first.",
             22, 135, 276, 30, 11, opensampl_popup::muted);
    } else if (phase == Phase::Testing || phase == Phase::Waiting) {
        text("The test ends automatically if no mouse is found.", 22, 135, 276, 30, 11, opensampl_popup::muted);
    } else if (phase == Phase::Active) {
        text("B3 returns the port to USB device mode.", 22, 135, 276, 30, 11, opensampl_popup::muted);
    }
    const bool testing = phase == Phase::Waiting || phase == Phase::Testing;
    text(testing ? "B1 CANCEL" : "B1 BACK", 17, 186, 140, 34, 12, opensampl_popup::muted);
    const char* action = phase == Phase::Returning ? "" : testing ? "B3 CANCEL" :
        phase == Phase::Active ? "B3 END" : usbMouseHost.busy() ? "B3 RETRY" :
        canStart ? "B3 START TEST" : "";
    text(action, 163, 186, 140, 34, 12, opensampl_popup::accent);
}
