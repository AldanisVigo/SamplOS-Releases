// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <CoreFoundation/CFNumber.h>
#include <IOKit/IOKitLib.h>

namespace studio {
inline bool mpcUsbAttached() {
    const auto match = IOServiceMatching("IOUSBHostDevice");
    if (!match) return false;
    io_iterator_t devices = IO_OBJECT_NULL;
    if (IOServiceGetMatchingServices(kIOMainPortDefault, match, &devices) != KERN_SUCCESS)
        return false;
    bool attached = false;
    while (const auto device = IOIteratorNext(devices)) {
        const auto product = IORegistryEntryCreateCFProperty(
            device, CFSTR("USB Product Name"), kCFAllocatorDefault, 0);
        const auto vendor = IORegistryEntryCreateCFProperty(
            device, CFSTR("idVendor"), kCFAllocatorDefault, 0);
        int vendorId = 0;
        if (vendor && CFGetTypeID(vendor) == CFNumberGetTypeID())
            CFNumberGetValue(static_cast<CFNumberRef>(vendor), kCFNumberIntType, &vendorId);
        attached = vendorId == 2536 && product && CFGetTypeID(product) == CFStringGetTypeID() &&
                   CFStringCompare(static_cast<CFStringRef>(product), CFSTR("MPC Sample"), 0)
                       == kCFCompareEqualTo;
        if (product) CFRelease(product);
        if (vendor) CFRelease(vendor);
        IOObjectRelease(device);
        if (attached) break;
    }
    IOObjectRelease(devices);
    return attached;
}

inline juce::File sdProjects() {
    return juce::File("/Volumes/OPENSAMPLOS/OpenSampl/Projects");
}

inline std::optional<TransportCommandType> midiTransport(const juce::MidiMessage& message) {
    if (message.isMidiStart()) return TransportCommandType::Play;
    if (message.isMidiContinue()) return TransportCommandType::Play;
    if (message.isMidiStop()) return TransportCommandType::Stop;
    if (message.isMidiMachineControlMessage()) {
        switch (message.getMidiMachineControlCommand()) {
            case juce::MidiMessage::mmc_stop: return TransportCommandType::Stop;
            case juce::MidiMessage::mmc_play:
            case juce::MidiMessage::mmc_deferredplay: return TransportCommandType::Play;
            default: break;
        }
    }
    return {};
}
}
