#include "opensampl/opensampl_app.h"
#include "drivers/clock_io.h"
#include "drivers/mixer.h"
#include "drivers/power_button.h"
#include <algorithm>
#include <chrono>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <thread>

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "Usage: native-session-smoke DISPOSABLE_SD_COPY\n";
        return 2;
    }
    try {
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
        const juce::File storage(argv[1]);
        const auto open = [&](OpenSamplApp& app, const std::string& filename) {
            std::istringstream list(app.command("os-project-list", "", hardware));
            std::string row;
            std::getline(list, row);
            for (int index = 1; std::getline(list, row); ++index) {
                if (row != filename) continue;
                if (app.command("os-project-select", std::to_string(index), hardware).rfind("OK", 0) != 0 ||
                    app.command("os-load", "", hardware) != "OK loaded")
                    throw std::runtime_error("Native project load failed: " + filename);
                return;
            }
            throw std::runtime_error("Project missing from native browser: " + filename);
        };
        const auto playAndDraw = [&](OpenSamplApp& app) {
            const auto send = [&](SurfaceButton button) {
                const auto key = surface_buttons[unsigned(button)].number;
                for (const uint8_t velocity : {uint8_t(127), uint8_t(0)}) {
                    const MidiEvent midi{0x90, key, velocity};
                    app.surface({midi, surface_input(midi)});
                }
            };
            send(SurfaceButton::Play);
            AudioBlock input{}, output{};
            bool sounding = false;
            for (int i = 0; i < 700; ++i) {
                app.render(input, output);
                sounding |= std::any_of(output.begin(), output.end(), [](int sample) { return sample != 0; });
                if (i % 10 == 0) std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            if (!sounding) throw std::runtime_error("Native renderer stayed silent after Play");
            juce::Image frame(juce::Image::RGB, 320, 240, true);
            juce::Graphics graphics(frame);
            app.draw(graphics);
            const auto background = frame.getPixelAt(0, 0);
            bool drewContent = false;
            for (int y = 0; y < frame.getHeight() && !drewContent; ++y)
                for (int x = 0; x < frame.getWidth() && !drewContent; ++x)
                    drewContent = frame.getPixelAt(x, y) != background;
            if (!drewContent) throw std::runtime_error("Native arranger render failed");
            send(SurfaceButton::Stop);
        };
        Session session;
        const auto saved = storage.getChildFile("OpenSampl/Projects/Studio round-trip.osampl");
        if (saved.exists()) throw std::runtime_error("Use a fresh disposable SD copy");
        {
            auto app = std::make_unique<OpenSamplApp>(nullptr, storage);
            app->attach(session);
            open(*app, "thanksgiving.osampl");
            playAndDraw(*app);
            if (app->command("os-project-name", "Studio round-trip", hardware) != "OK project name" ||
                app->command("os-save", "", hardware) != "OK saved")
                throw std::runtime_error("Native save failed");
        }
        const auto body = saved.loadFileAsString();
        if (!body.contains("/media/OPENSAMPLOS/") || body.contains(storage.getFullPathName()))
            throw std::runtime_error("Native save did not preserve portable SD paths");
        auto reopened = std::make_unique<OpenSamplApp>(nullptr, storage);
        reopened->attach(session);
        open(*reopened, "Studio round-trip.osampl");
        playAndDraw(*reopened);
        std::cout << "Native project browser, surface Play/Stop, audio, SD-path save, and reopen passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
