// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_graphics/juce_graphics.h>
#include <atomic>

namespace opensampl_plugins {

juce::StringArray artworkUrls(const juce::var& listing);
juce::Image fetchArtwork(const juce::String& url, const std::atomic<bool>& cancel);
juce::Image decodeArtwork(const juce::MemoryBlock& bytes);

} // namespace opensampl_plugins
