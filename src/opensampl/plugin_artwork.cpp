// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/plugin_artwork.h"
#include "opensampl/plugin_http.h"
#include <cstring>

namespace opensampl_plugins {
namespace {

constexpr size_t artworkLimit = 768 * 1024;
constexpr int maximumDimension = 1920;

juce::String artworkUrl(const juce::String& path) {
    if (!path.startsWith("media/") || !path.endsWithIgnoreCase(".webp") || path.length() > 240 ||
        path.contains("//") || !path.containsOnly("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/_.-"))
        return {};
    for (const auto& part : juce::StringArray::fromTokens(path, "/", ""))
        if (part == "." || part == "..") return {};
    return "https://samplemods.com/" + path;
}

std::pair<int, int> canvasSize(const juce::MemoryBlock& bytes) {
    const auto size = bytes.getSize();
    const auto* data = static_cast<const uint8_t*>(bytes.getData());
    if (size < 25 || std::memcmp(data, "RIFF", 4) || std::memcmp(data + 8, "WEBP", 4)) return {};
    const auto u24 = [](const uint8_t* p) { return int(p[0]) | int(p[1]) << 8 | int(p[2]) << 16; };
    if (size >= 30 && !std::memcmp(data + 12, "VP8X", 4)) {
        if ((data[20] & 2) != 0) return {}; // Preview stills only.
        return {1 + u24(data + 24), 1 + u24(data + 27)};
    }
    if (!std::memcmp(data + 12, "VP8L", 4) && data[20] == 0x2f) {
        const auto bits = juce::ByteOrder::littleEndianInt(data + 21);
        return {1 + int(bits & 0x3fff), 1 + int((bits >> 14) & 0x3fff)};
    }
    if (size >= 30 && !std::memcmp(data + 12, "VP8 ", 4) && (data[20] & 1) == 0 &&
        data[23] == 0x9d && data[24] == 0x01 && data[25] == 0x2a) {
        return {juce::ByteOrder::littleEndianShort(data + 26) & 0x3fff,
                juce::ByteOrder::littleEndianShort(data + 28) & 0x3fff};
    }
    return {};
}

} // namespace

juce::StringArray artworkUrls(const juce::var& listing) {
    const auto thumbs = listing.getProperty("thumbs", {});
    const auto screenshots = listing.getProperty("screenshots", {});
    const auto* small = thumbs.getArray();
    const auto* full = screenshots.getArray();
    const int count = std::min(24, std::max(small ? small->size() : 0, full ? full->size() : 0));
    juce::StringArray urls;
    for (int index = 0; index < count; ++index) {
        auto url = small && index < small->size() ? artworkUrl((*small)[index].toString()) : juce::String();
        if (url.isEmpty() && full && index < full->size()) url = artworkUrl((*full)[index].toString());
        if (url.isNotEmpty()) urls.addIfNotAlreadyThere(url);
    }
    return urls;
}

juce::Image decodeArtwork(const juce::MemoryBlock& bytes) {
    if (bytes.getSize() > artworkLimit) return {};
    const auto [width, height] = canvasSize(bytes);
    if (width <= 0 || height <= 0 || width > maximumDimension || height > maximumDimension) return {};
    auto image = juce::ImageFileFormat::loadFrom(bytes.getData(), bytes.getSize());
    if (!image.isValid() || image.getWidth() != width || image.getHeight() != height) return {};
    const float scale = std::min({1.f, 320.f / float(width), 220.f / float(height)});
    return image.rescaled(std::max(1, juce::roundToInt(width * scale)),
                          std::max(1, juce::roundToInt(height * scale)), juce::Graphics::mediumResamplingQuality);
}

juce::Image fetchArtwork(const juce::String& url, const std::atomic<bool>& cancel) {
    constexpr auto base = "https://samplemods.com/";
    if (!url.startsWith(base) || artworkUrl(url.substring(int(std::strlen(base)))) != url) return {};
    const UsbInternet usb(cancel);
    if (usb.error().isNotEmpty()) return {};
    juce::MemoryBlock bytes;
    const auto error = downloadHttps(url, {"samplemods.com"}, &usb, artworkLimit, [&](const char* data, size_t count) {
        bytes.append(data, count);
        return true;
    }, cancel);
    return error.isEmpty() && !cancel.load() ? decodeArtwork(bytes) : juce::Image();
}

} // namespace opensampl_plugins
