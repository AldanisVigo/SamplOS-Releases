// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_plugin_manager.h"
#include "opensampl/plugin_http.h"
#include "opensampl/plugin_uid.h"

#include <array>
#include <cstdio>
#include <map>
#include <set>

namespace opensampl_plugins {
namespace {
constexpr int maximumArchive = 128 * 1024 * 1024;
constexpr int64_t maximumExpand = 512ll * 1024 * 1024;
constexpr int maximumManifest = 65536;

bool pathValid(const juce::String& path) {
    if (path.isEmpty() || path.length() > 700 || path.startsWithChar('/') || path.contains("//") || path.containsAnyOf("\\:*?\"<>|"))
        return false;
    for (auto part : juce::StringArray::fromTokens(path, "/", "")) {
        if (part.isEmpty() || part == "." || part == ".." || part.endsWithChar(' ') ||
            part.endsWithChar('.') || part.length() > 255) return false;
        for (auto point : part) if (point < 32) return false;
    }
    return true;
}

bool isAarch64(juce::InputStream& source) {
    constexpr std::array<uint8_t, 7> elf {0x7f, 'E', 'L', 'F', 2, 1, 1};
    std::array<uint8_t, 64> header {};
    return source.read(header.data(), int(header.size())) == int(header.size()) &&
        std::equal(elf.begin(), elf.end(), header.begin()) && header[16] == 3 && header[17] == 0 &&
        header[18] == 183 && header[19] == 0;
}

bool instrument(const juce::var& manifest) {
    const auto flag = manifest.getProperty("isInstrument", {});
    return flag.isBool() ? bool(flag) : manifest.getProperty("kind", "instrument").toString().equalsIgnoreCase("instrument");
}

bool validUid(const juce::String& uid) {
    if (uid.length() != 4) return false;
    for (auto point : uid) if (point < 33 || point > 126) return false;
    return true;
}

struct StagingFolder {
    juce::File path;
    ~StagingFolder() { if (path.isDirectory()) path.deleteRecursively(); }
};

juce::File installRoot(const juce::File& card) {
    const auto root = card.getChildFile("VST2 Plugins");
    if (!card.isDirectory() || card.isSymbolicLink() || root.isSymbolicLink() || root.createDirectory().failed())
        return {};
    return root;
}
} // namespace

Reply installPackage(const juce::File& card, const Entry& entry, const juce::String& url, const std::atomic<bool>& cancel) {
    const UsbInternet usb(cancel);
    if (usb.error().isNotEmpty()) return {usb.error(), {}, 0};
    const auto root = installRoot(card);
    if (root == juce::File()) return {"Can't write to the SD card.", {}, 0};
    juce::TemporaryFile archive(root.getNonexistentChildFile(".samplos-download", ".zip"));
    const auto path = archive.getFile();
    {
        auto output = path.createOutputStream();
        if (!output || !output->openedOk()) return {"Can't write to the SD card.", {}, 0};
        const auto error = downloadHttps(url, releaseHosts(), &usb, maximumArchive,
                                         [&](const char* bytes, size_t count) { return output->write(bytes, count); }, cancel);
        if (error.isNotEmpty()) return {error, {}, 0};
        output->flush();
        if (output->getStatus().failed()) return {"Can't write to the SD card.", {}, 0};
    }
    return installArchive(card, path, entry.kind == 0, cancel);
}

Reply installArchive(const juce::File& card, const juce::File& archive, bool effect,
                     const std::atomic<bool>& cancel) {
    const auto root = installRoot(card);
    if (root == juce::File()) return {"Can't write to the SD card.", {}, 0};
    juce::ZipFile zip(archive);
    if (zip.getNumEntries() < 1 || zip.getNumEntries() > 16000)
        return {"Invalid or unsupported release ZIP.", {}, 0};

    std::map<juce::String, const juce::ZipFile::ZipEntry*> files;
    std::set<juce::String> foldedPaths;
    int64_t total = 0;
    for (int index = 0; index < zip.getNumEntries(); ++index) {
        const auto* entry = zip.getEntry(index);
        const bool directory = entry->filename.endsWithChar('/');
        const auto path = directory ? entry->filename.dropLastCharacters(1) : entry->filename;
        const auto mode = (entry->externalFileAttributes >> 16) & 0170000u;
        if (!pathValid(path) || entry->isSymbolicLink || (mode && mode != (directory ? 0040000u : 0100000u)) ||
            entry->uncompressedSize < 0 || entry->uncompressedSize > maximumExpand - total)
            return {"The release ZIP contains unsafe or oversized entries.", {}, 0};
        total += entry->uncompressedSize;
        if (!directory && !path.startsWith("__MACOSX/")) {
            if (!foldedPaths.insert(path.toLowerCase()).second) return {"Duplicate release paths.", {}, 0};
            files.emplace(path, entry);
        }
    }

    std::set<juce::String> ids;
    for (const auto& folder : root.findChildFiles(juce::File::findDirectories, false)) {
        const auto manifest = folder.getChildFile("plugin.json");
        if (folder.isSymbolicLink() || manifest.isSymbolicLink() || !manifest.existsAsFile() ||
            manifest.getSize() > maximumManifest) continue;
        const auto json = juce::JSON::parse(manifest);
        if (json.isObject() && instrument(json) != effect) ids.insert(json.getProperty("uid", {}).toString());
    }

    StagingFolder staging {root.getNonexistentChildFile(".samplos-install", "")};
    if (staging.path.createDirectory().failed()) return {"Can't create temporary install folder.", {}, 0};
    Reply result;
    bool compatible = false;
    std::vector<juce::String> publishedPrefixes;
    for (const auto& [path, zipEntry] : files) {
        if (cancel.load()) return {"Install cancelled.", {}, result.installed};
        const bool flat = path == "plugin.json";
        if ((!flat && !path.endsWith("/plugin.json")) || zipEntry->uncompressedSize > maximumManifest) continue;
        const auto prefix = flat ? juce::String() : path.upToLastOccurrenceOf("/", true, false);
        const auto parts = juce::StringArray::fromTokens(prefix.dropLastCharacters(1), "/", "");
        if (std::any_of(parts.begin(), parts.end(), [](const auto& part) {
            return part.startsWithChar('.') || part.equalsIgnoreCase("source") || part.equalsIgnoreCase("src") ||
                part.equalsIgnoreCase("examples") || part.equalsIgnoreCase("templates");
        }) || std::any_of(publishedPrefixes.begin(), publishedPrefixes.end(), [&](const auto& parent) {
            return prefix.startsWith(parent);
        })) continue;
        auto stream = std::unique_ptr<juce::InputStream>(zip.createStreamForEntry(*zipEntry));
        if (!stream) continue;
        juce::MemoryBlock manifestBytes;
        stream->readIntoMemoryBlock(manifestBytes, maximumManifest + 1);
        if (manifestBytes.getSize() != size_t(zipEntry->uncompressedSize)) continue;
        const auto manifest = juce::JSON::parse(manifestBytes.toString());
        const auto* object = manifest.getDynamicObject();
        if (!object || instrument(manifest) == effect) continue;
        const auto kind = manifest.getProperty("kind", {}).toString();
        const auto format = manifest.getProperty("format", "vst2").toString();
        if (!format.equalsIgnoreCase("vst2") ||
            (kind.isNotEmpty() && !kind.equalsIgnoreCase("effect") && !kind.equalsIgnoreCase("instrument"))) continue;
        const auto uid = normalizeUid(manifest.getProperty("uid", {}).toString());
        if (!validUid(uid)) continue;
        const auto name = manifest.getProperty("name", {}).toString().trim();
        const auto binary = manifest.getProperty(object->hasProperty("file64") || object->hasProperty("file32")
                                                    ? "file64" : "file", {}).toString();
        if (name.isEmpty() || !pathValid(binary)) continue;
        const auto elf = files.find(prefix + binary);
        if (elf == files.end()) continue;
        auto executable = std::unique_ptr<juce::InputStream>(zip.createStreamForEntry(*elf->second));
        if (!executable || !isAarch64(*executable)) continue;
        compatible = true;
        const auto folder = flat ? juce::File::createLegalFileName(name).substring(0, 90) +
            " [" + juce::String::toHexString(uid.toRawUTF8(), 4, 0) + "]" : parts[parts.size() - 1];
        if (!pathValid(folder) || folder.startsWithChar('.')) continue;
        const auto target = root.getChildFile(folder);
        if (ids.count(uid) || target.exists() || target.isSymbolicLink()) continue;
        const auto prepared = staging.path.getChildFile(folder);
        for (auto resource = files.lower_bound(prefix); resource != files.end() && resource->first.startsWith(prefix); ++resource) {
            if (cancel.load()) return {"Install cancelled.", {}, result.installed};
            const auto file = prepared.getChildFile(resource->first.substring(prefix.length()));
            if (file.getParentDirectory().createDirectory().failed()) return {"Can't write plug-in resources.", {}, result.installed};
            auto input = std::unique_ptr<juce::InputStream>(zip.createStreamForEntry(*resource->second));
            auto output = file.createOutputStream();
            const auto length = resource->second->uncompressedSize;
            if (!input || !output || output->writeFromInputStream(*input, length + 1) != length)
                return {"Incomplete plug-in resource.", {}, result.installed};
            output->flush();
            if (output->getStatus().failed()) return {"Can't finish copying plug-in resources.", {}, result.installed};
        }
        if (target.exists() || target.isSymbolicLink() ||
            std::rename(prepared.getFullPathName().toRawUTF8(), target.getFullPathName().toRawUTF8()) != 0)
            return {"Could not publish the plug-in folder.", {}, result.installed};
        publishedPrefixes.push_back(prefix);
        ids.insert(uid);
        ++result.installed;
    }
    if (!result.installed)
        result.error = compatible ? "Already installed or the folder already exists." : "No compatible MPC ARM64 bundle in this ZIP.";
    return result;
}

} // namespace opensampl_plugins
