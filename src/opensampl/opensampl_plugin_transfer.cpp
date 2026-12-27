// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_plugin_manager.h"

#include <arpa/inet.h>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <fcntl.h>
#include <map>
#include <poll.h>
#include <set>
#include <sys/socket.h>
#include <unistd.h>

namespace opensampl_plugins {
namespace {
using namespace std::chrono;
using Clock = steady_clock;
constexpr int maximumCatalog = 768 * 1024;
constexpr int maximumArchive = 128 * 1024 * 1024;
constexpr int64_t maximumExpand = 512ll * 1024 * 1024;
constexpr int maximumManifest = 65536;
constexpr int relayPort = 8088;
constexpr auto relayAddress = "192.168.155.1";

struct Socket {
    explicit Socket(int value = -1) : fd(value) {
        if (fd >= 0) {
            fcntl(fd, F_SETFD, FD_CLOEXEC);
#if defined(SO_NOSIGPIPE)
            const int yes = 1;
            setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof(yes));
#endif
        }
    }
    ~Socket() { if (fd >= 0) close(fd); }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
    int fd;
};

bool ready(int fd, Clock::time_point deadline, const std::atomic<bool>& cancel) {
    while (!cancel.load() && Clock::now() < deadline) {
        pollfd event {fd, POLLIN, 0};
        if (poll(&event, 1, 150) > 0) return (event.revents & POLLIN) != 0;
    }
    return false;
}

using Sink = std::function<bool(const char*, int)>;
juce::String receive(const juce::String& command, int limit, const Sink& sink,
                     const std::atomic<bool>& cancel) {
    Socket listener(socket(AF_INET, SOCK_STREAM, 0));
    if (listener.fd < 0) return "USB network unavailable.";
    const int reuse = 1;
    setsockopt(listener.fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    sockaddr_in address {};
    address.sin_family = AF_INET;
    address.sin_port = htons(relayPort);
    inet_pton(AF_INET, relayAddress, &address.sin_addr);
    if (bind(listener.fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) || listen(listener.fd, 1))
        return "Connect the MPC USB network first.";
    if (!ready(listener.fd, Clock::now() + seconds(8), cancel))
        return "Start the Sample Mods relay on your computer.";
    Socket peer(accept(listener.fd, nullptr, nullptr));
    if (peer.fd < 0) return "Could not connect to the USB relay.";
#if defined(MSG_NOSIGNAL)
    constexpr int sendFlags = MSG_NOSIGNAL;
#else
    constexpr int sendFlags = 0;
#endif
    const auto request = (command + "\n").toStdString();
    if (send(peer.fd, request.data(), request.size(), sendFlags) != ssize_t(request.size()))
        return "USB relay disconnected.";

    const auto deadline = Clock::now() + seconds(150);
    std::string header;
    for (char ch = 0; header.size() < 32; header += ch) {
        if (!ready(peer.fd, deadline, cancel) || recv(peer.fd, &ch, 1, 0) != 1)
            return "USB relay timed out or disconnected.";
        if (ch == '\n') break;
    }
    const bool error = header.compare(0, 4, "ERR ") == 0;
    const unsigned prefix = error ? 4 : 3;
    if (header.size() <= prefix || (!error && header.compare(0, prefix, "OK ") != 0))
        return "Invalid USB relay response.";
    int left = 0;
    const auto end = header.data() + header.size();
    const auto parsed = std::from_chars(header.data() + prefix, end, left);
    if (parsed.ec != std::errc() || parsed.ptr != end || left < 0 || left > (error ? 500 : limit))
        return "USB relay response is too large or invalid.";
    std::array<char, 32768> bytes {};
    juce::MemoryBlock failure;
    while (left > 0) {
        if (!ready(peer.fd, deadline, cancel)) return "USB transfer interrupted.";
        const int got = int(recv(peer.fd, bytes.data(), size_t(std::min(left, int(bytes.size()))), 0));
        if (got <= 0) return "USB transfer interrupted.";
        if (error) failure.append(bytes.data(), size_t(got));
        else if (!sink(bytes.data(), got)) return "Can't write to the SD card.";
        left -= got;
    }
    return error ? "Relay: " + failure.toString() : juce::String();
}

Reply query(const juce::String& command, int limit, const std::atomic<bool>& cancel) {
    Reply reply;
    juce::MemoryBlock bytes;
    reply.error = receive(command, limit, [&](const char* data, int count) {
        bytes.append(data, size_t(count));
        return true;
    }, cancel);
    if (reply.error.isEmpty()) {
        const auto parsed = juce::JSON::parse(bytes.toString(), reply.data);
        if (parsed.failed() || !reply.data.isArray()) reply.error = "Invalid Sample Mods list.";
    }
    return reply;
}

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

Reply fetchCatalog(const std::atomic<bool>& cancel) {
    return query("CATALOG", maximumCatalog, cancel);
}

Reply fetchPackages(const juce::String& id, const std::atomic<bool>& cancel) {
    return query("PACKAGES " + id, 32768, cancel);
}

Reply installPackage(const juce::File& card, const Entry& entry, int index, const std::atomic<bool>& cancel) {
    const auto root = installRoot(card);
    if (root == juce::File()) return {"Can't write to the SD card.", {}, 0};
    juce::TemporaryFile archive(root.getNonexistentChildFile(".samplos-download", ".zip"));
    const auto path = archive.getFile();
    {
        auto output = path.createOutputStream();
        if (!output || !output->openedOk()) return {"Can't write to the SD card.", {}, 0};
        const auto error = receive("INSTALL " + entry.id + " " + juce::String(index), maximumArchive,
                                   [&](const char* bytes, int count) { return output->write(bytes, size_t(count)); }, cancel);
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
        const auto uid = manifest.getProperty("uid", {}).toString();
        const auto name = manifest.getProperty("name", {}).toString().trim();
        const auto binary = manifest.getProperty(object->hasProperty("file64") || object->hasProperty("file32")
                                                    ? "file64" : "file", {}).toString();
        if (!validUid(uid) || name.isEmpty() || !pathValid(binary)) continue;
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
