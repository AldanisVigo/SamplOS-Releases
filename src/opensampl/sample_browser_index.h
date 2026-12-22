// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "opensampl/sample_browser_files.h"
#include <array>

namespace opensampl_browser {

inline juce::File sampleIndexFile(const juce::File& root) {
    return root.getChildFile("SamplOS/Cache/sample-index.bin");
}

// Stream a compact catalog instead of retaining an additional list of every audio file
// in RAM. Directory stamps track additions, renames and removals, and XPM types
// are checked by the normal search code only for matching names.
inline constexpr int sampleIndexVersion = 0x53424902;
inline constexpr juce::int64 sampleIndexBytes = 32 * 1024 * 1024;
inline constexpr size_t sampleIndexPathBytes = 4096;

inline juce::int64 sampleDirectoryStamp(const juce::File& directory, const juce::File& root,
                                       const std::atomic<bool>& cancel) {
    if (directory != root) return directory.getLastModificationTime().toMilliseconds();
    // FAT's root directory can have an artificial modification time. Inspect
    // just the root's direct entries so newly copied top-level folders are seen.
    juce::uint64 stamp = 0;
    for (const auto& entry : juce::RangedDirectoryIterator(root, false, "*",
            juce::File::findFilesAndDirectories, juce::File::FollowSymlinks::no)) {
        if (cancel.load(std::memory_order_relaxed)) break;
        const auto file = entry.getFile();
        const auto name = file.getFileName();
        if (!name.startsWithChar('.')) {
            const auto type = file.isSymbolicLink() ? "L" : entry.isDirectory() ? "D" : "F";
            stamp += juce::uint64((type + name).hashCode64());
        }
    }
    return juce::int64(stamp);
}

template <typename Visit>
bool readSampleIndex(const juce::File& root, const std::atomic<bool>& cancel, Visit&& visit) {
    const auto cache = sampleIndexFile(root);
    const auto directory = cache.getParentDirectory();
    if (!withinSource(cache, root)) return false;
    juce::FileInputStream source(cache);
    const auto length = source.getTotalLength();
    if (!source.openedOk() || length > sampleIndexBytes) return false;
    juce::BufferedInputStream input(source, 64 * 1024);
    if (input.readInt() != sampleIndexVersion) return false;
    bool sawRoot = false;
    std::array<char, sampleIndexPathBytes> bytes;
    while (input.getPosition() < length && !cancel.load(std::memory_order_relaxed)) {
        const auto type = input.readByte();
        if (type == 'E') return sawRoot && input.getPosition() == length;
        if (type != 'D' && type != 'F') return false;
        const int size = input.readInt();
        if (size <= 0 || size > int(bytes.size()) || input.read(bytes.data(), size) != size ||
            !juce::CharPointer_UTF8::isValidString(bytes.data(), size))
            return false;
        const auto relative = juce::String::fromUTF8(bytes.data(), size);
        if (relative.getNumBytesAsUTF8() != size_t(size) || juce::File::isAbsolutePath(relative)) return false;
        const auto file = relative == "." ? root : root.getChildFile(relative);
        if (!sawRoot) {
            if (type != 'D' || file != root) return false;
            sawRoot = true;
        } else if (!file.isAChildOf(root) || file == directory || file.isAChildOf(directory)) return false;
        if (type == 'D') {
            if (length - input.getPosition() < 8) return false;
            const auto modified = input.readInt64();
            if (!file.isDirectory() || !withinSource(file, root) ||
                sampleDirectoryStamp(file, root, cancel) != modified) return false;
        } else {
            if ((!file.hasFileExtension("wav;mp3;xpm") || file.getFileName().endsWithIgnoreCase(".xpm.wav")) ||
                !visit(file)) return false;
        }
    }
    return false;
}

template <typename Visit>
void scanSampleIndex(const juce::File& root, const std::atomic<bool>& cancel, Visit&& visit) {
    const auto cache = sampleIndexFile(root);
    const auto directory = cache.getParentDirectory();
    // Create the cache directory before recording any directory stamps. The
    // scanner then excludes it, so replacing the cache never invalidates itself.
    const bool writable = withinSource(cache, root) && directory.createDirectory().wasOk();
    juce::TemporaryFile temporary(cache);
    std::unique_ptr<juce::FileOutputStream> output;
    if (writable) {
        output = std::make_unique<juce::FileOutputStream>(temporary.getFile());
        if (!output->openedOk() || !output->writeInt(sampleIndexVersion)) output.reset();
    }
    const auto prefixLength = root.getFullPathName().trimCharactersAtEnd(juce::File::getSeparatorString()).length() + 1;
    const auto record = [&](char type, const juce::File& file) {
        if (!output) return;
        const auto relative = file == root ? juce::String(".") : file.getFullPathName().substring(prefixLength);
        const auto size = relative.getNumBytesAsUTF8();
        if (size == 0 || size > sampleIndexPathBytes || output->getPosition() + juce::int64(size) + 14 > sampleIndexBytes ||
            !output->writeByte(type) || !output->writeInt(int(size)) || !output->write(relative.toRawUTF8(), size_t(size)) ||
            (type == 'D' && !output->writeInt64(sampleDirectoryStamp(file, root, cancel)))) output.reset();
    };
    const bool complete = visitSamples(root, cancel, false, [&](const auto& entry) {
        const auto file = entry.getFile();
        record('F', file);
        return visit(file);
    }, true, [&](const auto& folder) {
        if (folder == directory) return false;
        record('D', folder);
        return true;
    });
    if (!output || !complete || cancel.load(std::memory_order_relaxed) || !output->writeByte('E')) return;
    output->flush();
    const bool saved = output->getStatus().wasOk();
    output.reset();
    if (saved && !cancel.load(std::memory_order_relaxed) && withinSource(cache, root))
        temporary.overwriteTargetFileWithTemporary();
}

} // namespace opensampl_browser
