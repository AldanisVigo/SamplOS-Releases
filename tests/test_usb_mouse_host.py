"""Exercise the USB role state machine against temporary files, never live sysfs."""

import os
from pathlib import Path
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]


class UsbMouseHostTests(unittest.TestCase):
    def test_cable_guard_timeout_mouse_and_restore(self):
        with tempfile.TemporaryDirectory() as work:
            binary = Path(work) / "usb-host"
            subprocess.run(
                [os.environ.get("CXX", "c++"), "-std=c++17", "-Isrc",
                 "src/drivers/usb_mouse_host.cpp", "-x", "c++", "-", "-o", str(binary)],
                cwd=ROOT, text=True, check=True, input=r'''
#include "drivers/usb_mouse_host.h"
#include <cassert>
#include <fstream>
#include <string>

int main(int argc, char** argv) {
    using namespace std::chrono_literals;
    using Phase = UsbMouseHost::Phase;
    assert(argc == 2);
    const std::filesystem::path root = argv[1];
    const auto put = [&](const char* path, const char* data) {
        const auto file = root / path;
        std::filesystem::create_directories(file.parent_path());
        std::ofstream(file) << data << '\n';
    };
    const auto read = [&](const char* path) {
        std::ifstream in(root / path);
        std::string line;
        std::getline(in, line);
        return line;
    };
    constexpr const char* mode = "sys/kernel/debug/usb/fcc00000.usb/mode";
    constexpr const char* ext = "sys/class/extcon/extcon0/state";
    constexpr const char* udc = "sys/kernel/config/usb_gadget/ac50/UDC";
    constexpr const char* recovery = "run/sample-base-usb-mouse-host";
    std::filesystem::create_directories(root / "run");
    std::filesystem::create_directories(root / "sys/class/udc/fcc00000.usb");
    put(mode, "device");
    put(udc, "fcc00000.usb");
    put(ext, "USB=1\nSDP=1");
    UsbMouseHost host(root);
    const auto now = UsbMouseHost::Clock::time_point{1s};

    host.arm(now);
    host.poll(now + 5s, false);
    assert(host.phase() == Phase::Waiting && read(mode) == "device");
    put(ext, "USB=0\nDCP=1");
    host.poll(now + 10s, false);
    assert(host.phase() == Phase::Waiting && read(mode) == "device");

    put(ext, "USB=0\nDCP=0");
    host.poll(now + 11s, false);
    host.poll(now + 12s, false);
    assert(host.phase() == Phase::Testing && read(mode) == "host");
    assert(read(udc).empty() && read(recovery) == "bound");

    put("sys/bus/usb/devices/1-1/idVendor", "1234");
    host.poll(now + 37s, false);
    assert(host.phase() == Phase::Returning);
    host.poll(now + 38s, false);
    assert(host.phase() == Phase::Idle && read(mode) == "device");
    assert(read(udc) == "fcc00000.usb" && !std::filesystem::exists(root / recovery));
    assert(std::string(host.status()).find("USB device detected") == 0);

    host.arm(now + 39s);
    host.poll(now + 39s, false);
    host.poll(now + 40s, false);
    host.poll(now + 41s, true);
    assert(host.phase() == Phase::Active);
    host.poll(now + 42s, false);
    assert(host.phase() == Phase::Active);
    host.poll(now + 44s, false);
    host.poll(now + 45s, false);
    assert(host.phase() == Phase::Idle && read(mode) == "device");

    host.arm(now + 46s);
    host.poll(now + 46s, false);
    host.poll(now + 47s, false);
    assert(host.phase() == Phase::Testing);
    put(ext, "USB=1\nSDP=1");
    host.poll(now + 48s, true);
    host.poll(now + 49s, false);
    assert(host.phase() == Phase::Idle && read(mode) == "device");
    assert(read(udc) == "fcc00000.usb");

    host.arm(now + 50s);
    host.stop(now + 51s);
    assert(host.phase() == Phase::Idle && read(mode) == "device");
}
''')
            subprocess.run([binary, work], check=True)


if __name__ == "__main__":
    unittest.main()
