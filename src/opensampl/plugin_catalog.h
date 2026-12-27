// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "opensampl/opensampl_plugin_manager.h"

namespace opensampl_plugins {

juce::Array<juce::var> catalogEntries(const juce::var& feed);
juce::Array<juce::var> packageOptions(const Entry& entry, const juce::var& releaseAssets = {});

} // namespace opensampl_plugins
