// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace opensampl_controller {
enum class Op : uint8_t { Play = 1, Stop, State, Ready, Exit, View, Select, Begin, Commit, Clip, Ack, Tempo, Step, NotesBegin, Note, NotesCommit, NotesAck, PatternLength, ToggleNote, Mix, Peaks, Meter, MoveClip, MixerEdit, MixerTrack, ClipPlacement };
struct Message {
    Op op;
    bool playing = false;
    uint32_t tick = 0;
};

// Separate versioned wire namespace from the inbound hardware web remote.
constexpr std::array<uint8_t, 6> prefix{0xf0, 0x7d, 'O', 'S', 'C', 1};
using Packet = std::array<uint8_t, 13>;
constexpr uint32_t maxTick = (1u << 28) - 1;

inline Packet encode(Message value) {
    Packet packet{};
    std::copy(prefix.begin(), prefix.end(), packet.begin());
    packet[6] = uint8_t(value.op);
    packet[7] = uint8_t(value.playing);
    const auto tick = std::min(maxTick, value.tick);
    for (unsigned i = 0; i < 4; ++i) packet[8 + i] = uint8_t((tick >> (7 * i)) & 127);
    packet.back() = 0xf7;
    return packet;
}

inline std::optional<Message> decode(const uint8_t* data, size_t size) {
    if (!data || size != Packet{}.size() || data[size - 1] != 0xf7 ||
        !std::equal(prefix.begin(), prefix.end(), data) || data[7] > 1 ||
        !std::all_of(data + 8, data + 12, [](uint8_t byte) { return byte < 128; }))
        return {};
    const auto op = Op(data[6]);
    if (op < Op::Play || op > Op::ClipPlacement || op == Op::Clip || op == Op::Note) return {};
    uint32_t tick = 0;
    for (unsigned i = 0; i < 4; ++i) tick |= uint32_t(data[8 + i]) << (7 * i);
    if (op != Op::State && data[7]) return {};
    if ((op == Op::Play || op == Op::Stop || op == Op::Ready || op == Op::Exit) && tick)
        return {};
    if ((op == Op::View && tick > 9) || (op == Op::Step && tick > 1) ||
        (op == Op::Tempo && (tick < 30 || tick > 300)) ||
        (op == Op::ToggleNote && tick >= 128 * 16) || (op == Op::Meter && tick > 8)) return {};
    return Message{op, data[7] != 0, tick};
}

constexpr int arrangerPixelsForFader(int value) {
    constexpr int widths[]{16, 22, 33, 44, 66};
    return widths[std::clamp(value, 0, 127) * 5 / 128];
}

constexpr int arrangerLanesForFader(int value) {
    return 8 - 2 * (std::clamp(value, 0, 127) / 32);
}

struct ClipMove { unsigned selection; int delta; bool acrossTracks; };
constexpr uint32_t packClipMove(unsigned selection, int delta, bool acrossTracks) {
    return (std::min(selection, 256u) << 8) | (uint32_t(acrossTracks) << 7) |
           uint32_t(std::clamp(delta, -63, 63) + 64);
}
inline std::optional<ClipMove> unpackClipMove(uint32_t value) {
    const unsigned selection = value >> 8;
    const int delta = int(value & 127) - 64;
    if (!selection || selection > 256 || !delta || delta == -64) return {};
    return ClipMove{selection, delta, bool(value & 128)};
}

struct ClipPlacement { unsigned selection; int track; int bar; };
constexpr uint32_t packClipPlacement(unsigned selection, int track, int bar) {
    return (std::clamp(selection, 1u, 256u) - 1) | (uint32_t(std::clamp(track, 0, 31)) << 8) |
           (uint32_t(std::clamp(bar, 0, 255)) << 13);
}
inline std::optional<ClipPlacement> unpackClipPlacement(uint32_t value) {
    if (value >= (1u << 21)) return {};
    return ClipPlacement{(value & 255) + 1, int((value >> 8) & 31), int(value >> 13)};
}

