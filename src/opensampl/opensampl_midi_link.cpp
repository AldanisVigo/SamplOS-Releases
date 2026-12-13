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

    const bool running = playing.load();
    const bool enabled = !studioMode.load() && !typedArrangementEnabled.load() && !mixExportActive.load();
    const auto& ports = out.ports();
    const auto* usb = static_cast<const MidiPortInfo*>(nullptr);
    const auto* din = static_cast<const MidiPortInfo*>(nullptr);
    for (const auto& port : ports) {
        if (!port.output || port.surface) continue;
        if (!usb && port.driver == "MIDI Gadget") usb = &port;
        if (!din && port.driver == "SerialMIDI") din = &port;
    }
    const auto globalRoute = midiOutRoute.load(std::memory_order_acquire);
    const auto globalChannel = midiOutChannel.load(std::memory_order_acquire);
    const bool globalEnabled = enabled && (running || liveMidiOutEnabled.load()) &&
        midiOutReadyConfig.load(std::memory_order_acquire) == unsigned(globalRoute) * 32 + globalChannel;
    const auto globalDestination = globalEnabled && globalRoute != MidiRoute::Off
        ? globalChannel + (globalRoute == MidiRoute::Din ? 16 : 0) : 0;
    std::array<opensampl_midi_link::NoteOutput*, arrangerTrackCount + 1> queues {};
    std::array<bool, arrangerTrackCount + 1> blocked {};
    queues[0] = &midiNoteOutput;
    for (size_t i = 1; i < queues.size(); ++i) queues[i] = &arrangerMidiNotes[i - 1];
    for (size_t i = 0; i < queues.size(); ++i) {
        auto& state = midiDelivery[i];
        unsigned destination = globalDestination;
        if (i) {
            const auto track = i - 1;
            destination = enabled && running ? arrangerMidiReady[track].load(std::memory_order_acquire) : 0u;
            if (destination != opensampl_midi_link::TrackRoute(unsigned(arrangerTrackMidi[track].load())).destination() ||
                arrangerMuted[track].load(std::memory_order_relaxed)) destination = 0;
        }
        const auto* port = !destination ? nullptr : destination <= 16 ? usb : din;
        const unsigned channel = destination > 16 ? destination - 16 : destination;
        const auto generation = queues[i]->generation();
        if (port && state.address == port->address && state.channel == channel && state.generation == generation)
            continue;
        if (!state.address.empty()) {
            const bool available = std::any_of(ports.begin(), ports.end(), [&](const auto& item) {
                return item.output && item.address == state.address;
            });
            if (!available) {
                state.held.fill(false);
            } else {
                for (unsigned note = 0; note < state.held.size(); ++note) {
                    if (state.held[note] && !deliverMidiNote(out, state, note, 0)) {
                        blocked[i] = true;
                        break;
                    }
                }
                if (blocked[i]) continue;
            }
        }
        state.address = port ? port->address : std::string{};
        state.channel = channel;
        state.generation = generation;
    }

    // Merge the tracks by timestamp. Work is bounded even when a reconnect
    // leaves several queues full of obsolete messages.
    for (unsigned pass = 0; pass < 256; ++pass) {
        size_t selected = queues.size();
        opensampl_midi_link::NoteMessage earliest;
        bool discarded = false;
        for (size_t i = 0; i < queues.size(); ++i) {
            if (blocked[i]) continue;
            opensampl_midi_link::NoteMessage event;
            if (!queues[i]->peek(event)) continue;
            const auto& state = midiDelivery[i];
            if (state.address.empty() || event.generation != state.generation) {
                queues[i]->pop();
                discarded = true;
            } else if (selected == queues.size() || event.when < earliest.when) {
                selected = i;
                earliest = event;
            }
        }
        if (discarded) continue;
        if (selected == queues.size()) break;
        if (earliest.when > when) {
            out.wake_at(Clock::time_point(std::chrono::nanoseconds(earliest.when)));
            break;
        }
        auto& state = midiDelivery[selected];
        if (deliverMidiNote(out, state, earliest.note, earliest.velocity)) queues[selected]->pop();
        else blocked[selected] = true;
    }
}

bool OpenSamplApp::deliverMidiNote(MidiOutput& out, MidiDelivery& state, unsigned note, unsigned velocity) {
    const bool down = velocity != 0;
    if (state.held[note] == down) return true;
    const bool shared = std::any_of(midiDelivery.begin(), midiDelivery.end(), [&](const auto& other) {
        return &other != &state && other.held[note] && other.channel == state.channel &&
            other.address == state.address;
    });
    if (!shared && !sendNote(out, state.address, state.channel, note, velocity)) return false;
    state.held[note] = down;
    return true;
}

void OpenSamplApp::midi_closing(MidiOutput& out) {
    for (auto& state : midiDelivery) {
        if (state.address.empty() || std::none_of(state.held.begin(), state.held.end(), [](bool held) { return held; }))
            continue;
        MidiPacket packet;
        packet.size = 3;
        packet.bytes[0] = uint8_t(0xb0 | (state.channel - 1));
        packet.bytes[1] = 123; // All Notes Off on a channel that SamplOS used.
        out.send(state.address, packet);
        for (auto& other : midiDelivery)
            if (other.address == state.address && other.channel == state.channel) other.held.fill(false);
    }
}
