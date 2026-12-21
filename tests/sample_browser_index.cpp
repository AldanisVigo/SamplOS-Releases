// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/sample_browser_index.h"
#include <stdexcept>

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

int main() {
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
}
