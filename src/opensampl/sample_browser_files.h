// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <juce_core/juce_core.h>
#include <atomic>
#include <functional>

namespace opensampl_browser {
inline bool supportedAudio(const juce::File& file) {
    return file.hasFileExtension("wav;mp3");
}
inline bool browserAudio(const juce::File& file) {
    return file.existsAsFile() && opensampl_browser::supportedAudio(file);
}

inline bool browserWithin(const juce::File& path, const juce::File& root) {
    return path == root || path.isAChildOf(root);
}

inline bool withinSource(const juce::File& file, const juce::File& root) {
    if (root == juce::File() || (file != root && !file.isAChildOf(root))) return false;
    for (auto path = file; path != root; path = path.getParentDirectory())
        if (path.isSymbolicLink()) return false;
    return !root.isSymbolicLink();
}

template <typename Visit>
bool visitSamples(const juce::File& directory, const std::atomic<bool>& cancel, bool skipProjectData,
                  Visit&& visit, bool includePrograms = false,
                  const std::function<bool(const juce::File&)>& enterDirectory = {}) {
    const auto walk = [&](const auto& descend, const juce::File& folder) -> bool {
        if (cancel.load(std::memory_order_relaxed)) return false;
        if (enterDirectory && !enterDirectory(folder)) return true;
        for (const auto& entry : juce::RangedDirectoryIterator(folder, false, "*",
                juce::File::findFilesAndDirectories, juce::File::FollowSymlinks::no)) {
            if (cancel.load(std::memory_order_relaxed)) return false;
            const auto file = entry.getFile();
            if (file.isSymbolicLink()) continue;
            const auto name = file.getFileName();
            if (name.startsWithChar('.')) continue;
            if (entry.isDirectory()) {
                if (name.equalsIgnoreCase("[Previews]") || name.equalsIgnoreCase("Previews") ||
                    name.equalsIgnoreCase("autorun") ||
                    (skipProjectData && name.endsWithIgnoreCase("_[ProjectData]"))) continue;
                if (!descend(descend, file)) return false;
            } else if (((supportedAudio(file) && !name.endsWithIgnoreCase(".xpm.wav")) ||
                        (includePrograms && file.hasFileExtension("xpm"))) && !visit(entry)) return false;
        }
        return true;
    };
    return walk(walk, directory);
}
}