enum class MixerAction : uint8_t { Level, Pan, Mute, Solo };
struct MixerEdit { unsigned track; MixerAction action; unsigned value; };
constexpr uint32_t packMixerEdit(unsigned track, MixerAction action, unsigned value) {
    return std::min(track, 31u) | (unsigned(action) << 5) | (std::min(value, 127u) << 7);
}
inline std::optional<MixerEdit> unpackMixerEdit(uint32_t value) {
    if (value >= (1u << 14)) return {};
    return MixerEdit{value & 31, MixerAction((value >> 5) & 3), value >> 7};
}

constexpr size_t maxSnapshotClips = 256;
struct Clip {
    uint8_t track = 0, kind = 0;
    uint32_t position = 0, length = 0;
    uint8_t velocity = 0;
};
using ClipPacket = std::array<uint8_t,23>;

inline void putTick(uint8_t* dest, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) dest[i] = uint8_t((value >> (7 * i)) & 127);
}

inline uint32_t getTick(const uint8_t* src) {
    uint32_t result = 0;
    for (unsigned i = 0; i < 4; ++i) result |= uint32_t(src[i]) << (7 * i);
    return result;
}

inline ClipPacket encodeClip(uint32_t revision, unsigned index, Clip clip, Op op = Op::Clip) {
    ClipPacket result{};
    std::copy(prefix.begin(), prefix.end(), result.begin());
    result[6] = uint8_t(op);
    putTick(result.data()+7, revision);
    result[11] = uint8_t(index & 127);
    result[12] = uint8_t(index >> 7);
    result[13] = clip.track;
    result[14] = clip.kind;
    // Position and length use three bytes each. The device's arranger is
    // limited to 256 bars, which fits comfortably in 21 bits.
    for (unsigned i = 0; i < 3; ++i) {
        result[15+i] = uint8_t((clip.position >> (7*i)) & 127);
        result[18+i] = uint8_t((clip.length >> (7*i)) & 127);
    }
    result[21] = clip.velocity;
    result[22] = 0xf7;
    return result;
}

struct ClipRecord { uint32_t revision; unsigned index; Clip clip; };

inline std::optional<ClipRecord> decodeClip(const uint8_t* data, size_t size, Op op = Op::Clip) {
    if (!data || size != ClipPacket{}.size() || data[22] != 0xf7 ||
        !std::equal(prefix.begin(), prefix.end(), data) || data[6] != uint8_t(op) ||
        !std::all_of(data + 7, data + 22, [](uint8_t value) { return value < 128; }) ||
        (op == Op::Clip && (data[13] >= 64 || data[14] > 1 || data[21] != 0)) ||
        (op == Op::Note && !data[21])) return {};
    ClipRecord record{getTick(data+7), unsigned(data[11] | (data[12] << 7)),
                      {data[13], data[14], 0, 0, data[21]}};
    if (!record.revision || record.index >= maxSnapshotClips) return {};
    for (unsigned i = 0; i < 3; ++i) {
        record.clip.position |= uint32_t(data[15+i]) << (7*i);
        record.clip.length |= uint32_t(data[18+i]) << (7*i);
    }
    if (!record.clip.length) return {};
    return record;
}

struct Snapshot {
    uint32_t revision = 0;
    unsigned count = 0;
    std::array<Clip,maxSnapshotClips> clips{};
};

class SnapshotReceiver {
public:
    // Begin packs a 19-bit revision and a 9-bit record count.
    bool begin(uint32_t packed) {
        const auto revision = packed >> 9;
        const auto count = unsigned(packed & 511);
        if (!revision || count > maxSnapshotClips) return false;
        staged = {};
        staged.revision = revision;
        staged.count = count;
        received.fill(false);
        return true;
    }

    bool add(const ClipRecord& record) {
        if (record.revision != staged.revision || record.index >= staged.count) return false;
        staged.clips[record.index] = record.clip;
        received[record.index] = true;
        return true;
    }

    const Snapshot* commit(uint32_t revision) const {
        if (!revision || revision != staged.revision ||
            !std::all_of(received.begin(), received.begin()+staged.count, [](bool found) { return found; }))
            return nullptr;
        return &staged;
    }

private:
    Snapshot staged;
    std::array<bool,maxSnapshotClips> received{};
};
}
