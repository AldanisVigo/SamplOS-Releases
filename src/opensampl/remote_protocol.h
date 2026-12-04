// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "surface/midi.h"
#include <algorithm>
#include <array>

namespace opensampl_remote {
constexpr std::array<uint8_t, 6> prefix {0xf0, 0x7d, 'O', 'S', 'M', 1};
enum class Op : uint8_t { Hello = 1, Bye, Button, Pad, Control, PointerDown, PointerUp, Release, Ack, PointerMove };
struct Message {
    Op op;
    uint16_t token;
    std::array<uint8_t, 4> args {};
};

inline unsigned argumentCount(Op op) {
    switch (op) {
        case Op::Hello: case Op::Bye: case Op::PointerUp: case Op::Release: return 0;
        case Op::Ack: return 1;
        case Op::Button: case Op::Pad: case Op::Control: return 2;
        case Op::PointerDown: case Op::PointerMove: return 4;
    }
    return 5;
}

inline bool decode(const MidiPacket& packet, Message& result) {
    if (packet.size < 10 || packet.size > 14 ||
        !std::equal(prefix.begin(), prefix.end(), packet.bytes.begin()) ||
        packet.bytes[packet.size - 1] != 0xf7 ||
        !std::all_of(packet.bytes.begin() + 6, packet.bytes.begin() + packet.size - 1,
            [](uint8_t byte) { return byte < 128; }))
        return false;
    const auto op = Op(packet.bytes[6]);
    if (packet.size != 10 + argumentCount(op)) return false;
    const auto token = uint16_t(packet.bytes[7] | (packet.bytes[8] << 7));
    if (token == 0) return false;
    result = {op, token, {}};
    std::copy_n(packet.bytes.begin() + 9, packet.size - 10, result.args.begin());
    return true;
}

inline MidiPacket acknowledge(uint16_t token, uint8_t mode) {
    MidiPacket packet;
    std::copy(prefix.begin(), prefix.end(), packet.bytes.begin());
    packet.bytes[6] = uint8_t(Op::Ack);
    packet.bytes[7] = uint8_t(token & 127);
    packet.bytes[8] = uint8_t(token >> 7);
    packet.bytes[9] = mode;
    packet.bytes[10] = 0xf7;
    packet.size = 11;
    return packet;
}

constexpr int navigationTop = 31, navigationBottom = 46, navigationTabs = 7;
constexpr int arrangerTimelineLift = 23, arrangerControlsTop = 218;
constexpr int homePadX = 128, homePadY = 153, padStride = 16, padSide = 15;
constexpr int homePadAt(int x, int y) {
    x -= homePadX;
    y -= homePadY;
    if (x < 0 || x >= 4 * padStride || y < 0 || y >= 4 * padStride ||
        x % padStride >= padSide || y % padStride >= padSide)
        return -1;
    return (3 - y / padStride) * 4 + x / padStride;
}
} // namespace opensampl_remote
