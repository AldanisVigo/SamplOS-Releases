// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include <stdexcept>

namespace {
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

struct TestCard {
    juce::File root = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getNonexistentChildFile("samplos-expansion-index", "", false);
    TestCard() { check(root.createDirectory(), "create test SD card"); }
    ~TestCard() { root.deleteRecursively(); }
};

void write(const juce::File& file, const juce::String& text) {
    check(file.getParentDirectory().createDirectory() && file.replaceWithText(text), "write test expansion file");
}
}

int main() {
    const TestCard card;
    const auto root = card.root.getChildFile("Expansions");
    const auto pack = root.getChildFile("Content/Drum Pack");
    const auto program = pack.getChildFile("Programs/Kit.xpm");
    const auto preview = pack.getChildFile("[Previews]/Kit.xpm.wav");
    const auto keygroup = pack.getChildFile("Programs/Piano.xpm");
    const auto unsupported = pack.getChildFile("Programs/Plugin.xpm");
    const auto manifest = root.getChildFile("Expansions/Drum Pack.xml");
    const auto artwork = pack.getChildFile("Cover.png");
    const auto cache = card.root.getChildFile("SamplOS/Cache/expansion-index.xml");
    const juce::String drumXml = "<MPCVObject><Program type=\"Drum\"/></MPCVObject>";
    const juce::String keygroupXml = "<MPCVObject><Program type=\"Keygroup\"/></MPCVObject>";
    write(program, drumXml);
    write(preview, "preview");
    write(keygroup, keygroupXml);
    write(unsupported, "<MPCVObject><Program type=\"Plugin\"/></MPCVObject>");
    write(manifest, "<expansion><title>My Expansion</title><img>Cover.png</img></expansion>");
    write(artwork, "artwork");

    const auto checkCatalog = [&](const auto& packs) {
        check(packs.size() == 1, "find desktop-layout expansion pack");
        check(packs[0].folder == pack && packs[0].name == "My Expansion", "preserve manifest name and pack folder");
        check(packs[0].artwork == artwork && packs[0].kits.size() == 2, "preserve artwork and only supported programs");
        const auto& kit = packs[0].kits[0];
        check(kit.name == "Kit" && kit.program == program && kit.preview == preview && !kit.keygroup,
              "preserve drum metadata and preview");
        check(packs[0].kits[1].program == keygroup && packs[0].kits[1].keygroup, "preserve keygroup metadata");
    };
    checkCatalog(OpenSamplApp::scanExpansions(root));
    check(cache.existsAsFile(), "catalog persisted to SD");
    const juce::Time marker(946684800000LL);
    check(cache.setLastModificationTime(marker), "mark catalog timestamp");
    checkCatalog(OpenSamplApp::scanExpansions(root));
    check(cache.getLastModificationTime() == marker, "a warm scan must use the persisted catalog without rewriting it");

    write(unsupported, drumXml);
    auto packs = OpenSamplApp::scanExpansions(root);
    check(packs[0].kits.size() == 3, "existing unsupported program edit invalidates cache");
    check(cache.getLastModificationTime() != marker, "stale index rewritten");
    const auto another = pack.getChildFile("Programs/Other.xpm");
    write(another, drumXml);
    packs = OpenSamplApp::scanExpansions(root);
    check(packs[0].kits.size() == 4, "new program detected in nested directory");
    check(another.deleteFile(), "delete program");
    check(preview.deleteFile(), "delete preview");
    write(program, keygroupXml);
    write(manifest, "<expansion><title>Renamed Expansion</title><img>Cover.png</img></expansion>");
    packs = OpenSamplApp::scanExpansions(root);
    check(packs[0].name == "Renamed Expansion" && packs[0].kits.size() == 3, "refresh removed program and external manifest");
    check(packs[0].kits[0].keygroup && packs[0].kits[0].preview == juce::File(), "refresh changed program type and removed preview");

    check(cache.setLastModificationTime(marker), "mark refreshed catalog timestamp");
    check(OpenSamplApp::scanExpansions(root, true).size() == 1, "manual refresh scans the expansion");
    check(cache.getLastModificationTime() != marker, "forced refresh rewrites even a valid index");
    write(cache, "corrupt catalog");
    check(OpenSamplApp::scanExpansions(root).size() == 1, "corrupt index falls back to scan");

    check(pack.deleteRecursively(), "remove expansion pack");
    check(OpenSamplApp::scanExpansions(root).empty(), "removed pack omitted from search");
    write(root.getChildFile("New Pack/New.xpm"), drumXml);
    check(OpenSamplApp::scanExpansions(root).size() == 1, "new root pack discovered after caching an empty catalog");
}
