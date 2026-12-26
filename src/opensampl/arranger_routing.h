// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace opensampl_routing {
inline constexpr int tracks = 32;
inline constexpr int subs = 8;
inline constexpr int returns = 4;
inline constexpr int buses = subs + returns;
inline constexpr int usbOutputs = 16;
inline constexpr int lastOutput = subs + usbOutputs;
constexpr bool isSubOutput(int output) { return output >= 1 && output <= subs; }
constexpr bool isUsbOutput(int output) { return output > subs && output <= lastOutput; }
constexpr int usbOutputIndex(int output) { return output - subs - 1; }
inline constexpr int flexerMixerChannel = 34;
inline constexpr int firstMixerBus = 35; // Retain the existing IN, Master and Flexer IDs.
inline constexpr int lastMixerChannel = firstMixerBus + buses - 1;
inline constexpr size_t legacyFxChannels = 34; // tracks, master, IN parameter row
inline constexpr size_t fxChannels = legacyFxChannels + buses;

constexpr bool isBus(int channel) { return channel >= firstMixerBus && channel <= lastMixerChannel; }
constexpr bool isSub(int channel) { return channel >= firstMixerBus && channel < firstMixerBus + subs; }
constexpr bool hasSends(int channel) { return (channel >= 0 && channel < tracks) || isSub(channel); }
constexpr size_t fxIndex(int channel) {
    return size_t(isBus(channel) ? channel - 1 : channel == 33 ? 32 : channel);
}
constexpr size_t sendIndex(int channel) { return size_t(isSub(channel) ? tracks + channel - firstMixerBus : channel); }

// Mixer order is tracks, submixes, returns, then IN, FLEX and MASTER.
constexpr int position(int channel) {
    if (isBus(channel)) return tracks + channel - firstMixerBus;
    if (channel < tracks) return channel;
    return tracks + buses + (channel == 32 ? 0 : channel == 34 ? 1 : 2);
}
constexpr int channelAt(int pos) {
    if (pos < tracks) return pos;
    if (pos < tracks + buses) return firstMixerBus + pos - tracks;
    return pos == tracks + buses ? 32 : pos == tracks + buses + 1 ? 34 : 33;
}

struct Stereo {
    float l = 0.f, r = 0.f;
    void add(float left, float right, float level = 1.f) {
        l += left * level;
        r += right * level;
    }
};
struct BusControl {
    float gain = 1.f, pan = 0.f;
    bool muted = false, solo = false, hasEffects = false;
};
struct Routing {
    std::array<int, tracks> output {}; // 0 = Master; 1–8 = SUB; 9–24 = USB
    std::array<std::array<float, returns>, tracks + subs> sends {};
    std::array<BusControl, buses> bus {};
    std::array<bool, tracks> trackMute {}, trackSolo {};
    std::array<bool, tracks> sourceEnabled {};
    uint32_t activeBuses = 0;
    std::array<Stereo, buses> busGain {};
    bool active = false;
    bool hasUsbRoutes = false;
    bool soloReturn = false;
    bool soloSource = false;

    void update() {
        soloSource = std::any_of(trackSolo.begin(), trackSolo.end(), [](bool solo) { return solo; });
        active = false;
        hasUsbRoutes = false;
        soloReturn = false;
        activeBuses = 0;
        for (int i = 0; i < buses; ++i) {
            const auto& channel = bus[size_t(i)];
            if (i < subs) soloSource |= channel.solo;
            else soloReturn |= channel.solo;
            active |= channel.solo || channel.hasEffects;
            if (channel.hasEffects) activeBuses |= uint32_t{1} << i;
            busGain[size_t(i)] = {channel.gain * std::min(1.f, 1.f - channel.pan),
                                  channel.gain * std::min(1.f, 1.f + channel.pan)};
        }
        for (const auto& levels : sends)
            for (const float level : levels) active |= level > 0.f;
        for (int i = 0; i < tracks; ++i) {
            const auto index = size_t(i);
            const int destination = output[index];
            active |= destination != 0;
            hasUsbRoutes |= isUsbOutput(destination);
            sourceEnabled[index] = !trackMute[index] &&
                (!soloSource || trackSolo[index] ||
                 (isSubOutput(destination) && bus[size_t(destination - 1)].solo));
            if (sourceEnabled[index] && isSubOutput(destination))
                activeBuses |= uint32_t{1} << (destination - 1);
        }
    }
};

// One frame of accumulated post-insert track signals. Returns have no
// onward sends, and submixes feed only Master or the Returns.
struct Frame {
    Stereo master;
    std::array<Stereo, buses> bus {};
    std::array<float, usbOutputs> usb {};
    void addTrack(const Routing& routing, size_t track, float l, float r) {
        if (!routing.sourceEnabled[track]) return;
        const int destination = routing.output[track];
        if (isSubOutput(destination)) bus[size_t(destination - 1)].add(l, r);
        else if (isUsbOutput(destination)) usb[size_t(usbOutputIndex(destination))] += .5f * (l + r);
        else if (!routing.soloReturn) master.add(l, r);
        addSends(routing.sends[track], l, r);
    }

    template<class Process>
    void finish(const Routing& routing, Process process) {
        // Empty returns keep their input for metering but do not pass dry audio.
        // Configured effects run even without input so their tails remain audible.
        for (uint32_t mask = routing.activeBuses; mask != 0; mask &= mask - 1) {
            const size_t i = size_t(__builtin_ctz(mask));
            auto& signal = bus[i];
            const auto& control = routing.bus[i];
            if (control.hasEffects) process(i, signal.l, signal.r);
            signal.l *= routing.busGain[i].l;
            signal.r *= routing.busGain[i].r;
            if (control.muted) {
                signal = {};
                continue;
            }
            if (i < subs) {
                addSends(routing.sends[tracks + i], signal.l, signal.r);
                if (!routing.soloReturn) master.add(signal.l, signal.r);
            } else if (!routing.soloReturn || control.solo) master.add(signal.l, signal.r);
        }
    }
private:
    void addSends(const std::array<float, returns>& sends, float l, float r) {
        for (size_t i = 0; i < sends.size(); ++i)
            if (sends[i] > 0.f) bus[subs + i].add(l, r, sends[i]);
    }
};
} // namespace opensampl_routing
