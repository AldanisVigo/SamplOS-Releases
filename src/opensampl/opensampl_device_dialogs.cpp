// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/display_type.h"
#include "opensampl/opensampl_app.h"
#include "opensampl/popup_style.h"
#include "drivers/power_button.h"
#include <utility>

bool OpenSamplApp::storageActivityInProgress() const {
    return captureState.load() != 0 || recording.load() || mixExportActive.load() ||
        mixExportRequested.load() || stemTask.valid() || smartKitController.busy() || generateController.busy() || sampleEditTask.valid() || projectLoading.load() ||
        projectSaveBusy() || loadRequested.load() || projectNewRequested.load() ||
        projectDeleteRequested.load() || flattenController.busy() || clipEditJob.valid() ||
        clipEditorWaveform.valid() || clipEditorPreview.valid() || expansionScan.valid() || expansionMediaJob.valid() ||
        browserSearchController.busy() || pluginManagerTask.valid();
}

bool OpenSamplApp::deviceDialogSurface(const SurfaceEvent& event) {
    if (shutdownInProgress) return true;
    if (deviceDialog == DeviceDialog::None) return sdDiskPaused.load(std::memory_order_acquire);
    if (is_button(event.input, SurfaceButton::Shift)) {
        shiftHeld.store(event.input.pressed);
        return true;
    }
    if (is_control(event.input, SurfaceControl::MainVolume)) return false;
    const auto kind = event.midi.status & 0xf0;
    if (event.pad >= 0 && event.pad < 16 && (kind == 0x80 || (kind == 0x90 && !event.midi.value)))
        return false;
    if (!event.input.pressed || deviceAction != DeviceAction::None) return true;
    const bool cardHome = cardAccessStatus.state == CardShareState::Home &&
        !sdDiskPaused.load(std::memory_order_acquire);
    if (cardHome && is_button(event.input, SurfaceButton::Stop)) return false;
    const bool back = is_button(event.input, SurfaceButton::TopLeft);
    const bool middle = is_button(event.input, SurfaceButton::TopMiddle);
    const bool right = is_button(event.input, SurfaceButton::TopRight);
    if (deviceDialog == DeviceDialog::Power) {
        if (back) {
            deviceMessage.clear();
            deviceDialog = cardHome ? DeviceDialog::None : DeviceDialog::Card;
        } else if (middle || right) {
            deviceAction = right ? DeviceAction::Shutdown : DeviceAction::Stock;
        }
    } else if (middle) {
        if (cardHome) deviceAction = DeviceAction::ShareCard;
        else if (cardAccessStatus.state == CardShareState::Lent) deviceAction = DeviceAction::ReturnCard;
    } else if (back && cardHome) {
        deviceDialog = DeviceDialog::None;
        deviceMessage.clear();
    }
    return true;
}

