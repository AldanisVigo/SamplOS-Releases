"""Exercise the USB role state machine against temporary files, never live sysfs."""

import os
from pathlib import Path
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]


class UsbHostSessionTests(unittest.TestCase):
    def test_cable_guard_inventory_power_and_restore(self):
        with tempfile.TemporaryDirectory() as work:
            binary = Path(work) / "usb-host"
            subprocess.run(
                [os.environ.get("CXX", "c++"), "-std=c++17", "-Isrc",
                 "src/drivers/usb_host_session.cpp", "-x", "c++", "-", "-o", str(binary)],
                cwd=ROOT, text=True, check=True, input=r'''
#include "drivers/usb_host_session.h"
#include <cassert>
#include <fstream>
#include <string>

int main(int argc, char** argv) {
    using namespace std::chrono_literals;
    using Phase = UsbHostSession::Phase;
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
    UsbHostSession host(root);
    const auto now = UsbHostSession::Clock::time_point{1s};

    host.arm(now);
    host.poll(now + 5s);
    assert(host.phase() == Phase::Waiting && read(mode) == "device");
    put(ext, "USB=0\nCDP=1");
    host.poll(now + 10s);
    assert(host.phase() == Phase::Waiting && read(mode) == "device");

    // A dedicated charging source has no host data connection.
    put(ext, "USB=0\nSDP=0\nCDP=0\nDCP=1");
    host.poll(now + 11s);
    host.poll(now + 12s);
    assert(host.phase() == Phase::Switching && read(mode) == "device");
    assert(read(udc).empty() && read(recovery) == "bound");
    host.poll(now + 12100ms);
    assert(read(mode) == "device");
    host.poll(now + 13s);
    host.poll(now + 14s);
    assert(host.phase() == Phase::Active && read(mode) == "host" && host.devices().empty());

    put("sys/bus/usb/devices/usb1/idVendor", "1d6b");
    put("sys/bus/usb/devices/usb1/idProduct", "0002");
    put("sys/bus/usb/devices/usb1/power/control", "auto");
    put("sys/bus/usb/devices/1-1/idVendor", "1234");
    put("sys/bus/usb/devices/1-1/bDeviceClass", "09");
    put("sys/bus/usb/devices/1-1.1/idVendor", "4321");
    put("sys/bus/usb/devices/1-1.1/product", "Mouse For Test");
    put("sys/bus/usb/devices/1-1.1:1.0/bInterfaceClass", "03");
    put("sys/bus/usb/devices/1-1.1:1.0/bInterfaceProtocol", "02");
    put("sys/bus/usb/devices/1-1.2/idVendor", "4321");
    put("sys/bus/usb/devices/1-1.2/product", "Interface For Test");
    put("sys/bus/usb/devices/1-1.2:1.0/bInterfaceClass", "01");
    put("sys/bus/usb/devices/1-1.2:1.0/bInterfaceSubClass", "02");
    host.poll(now + 60s);
    assert(host.phase() == Phase::Active && host.devices().size() == 3);
    assert(host.devices()[0].type == "Hub" && host.devices()[1].type == "Mouse" &&
           host.devices()[2].type == "Audio");
    assert(read("sys/bus/usb/devices/usb1/power/control") == "on");

    put(ext, "USB=1\nSDP=1");
    host.poll(now + 61s);
    assert(host.phase() == Phase::Returning);
    host.poll(now + 62s);
    assert(host.phase() == Phase::Idle && read(mode) == "device");
    assert(read(udc) == "fcc00000.usb" && !std::filesystem::exists(root / recovery));
    assert(host.devices().empty() && read("sys/bus/usb/devices/usb1/power/control") == "auto");

    host.arm(now + 63s);
    host.stop(now + 64s);
    assert(host.phase() == Phase::Idle && read(mode) == "device");
}
''')
            subprocess.run([binary, work], check=True)


if __name__ == "__main__":
    unittest.main()
