// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include <stdexcept>

int main() {
    const auto check = [](bool condition, const char* message) {
        if (!condition) throw std::runtime_error(message);
    };
    Session session;
    auto app = std::make_unique<OpenSamplApp>();
    app->attach(session);
    auto sample = std::make_shared<OpenSamplApp::Sample>();
    sample->rate = 44100;
    sample->stereo.resize(2048);
    for (unsigned pad : {0, 1, 2})
        std::atomic_store(&app->slots[pad].sample, std::shared_ptr<const OpenSamplApp::Sample>(sample));
    app->captureSoundKit(0);
    app->captureSoundKit(1);
    app->playing.store(true);

    const auto hit = [&](unsigned pad, int sequence) {
        check(app->startVoice(pad, 100, true, 60, 16, 0, sequence, sequence) != nullptr,
              "playback voice should start");
    };
    hit(0, 0);
    hit(1, 1);
    hit(2, 0);
    hit(2, 1); // Overlapping hits on the same pad retain both sequences' flashes.

    const auto now = OpenSamplApp::Clock::now();
    const auto bright = [&](int page, int sequence, auto time) {
        SurfaceLights lights;
        app->page.store(page);
        app->activePattern.store(sequence);
        app->lights(lights, time);
        unsigned mask = 0;
        lights.update([&](const MidiPacket& packet) {
            if (packet.size == 12 && packet.bytes[7] < 16 &&
                packet.bytes[9] == 90 && packet.bytes[10] == 127)
                mask |= 1u << packet.bytes[7];
            return true;
        }, 128);
        return mask;
    };
    check(bright(0, 0, now) == 0b101, "Main must show only sequence one's hits");
    check(bright(0, 1, now) == 0b110, "Main must follow a switch to sequence two");
    app->gridMode.store(0);
    check(bright(2, 1, now) == 0b110, "Drum Grid must follow the current sequence");
    check(bright(7, 1, now) == 0b111, "Arranger must show both sequences' hits");
    check(bright(7, 1, now + std::chrono::milliseconds(80)) == 0, "flashes must expire");
    app->playing.store(false);
    check(bright(0, 1, now) == 0, "stopping playback must suppress flashes");
    session.held.store(1u << 1);
    check(bright(0, 1, now) == 0b010, "held pads still light while stopped");
}
