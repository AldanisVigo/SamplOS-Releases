// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include <stdexcept>

namespace {
struct Ports : MidiOutput {
    std::vector<MidiPortInfo> devices {
        {"usb", "fmidi", "USB MIDI", "MIDI Gadget", true, true, false},
        {"din", "MIDI", "External MIDI", "SerialMIDI", true, true, false}
    };
    std::vector<std::pair<std::string, MidiPacket>> sent;
    Clock::time_point wake {};
    const std::vector<MidiPortInfo>& ports() const override { return devices; }
    bool send(const std::string& address, const MidiPacket& packet) override {
        sent.emplace_back(address, packet);
        return true;
    }
    bool sync(bool) override { return false; }
    void wake_at(Clock::time_point at) override { wake = at; }
};
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
}

int main() {
    juce::ScopedJuceInitialiser_GUI gui;
    auto app = std::make_unique<OpenSamplApp>();
    Ports ports;
    AudioBlock input{}, output{};
    const auto now = App::Clock::now();
    constexpr auto pulse = std::chrono::nanoseconds(20'833'333);
    const auto send = [&](size_t port, uint8_t byte, App::Clock::time_point at) {
        MidiPacket packet;
        packet.size = 1;
        packet.bytes[0] = byte;
        packet.timestamp_ns = uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(at.time_since_epoch()).count());
        app->midi(ports.devices[port], packet);
    };
    app->page.store(2);
    send(0, 0xfa, now);
    send(0, 0xf8, now);
    check(!app->playing.load(), "external transport is off by default");
    app->midiClockEnabled.store(true);
    send(1, 0xfa, now);
    send(1, 0xf8, now);
    check(!app->playing.load(), "the clock setting follows USB-C only");
    send(0, 0xf8, now);
    send(0, 0xf8, now + pulse);
    check(!app->playing.load(), "clock pulses alone must not start transport");
    send(0, 0xfa, now + 2 * pulse);
    check(!app->playing.load(), "start must wait for its first clock");
    app->recording.store(true);
    app->countInEnabled.store(true);
    send(0, 0xf8, now + 2 * pulse);
    check(app->playing.load() && app->recording.load() && app->arrangerSeekTick.load() == 0,
          "USB Start must rewind and keep record armed");
    send(0, 0xf8, now + 3 * pulse);
    const auto timing = app->midiClock.read();
    check(timing.pulses == 1 && std::abs(timing.tempo() - 120.) < .001, "24 clock pulses per quarter imply 120 BPM");
    check(timing.renderTempo(timing.pulseTime, timing.renderOrigin) > 120., "a late renderer should catch up gradually");
    app->render(input, output);
    check(app->sequenceRecordReady.load() && app->midiTick.load() > 0,
          "an external downbeat must bypass the local recording count-in and advance playback");
    app->midiAbsoluteTick.store(320);
    send(0, 0xfc, now + 4 * pulse);
    check(!app->playing.load() && !app->recording.load() && app->midiClockResumeTick == 320,
          "Stop must finish the take and retain a continue position");
    send(0, 0xfb, now + 5 * pulse);
    send(0, 0xf8, now + 5 * pulse);
    check(app->playing.load() && app->arrangerSeekTick.load() == 320, "Continue must resume from Stop");
    app->midi_output(ports, now + std::chrono::seconds(1));
    check(!app->playing.load(), "a missing clock must stop playback");
    check(ports.sent.empty(), "clock following must not transmit when MIDI Out is off");

    app->midiClockEnabled.store(false);
    app->midiOutRoute.store(OpenSamplApp::MidiRoute::Usb);
    app->midiOutChannel.store(4);
    app->midiEditor.add(0, 60, 0, 16, 100, 0);
    app->midiEditor.add(0, 64, 0, 16, 90, 0);
    app->publishMidi();
    app->playing.store(true);
    app->arrangerSeekTick.store(0);
    app->render(input, output);
    const auto future = App::Clock::now() + std::chrono::seconds(1);
    app->midi_output(ports, App::Clock::now());
    check(ports.sent.empty() && ports.wake != App::Clock::time_point{}, "note output should wait for the playback timestamp");
    app->midi_output(ports, future);
    check(ports.sent.size() == 2 && ports.sent[0].first == "usb" &&
          ports.sent[0].second.bytes[0] == 0x93 && ports.sent[0].second.bytes[1] == 60 &&
          ports.sent[1].second.bytes[1] == 64, "send the sequenced chord through USB on channel 4");
    for (int i = 0; i < 60; ++i) app->render(input, output);
    app->midi_output(ports, future);
    check(ports.sent.size() == 4 && ports.sent[2].second.bytes[0] == 0x83 &&
          ports.sent[3].second.bytes[0] == 0x83, "release both notes at their sequenced duration");

    app->midiOutRoute.store(OpenSamplApp::MidiRoute::Din);
    app->arrangerSeekTick.store(0);
    app->render(input, output);
    app->midi_output(ports, future);
    check(ports.sent.size() == 6 && ports.sent[4].first == "din",
          "changing the destination must route new notes to the TRS output");
    app->playing.store(false);
    app->midi_output(ports, future);
    check(ports.sent.size() == 8 && ports.sent[6].second.bytes[0] == 0x83 &&
          ports.sent[7].second.bytes[0] == 0x83, "stopping must release held external voices");
}
