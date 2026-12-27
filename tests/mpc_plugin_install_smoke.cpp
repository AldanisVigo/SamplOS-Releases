// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_plugin_manager.h"
#include <cstdio>
#include <cstdlib>

namespace {
void require(bool condition, const juce::String& message) {
    if (condition) return;
    std::fprintf(stderr, "%s\n", message.toRawUTF8());
    std::exit(1);
}
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fputs("Pass absolute paths to one or more MPC Sample release ZIPs.\n", stderr);
        return 2;
    }
    const juce::TemporaryFile temporary;
    const auto card = temporary.getFile();
    require(card.createDirectory().wasOk(), "Could not create the test card.");
    const std::atomic<bool> cancel {false};
    size_t installed = 0;
    for (int number = 1; number < argc; ++number) {
        const auto zip = juce::File(argv[number]);
        const auto result = opensampl_plugins::installArchive(card, zip, true, cancel);
        require(result.error.isEmpty() && result.installed > 0, zip.getFileName() + ": " + result.error);
        installed += result.installed;
        const auto again = opensampl_plugins::installArchive(card, zip, true, cancel);
        require(again.installed == 0 && again.error.containsIgnoreCase("already installed"), "Duplicate installation overwrote a bundle.");
    }
    auto folders = card.getChildFile("VST2 Plugins").findChildFiles(juce::File::findDirectories, false);
    require(size_t(folders.size()) == installed, "A temporary install folder was left behind.");
    for (const auto& folder : folders)
        require(folder.getChildFile("plugin.json").existsAsFile(), "A published bundle had no manifest.");
    require(card.deleteRecursively(), "Could not remove the test card.");
    std::printf("Installed and checked %zu MPC ARM64 bundle(s) without executing them.\n", installed);
}
