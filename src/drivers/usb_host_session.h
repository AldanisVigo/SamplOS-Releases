// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <chrono>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

class UsbHostSession {
public:
    using Clock = std::chrono::steady_clock;
    enum class Phase { Idle, Waiting, Switching, Active, Returning };
    struct Device {
        std::string address;
        std::string name;
        std::string type;
        bool operator==(const Device& other) const {
            return address == other.address && name == other.name && type == other.type;
        }
    };

    explicit UsbHostSession(std::filesystem::path root = "/");
    UsbHostSession(const UsbHostSession&) = delete;
    UsbHostSession& operator=(const UsbHostSession&) = delete;

    void arm(Clock::time_point);
    void stop(Clock::time_point);
    void poll(Clock::time_point);
    Phase phase() const { return state; }
    bool busy() const { return state != Phase::Idle || needsRestore; }
    const char* status() const { return message; }
    const std::vector<Device>& devices() const { return inventory; }

private:
    enum class Cable { Unavailable, Clear, Computer };
    Cable cable() const;
    bool unbind();
    bool restore();
    void scanDevices();
    void beginReturn(Clock::time_point, const char*);
    std::filesystem::path root;
    Phase state = Phase::Idle;
    const char* message = "Connect a peripheral through a powered hub.";
    const char* returnMessage = "USB device mode restored.";
    Clock::time_point deadline {}, clearSince {}, switchAt {}, nextScan {};
    bool wasBound = false, needsRestore = false, hostRequested = false;
    std::vector<Device> inventory;
    std::map<std::filesystem::path, std::string> powerSettings;
};
