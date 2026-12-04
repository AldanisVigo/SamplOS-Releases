// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "drivers/clock_io.h"
#include "drivers/mixer.h"
#include "drivers/power_button.h"
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

int main(int argc, char** argv) {
    require(argc == 2, "Pass a SamplOS storage root containing the Room Keys bundle");
    juce::ScopedJuceInitialiser_GUI juce;
    HardwareMixer mixer("null");
    Platform platform;
    SystemServices services;
    ClockIo clock;
    CardShare card(services);
    PowerButton power;
    JackDetect jacks("null");
    UsbAudioOutput usbOutput;
    MidiPorts ports;
    Hardware hardware{mixer, platform, services, clock, card, power, jacks, usbOutput, ports};
    const juce::File root(argv[1]);
    const auto projects = root.getChildFile("OpenSampl/Projects");
    require(projects.createDirectory().wasOk(), "Test project folder");
    projects.getChildFile("Third Party Instrument Smoke.osampl").deleteFile();
    projects.getChildFile("Third Party Instrument Smoke.wav").deleteFile();

    const auto run = [&](bool reopen) {
        Session session;
        auto app = std::make_unique<OpenSamplApp>(nullptr, root);
        app->attach(session);
        const auto send = [&](MidiEvent midi, int pad = -1) {
            app->surface({midi, surface_input(midi), pad});
        };
        const auto button = [&](uint8_t key) {
            send({0x90, key, 127});
            send({0x80, key, 0});
        };
        const auto capture = [&](const char* name) {
            juce::Image screen(juce::Image::RGB, 320, 240, true);
            juce::Graphics g(screen);
            app->draw(g);
            const auto file = root.getChildFile(name);
            file.deleteFile();
            auto stream = file.createOutputStream();
            require(stream && juce::PNGImageFormat().writeImageToStream(screen, *stream), "Write keys UI");
        };
        send({0xb0, 19, 127});
        if (reopen) {
            const auto scan = app->command("os-project-rescan", "", hardware);
            const auto selected = app->command("os-project-select", "1", hardware);
            require(selected.rfind("OK", 0) == 0, "Select Room Keys project: " + scan + " / " + selected);
            require(app->command("os-load", "", hardware) == "OK loaded", "Reopen Room Keys project");
            button(6);
        } else {
            send({0x90, 49, 127});
            button(36); // SHIFT + SAMPLE SELECT opens Instruments.
            send({0x80, 49, 0});
            send({0xb0, 100, 63});
            capture("room-keys-browser.png");
            button(111);
            capture("room-keys-editor.png");
            if (std::getenv("SAMPLOS_CHECK_KEY_FEEDBACK")) {
                const auto keyDown = [&] {
                    juce::Image screen(juce::Image::RGB, 320, 240, true);
                    juce::Graphics g(screen);
                    app->draw(g);
                    unsigned count = 0;
                    for (int y = 98; y < 140; ++y)
                        for (int x = 12; x < 308; ++x)
                            count += screen.getPixelAt(x, y) == juce::Colour(0xfff6c36a);
                    return count;
                };
                const auto idle = keyDown();
                send({0x99, 36, 110}, 0);
                const auto one = keyDown();
                send({0x99, 37, 105}, 1);
                const auto chord = keyDown();
                send({0x89, 36, 0}, 0);
                const auto remaining = keyDown();
                send({0x89, 37, 0}, 1);
                require(one > idle + 100 && chord > one + 100 && remaining > idle + 100 &&
                        remaining < chord && keyDown() == idle, "Keyboard follows pad presses and releases");
            }
            button(13); // B2 opens the plug-in's factory programs.
            send({0xb0, 100, 1});
            button(111); // Soft Piano.
            button(12);
        }
        AudioBlock in{}, out{};
        for (int i = 0; i < 4; ++i) app->render(in, out);
        send({0x99, 36, 110}, 0);
        std::vector<int32_t> audio;
        float peak = 0.f, releasedPeak = 0.f;
        for (int i = 0; i < 220; ++i) {
            if (i == 68) send({0x89, 36, 0}, 0);
            app->render(in, out);
            for (int32_t sample : out) {
                const float value = float(sample) / 2147483647.f;
                if (i < 68) peak = std::max(peak, std::abs(value));
                if (i > 190) releasedPeak = std::max(releasedPeak, std::abs(value));
            }
            audio.insert(audio.end(), out.begin(), out.end());
        }
        std::cerr << (reopen ? "Reopened" : "Selected") << " piano peak " << peak << ", after release " << releasedPeak << '\n';
        require(peak > .003f && peak < .9f, "Room Keys should play from the sequence");
        require(releasedPeak < .001f, "Key release should settle");
        if (!reopen) {
            const auto note = app->command("os-midi", "add 0 60 0 48 110", hardware);
            require(note.rfind("OK note", 0) == 0, "Add sequenced note");
        }
        button(82);
        float sequencePeak = 0.f;
        for (int i = 0; i < 120; ++i) {
            app->render(in, out);
            for (int32_t sample : out) sequencePeak = std::max(sequencePeak, std::abs(float(sample) / 2147483647.f));
        }
        button(81);
        require(sequencePeak > .003f, "Sequencer plays the external instrument");
        if (!reopen) {
            require(app->command("os-project-name", "Third Party Instrument Smoke", hardware) == "OK project name", "Name Room Keys project");
            require(app->command("os-save", "", hardware) == "OK saved", "Save Room Keys assignment");
            std::ifstream project(projects.getChildFile("Third Party Instrument Smoke.osampl").getFullPathName().toStdString());
            std::string line;
            std::getline(project, line);
            require(line == "OPENSAMPL 57", "External assignment uses v57");
            while (std::getline(project, line) && line != "SEQUENCE_INSTRUMENTS_V33") {}
            std::getline(project, line);
            const uint32_t uid = (uint32_t('S') << 24) | (uint32_t('o') << 16) | (uint32_t('K') << 8) | uint32_t('1');
            require(line.rfind("11 1 " + std::to_string(uid) + " ", 0) == 0, "Stable external UID and preset saved");
            std::ofstream file(root.getChildFile("room-keys-audition.raw").getFullPathName().toStdString(), std::ios::binary);
            file.write(reinterpret_cast<const char*>(audio.data()), audio.size() * sizeof(int32_t));
        }
    };
    run(false);
    run(true);
}
