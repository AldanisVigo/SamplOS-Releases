// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/display_type.h"
#include "opensampl/opensampl_app.h"
#include "opensampl/opensampl_generate.h"
#include "opensampl/popup_style.h"
#include <opensampl-harmony-data.h>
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

struct GenerateController::Impl {
    enum class Stage { Closed, Prompt, Confirm, Running, Done, Error };
    struct Result {
        juce::File file;
        juce::String message;
    };
    std::atomic<Stage> stage {Stage::Closed};
    opensampl_lyrics::Editor editor {180};
    int pad = 0, pattern = 0, length = 0;
    bool useContext = true;
    std::array<bool, 16> consumedPads {};
    std::shared_ptr<const opensampl::Sample> original;
    juce::String context, message;
    std::future<Result> task;
    std::atomic<bool> cancel {false};
    std::atomic<int> progress {0};
};

GenerateController::GenerateController(OpenSamplApp& owner)
    : app(owner), impl(std::make_unique<Impl>()) {}

GenerateController::~GenerateController() { shutdown(); }

bool GenerateController::closed() const { return impl->stage.load() == Impl::Stage::Closed; }
bool GenerateController::active() const { return impl->stage.load() != Impl::Stage::Closed; }
bool GenerateController::promptOpen() const { return impl->stage.load() == Impl::Stage::Prompt; }
bool GenerateController::confirmOpen() const { return impl->stage.load() == Impl::Stage::Confirm; }
bool GenerateController::busy() const { return impl->task.valid(); }

void GenerateController::shutdown() {
    impl->cancel.store(true);
    if (impl->task.valid()) impl->task.wait();
}

