// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <filesystem>

class UsbMouse {
public:
    enum class Kind { MoveX, MoveY, Wheel, Left, Sync, Cancel };
    struct Event { Kind kind; int value; };
    struct Poll {
        std::array<Event, 64> events {};
        size_t count = 0;
        bool connected = false;
    };

    explicit UsbMouse(std::filesystem::path devices = "/dev/input");
    ~UsbMouse();
    UsbMouse(const UsbMouse&) = delete;
    UsbMouse& operator=(const UsbMouse&) = delete;
    Poll poll();

private:
    std::filesystem::path devices;
    int fd = -1;
    bool syncing = true;
    std::chrono::steady_clock::time_point retry {};
    void discover();
};
