// SPDX-License-Identifier: AGPL-3.0-only
#include "drivers/kernel_module.h"
#include "opensampl/display_type.h"
#include "opensampl/opensampl_app.h"
#include "opensampl/popup_style.h"

namespace {
constexpr int visibleDevices = 4;
using Phase = UsbHostSession::Phase;
}

bool OpenSamplApp::usbHostSurface(const SurfaceEvent& event) {
    if (!settingsOpen || !usbHostDialog) return false;
    if (is_button(event.input, SurfaceButton::Shift)) {
        shiftHeld.store(event.input.pressed);
        return true;
    }
    if (is_control(event.input, SurfaceControl::MainVolume) ||
        (event.pad >= 0 && ((event.midi.status & 0xf0) == 0x80 ||
                          ((event.midi.status & 0xf0) == 0x90 && !event.midi.value)))) return false;
    if (!event.syncing && is_control(event.input, SurfaceControl::Wheel)) {
        usbHostDeviceScroll = std::clamp(usbHostDeviceScroll + event.input.delta, 0,
                                         std::max(0, int(usbHost.devices().size()) - visibleDevices));
        return true;
    }
    if (!event.input.pressed) return true;

    const auto phase = usbHost.phase();
    const auto stop = [&] {
        usbInterfaceOutputEnabled.store(false);
        usbHost.stop(Clock::now());
    };
    if (is_button(event.input, SurfaceButton::TopLeft)) {
        if (phase == Phase::Waiting || phase == Phase::Switching) stop();
        else usbHostDialog = false;
    } else if (is_button(event.input, SurfaceButton::Stop)) {
        if (playing.load() || editTakeActive()) return false;
        stop();
    } else if (is_button(event.input, SurfaceButton::TopMiddle) && phase == Phase::Active) {
        usbInterfaceOutputEnabled.store(!usbInterfaceOutputEnabled.load());
    } else if (is_button(event.input, SurfaceButton::TopRight)) {
        if (usbHost.busy()) {
            if (!playing.load() && !editTakeActive() && !storageActivityInProgress())
                stop();
        } else if (!playing.load() && !editTakeActive() && !storageActivityInProgress() &&
                   !sdDiskPaused.load() && deviceDialog == DeviceDialog::None) {
            usbHost.arm(Clock::now());
            if (usbHost.phase() == Phase::Waiting) {
                usbHostModulesPending = true;
                remoteMode.store(0);
            }
        }
    }
    settingsDisplayRefresh.store(true);
    return true;
}

void OpenSamplApp::serviceUsbHost() {
    const auto now = Clock::now();
    bool probe = false;
    {
        std::lock_guard<std::recursive_mutex> lock(insertAutomationMutex);
        if (!usbHost.busy() || now < usbHostNextPoll) return;
        usbHostNextPoll = now + std::chrono::milliseconds(150);
        probe = std::exchange(usbHostModulesPending, false) && usbHost.phase() == Phase::Waiting;
    }
    if (probe) kernel_module::probe({"snd-usb-audio", "usbhid"});

    std::lock_guard<std::recursive_mutex> lock(insertAutomationMutex);
    const auto previous = usbHost.phase();
    const auto inventory = usbHostDialog ? usbHost.devices() : std::vector<UsbHostSession::Device>{};
    usbHost.poll(Clock::now());
    const auto current = usbHost.phase();
    const auto changed = current != previous || (usbHostDialog && inventory != usbHost.devices());
    if (current != previous && (current == Phase::Idle || current == Phase::Returning))
        usbInterfaceOutputEnabled.store(false);
    if (changed) {
        usbHostDeviceScroll = std::clamp(usbHostDeviceScroll, 0,
                                         std::max(0, int(usbHost.devices().size()) - visibleDevices));
        settingsDisplayRefresh.store(true);
    }
}

void OpenSamplApp::drawUsbHost(juce::Graphics& g) {
    const auto phase = usbHost.phase();
    const bool canSwitch = !playing.load() && !editTakeActive() && !storageActivityInProgress() &&
                           !sdDiskPaused.load();
    const auto text = [&](const juce::String& value, int x, int y, int w, int h, float size, juce::Colour color,
                          juce::Justification alignment = juce::Justification::centred) {
        g.setColour(color);
        g.setFont(juce::Font(opensampl_display::type(size, float(h))));
        g.drawFittedText(value, x, y, w, h, alignment, 1);
    };
    opensampl_popup::screen(g);
    opensampl_popup::card(g, {12.f, 27.f, 296.f, 202.f});
    text("USB Host", 18, 35, 284, 23, 18, opensampl_popup::ink);
    text(usbHost.status(), 21, 65, 278, 22, 11, opensampl_popup::ink);
    if (phase == Phase::Active) {
        const auto& list = usbHost.devices();
        if (list.empty()) text("No USB devices detected.", 22, 100, 276, 21, 12, opensampl_popup::muted);
        for (int row = 0; row < visibleDevices; ++row) {
            const auto index = size_t(usbHostDeviceScroll + row);
            if (index >= list.size()) break;
            const auto& device = list[index];
            const int y = 92 + row * 20;
            text(juce::String(device.type), 22, y, 45, 19, 10, opensampl_popup::accent,
                 juce::Justification::centredLeft);
            text(juce::String::fromUTF8(device.name.c_str()), 73, y, 225, 19, 11,
                 opensampl_popup::ink, juce::Justification::centredLeft);
        }
        if (list.size() > visibleDevices)
            text("Wheel scrolls device list", 24, 173, 272, 15, 10, opensampl_popup::muted);

        const auto state = usbInterfaceOutputStatus.load();
        const char* playback = !usbInterfaceOutputEnabled.load() ? "B2 AUDIO OFF" :
            state == UsbStreamState::Running ? "B2 AUDIO ON" :
            state == UsbStreamState::Failed ? "AUDIO FAILED" : "AUDIO WAITING";
        text(playback, 112, 193, 100, 34, 10, opensampl_popup::accent);
    } else if (phase == Phase::Waiting || phase == Phase::Switching) {
        text("The Mac connection pauses in Host mode.", 22, 111, 276, 20, 11, opensampl_popup::muted);
    } else if (phase == Phase::Idle && !usbHost.busy()) {
        text(canSwitch ? "Use wall power for your hub." : "Stop transport and USB operations first.",
             22, 111, 276, 20, 11, opensampl_popup::muted);
    }
    const bool starting = phase == Phase::Waiting || phase == Phase::Switching;
    text(starting ? "B1 CANCEL" : "B1 BACK", 17, 193, 93, 34, 11, opensampl_popup::muted);
    const char* action = phase == Phase::Returning || !canSwitch ? "" : starting ? "B3 CANCEL" :
        phase == Phase::Active ? "B3 END" : usbHost.busy() ? "B3 RETRY" : "B3 START";
    text(action, 213, 193, 90, 34, 11, opensampl_popup::accent);
}