juce::String GenerateController::generationContext() const {
    constexpr const char* notes[] {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
    const int pattern = app.activePattern.load();
    const float tempo = app.usesArrangerPlayback(app.page.load()) ? app.bpm.load() : app.tempoForSequence(pattern);
    juce::String result = app.tempoText(tempo) + " BPM";
    const bool instrumental = bool(std::atomic_load(&app.sequenceInstruments[size_t(pattern)]));
    std::array<float, 12> histogram {};
    const auto sequenceNotes = std::atomic_load(&app.midiPlayback);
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
    const auto mode = app.levelsMode.load();
    if (total > 0.f && bestScore - runnerUp > total * .06f)
        result += ", " + juce::String(notes[best % 12]) + (best < 12 ? " major" : " minor");
    else if (mode == 5)
        result += ", tonic " + juce::String(notes[std::clamp(app.levelsRoot.load(), 0, 11)]);
    if (mode == 5) result += ", " + juce::String(generationProgressionGenre());
    return result;
}

const char* GenerateController::generationProgressionGenre() const {
    const int genre = std::clamp(app.progressionGenre.load(), 0, int(std::size(opensampl_harmony::genres)) - 1);
    return opensampl_harmony::genres[genre].name;
}

bool GenerateController::surface(const SurfaceEvent& event) {
    const auto kind = event.midi.status & 0xf0;
    if (event.pad >= 0 && event.pad < 16) {
        auto& consumed = impl->consumedPads[size_t(event.pad)];
        if (kind == 0x80 || (kind == 0x90 && !event.midi.value)) {
            return std::exchange(consumed, false);
        }
        if (kind == 0x90 && impl->stage != Impl::Stage::Closed) {
            consumed = true;
            if (impl->stage == Impl::Stage::Prompt)
                impl->editor.tapPad(event.pad, OpenSamplApp::Clock::now(), false);
            return true;
        }
    }
    if (impl->stage == Impl::Stage::Closed) {
        if (!event.input.pressed || !app.shiftHeld.load() ||
            !is_button(event.input, SurfaceButton::KnobFx)) return false;
        if (app.manualOpen || app.settingsOpen || app.projectOperationVisible.load() ||
            (app.page.load() != 0 && (app.page.load() != 7 || app.flexerOpen.load() || app.lyricsOpen.load())))
            return false;
        open();
        return true;
    }
    if (is_button(event.input, SurfaceButton::Shift)) app.shiftHeld.store(event.input.pressed);
    if (is_control(event.input, SurfaceControl::MainVolume)) return false;
    if (impl->stage == Impl::Stage::Prompt && !event.syncing) {
        if (is_control(event.input, SurfaceControl::Wheel)) impl->editor.move(event.input.delta);
        if (is_control(event.input, SurfaceControl::K3)) impl->length = std::min(2, int(event.input.value) * 3 / 128);
    }
    if (!event.input.pressed) return true;
    if (is_button(event.input, SurfaceButton::TopLeft) ||
        is_button(event.input, SurfaceButton::Stop)) {
        if (impl->stage == Impl::Stage::Running) impl->cancel.store(true);
        else if (impl->stage == Impl::Stage::Confirm) impl->stage = Impl::Stage::Prompt;
        else {
            impl->stage = Impl::Stage::Closed;
            impl->original.reset();
        }
    } else if (impl->stage == Impl::Stage::Prompt && is_button(event.input, SurfaceButton::TopRight)) {
        impl->useContext = !impl->useContext;
    } else if (is_button(event.input, SurfaceButton::TopMiddle) ||
               is_button(event.input, SurfaceButton::WheelPush)) {
        if (impl->stage == Impl::Stage::Confirm) startGeneration();
        else if (impl->stage == Impl::Stage::Prompt) {
            impl->editor.commit();
            if (juce::String::fromUTF8(impl->editor.text.c_str()).trim().isEmpty()) {
                impl->message = "Enter a prompt first";
            } else if (impl->original) impl->stage = Impl::Stage::Confirm;
            else startGeneration();
        }
    }
    return true;
}

void GenerateController::open() {
    if (app.storageActivityInProgress() || app.playing.load()) {
        impl->message = "Stop transport or wait for the current task.";
        impl->stage = Impl::Stage::Error;
        return;
    }
    impl->pad = std::clamp(app.selectedPad.load(), 0, 127);
    impl->pattern = app.activePattern.load();
    impl->original = std::atomic_load(&app.slots[size_t(impl->pad)].sample);
    impl->context = generationContext();
    impl->editor.reset();
    impl->message.clear();
    impl->stage = Impl::Stage::Prompt;
}

void GenerateController::startGeneration() {
    const auto card = app.sampleStorageRoot();
    const auto runtime = card.getChildFile("SamplOS/AI");
    const auto models = runtime.getChildFile("Models");
    const auto executable = generatorExecutable(runtime);
    if (!executable.existsAsFile() ||
        !std::all_of(modelFiles.begin(), modelFiles.end(), [&](const char* name) {
            return models.getChildFile(name).existsAsFile();
        })) {
        impl->message = "Copy the AI pack to SamplOS/AI on the SD card.";
        impl->stage = Impl::Stage::Error;
        return;
    }
    const auto text = juce::String::fromUTF8(impl->editor.text.c_str()).trim();
    auto prompt = text + ". Single isolated one shot, clean audio.";
    if (impl->useContext) prompt += " Project context if musically relevant: " + impl->context + ".";
    const int duration = durations[size_t(impl->length)];
    const auto seed = juce::Random::getSystemRandom().nextInt();
    impl->progress.store(0);
    impl->cancel.store(false);
    impl->stage = Impl::Stage::Running;
    try {
        impl->task = std::async(std::launch::async, [this, card, models, executable, text, prompt, duration, seed]() -> Impl::Result {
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
            if (impl->cancel.load()) return {{}, "Generation canceled"};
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
            const auto deadline = OpenSamplApp::Clock::now() + std::chrono::minutes(10);
            int exitStatus = 0;
            while (true) {
                const auto done = ::waitpid(child.pid, &exitStatus, WNOHANG);
                if (done == child.pid) { child.pid = 0; break; }
                if (done < 0 && errno != EINTR) {
                    if (errno == ECHILD) child.pid = 0;
                    return {{}, "Lost contact with the generator"};
                }
                if (impl->cancel.load()) return {{}, "Generation canceled"};
                if (OpenSamplApp::Clock::now() >= deadline) return {{}, "Generation timed out"};
                std::ifstream stream(log.getFullPathName().toStdString());
                std::string line;
                int progress = 0;
                while (std::getline(stream, line)) {
                    int step = 0, count = 0;
                    if (line.compare(0, 6, "model:") == 0) progress = 8;
                    if (std::sscanf(line.c_str(), "step %d/%d", &step, &count) == 2 && count > 0)
                        progress = 10 + 80 * std::clamp(step, 0, count) / count;
                }
                impl->progress.store(std::max(impl->progress.load(), progress));
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
            }
            if (impl->cancel.load()) return {{}, "Generation canceled"};
            if (!WIFEXITED(exitStatus) || WEXITSTATUS(exitStatus) != 0 || !staged.getFile().existsAsFile())
                return {{}, "Generator failed. Check the AI pack and free memory."};
            impl->progress.store(94);
            if (!OpenSamplApp::decodeWav(staged.getFile())) return {{}, "The generator produced an unreadable WAV"};
            const auto name = juce::File::createLegalFileName(text.substring(0, 40)).trim();
            const auto destination = output.getNonexistentChildFile(name.isEmpty() ? "One shot" : name, ".wav");
            if (impl->cancel.load()) return {{}, "Generation canceled"};
            if (!staged.getFile().moveFileTo(destination)) return {{}, "Could not save the WAV to Generated Samples"};
            return {destination, {}};
        });
    } catch (...) {
        impl->message = "Could not start the generation task";
        impl->stage = Impl::Stage::Error;
    }
}

void GenerateController::service() {
    if (!impl->task.valid() || impl->task.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    Impl::Result result;
    try { result = impl->task.get(); }
    catch (...) { result.message = "The generation task failed"; }
    const bool saved = result.file != juce::File();
    impl->stage = saved ? Impl::Stage::Done : Impl::Stage::Error;
    if (saved) {
        const bool samePad = app.activePattern.load() == impl->pattern &&
            std::atomic_load(&app.slots[size_t(impl->pad)].sample) == impl->original;
        impl->message = samePad && app.assignFile(unsigned(impl->pad), result.file, true)
            ? "Saved and loaded to " + padName(impl->pad)
            : "Saved to SD. Pad assignment skipped.";
        impl->progress.store(100);
    } else impl->message = result.message;
    impl->original.reset();
}

void GenerateController::draw(juce::Graphics& g) {
    const auto paper = opensampl_popup::ink, quiet = opensampl_popup::muted;
    const auto accent = opensampl_popup::accent, panel = opensampl_popup::surface;
    const auto text = [&](const juce::String& str, int y, float size, juce::Colour colour) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.drawFittedText(str, 12, y, 296, 30, juce::Justification::centredLeft, 2);
    };
    const auto stage = impl->stage.load();
    opensampl_popup::screen(g);
    text("Generate Sample", 5, 21, paper);
    if (stage != Impl::Stage::Prompt)
        opensampl_popup::card(g, {8.f, 61.f, 304.f, 108.f});
    if (stage == Impl::Stage::Prompt) {
        text("PAD " + padName(impl->pad) + "   K3 LENGTH " + juce::String(durations[size_t(impl->length)]) + "s", 32, 12, accent);
        text(impl->useContext ? impl->context : juce::String("Project context off"), 52, 11, quiet);
        g.setColour(panel);
        g.fillRoundedRectangle(10.f, 81.f, 300.f, 47.f, 4.f);
        OpenSamplApp::drawKeypadInput(g, impl->editor, "e.g. Dry punchy kick drum", {16, 87, 288, 30}, 13.f, paper);
        text(impl->message, 119, 10, quiet);
        app.drawPhoneKeypad(g, 141, false);
        text("B1 BACK      B2 GENERATE      B3 CONTEXT", 213, 10, accent);
    } else if (stage == Impl::Stage::Confirm) {
        text("Replace the sample on pad " + padName(impl->pad) + "?", 75, 15, paper);
        text("B1 BACK                          B2 REPLACE", 191, 11, accent);
    } else if (stage == Impl::Stage::Running) {
        const int progress = impl->progress.load();
        text(impl->cancel.load() ? "Canceling..." : progress < 8 ? "Loading model..." :
            progress < 90 ? "Generating one-shot..." : "Decoding and saving WAV...", 66, 15, paper);
        g.setColour(opensampl_popup::background);
        g.fillRoundedRectangle(12.f, 109.f, 296.f, 12.f, 4.f);
        g.setColour(opensampl_popup::red);
        g.fillRoundedRectangle(12.f, 109.f, 296.f * float(progress) / 100.f, 12.f, 4.f);
        text(juce::String(progress) + "%     SD / Generated Samples", 126, 12, quiet);
        text("B1 CANCEL", 191, 11, accent);
    } else {
        text(impl->message, 75, 15, paper);
        if (stage == Impl::Stage::Done) text("SD / Generated Samples", 109, 13, quiet);
        text("B1 CLOSE", 191, 11, accent);
    }
}
