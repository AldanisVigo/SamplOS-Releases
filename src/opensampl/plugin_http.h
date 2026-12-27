// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "opensampl/usb_internet.h"
#include <functional>

namespace opensampl_plugins {

using HttpSink = std::function<bool(const char*, size_t)>;

const juce::StringArray& releaseHosts();
juce::String httpsHost(const juce::String& url);
juce::String downloadHttps(const juce::String& url, const juce::StringArray& allowedHosts,
                            const UsbInternet* usb, size_t limit, const HttpSink& sink,
                            const std::atomic<bool>& cancel);

} // namespace opensampl_plugins
