// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_core/juce_core.h>
#include <atomic>
#include <memory>

namespace opensampl_plugins {

// An Internet Sharing lease for the duration of a Plugin Manager operation.
// The static USB address stays available to the remote viewer and device tools.
class UsbInternet {
public:
    explicit UsbInternet(const std::atomic<bool>& cancel);
    ~UsbInternet();

    juce::String error() const;
    juce::String address() const;
    juce::String resolveIPv4(const juce::String& host, const std::atomic<bool>& cancel) const;
private:
    struct Impl;
    std::unique_ptr<Impl> state;
};

} // namespace opensampl_plugins
