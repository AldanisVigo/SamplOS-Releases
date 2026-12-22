// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/sample_browser_index.h"
#include <stdexcept>
#include <lame/lame.h>
#include <cmath>

namespace {
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

struct TestStorage {
    juce::File root = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getNonexistentChildFile("samplos-sample-index", "", false);
    TestStorage() { check(root.createDirectory(), "create test storage"); }
    ~TestStorage() { root.deleteRecursively(); }
};

void write(const juce::File& file, const juce::String& text = "test") {
    check(file.getParentDirectory().createDirectory() && file.replaceWithText(text), "write test file");
}
}

int main(int argc, char** argv) {
    juce::ScopedJuceInitialiser_GUI gui;
    const TestStorage storage;
    const std::array<juce::File, 3> roots {{storage.root.getChildFile("Factory"),
        storage.root.getChildFile("Internal"), storage.root.getChildFile("SD")}};
    const auto sd = roots.back();
    const auto folder = sd.getChildFile("Expansions/Pack/WAVs");
    const auto wav = folder.getChildFile("Kick 01.wav");
    const auto program = folder.getChildFile("Kick Piano.xpm");
    const auto cache = opensampl_browser::sampleIndexFile(sd);
    write(wav);
    write(program, "<MPCVObject><Program type=\"Keygroup\"/></MPCVObject>");
    write(folder.getChildFile("Kick Drum.xpm"), "<MPCVObject><Program type=\"Drum\"/></MPCVObject>");
    write(folder.getChildFile("Kick Drum.xpm.wav"));
    write(sd.getChildFile("Expansions/Pack/[Previews]/Kick.wav"));
    write(sd.getChildFile(".hidden/Kick.wav"));
    write(sd.getChildFile("autorun/Kick.wav"));
    write(sd.getChildFile("Project_[ProjectData]/Kick 02.wav"));
    write(roots[0].getChildFile("Kick Factory.wav"));
    const auto cancel = std::make_shared<std::atomic<bool>>(false);
    const auto search = [&](const juce::String& query, bool keygroups = true, bool refresh = false) {
        return OpenSamplApp::searchBrowserSamples(roots, query, cancel, keygroups, refresh);
    };
    auto results = search("kick");
    check(results.size() == 4 && cache.existsAsFile(), "cold search preserves source filters and persists catalog");
    check(results[0].file == wav && results[0].root == sd, "preserve indexed sample source and natural ordering");
    const juce::Time marker(946684800000LL);
    check(cache.setLastModificationTime(marker), "mark cache timestamp");
    check(search("kick piano").size() == 1, "warm multi-token query finds expansion keygroup");
    check(search("kick", false).size() == 3, "arranger search skips keygroups on warm catalog");
    write(roots[1].getChildFile("Kick Internal.wav"));
    check(search("kick").size() == 5, "keep internal roots live");
    check(cache.getLastModificationTime() == marker, "warm searches do not rewrite the index");
    const auto added = sd.getChildFile("New Top Folder/Kick 03.wav");
    write(added);
    check(search("kick").size() == 6, "root folder additions invalidate catalog");
    check(wav.deleteFile() && folder.setLastModificationTime(marker), "delete nested indexed sample");
    check(search("kick").size() == 5, "nested folder changes invalidate catalog");

    check(cache.setLastModificationTime(marker), "mark refreshed catalog timestamp");
    cancel->store(true);
    check(search("kick").empty() && cache.getLastModificationTime() == marker, "cancellation leaves catalog intact");
    cancel->store(false);
    check(search("kick", true, true).size() == 5 && cache.getLastModificationTime() != marker,
          "forced refresh replaces a valid catalog");
    write(cache, "corrupt catalog");
    check(search("kick").size() == 5, "corrupt catalog falls back to live search");

    const auto mp3 = folder.getChildFile("Melody.MP3");
    std::vector<short> pcm(44100 * 2);
    for (size_t i = 0; i < pcm.size() / 2; ++i) {
        pcm[i * 2] = short(10000 * std::sin(double(i) * 0.062689));
        pcm[i * 2 + 1] = pcm[i * 2] / 2;
    }
    auto encoder = lame_init();
    check(encoder != nullptr, "create fixture encoder");
    lame_set_in_samplerate(encoder, 44100);
    lame_set_num_channels(encoder, 2);
    lame_set_brate(encoder, 128);
    check(lame_init_params(encoder) >= 0, "configure fixture encoder");
    std::vector<unsigned char> encoded(80000);
    const int bytes = lame_encode_buffer_interleaved(encoder, pcm.data(), 44100, encoded.data(), int(encoded.size()));
    check(bytes > 0, "encode fixture");
    const int tail = lame_encode_flush(encoder, encoded.data() + bytes, int(encoded.size()) - bytes);
    lame_close(encoder);
    check(tail > 0 && mp3.replaceWithData(encoded.data(), size_t(bytes + tail)), "write MP3 fixture");
    const auto mp3Results = search("melody", false);
    check(mp3Results.size() == 1 && mp3Results[0].file == mp3, "find MP3 in a refreshed catalog");
    check(search("melody", false).size() == 1, "find MP3 in a warm catalog");
    const auto decoded = OpenSamplApp::decodeWav(mp3);
    check(decoded && decoded->frames() >= 43000 && decoded->frames() < 48000 && decoded->rate == 44100,
          "decode one second of stereo MP3");
    check(std::any_of(decoded->stereo.begin(), decoded->stereo.end(), [](float value) { return value > .1f; }),
          "decoded audio contains the signal");
    const auto preview = OpenSamplApp::decodeWav(mp3, true, 1000);
    check(preview && preview->frames() == 1000, "decode bounded preview");
    Session session;
    auto app = std::make_unique<OpenSamplApp>(nullptr, sd);
    app->attach(session);
    check(app->assignFile(0, mp3, false), "assign MP3 to pad");
    check(app->importArrangerAudio(mp3, 0, 0), "import MP3 to arranger");
    check(app->playlist.clips().size() == 1 && juce::File(app->playlist.clips()[0].source).hasFileExtension("wav"),
          "arranger imports a streaming WAV");
    app->projectNameDraft = "MP3 Test";
    check(app->saveProject(), "save MP3 project");
    check(app->loadProjectFile(app->projectCurrentFile), "reopen MP3 project");
    check(std::atomic_load(&app->slots[0].sample) != nullptr, "restore MP3 pad");
    const auto invalid = folder.getChildFile("invalid.mp3");
    write(invalid);
    check(!app->assignFile(1, invalid, false), "reject invalid MP3 without assignment");
    const auto longFile = folder.getChildFile("Long record.mp3");
    auto longEncoder = lame_init();
    check(longEncoder != nullptr, "create long fixture encoder");
    lame_set_in_samplerate(longEncoder, 8000);
    lame_set_out_samplerate(longEncoder, 8000);
    lame_set_num_channels(longEncoder, 1);
    lame_set_brate(longEncoder, 24);
    check(lame_init_params(longEncoder) >= 0, "configure long fixture encoder");
    std::vector<short> mono(301u * 8000u);
    std::vector<unsigned char> longBytes(mono.size() * 2 + 7200);
    const int longLength = lame_encode_buffer(longEncoder, mono.data(), mono.data(), int(mono.size()),
                                              longBytes.data(), int(longBytes.size()));
    check(longLength > 0, "encode recording over five minutes");
    const int longTail = lame_encode_flush(longEncoder, longBytes.data() + longLength,
                                           int(longBytes.size()) - longLength);
    lame_close(longEncoder);
    check(longTail > 0 && longFile.replaceWithData(longBytes.data(), size_t(longLength + longTail)),
          "write long MP3 fixture");
    check(app->assignFile(1, longFile, false), "load recording over five minutes");
    const auto longSample = std::atomic_load(&app->slots[1].sample);
    check(longSample && longSample->frames() > 300u * 8000u, "retain the entire long recording");
    check(app->importArrangerAudio(longFile, 1, 0), "import recording over five minutes to arranger");
    if (argc > 1) {
        const auto path = juce::File::getCurrentWorkingDirectory().getChildFile(juce::String(argv[1]));
        const auto actual = OpenSamplApp::decodeMp3(path, false, 0, OpenSamplApp::maxMp3SampleSeconds);
        check(actual && actual->frames() > 300 * actual->rate, "decode additional long MP3 reproduction");
        if (argc > 2)
            check(std::abs(actual->frames() / actual->rate - std::stod(argv[2])) < 2., "decode the full recording duration");
    }
}