bool OpenSamplApp::serviceDeviceDialogs(Hardware& hardware) {
    std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
    const auto& status = hardware.card.status();
    if (status.state != CardShareState::Home || deviceDialog != DeviceDialog::None || cardAccessStatus.state != CardShareState::Home)
        cardAccessStatus = status;
    const bool shared = status.state != CardShareState::Home;
    sdDiskPaused.store(shared, std::memory_order_release);
    if (shared && deviceDialog == DeviceDialog::None) {
        deviceDialog = DeviceDialog::Card;
        displayInputChanged.store(true, std::memory_order_release);
    }
    if (status.returns != cardReturnGeneration) {
        cardReturnGeneration = status.returns;
        {
            std::lock_guard<std::mutex> diskGuard(audioWorkerDiskMutex);
            std::atomic_store(&audioWindows, std::make_shared<const std::vector<AudioWindow>>());
        }
        browserDirectory = juce::File();
        browserRoot = juce::File();
        projectDirectory = sampleStorageRoot().getChildFile("SamplOS/Projects");
        scanBrowser();
        scanProjects();
        deviceMessage = status.message.empty() ? "Card is back on the MPC." :
            juce::String::fromUTF8(status.message.c_str());
    }

    if (hardware.power.presses() != powerButtonPresses) {
        powerButtonPresses = hardware.power.presses();
        deviceDialog = DeviceDialog::Power;
        deviceMessage.clear();
        displayInputChanged.store(true, std::memory_order_release);
    }
    const auto action = std::exchange(deviceAction, DeviceAction::None);
    switch (action) {
        case DeviceAction::None:
            break;
        case DeviceAction::ShareCard:
            if (usbHost.busy()) {
                deviceMessage = "End USB Host before sharing the card.";
            } else if (storageActivityInProgress() || playing.load()) {
                deviceMessage = "Stop playback and recording, then try again.";
            } else {
                sdDiskPaused.store(true, std::memory_order_release);
                std::lock_guard<std::mutex> diskGuard(audioWorkerDiskMutex);
                if (hardware.card.lend()) deviceMessage.clear();
                else {
                    sdDiskPaused.store(false, std::memory_order_release);
                    deviceMessage = juce::String::fromUTF8(hardware.card.status().message.c_str());
                }
            }
            break;
        case DeviceAction::ReturnCard:
            if (status.ejected || !status.connected) {
                deviceMessage.clear();
                hardware.card.take_back();
            } else {
                deviceMessage = "Eject the SD drive on your computer first.";
            }
            break;
        case DeviceAction::Stock:
        case DeviceAction::Shutdown: {
            if (shared) deviceMessage = "Eject and return the SD card first.";
            else if (storageActivityInProgress()) deviceMessage = "Stop recording or wait for the current task.";
            else if (action == DeviceAction::Stock) exitRequested.store(true, std::memory_order_release);
            else if (hardware.services.request_power_off()) {
                shutdownInProgress = true;
                deviceMessage = "Shutting down...";
            } else deviceMessage = "Could not request system shutdown.";
            break;
        }
    }
    return shutdownInProgress || sdDiskPaused.load(std::memory_order_acquire) ||
        exitRequested.load(std::memory_order_acquire);
}

