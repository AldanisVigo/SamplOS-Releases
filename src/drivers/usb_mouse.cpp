// SPDX-License-Identifier: AGPL-3.0-only
#include "drivers/usb_mouse.h"

#include <cerrno>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <utility>

namespace {
template <size_t N>
bool supports(const std::array<unsigned char, N>& bits, unsigned code) {
    return (bits[code / 8] & (1u << (code % 8))) != 0;
}
}

UsbMouse::UsbMouse(std::filesystem::path devices) : devices(std::move(devices)) {}

UsbMouse::~UsbMouse() {
    if (fd >= 0) close(fd);
}

void UsbMouse::discover() {
    retry = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    std::error_code error;
    std::filesystem::directory_iterator entry(devices, error), end;
    for (; !error && entry != end; entry.increment(error)) {
        if (entry->path().filename().string().rfind("event", 0) != 0) continue;
        const int candidate = open(entry->path().c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (candidate < 0) continue;
        input_id id {};
        std::array<unsigned char, REL_MAX / 8 + 1> relative {};
        std::array<unsigned char, KEY_MAX / 8 + 1> keys {};
        if (ioctl(candidate, EVIOCGID, &id) == 0 && id.bustype == BUS_USB &&
            ioctl(candidate, EVIOCGBIT(EV_REL, relative.size()), relative.data()) > 0 &&
            ioctl(candidate, EVIOCGBIT(EV_KEY, keys.size()), keys.data()) > 0 &&
            supports(relative, REL_X) && supports(relative, REL_Y) && supports(keys, BTN_LEFT)) {
            fd = candidate;
            syncing = false;
            return;
        }
        close(candidate);
    }
}

UsbMouse::Poll UsbMouse::poll() {
    Poll result;
    if (fd < 0 && std::chrono::steady_clock::now() >= retry) discover();
    if (fd < 0) return result;
    result.connected = true;

    std::array<input_event, 64> input {};
    const auto bytes = read(fd, input.data(), sizeof(input));
    if (bytes < 0 && (errno == EAGAIN || errno == EINTR)) return result;
    if (bytes <= 0) {
        close(fd);
        fd = -1;
        retry = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        result.connected = false;
        return result;
    }

    for (size_t i = 0; i < size_t(bytes) / sizeof(input_event); ++i) {
        const auto& event = input[i];
        const auto emit = [&](Kind kind) { result.events[result.count++] = {kind, event.value}; };
        if (event.type == EV_SYN && event.code == SYN_DROPPED) {
            syncing = true;
            emit(Kind::Cancel);
        } else if (event.type == EV_SYN && event.code == SYN_REPORT) {
            syncing = false;
            emit(Kind::Sync);
        } else if (!syncing && event.type == EV_REL) {
            if (event.code == REL_X) emit(Kind::MoveX);
            else if (event.code == REL_Y) emit(Kind::MoveY);
            else if (event.code == REL_WHEEL) emit(Kind::Wheel);
        } else if (!syncing && event.type == EV_KEY && event.code == BTN_LEFT && event.value != 2) {
            emit(Kind::Left);
        }
    }
    return result;
}
