// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_core/juce_core.h>
#include <atomic>
#include <future>
#include <vector>

namespace opensampl_plugins {

struct Entry {
    juce::String id, name, maker, description, version, hosts;
    int kind = 0;
    bool canInstall = false;
    juce::var release;
};

struct Reply {
    juce::String error;
    juce::var data;
    size_t installed = 0;
};

Reply fetchCatalog(const std::atomic<bool>& cancel);
Reply fetchPackages(const Entry& entry, const std::atomic<bool>& cancel);
Reply installPackage(const juce::File& card, const Entry&, const juce::String& url, const std::atomic<bool>& cancel);
Reply installArchive(const juce::File& card, const juce::File& archive, bool effect, const std::atomic<bool>& cancel);

} // namespace opensampl_plugins
