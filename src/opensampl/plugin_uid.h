// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_core/juce_core.h>
#include <cstdint>

namespace opensampl_plugins {
// Normalise a plugin UID: accepts a 4-char string as-is, or a "0x"-prefixed
// 8-digit hex value (e.g. "0x47634d63") converted to its 4-byte string.
inline juce::String normalizeUid(const juce::String& uid) {
    if (uid.startsWithIgnoreCase("0x") && uid.length() == 10) {
        const auto hex = uid.substring(2);
        uint32_t value = 0;
        for (auto c : hex) {
            value <<= 4;
            if (c >= '0' && c <= '9') value += uint32_t(c - '0');
            else if (c >= 'a' && c <= 'f') value += uint32_t(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') value += uint32_t(c - 'A' + 10);
            else return {};
        }
        char bytes[4];
        for (int i = 0; i < 4; ++i) {
            const auto byte = (value >> (24 - i * 8)) & 0xff;
            if (byte < 33 || byte > 126) return {};
            bytes[i] = char(byte);
        }
        return juce::String::fromUTF8(bytes, 4);
    }
    return uid;
}

} // namespace opensampl_plugins