void OpenSamplApp::drawDeviceDialog(juce::Graphics& g) {
    const auto ink = opensampl_popup::ink, muted = opensampl_popup::muted;
    const auto accent = opensampl_popup::accent;
    const auto label = [&](const juce::String& text, int y, int height, float size, juce::Colour colour) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.drawFittedText(text, 15, y, 290, height, juce::Justification::centred, 2);
    };
    opensampl_popup::screen(g);
    if (deviceDialog == DeviceDialog::Power) {
        opensampl_popup::card(g, {10.f, 25.f, 300.f, 185.f});
        label("Power", 39, 34, 23, ink);
        label(cardAccessStatus.state == CardShareState::Home ?
            "Save your work before leaving SamplOS." : "Return the SD card from your computer first.",
            80, 32, 13, muted);
        label(deviceMessage, 115, 36, 12, accent);
        label("B1 CANCEL     B2 STOCK     B3 SHUT DOWN", 166, 26, 11, ink);
        return;
    }
    const auto panel = opensampl_popup::surface;
    const auto border = opensampl_popup::border;
    const auto amber = juce::Colour(0xffffcb78);
    const auto state = cardAccessStatus.state;
    const bool home = state == CardShareState::Home;
    const bool lent = state == CardShareState::Lent;
    const bool linked = lent && cardAccessStatus.connected && !cardAccessStatus.ejected;
    const bool canReturn = lent && !linked;
    const bool busy = state == CardShareState::Lending || state == CardShareState::Returning;
    const auto statusColour = linked ? accent : canReturn && !cardAccessStatus.ejected ? amber : ink;
    juce::String title, detail;
    switch (state) {
        case CardShareState::Home:
            title = "Card on MPC";
            detail = "Connect a computer by USB-C, then share the card.";
            break;
        case CardShareState::Lending:
            title = "Preparing card";
            detail = "Handing the SD card over to USB.";
            break;
        case CardShareState::Lent:
            title = cardAccessStatus.ejected ? "Safely ejected" : linked ? "Shared over USB" : "Waiting for USB";
            detail = cardAccessStatus.ejected ? "Press B2 to return the card to the MPC." :
                linked ? "Eject the SD drive on your computer before returning." :
                         "Connect USB-C to your computer to access the card.";
            break;
        case CardShareState::Returning:
            title = "Returning card";
            detail = "Mounting the SD card on the MPC.";
            break;
    }
    const auto text = [&](const juce::String& value, int x, int y, int w, int h, float size,
                          juce::Colour colour, juce::Justification alignment = juce::Justification::centredLeft,
                          int lines = 1) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.drawFittedText(value, x, y, w, h, alignment, lines);
    };
    text("SD Card Access", 14, 3, 292, 32, 24, ink);

    g.setColour(panel);
    g.fillRoundedRectangle(13.f, 48.f, 294.f, 99.f, 9.f);
    g.setColour(border);
    g.drawRoundedRectangle(13.5f, 48.5f, 293.f, 98.f, 9.f, 1.f);

    // SD card with its clipped corner, contacts and capacity label.
    juce::Path card;
    card.startNewSubPath(63.f, 62.f);
    card.lineTo(91.f, 62.f);
    card.lineTo(91.f, 109.f);
    card.lineTo(55.f, 109.f);
    card.lineTo(55.f, 72.f);
    card.closeSubPath();
    const auto cardColour = home || linked || canReturn ? accent : muted;
    g.setColour(cardColour.withAlpha(0.12f));
    g.fillPath(card);
    g.setColour(cardColour);
    g.strokePath(card, juce::PathStrokeType(1.7f));
    for (int pin = 0; pin < 5; ++pin)
        g.fillRoundedRectangle(64.f + float(pin) * 4.5f, 67.f, 2.f, 8.f, 0.6f);
    text("SD", 55, 81, 36, 22, 15, cardColour, juce::Justification::centred);
    text("SD CARD", 34, 118, 78, 15, 10, muted, juce::Justification::centred);

    // Laptop and the mounted drive inside its display.
    const auto hostColour = linked ? accent : muted;
    g.setColour(hostColour);
    g.drawRoundedRectangle(222.f, 65.f, 49.f, 33.f, 3.f, 1.7f);
    juce::Path base;
    base.startNewSubPath(220.f, 102.f);
    base.lineTo(273.f, 102.f);
    base.lineTo(278.f, 108.f);
    base.lineTo(215.f, 108.f);
    base.closeSubPath();
    g.strokePath(base, juce::PathStrokeType(1.5f));
    if (linked) {
        g.drawRoundedRectangle(238.f, 75.f, 17.f, 11.f, 2.f, 1.f);
        g.fillEllipse(250.f, 81.f, 2.f, 2.f);
    }
    text("COMPUTER", 202, 118, 89, 15, 10, muted, juce::Justification::centred);

    g.setColour(linked || busy ? accent : border);
    for (int dot = 0; dot < 11; ++dot)
        g.fillEllipse(111.f + 9.5f * float(dot), 83.f, 3.f, 3.f);
    if (linked || busy) {
        const float x = state == CardShareState::Returning ? 110.f : 210.f;
        const float offset = state == CardShareState::Returning ? 5.f : -5.f;
        g.drawLine(x, 84.5f, x + offset, 79.5f, 1.5f);
        g.drawLine(x, 84.5f, x + offset, 89.5f, 1.5f);
    }
    text("USB-C", 130, 92, 60, 15, 10, linked ? accent : muted, juce::Justification::centred);

    g.setColour(statusColour);
    g.fillEllipse(15.f, 159.f, 6.f, 6.f);
    text(title, 28, 151, 277, 21, 15, statusColour);
    text(deviceMessage.isEmpty() ? detail : deviceMessage, 15, 173, 290, 27, 12,
         linked || deviceMessage.isNotEmpty() ? amber : muted, juce::Justification::centredLeft, 2);

    g.setColour(border);
    g.fillRect(13, 205, 294, 1);
    if (home) text("B1  BACK", 15, 209, 115, 23, 11, muted);
    if (home || canReturn) {
        g.setColour(accent);
        g.fillRoundedRectangle(170.f, 211.f, 136.f, 22.f, 5.f);
        text(home ? "B2  SHARE CARD" : "B2  RETURN CARD", 170, 211, 136, 22, 11,
             juce::Colour(0xff122329), juce::Justification::centred);
    }
}
