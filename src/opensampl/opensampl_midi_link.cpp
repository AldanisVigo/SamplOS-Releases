// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"

namespace {
int64_t nanos(std::chrono::steady_clock::time_point now) {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count();
}

bool sendNote(MidiOutput& out, const std::string& address, unsigned channel, unsigned note, unsigned velocity) {
    MidiPacket packet;
    packet.size = 3;
    packet.bytes[0] = uint8_t((velocity ? 0x90 : 0x80) | (channel - 1));
    packet.bytes[1] = uint8_t(note);
    packet.bytes[2] = uint8_t(velocity);
    return out.send(address, packet);
}
}

void OpenSamplApp::receiveMidiClock(const MidiPortInfo& port, const MidiPacket& packet, Clock::time_point now) {
    if (!midiClockEnabled.load(std::memory_order_acquire) || studioMode.load() ||
        typedArrangementEnabled.load() || mixExportActive.load()) return;
    const auto status = packet.bytes[0];
    if (status != 0xf8 && status != 0xfa && status != 0xfb && status != 0xfc) return;
    if (midiClockAddress.empty()) midiClockAddress = port.address;
    if (port.address != midiClockAddress) return;
    if (status == 0xfc) {
        stopMidiClock();
        return;
    }
    if (status == 0xfa || status == 0xfb) {
        midiClockPending = status == 0xfa ? MidiClockCommand::Start : MidiClockCommand::Continue;
        return;
    }
    const auto time = packet.timestamp_ns ? int64_t(packet.timestamp_ns) : nanos(now);
    midiClock.pulse(time);
    if (midiClockPending == MidiClockCommand::None) return;
    std::lock_guard<std::recursive_mutex> lock(insertAutomationMutex);
    if (!midiClockEnabled.load() || sdDiskPaused.load() || projectLoading.load() ||
        mixExportActive.load() || mixExportRequested.load() || arrangerCapture.load() ||
        classicSongOpen.load() || flexerOpen.load() || looperOpen.load()) {
        midiClockPending = MidiClockCommand::None;
        return;
    }
    const bool restart = midiClockPending == MidiClockCommand::Start;
    midiClockPending = MidiClockCommand::None;
    const auto start = restart ? 0 : midiClockResumeTick;
    playing.store(false, std::memory_order_release);
    playlistMode.store(usesArrangerPlayback(page.load()), std::memory_order_release);
    songPosition.store(restart ? 0 : midiClockResumeSong);
    midiClock.start(midiRenderTick.load(std::memory_order_relaxed));
    midiClockRunning.store(true, std::memory_order_release);
    arrangerSeekTick.store(start, std::memory_order_release);
    playing.store(true, std::memory_order_release);
    displayInputChanged.store(true, std::memory_order_release);
}

void OpenSamplApp::stopMidiClock() {
    midiClockPending = MidiClockCommand::None;
    midiClock.stop();
    if (!midiClockRunning.exchange(false, std::memory_order_acq_rel)) return;
    std::lock_guard<std::recursive_mutex> lock(insertAutomationMutex);
    midiClockResumeTick = midiAbsoluteTick.load();
    midiClockResumeSong = songPosition.load();
    stopSequencerTransport();
    displayInputChanged.store(true, std::memory_order_release);
}

void OpenSamplApp::serviceMidiLink(MidiOutput& out, Clock::time_point now) {
    const auto when = nanos(now);
    const bool followsClock = midiClockEnabled.load(std::memory_order_acquire) &&
        !studioMode.load() && !typedArrangementEnabled.load() && !mixExportActive.load();
    if ((!followsClock && !midiClockAddress.empty()) ||
        (midiClock.lastPulse() && when - midiClock.lastPulse() > opensampl_midi_link::clockTimeout)) {
        stopMidiClock();
        midiClock.reset();
        midiClockAddress.clear();
        if (!followsClock) {
            midiClockResumeTick = 0;
            midiClockResumeSong = 0;
        }
    } else if (midiClock.following() && (!midiClockRunning.load() || !playing.load())) {
        midiClock.stop();
        midiClockRunning.store(false, std::memory_order_release);
    }

    const auto route = midiOutRoute.load(std::memory_order_acquire);
    const auto channel = midiOutChannel.load(std::memory_order_acquire);
    const auto generation = midiNoteOutput.generation();
    const auto& ports = out.ports();
    const auto port = std::find_if(ports.begin(), ports.end(), [&](const auto& item) {
        return item.output && !item.surface &&
            ((route == MidiRoute::Usb && item.driver == "MIDI Gadget") ||
             (route == MidiRoute::Din && item.driver == "SerialMIDI"));
    });
    const bool enabled = port != ports.end() && (playing.load() || liveMidiOutEnabled.load()) &&
        !studioMode.load() && !typedArrangementEnabled.load() && !mixExportActive.load() &&
        midiOutReadyConfig.load(std::memory_order_acquire) == unsigned(route) * 32 + channel;
    const bool sameDestination = enabled && midiOutAddress == port->address && midiOutHardwareChannel == channel;
    if (!sameDestination || generation != midiOutGeneration || midiOutNeedsFlush) {
        if (!midiOutAddress.empty()) {
            const bool available = std::any_of(ports.begin(), ports.end(), [&](const auto& item) {
                return item.output && item.address == midiOutAddress;
            });
            bool retry = false;
            for (size_t note = 0; note < midiOutHeld.size(); ++note) {
                if (!midiOutHeld[note]) continue;
                if (available && !sendNote(out, midiOutAddress, midiOutHardwareChannel, unsigned(note), 0)) retry = true;
                else midiOutHeld[note] = false;
            }
            if (retry) {
                midiOutNeedsFlush = true;
                return;
            }
        }
        midiOutNeedsFlush = false;
        midiOutAddress = enabled ? port->address : std::string{};
        midiOutHardwareChannel = channel;
        midiOutGeneration = generation;
    }
    opensampl_midi_link::NoteMessage event;
    while (midiNoteOutput.peek(event)) {
        if (!enabled || event.generation != midiOutGeneration) {
            midiNoteOutput.pop();
            continue;
        }
        if (event.when > when) {
            out.wake_at(Clock::time_point(std::chrono::nanoseconds(event.when)));
            break;
        }
        if (!sendNote(out, midiOutAddress, channel, event.note, event.velocity)) {
            // Leave the failed event queued, with note-offs retried in order.
            break;
        }
        midiOutHeld[event.note] = event.velocity != 0;
        midiNoteOutput.pop();
    }
}

void OpenSamplApp::midi_closing(MidiOutput& out) {
    if (midiOutAddress.empty() || std::none_of(midiOutHeld.begin(), midiOutHeld.end(), [](bool held) { return held; }))
        return;
    MidiPacket packet;
    packet.size = 3;
    packet.bytes[0] = uint8_t(0xb0 | (midiOutHardwareChannel - 1));
    packet.bytes[1] = 123; // All Notes Off, only on the opt-in output channel.
    out.send(midiOutAddress, packet);
}
