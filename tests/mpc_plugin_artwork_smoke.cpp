// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/plugin_artwork.h"
#include "opensampl/plugin_http.h"
#include <cstdio>
#include <cstdlib>

namespace {
void require(bool condition, const char* message) {
    if (condition) return;
    std::fputs(message, stderr);
    std::fputc('\n', stderr);
    std::exit(1);
}
}

int main(int argc, char** argv) {
    using namespace opensampl_plugins;
    const auto listing = juce::JSON::parse(R"({
      "thumbs": ["media/echo-16-mpc/thumbs/01-knob-fx.webp", "media/../outside.webp", "https://example.com/image.webp"],
      "screenshots": ["media/echo-16-mpc/screenshots/01-knob-fx.webp", "media/echo-16-mpc/screenshots/02-shift-controls.webp"]
    })");
    const auto urls = artworkUrls(listing);
    require(urls.size() == 2 && urls[0] == "https://samplemods.com/media/echo-16-mpc/thumbs/01-knob-fx.webp" &&
            urls[1] == "https://samplemods.com/media/echo-16-mpc/screenshots/02-shift-controls.webp",
            "Invalid gallery URLs or missing thumbnail fallback.");
    char oversized[] = "RIFFxxxxxxxxWEBP"; // An invalid RIFF canvas must never be sent to the decoder.
    require(!decodeArtwork({oversized, sizeof(oversized)}).isValid(), "Decoded malformed artwork.");
    if (argc == 2 && juce::String(argv[1]) == "--online") {
        for (const auto& url : urls) {
            juce::MemoryBlock bytes;
            const std::atomic<bool> cancel {false};
            const auto error = downloadHttps(url, {"samplemods.com"}, nullptr, 768 * 1024,
                                             [&](const char* chunk, size_t count) {
                bytes.append(chunk, count);
                return true;
            }, cancel);
            require(error.isEmpty(), error.toRawUTF8());
            const auto image = decodeArtwork(bytes);
            require(image.isValid() && image.getWidth() <= 320 && image.getHeight() <= 220,
                    "The Sample Mods artwork was not decoded and bounded.");
        }
    }
    std::puts("Sample Mods artwork URL and image checks passed.");
}
