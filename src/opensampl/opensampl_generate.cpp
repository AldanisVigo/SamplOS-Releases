// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/display_type.h"
#include "opensampl/opensampl_app.h"
#include "opensampl/popup_style.h"
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <fcntl.h>
#include <fstream>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <utility>
#if defined(__linux__) && defined(__aarch64__)
#include <asm/hwcap.h>
#include <sys/auxv.h>
#endif

namespace {
constexpr std::array<int, 3> durations {1, 2, 4};
constexpr std::array<const char*, 3> modelFiles {
    "stable-audio-open-small-dit-0.3B-v1.0-Q5_K_M.gguf",
    "t5-base-encoder-0.1B-v1.0-Q4_K_M.gguf",
    "stable-audio-open-small-oobleck-v1.0-F16.gguf"
};

juce::String padName(int pad) {
    return juce::String::charToString(juce::juce_wchar('A' + pad / 16)) + juce::String(1 + pad % 16);
}

juce::File generatorExecutable(const juce::File& runtime) {
#if defined(__linux__) && defined(__aarch64__)
    constexpr unsigned long required = HWCAP_ASIMD | HWCAP_ATOMICS | HWCAP_CRC32 |
                                       HWCAP_FPHP | HWCAP_ASIMDHP | HWCAP_ASIMDDP;
    const auto optimized = runtime.getChildFile("sat-generate-a55");
    if ((::getauxval(AT_HWCAP) & required) == required && optimized.existsAsFile())
        return optimized;
#endif
    return runtime.getChildFile("sat-generate");
}

struct RemoveDirectory {
    juce::File path;
    ~RemoveDirectory() { path.deleteRecursively(); }
};

struct GeneratorProcess {
    pid_t pid = 0;
    ~GeneratorProcess() {
        if (pid <= 0) return;
        ::kill(pid, SIGKILL);
        while (::waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {}
    }
};
}

juce::String OpenSamplApp::generationContext() const {
    constexpr const char* notes[] {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
    const int pattern = activePattern.load();
    const int tempo = usesArrangerPlayback(page.load()) ? bpm.load() : tempoForSequence(pattern);
    juce::String result = juce::String(tempo) + " BPM";
    const bool instrumental = bool(std::atomic_load(&sequenceInstruments[size_t(pattern)]));
    std::array<float, 12> histogram {};
    const auto sequenceNotes = std::atomic_load(&midiPlayback);
    for (const auto& note : sequenceNotes->notes) {
        if (note.pattern != pattern || note.pitch < 0 || note.pitch > 127 ||
            (!instrumental && note.pitch == midi_grid::drum_key_for_pad(note.lane))) continue;
        const int pitch = instrumental ? note.pitch : midi_grid::sampler_pitch_for_note(note.lane, note.pitch);
        histogram[size_t((pitch % 12 + 12) % 12)] += std::clamp(note.length, 1, 64) * std::clamp(note.velocity, 1, 127);
    }
    int best = 0;
    float bestScore = 0.f, runnerUp = 0.f, total = 0.f;
    for (auto weight : histogram) total += weight;
    if (std::count_if(histogram.begin(), histogram.end(), [](float w) { return w > 0.f; }) >= 3) {
        constexpr int scaleMasks[] {0xAB5, 0x5AD};
        for (int key = 0; key < 24; ++key) {
            const int root = key % 12;
            float score = 0.35f * histogram[size_t(root)];
            for (int offset = 0; offset < 12; ++offset)
                if (scaleMasks[key / 12] & (1 << offset)) score += histogram[size_t((root + offset) % 12)];
            if (score > bestScore) {
                runnerUp = bestScore;
                bestScore = score;
                best = key;
            } else runnerUp = std::max(runnerUp, score);
        }
    }
    const auto mode = levelsMode.load();
    if (total > 0.f && bestScore - runnerUp > total * .06f)
        result += ", " + juce::String(notes[best % 12]) + (best < 12 ? " major" : " minor");
    else if (mode == 5)
        result += ", tonic " + juce::String(notes[std::clamp(levelsRoot.load(), 0, 11)]);
    if (mode == 5) result += ", " + juce::String(generationProgressionGenre());
    return result;
}

bool OpenSamplApp::generationSurface(const SurfaceEvent& event) {
    const auto kind = event.midi.status & 0xf0;
    if (event.pad >= 0 && event.pad < 16) {
        auto& consumed = generateConsumedPads[size_t(event.pad)];
        if (kind == 0x80 || (kind == 0x90 && !event.midi.value)) {
            return std::exchange(consumed, false);
        }
        if (kind == 0x90 && generateStage != GenerateStage::Closed) {
            consumed = true;
            if (generateStage == GenerateStage::Prompt)
                generateEditor.tapPad(event.pad, Clock::now(), false);
            return true;
        }
    }
    if (generateStage == GenerateStage::Closed) {
        if (!event.input.pressed || !shiftHeld.load() ||
            !is_button(event.input, SurfaceButton::KnobFx)) return false;
        if (manualOpen || settingsOpen || projectOperationVisible.load() ||
            (page.load() != 0 && (page.load() != 7 || flexerOpen.load() || lyricsOpen.load())))
            return false;
        openGeneration();
        return true;
    }
    if (is_button(event.input, SurfaceButton::Shift)) shiftHeld.store(event.input.pressed);
    if (is_control(event.input, SurfaceControl::MainVolume)) return false;
    if (generateStage == GenerateStage::Prompt && !event.syncing) {
        if (is_control(event.input, SurfaceControl::Wheel)) generateEditor.move(event.input.delta);
        if (is_control(event.input, SurfaceControl::K3)) generateLength = std::min(2, int(event.input.value) * 3 / 128);
    }
    if (!event.input.pressed) return true;
    if (is_button(event.input, SurfaceButton::TopLeft) ||
        is_button(event.input, SurfaceButton::Stop)) {
        if (generateStage == GenerateStage::Running) generateCancel.store(true);
        else if (generateStage == GenerateStage::Confirm) generateStage = GenerateStage::Prompt;
        else {
            generateStage = GenerateStage::Closed;
            generateOriginal.reset();
        }
    } else if (generateStage == GenerateStage::Prompt && is_button(event.input, SurfaceButton::TopRight)) {
        generateUseContext = !generateUseContext;
    } else if (is_button(event.input, SurfaceButton::TopMiddle) ||
               is_button(event.input, SurfaceButton::WheelPush)) {
        if (generateStage == GenerateStage::Confirm) startGeneration();
        else if (generateStage == GenerateStage::Prompt) {
            generateEditor.commit();
            if (juce::String::fromUTF8(generateEditor.text.c_str()).trim().isEmpty()) {
                generateMessage = "Enter a prompt first";
            } else if (generateOriginal) generateStage = GenerateStage::Confirm;
            else startGeneration();
        }
    }
    return true;
}

void OpenSamplApp::openGeneration() {
    if (storageActivityInProgress() || playing.load()) {
        generateMessage = "Stop transport or wait for the current task.";
        generateStage = GenerateStage::Error;
        return;
    }
    generatePad = std::clamp(selectedPad.load(), 0, 127);
    generatePattern = activePattern.load();
    generateOriginal = std::atomic_load(&slots[size_t(generatePad)].sample);
    generateContext = generationContext();
    generateEditor.reset();
    generateMessage.clear();
    generateStage = GenerateStage::Prompt;
}

void OpenSamplApp::startGeneration() {
    const auto card = sampleStorageRoot();
    const auto runtime = card.getChildFile("OpenSampl/AI");
    const auto models = runtime.getChildFile("Models");
    const auto executable = generatorExecutable(runtime);
    if (!executable.existsAsFile() ||
        !std::all_of(modelFiles.begin(), modelFiles.end(), [&](const char* name) {
            return models.getChildFile(name).existsAsFile();
        })) {
        generateMessage = "Copy the AI pack to OpenSampl/AI on the SD card.";
        generateStage = GenerateStage::Error;
        return;
    }
    const auto text = juce::String::fromUTF8(generateEditor.text.c_str()).trim();
    auto prompt = text + ". Single isolated one shot, clean audio.";
    if (generateUseContext) prompt += " Project context if musically relevant: " + generateContext + ".";
    const int duration = durations[size_t(generateLength)];
    const auto seed = juce::Random::getSystemRandom().nextInt();
    generateProgress.store(0);
    generateCancel.store(false);
    generateStage = GenerateStage::Running;
    try {
        generateTask = std::async(std::launch::async, [this, card, models, executable, text, prompt, duration, seed]() -> GenerateResult {
            char workspace[] = "/run/opensampl-ai-XXXXXX";
            if (!::mkdtemp(workspace)) return {{}, "Could not open the generator workspace"};
            const RemoveDirectory cleanup {juce::File(workspace)};
            const auto binary = cleanup.path.getChildFile("sat-generate");
            if (!executable.copyFileTo(binary) || ::chmod(binary.getFullPathName().toRawUTF8(), 0700) != 0)
                return {{}, "Could not prepare the generator"};
            const auto output = card.getChildFile("Generated Samples");
            if (!output.createDirectory()) return {{}, "Could not open Generated Samples on the SD card"};
            juce::TemporaryFile staged(output.getChildFile("sample.wav"), juce::TemporaryFile::useHiddenFile);
            const auto log = cleanup.path.getChildFile("progress");
            std::array<std::string, 17> args {
                binary.getFullPathName().toStdString(), "--model", "arc",
                "--dit", models.getChildFile(modelFiles[0]).getFullPathName().toStdString(),
                "--t5", models.getChildFile(modelFiles[1]).getFullPathName().toStdString(),
                "--ae", models.getChildFile(modelFiles[2]).getFullPathName().toStdString(),
                "--prompt", prompt.toStdString(), "--seconds", std::to_string(duration),
                "--seed", std::to_string(uint32_t(seed)), "--out", staged.getFile().getFullPathName().toStdString()
            };
            std::array<char*, 18> argv {};
            for (size_t i = 0; i < args.size(); ++i) argv[i] = args[i].data();
            // Keep one core available for the surface and audio while transport is stopped.
            const auto onlineCores = ::sysconf(_SC_NPROCESSORS_ONLN);
            const auto workerCores = std::clamp(onlineCores, 2L, 4L) - 1;
            char cpu[] = "SA3_DEVICE=cpu";
            auto threads = "SA3_THREADS=" + std::to_string(workerCores);
            char* env[] {cpu, threads.data(), nullptr};
            if (generateCancel.load()) return {{}, "Generation canceled"};
            posix_spawn_file_actions_t actions;
            if (::posix_spawn_file_actions_init(&actions) != 0) return {{}, "Could not prepare the generator"};
            const int out = ::posix_spawn_file_actions_addopen(&actions, 1, log.getFullPathName().toRawUTF8(),
                O_CREAT | O_WRONLY | O_TRUNC, 0600);
            const int err = ::posix_spawn_file_actions_adddup2(&actions, 1, 2);
            GeneratorProcess child;
            const int launch = out || err ? -1 :
                ::posix_spawn(&child.pid, argv[0], &actions, nullptr, argv.data(), env);
            ::posix_spawn_file_actions_destroy(&actions);
            if (launch != 0) { child.pid = 0; return {{}, "Could not start the ARM generator"}; }
            const auto deadline = Clock::now() + std::chrono::minutes(10);
            int exitStatus = 0;
            while (true) {
                const auto done = ::waitpid(child.pid, &exitStatus, WNOHANG);
                if (done == child.pid) { child.pid = 0; break; }
                if (done < 0 && errno != EINTR) {
                    if (errno == ECHILD) child.pid = 0;
                    return {{}, "Lost contact with the generator"};
                }
                if (generateCancel.load()) return {{}, "Generation canceled"};
                if (Clock::now() >= deadline) return {{}, "Generation timed out"};
                std::ifstream stream(log.getFullPathName().toStdString());
                std::string line;
                int progress = 0;
                while (std::getline(stream, line)) {
                    int step = 0, count = 0;
                    if (line.compare(0, 6, "model:") == 0) progress = 8;
                    if (std::sscanf(line.c_str(), "step %d/%d", &step, &count) == 2 && count > 0)
                        progress = 10 + 80 * std::clamp(step, 0, count) / count;
                }
                generateProgress.store(std::max(generateProgress.load(), progress));
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
            }
            if (generateCancel.load()) return {{}, "Generation canceled"};
            if (!WIFEXITED(exitStatus) || WEXITSTATUS(exitStatus) != 0 || !staged.getFile().existsAsFile())
                return {{}, "Generator failed. Check the AI pack and free memory."};
            generateProgress.store(94);
            if (!decodeWav(staged.getFile())) return {{}, "The generator produced an unreadable WAV"};
            const auto name = juce::File::createLegalFileName(text.substring(0, 40)).trim();
            const auto destination = output.getNonexistentChildFile(name.isEmpty() ? "One shot" : name, ".wav");
            if (generateCancel.load()) return {{}, "Generation canceled"};
            if (!staged.getFile().moveFileTo(destination)) return {{}, "Could not save the WAV to Generated Samples"};
            return {destination, {}};
        });
    } catch (...) {
        generateMessage = "Could not start the generation task";
        generateStage = GenerateStage::Error;
    }
}

void OpenSamplApp::serviceGeneration() {
    if (!generateTask.valid() || generateTask.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    GenerateResult result;
    try { result = generateTask.get(); }
    catch (...) { result.message = "The generation task failed"; }
    const bool saved = result.file != juce::File();
    generateStage = saved ? GenerateStage::Done : GenerateStage::Error;
    if (saved) {
        const bool samePad = activePattern.load() == generatePattern &&
            std::atomic_load(&slots[size_t(generatePad)].sample) == generateOriginal;
        generateMessage = samePad && assignFile(unsigned(generatePad), result.file, true)
            ? "Saved and loaded to " + padName(generatePad)
            : "Saved to SD. Pad assignment skipped.";
        generateProgress.store(100);
    } else generateMessage = result.message;
    generateOriginal.reset();
}

void OpenSamplApp::drawGeneration(juce::Graphics& g) {
    const auto paper = opensampl_popup::ink, quiet = opensampl_popup::muted;
    const auto accent = opensampl_popup::accent, panel = opensampl_popup::surface;
    const auto text = [&](const juce::String& str, int y, float size, juce::Colour colour) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.drawFittedText(str, 12, y, 296, 30, juce::Justification::centredLeft, 2);
    };
    opensampl_popup::screen(g);
    text("Generate Sample", 5, 21, paper);
    if (generateStage != GenerateStage::Prompt)
        opensampl_popup::card(g, {8.f, 61.f, 304.f, 108.f});
    if (generateStage == GenerateStage::Prompt) {
        text("PAD " + padName(generatePad) + "   K3 LENGTH " + juce::String(durations[size_t(generateLength)]) + "s", 32, 12, accent);
        text(generateUseContext ? generateContext : juce::String("Project context off"), 52, 11, quiet);
        g.setColour(panel);
        g.fillRoundedRectangle(10.f, 81.f, 300.f, 47.f, 4.f);
        const auto prompt = juce::String::fromUTF8(generateEditor.text.c_str());
        const int cursor = juce::String::fromUTF8(generateEditor.text.data(), int(generateEditor.cursor)).length();
        const int first = std::max(0, cursor - 24);
        const auto displayed = prompt.substring(first, cursor) + "|" + prompt.substring(cursor, first + 36);
        text(prompt.isEmpty() ? "e.g. Dry punchy kick drum" : displayed, 87, 13, paper);
        text(generateMessage, 119, 10, quiet);
        drawPhoneKeypad(g, 141, false);
        text("B1 BACK      B2 GENERATE      B3 CONTEXT", 213, 10, accent);
    } else if (generateStage == GenerateStage::Confirm) {
        text("Replace the sample on pad " + padName(generatePad) + "?", 75, 15, paper);
        text("B1 BACK                          B2 REPLACE", 191, 11, accent);
    } else if (generateStage == GenerateStage::Running) {
        const int progress = generateProgress.load();
        text(generateCancel.load() ? "Canceling..." : progress < 8 ? "Loading model..." :
            progress < 90 ? "Generating one-shot..." : "Decoding and saving WAV...", 66, 15, paper);
        g.setColour(opensampl_popup::background);
        g.fillRoundedRectangle(12.f, 109.f, 296.f, 12.f, 4.f);
        g.setColour(opensampl_popup::red);
        g.fillRoundedRectangle(12.f, 109.f, 296.f * float(progress) / 100.f, 12.f, 4.f);
        text(juce::String(progress) + "%     SD / Generated Samples", 126, 12, quiet);
        text("B1 CANCEL", 191, 11, accent);
    } else {
        text(generateMessage, 75, 15, paper);
        if (generateStage == GenerateStage::Done) text("SD / Generated Samples", 109, 13, quiet);
        text("B1 CLOSE", 191, 11, accent);
    }
}
