// SPDX-License-Identifier: AGPL-3.0-only
#include "drivers/usb_host_session.h"

#include <algorithm>
#include <fstream>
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

UsbHostSession::UsbHostSession(std::filesystem::path root) : root(std::move(root)) {
    const auto previous = readLine(this->root / recovery);
    if (previous == "bound" || previous == "unbound") {
        wasBound = previous == "bound";
        needsRestore = true;
        beginReturn(Clock::now(), "Recovered USB device mode.");
    }
}

UsbHostSession::Cable UsbHostSession::cable() const {
    std::ifstream input(root / "sys/class/extcon/extcon0/state");
    bool reported = false, computer = false;
    for (std::string line; std::getline(input, line);) {
        reported |= line == "USB=0" || line == "USB=1";
        computer |= line == "USB=1" || line == "SDP=1" || line == "CDP=1" ||
                    line == "SLOW-CHARGER=1";
        // DCP is a dedicated charging port and does not carry host data.
    }
    return !reported ? Cable::Unavailable : computer ? Cable::Computer : Cable::Clear;
}

void UsbHostSession::arm(Clock::time_point now) {
    if (busy()) return;
    std::error_code error;
    if (readLine(root / mode) != "device" || cable() == Cable::Unavailable ||
        !std::filesystem::exists(root / udc, error) || error) {
        message = "USB Host is unavailable on this device.";
        return;
    }
    state = Phase::Waiting;
    deadline = now + 60s;
    clearSince = {};
    message = "Unplug the computer. Connect your powered hub.";
}

bool UsbHostSession::unbind() {
    if (cable() != Cable::Clear || readLine(root / mode) != "device") return false;
    const auto binding = readLine(root / udc);
    if (!binding.empty() && binding != controller) return false;
    wasBound = binding == controller;
    // ExecStopPost uses this record if the app exits before it can restore.
    if (!writeLine(root / recovery, wasBound ? "bound" : "unbound")) return false;
    needsRestore = true;
    return !wasBound || writeLine(root / udc, "");
}

bool UsbHostSession::restore() {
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

void UsbHostSession::scanDevices() {
    std::error_code error;
    const auto bus = root / "sys/bus/usb/devices";
    std::vector<std::filesystem::path> paths;
    for (std::filesystem::directory_iterator i(bus, error), end; !error && i != end; i.increment(error))
        paths.push_back(i->path());
    std::sort(paths.begin(), paths.end());
    std::vector<Device> next;
    for (const auto& path : paths) {
        const auto address = path.filename().string();
        const auto vendor = readLine(path / "idVendor");
        if (vendor.empty()) continue;

        // Keep the controller and devices awake only during our host session.
        // Scope writes to USB device power controls, including its root hub.
        const auto power = path / "power/control";
        const auto current = readLine(power);
        if (current == "auto" && writeLine(power, "on"))
            powerSettings.try_emplace(power, vendor + ":" + readLine(path / "idProduct"));

        if (address.find('-') == std::string::npos) continue;
        const auto kind = readLine(path / "bDeviceClass");
        std::string type = kind == "09" ? "Hub" : "";
        for (const auto& interface : paths) {
            if (interface.filename().string().rfind(address + ":", 0) != 0) continue;
            const auto interfaceClass = readLine(interface / "bInterfaceClass");
            const auto subclass = readLine(interface / "bInterfaceSubClass");
            if (interfaceClass == "03" && readLine(interface / "bInterfaceProtocol") == "02") {
                type = "Mouse";
                break;
            }
            if (interfaceClass == "01" && (type.empty() || type == "HID" || type == "MIDI"))
                type = subclass == "03" && (type.empty() || type == "MIDI") ? "MIDI" : "Audio";
            if (interfaceClass == "03" && type.empty()) type = "HID";
        }
        auto name = readLine(path / "product");
        if (name.empty()) name = vendor + ":" + readLine(path / "idProduct");
        if (name.size() > 90) name.resize(90);
        next.push_back({address, std::move(name), type.empty() ? "USB" : std::move(type)});
    }
    inventory = std::move(next);
}

void UsbHostSession::beginReturn(Clock::time_point now, const char* result) {
    for (const auto& [path, id] : powerSettings) {
        const auto device = path.parent_path().parent_path();
        if (readLine(device / "idVendor") + ":" + readLine(device / "idProduct") == id &&
            readLine(path) == "on") writeLine(path, "auto");
    }
    powerSettings.clear();
    inventory.clear();
    if (!needsRestore) {
        state = Phase::Idle;
        message = result;
        return;
    }
    returnMessage = result;
    state = Phase::Returning;
    deadline = now + 6s;
    message = "Restoring USB device mode.";
    poll(now);
}

void UsbHostSession::stop(Clock::time_point now) {
    if (busy()) beginReturn(now, "USB Host is off.");
}

void UsbHostSession::poll(Clock::time_point now) {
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
            if (!unbind()) {
                beginReturn(now, "Could not disconnect the computer USB interface.");
                return;
            }
            state = Phase::Switching;
            hostRequested = false;
            switchAt = now + 200ms;
            deadline = now + 4s;
            message = "Starting USB Host.";
        } else {
            clearSince = {};
        }
        return;
    }
    if (link != Cable::Clear) {
        beginReturn(now, "Computer USB connection detected. Host ended.");
        return;
    }
    if (state == Phase::Switching) {
        if (now < switchAt) return;
        if (!hostRequested) {
            hostRequested = writeLine(root / mode, "host");
            if (!hostRequested) beginReturn(now, "Could not switch the USB controller.");
        } else if (readLine(root / mode) == "host") {
            state = Phase::Active;
            nextScan = now;
            message = "USB Host is on.";
        } else if (now >= deadline) {
            beginReturn(now, "The controller did not enter host mode.");
        }
    }
    if (state == Phase::Active && now >= nextScan) {
        if (readLine(root / mode) != "host") {
            beginReturn(now, "The controller left host mode.");
            return;
        }
        nextScan = now + 500ms;
        scanDevices();
    }
}
