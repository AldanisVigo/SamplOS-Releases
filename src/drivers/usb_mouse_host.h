// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <chrono>
#include <filesystem>

class UsbMouseHost {
public:
    using Clock = std::chrono::steady_clock;
    enum class Phase { Idle, Waiting, Testing, Active, Returning };

    explicit UsbMouseHost(std::filesystem::path root = "/");
    UsbMouseHost(const UsbMouseHost&) = delete;
    UsbMouseHost& operator=(const UsbMouseHost&) = delete;

    void arm(Clock::time_point);
    void stop(Clock::time_point);
    void poll(Clock::time_point, bool mouseConnected);
    Phase phase() const { return state; }
    bool busy() const { return state != Phase::Idle || needsRestore; }
    const char* status() const { return message; }

private:
    enum class Cable { Unavailable, Clear, Supplied };
    Cable cable() const;
    bool start();
    bool restore();
    bool peripheralSeen() const;
    void beginReturn(Clock::time_point, const char*);
    std::filesystem::path root;
    Phase state = Phase::Idle;
    const char* message = "Connect a USB mouse or a separately powered hub.";
    const char* returnMessage = "USB device mode restored.";
    Clock::time_point deadline {}, clearSince {}, mouseSeen {};
    bool wasBound = false, busDeviceSeen = false;
    bool needsRestore = false;
};
