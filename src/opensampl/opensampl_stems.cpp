// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/display_type.h"
#include "opensampl/opensampl_app.h"
#include "opensampl/popup_style.h"
#include <algorithm>
#include <chrono>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <fstream>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <sys/stat.h>

extern char** environ;

namespace {
constexpr std::array<const char*,4> stemNames {{"Vocals", "Drums", "Bass", "Other"}};
constexpr std::array<const char*,4> stemFiles {{"vocals.wav", "drums.wav", "bass.wav", "other.wav"}};

juce::String padLabel(int pad) {
    return juce::String::charToString(juce::juce_wchar('A' + pad / 16)) +
        juce::String(pad % 16 + 1);
}
}

bool OpenSamplApp::stemSurface(const SurfaceEvent& event) {
    if (page.load() != 1 || editTab.load() != 9) return false;
    if (stemDestinations.front() < 0) {
        const int first = activeBank.load() * 16;
        int dest = 0;
        for (int n = 0; n < 128 && dest < int(stemDestinations.size()); ++n) {
            const int pad = (first + n) % 128;
            if (!std::atomic_load(&slots[size_t(pad)].sample)) stemDestinations[size_t(dest++)] = pad;
        }
        for (; dest < int(stemDestinations.size()); ++dest) {
            int pad = first;
            while (std::find(stemDestinations.begin(), stemDestinations.end(), pad) != stemDestinations.end())
                pad = (pad + 1) % 128;
            stemDestinations[size_t(dest)] = pad;
        }
    }
    const bool plus = is_button(event.input, SurfaceButton::Plus);
    const bool minus = is_button(event.input, SurfaceButton::Minus);
    const bool wheel = !event.syncing && is_control(event.input, SurfaceControl::Wheel);
    const bool toggle = is_button(event.input, SurfaceButton::WheelPush);
    const bool separate = is_button(event.input, SurfaceButton::TopRight);
    const bool directPad = shiftHeld.load() && event.pad >= 0 && event.pad < 16 &&
        (event.midi.status & 0xf0) == 0x90 && event.midi.value > 0;
    if (event.pad >= 0 && event.pad < 16 &&
        ((event.midi.status & 0xf0) == 0x80 || ((event.midi.status & 0xf0) == 0x90 && event.midi.value == 0)) &&
        shiftedPadConsumed[size_t(event.pad)].exchange(false)) return true;
    if (!wheel && !plus && !minus && !toggle && !separate && !directPad) return false;
    if (!wheel && !directPad && !event.input.pressed) return true;
    if (directPad) shiftedPadConsumed[size_t(event.pad)].store(true);
    if (separate) {
        if (stemTask.valid()) stemCancel.store(true, std::memory_order_release);
        else startStemSeparation();
    } else if (!stemTask.valid()) {
        if (toggle) stemMask ^= 1 << stemSelection;
        else if (wheel && !shiftHeld.load()) stemSelection = std::clamp(stemSelection + event.input.delta, 0, 3);
        else {
            int& destination = stemDestinations[size_t(stemSelection)];
            if (directPad) destination = activeBank.load() * 16 + event.pad;
            else {
                const int delta = wheel ? event.input.delta : plus ? 1 : -1;
                destination = std::clamp(destination + delta, 0, 127);
            }
        }
        stemStatus.clear();
    }
    return true;
}

