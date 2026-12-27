// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <arpa/inet.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>

namespace opensampl_plugins::dhcp {

constexpr size_t dhcpHeader = 240;
constexpr size_t ipAndUdp = 28;
constexpr std::array<uint8_t, 4> cookie {99, 130, 83, 99};

struct Lease {
    in_addr_t ip = 0, mask = 0, router = 0, server = 0;
    std::array<in_addr_t, 3> dns {};
    unsigned type = 0;
};

inline in_addr_t ipv4(const uint8_t* data) {
    in_addr_t value;
    std::memcpy(&value, data, sizeof(value));
    return value;
}

inline Lease parseDhcp(const uint8_t* bytes, size_t length, uint32_t xid, const uint8_t* mac) {
    Lease lease;
    if (length < dhcpHeader || bytes[0] != 2 || bytes[1] != 1 || bytes[2] != 6 ||
        std::memcmp(bytes + 4, &xid, 4) || std::memcmp(bytes + 28, mac, 6) ||
        !std::equal(cookie.begin(), cookie.end(), bytes + 236)) return lease;
    lease.ip = ipv4(bytes + 16);
    for (size_t position = dhcpHeader; position < length;) {
        const auto option = bytes[position++];
        if (option == 0) continue;
        if (option == 255) break;
        if (position == length) return {};
        const auto size = bytes[position++];
        if (length - position < size) return {};
        const auto* data = bytes + position;
        if (option == 1 && size == 4) lease.mask = ipv4(data);
        if (option == 3 && size >= 4) lease.router = ipv4(data);
        if (option == 6)
            for (size_t i = 0; i < lease.dns.size() && 4 * (i + 1) <= size; ++i) lease.dns[i] = ipv4(data + 4 * i);
        if (option == 53 && size == 1) lease.type = data[0];
        if (option == 54 && size == 4) lease.server = ipv4(data);
        position += size;
    }
    return lease;
}

inline std::array<uint8_t, ipAndUdp + 300> dhcpRequest(uint32_t xid, const uint8_t* mac, const Lease& offer) {
    std::array<uint8_t, ipAndUdp + 300> bytes {};
    bytes[0] = 0x45;
    bytes[2] = uint8_t(bytes.size() >> 8);
    bytes[3] = uint8_t(bytes.size());
    bytes[8] = 64;
    bytes[9] = 17;
    std::fill_n(bytes.begin() + 16, 4, 255);
    unsigned sum = 0;
    for (size_t i = 0; i < 20; i += 2) sum += unsigned(bytes[i]) * 256 + bytes[i + 1];
    while (sum >> 16) sum = (sum & 65535) + (sum >> 16);
    bytes[10] = uint8_t((~sum) >> 8);
    bytes[11] = uint8_t(~sum);
    bytes[21] = 68;
    bytes[23] = 67;
    bytes[24] = uint8_t((bytes.size() - 20) >> 8);
    bytes[25] = uint8_t(bytes.size() - 20);
    auto* data = bytes.data() + ipAndUdp;
    data[0] = 1;
    data[1] = 1;
    data[2] = 6;
    data[10] = 128; // Ask the sharing host to broadcast its replies.
    std::memcpy(data + 4, &xid, 4);
    std::memcpy(data + 28, mac, 6);
    std::copy(cookie.begin(), cookie.end(), data + 236);
    size_t index = dhcpHeader;
    data[index++] = 53; data[index++] = 1; data[index++] = offer.ip ? 3 : 1;
    if (offer.ip) {
        data[index++] = 50; data[index++] = 4;
        std::memcpy(data + index, &offer.ip, 4); index += 4;
        data[index++] = 54; data[index++] = 4;
        std::memcpy(data + index, &offer.server, 4); index += 4;
    }
    data[index++] = 55; data[index++] = 3;
    data[index++] = 1; data[index++] = 3; data[index++] = 6;
    data[index] = 255;
    return bytes;
}

inline int prefixLength(in_addr_t mask) {
    auto bits = ntohl(mask);
    int prefix = 0;
    while (bits & 0x80000000u) {
        ++prefix;
        bits <<= 1;
    }
    return bits ? 0 : prefix;
}

} // namespace opensampl_plugins::dhcp
