// SPDX-License-Identifier: AGPL-3.0-only
#include "drivers/usb_mouse_host.h"

#include <fstream>
#include <string>
#include <utility>

namespace {
using namespace std::chrono_literals;
constexpr const char* controller = "fcc00000.usb";
constexpr const char* mode = "sys/kernel/debug/usb/fcc00000.usb/mode";
constexpr const char* udc = "sys/kernel/config/usb_gadget/ac50/UDC";
constexpr const char* registeredUdc = "sys/class/udc/fcc00000.usb";
constexpr const char* recovery = "run/sample-base-usb-mouse-host";

std::string readLine(const std::filesystem::path& path) {
    std::ifstream input(path);
    std::string value;
    std::getline(input, value);
    return value;
}

bool writeLine(const std::filesystem::path& path, const char* value) {
    std::ofstream output(path);
    output << value << '\n';
    output.close();
    return bool(output);
}
}

UsbMouseHost::UsbMouseHost(std::filesystem::path root) : root(std::move(root)) {
    const auto previous = readLine(this->root / recovery);
    if (previous == "bound" || previous == "unbound") {
        wasBound = previous == "bound";
        needsRestore = true;
        beginReturn(Clock::now(), "Recovered USB device mode.");
    }
}

UsbMouseHost::Cable UsbMouseHost::cable() const {
    std::ifstream input(root / "sys/class/extcon/extcon0/state");
    bool device = false, supplied = false;
    for (std::string line; std::getline(input, line);) {
        device |= line == "USB=0" || line == "USB=1";
        supplied |= line == "USB=1" || line == "SDP=1" || line == "CDP=1" ||
                    line == "DCP=1" || line == "SLOW-CHARGER=1";
    }
    return !device ? Cable::Unavailable : supplied ? Cable::Supplied : Cable::Clear;
}

void UsbMouseHost::arm(Clock::time_point now) {
    if (state != Phase::Idle || needsRestore) return;
    std::error_code error;
    if (readLine(root / mode) != "device" || cable() == Cable::Unavailable ||
        !std::filesystem::exists(root / udc, error) || error) {
        message = "USB host test unavailable on this device.";
        return;
    }
    state = Phase::Waiting;
    deadline = now + 60s;
    clearSince = {};
    busDeviceSeen = false;
    message = "Unplug the computer. Connect the mouse or hub.";
}

bool UsbMouseHost::start() {
    if (cable() != Cable::Clear || readLine(root / mode) != "device") return false;
    const auto binding = readLine(root / udc);
    if (!binding.empty() && binding != controller) return false;
    wasBound = binding == controller;
    // Leave a recovery record for ExecStopPost in case the app is stopped
    // before it gets another service pass.
    if (!writeLine(root / recovery, wasBound ? "bound" : "unbound")) return false;
    needsRestore = true;
    if (wasBound && !writeLine(root / udc, "")) return false;
    return cable() == Cable::Clear && writeLine(root / mode, "host");
}

bool UsbMouseHost::restore() {
    if (!needsRestore) return true;
    if (readLine(root / mode) != "device") {
        writeLine(root / mode, "device");
        return false;
    }
    if (wasBound && readLine(root / udc) != controller) {
        std::error_code error;
        if (!std::filesystem::exists(root / registeredUdc, error) ||
            !readLine(root / udc).empty() || !writeLine(root / udc, controller) ||
            readLine(root / udc) != controller) return false;
    }
    std::error_code error;
    std::filesystem::remove(root / recovery, error);
    if (error) return false;
    needsRestore = false;
    return true;
}

bool UsbMouseHost::peripheralSeen() const {
    std::error_code error;
    const auto bus = root / "sys/bus/usb/devices";
    for (std::filesystem::directory_iterator i(bus, error), end; !error && i != end; i.increment(error)) {
        // A peripheral or hub has its own idVendor and a topology name such
        // as 1-1. Root hubs are named usb1 and interfaces have no idVendor.
        const auto name = i->path().filename().string();
        if (name.find('-') != std::string::npos &&
            std::filesystem::exists(i->path() / "idVendor", error) && !error) return true;
    }
    return false;
}

void UsbMouseHost::beginReturn(Clock::time_point now, const char* result) {
    if (!needsRestore) {
        state = Phase::Idle;
        message = result;
        return;
    }
    returnMessage = result;
    state = Phase::Returning;
    deadline = now + 6s;
    message = "Restoring USB device mode.";
    poll(now, false);
}

void UsbMouseHost::stop(Clock::time_point now) {
    if (state != Phase::Idle || needsRestore) beginReturn(now, "USB mouse mode ended.");
}

void UsbMouseHost::poll(Clock::time_point now, bool mouseConnected) {
    if (state == Phase::Idle) return;
    if (state == Phase::Returning) {
        if (restore()) {
            state = Phase::Idle;
            message = returnMessage;
        } else if (now >= deadline) {
            state = Phase::Idle;
            message = "USB restore failed. Use B3 to retry or restart.";
        }
        return;
    }
    const auto link = cable();
    if (state == Phase::Waiting) {
        if (now >= deadline || link == Cable::Unavailable) {
            beginReturn(now, "No cable swap detected. USB mode unchanged.");
        } else if (link == Cable::Clear) {
            if (clearSince == Clock::time_point{}) clearSince = now;
            if (now - clearSince < 1s) return;
            if (!start()) {
                beginReturn(now, "Could not start the USB host controller.");
                return;
            }
            state = Phase::Testing;
            deadline = now + 25s;
            message = "Looking for a USB mouse. Move it to test.";
        } else {
            clearSince = {};
        }
        return;
    }
    if (link != Cable::Clear) {
        beginReturn(now, "USB power input detected. Host test ended.");
        return;
    }
    if (state == Phase::Testing) {
        const bool inHostMode = readLine(root / mode) == "host";
        if (!inHostMode && now + 22s >= deadline) {
            beginReturn(now, "The USB controller did not enter host mode.");
            return;
        }
        busDeviceSeen |= inHostMode && peripheralSeen();
        if (inHostMode && mouseConnected) {
            state = Phase::Active;
            mouseSeen = now;
            message = "USB mouse connected.";
        } else if (now >= deadline) {
            beginReturn(now, busDeviceSeen ? "USB device detected, but no mouse." :
                                             "No USB device detected in host mode.");
        }
    } else if (mouseConnected) {
        mouseSeen = now;
    } else if (now - mouseSeen >= 3s) {
        beginReturn(now, "Mouse disconnected. USB device mode restored.");
    }
}