void OpenSamplApp::startStemSeparation(bool smartKit) {
    const auto& slot = slots[size_t(std::clamp(selectedPad.load(), 0, 127))];
    const auto source = std::atomic_load(&slot.sample);
    if (!source) { stemStatus = "Select a source sample first"; return; }
    if (!smartKit && !stemMask) { stemStatus = "Enable at least one stem"; return; }
    std::array<bool,128> used {};
    for (size_t i = 0; !smartKit && i < stemDestinations.size(); ++i) {
        if (!(stemMask & (1 << i))) continue;
        const auto dest = size_t(stemDestinations[i]);
        if (used[dest]) { stemStatus = "Choose a different pad for each stem"; return; }
        used[dest] = true;
        stemDestinationsBeforeJob[i] = std::atomic_load(&slots[dest].sample);
    }
    stemSequence = activePattern.load();
    stemJobPads = stemDestinations;
    const int mask = smartKit ? smartKitStemMask() : stemMask;
    const auto card = sampleStorageRoot();
    const auto runtime = card.getChildFile("OpenSampl/StemRuntime");
    if (!runtime.getChildFile("stem-worker").existsAsFile() ||
        !runtime.getChildFile("lib/libonnxruntime.so.1").existsAsFile()) {
        stemStatus = "Stem pack missing from OpenSampl/StemRuntime";
        return;
    }
    for (size_t i = 0; i < stemNames.size(); ++i) {
        if (!(mask & (1 << i))) continue;
        if (!runtime.getChildFile("Models").getChildFile(juce::String(stemFiles[i]).dropLastCharacters(4) + ".onnx").existsAsFile()) {
            stemStatus = juce::String(stemNames[i]) + " model missing";
            return;
        }
    }
    const size_t begin = std::min(source->frames(), size_t(slot.start.load() * source->frames()));
    const size_t end = std::min(source->frames(), size_t(slot.end.load() * source->frames()));
    if (end <= begin) { stemStatus = "The sample trim range is empty"; return; }
    if (smartKit && end - begin > size_t(source->rate * 25.)) {
        stemStatus = "Trim the source to 25 seconds or less";
        return;
    }
    stemCancel.store(false, std::memory_order_release);
    stemProgress.store(0, std::memory_order_relaxed);
    stemStatus = "Preparing trimmed sample";
    stemSourceName = source->name;
    try {
        stemTask = std::async(std::launch::async, [this, source, card, runtime, begin, end, mask, smartKit] {
            StemResult result;
            const auto fail = [&](const char* message) {
                result.message = message;
                return result;
            };
            char temp[] = "/run/opensampl-stems-XXXXXX";
            if (!::mkdtemp(temp)) return fail("Could not prepare RAM workspace");
            struct Cleanup {
                juce::File directory;
                ~Cleanup() { directory.deleteRecursively(); }
            } cleanup {juce::File(temp)};
            const auto work = cleanup.directory;
            const auto binary = work.getChildFile("stem-worker");
            const auto lib = work.getChildFile("lib");
            if (!lib.createDirectory() || !runtime.getChildFile("stem-worker").copyFileTo(binary) ||
                !runtime.getChildFile("lib/libonnxruntime.so.1").copyFileTo(lib.getChildFile("libonnxruntime.so.1")) ||
                ::chmod(binary.getFullPathName().toRawUTF8(), 0700) != 0)
                return fail("Could not stage the separator in RAM");
            const auto input = work.getChildFile("input.wav");
            if (!writeFloatWav(input, source->stereo.data() + begin * 2, end - begin, uint32_t(source->rate)))
                return fail("Could not write the trimmed sample");
            const auto output = card.getChildFile("OpenSampl/Stems");
            if (!output.createDirectory()) return fail("Could not open the SD Stems folder");
            const auto staging = output.getChildFile("." + work.getFileName());
            Cleanup partial {staging};
            const auto status = work.getChildFile("progress");
            if (stemCancel.load(std::memory_order_acquire)) return fail("Separation canceled");
            std::array<std::string, 7> args {{binary.getFullPathName().toStdString(),
                runtime.getChildFile("Models").getFullPathName().toStdString(),
                input.getFullPathName().toStdString(), staging.getFullPathName().toStdString(),
                "2", status.getFullPathName().toStdString(), std::to_string(mask)}};
            std::array<char*, 8> argv {};
            for (size_t i = 0; i < args.size(); ++i) argv[i] = args[i].data();
            posix_spawn_file_actions_t actions;
            if (posix_spawn_file_actions_init(&actions) != 0) return fail("Could not prepare the separator");
            const int redirectOut = posix_spawn_file_actions_addopen(&actions, 1, "/dev/null", O_WRONLY, 0);
            const int redirectErr = posix_spawn_file_actions_adddup2(&actions, 1, 2);
            pid_t child = 0;
            const int launch = redirectOut || redirectErr ? -1 :
                posix_spawn(&child, argv[0], &actions, nullptr, argv.data(), environ);
            posix_spawn_file_actions_destroy(&actions);
            if (launch != 0) return fail("Could not start the separator");
            struct Worker {
                pid_t pid;
                ~Worker() {
                    if (pid <= 0) return;
                    ::kill(pid, SIGKILL);
                    while (::waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {}
                }
            } worker {child};
            const auto deadline = Clock::now() + std::chrono::minutes(15);
            std::string previousMessage;
            int exitStatus = 0;
            while (true) {
                const pid_t done = ::waitpid(child, &exitStatus, WNOHANG);
                if (done == child) {
                    worker.pid = 0;
                    break;
                }
                if (done < 0 && errno != EINTR) {
                    if (errno == ECHILD) worker.pid = 0;
                    return fail("Lost contact with the separator");
                }
                if (stemCancel.load(std::memory_order_acquire) || Clock::now() >= deadline)
                    return fail(stemCancel.load() ? "Separation canceled" : "Separator timed out");
                if (status.existsAsFile()) {
                    std::ifstream state(status.getFullPathName().toStdString());
                    std::string phase, message;
                    int percent = 0;
                    if (state >> phase >> percent) {
                        std::getline(state >> std::ws, message);
                        stemProgress.store(std::clamp(percent, 0, 99), std::memory_order_relaxed);
                        if (message != previousMessage) {
                            std::atomic_store(&stemLiveMessage,
                                std::make_shared<const juce::String>(juce::String::fromUTF8(message.c_str())));
                            previousMessage = std::move(message);
                        }
                    }
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
            }
            if (!WIFEXITED(exitStatus) || WEXITSTATUS(exitStatus) != 0 ||
                !staging.getChildFile("COMPLETE").existsAsFile()) {
                const auto lines = juce::StringArray::fromLines(status.loadFileAsString());
                if (lines.size() >= 2 && lines[0].startsWith("error")) {
                    result.message = lines[1];
                    return result;
                }
                return fail("Separator failed. Check the stem pack and free SD space");
            }
            if (smartKit) {
                if (stemCancel.load(std::memory_order_acquire)) return fail("Separation canceled");
                for (size_t i = 0; i < result.samples.size(); ++i) {
                    if (!(mask & (1 << i))) continue;
                    if (stemCancel.load(std::memory_order_acquire)) return fail("Separation canceled");
                    result.samples[i] = decodeWav(staging.getChildFile(stemFiles[i]));
                    if (!result.samples[i]) return fail("Could not load a SmartKit stem");
                }
                stemProgress.store(100, std::memory_order_relaxed);
                return result;
            }
            const auto final = output.getNonexistentChildFile(
                juce::File::createLegalFileName(source->name.upToLastOccurrenceOf(".", false, false)) +
                "-" + work.getFileName().getLastCharacters(6), "", false);
            if (!staging.moveFileTo(final)) return fail("Could not save separated stems to the SD card");
            for (size_t i = 0; i < result.samples.size(); ++i) {
                if (!(mask & (1 << i))) continue;
                result.samples[i] = decodeWav(final.getChildFile(stemFiles[i]));
                if (!result.samples[i]) return fail("Stems saved to SD. A stem could not be loaded");
            }
            stemProgress.store(100, std::memory_order_relaxed);
            return result;
        });
    } catch (const std::exception&) {
        stemStatus = "Could not start the separator";
    }
}

void OpenSamplApp::serviceStemSeparation() {
    if (!stemTask.valid() || stemTask.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    std::atomic_store(&stemLiveMessage, std::shared_ptr<const juce::String>{});
    StemResult result;
    try { result = stemTask.get(); }
    catch (const std::exception&) { result.message = "Separator did not finish"; }
    if (smartKitStage == SmartKitStage::Separating) {
        if (stemCancel.load()) closeSmartKit();
        else if (result.message.isNotEmpty()) {
            smartKitStage = SmartKitStage::Setup;
            smartKitStatus = result.message;
        } else {
            smartKitStems = std::move(result.samples);
            startSmartKitAnalysis();
        }
        return;
    }
    if (result.message.isNotEmpty()) { stemStatus = result.message; return; }
    if (activePattern.load() != stemSequence) {
        stemStatus = "Saved to OpenSampl/Stems. Sequence changed";
        return;
    }
    for (size_t i = 0; i < result.samples.size(); ++i) {
        if (result.samples[i] && std::atomic_load(&slots[size_t(stemJobPads[i])].sample) != stemDestinationsBeforeJob[i]) {
            stemStatus = "Saved to OpenSampl/Stems. Destination pads changed";
            return;
        }
    }
    juce::StringArray assigned;
    for (size_t i = 0; i < result.samples.size(); ++i) {
        if (!result.samples[i]) continue;
        const auto pad = size_t(stemJobPads[i]);
        auto& slot = slots[pad];
        slot.start.store(0.f); slot.end.store(1.f);
        slot.mono.store(true);
        std::atomic_store(&slot.sample, std::move(result.samples[i]));
        std::atomic_store(&slot.keygroup, std::shared_ptr<const KeygroupProgram>{});
        captureSoundKitPad(stemSequence, unsigned(pad));
        assigned.add(padLabel(int(pad)));
    }
    typedDrumParametersDirty.store(true, std::memory_order_release);
    stemStatus = "Stems assigned to " + assigned.joinIntoString(", ");
}

void OpenSamplApp::drawStems(juce::Graphics& g, const juce::String& source) {
    const auto ink = opensampl_popup::ink, dim = opensampl_popup::muted;
    const auto accent = opensampl_popup::accent, panel = opensampl_popup::surface;
    const auto text = [&](const juce::String& value, int x, int y, int w, int h, float font,
                          juce::Colour colour, juce::Justification align = juce::Justification::centredLeft) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(font)));
        g.drawFittedText(value, x, y, w, h, align, 1);
    };
    text(stemTask.valid() ? stemSourceName : source, 10, 83, 300, 16, 11, ink);
    const int first = activeBank.load() * 16;
    for (size_t i = 0; i < stemNames.size(); ++i) {
        const int y = 102 + int(i) * 22;
        const int pad = stemDestinations[i] < 0 ? first + int(i) : stemDestinations[i];
        const bool selected = int(i) == stemSelection;
        const bool enabled = stemMask & (1 << i);
        const bool occupied = std::atomic_load(&slots[size_t(pad)].sample) != nullptr;
        g.setColour(selected ? opensampl_popup::selected : panel);
        g.fillRoundedRectangle(9.f, float(y), 302.f, 20.f, 3.f);
        text(stemNames[i], 17, y, 119, 20, 13, enabled ? ink : dim);
        text(enabled ? "ON" : "OFF", 138, y, 39, 20, 10, enabled ? accent : dim);
        text(occupied && enabled ? "REPLACE " + padLabel(pad) : "PAD " + padLabel(pad),
             177, y, 123, 20, 11, enabled ? ink : dim, juce::Justification::centredRight);
    }
    if (stemTask.valid()) {
        const auto live = std::atomic_load(&stemLiveMessage);
        const auto label = stemCancel.load() ? juce::String("Canceling") : live ? *live : stemStatus;
        const int progress = stemProgress.load();
        text(label, 10, 191, 249, 17, 10, ink);
        text(juce::String(progress) + "%", 260, 191, 49, 17, 11, accent, juce::Justification::centredRight);
        g.setColour(panel); g.fillRect(10, 211, 300, 5);
        g.setColour(accent); g.fillRect(10, 211, 3 * progress, 5);
    } else {
        text(stemStatus.isNotEmpty() ? stemStatus : "B3 SEPARATE  |  RESULTS SAVE TO SD",
             10, 195, 300, 21, 11, accent);
    }
    text("WHEEL SELECT   PUSH TOGGLE   +/- PAD   SHIFT+PAD ASSIGN",
         10, 222, 300, 15, 8.5f, dim);
}
