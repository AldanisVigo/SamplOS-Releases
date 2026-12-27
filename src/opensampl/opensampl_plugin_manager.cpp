// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/display_type.h"
#include "opensampl/popup_style.h"

namespace {
constexpr std::array<const char*, 3> kinds {"Knob & Mixer FX", "Instruments", "Other Plug-ins"};
constexpr int visibleRows = 5;

bool entryId(const juce::String& id) {
    const auto section = id.upToFirstOccurrenceOf("/", false, false);
    const auto item = id.fromFirstOccurrenceOf("/", false, false);
    return (section == "knob-fx" || section == "plugins") && item.isNotEmpty() && item.length() <= 100 &&
        item.containsOnly("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-");
}
}

bool OpenSamplApp::pluginManagerSurface(const SurfaceEvent& event) {
    const auto& input = event.input;
    if (is_button(input, SurfaceButton::Shift)) {
        shiftHeld.store(input.pressed);
        return true;
    }
    if (is_control(input, SurfaceControl::MainVolume) || is_button(input, SurfaceButton::Stop)) return false;
    if (event.pad >= 0 && ((event.midi.status & 0xf0) == 0x80 || event.midi.value == 0)) return false;
    if (event.syncing) return true;
    if (pluginManagerTask.valid()) {
        if (input.pressed && is_button(input, SurfaceButton::TopLeft)) {
            pluginManagerCancel.store(true);
            pluginManagerMessage = "Cancelling…";
            settingsDisplayRefresh.store(true);
        }
        return true;
    }

    if (input.pressed && is_button(input, SurfaceButton::TopLeft)) {
        if (pluginManagerDetail) {
            pluginManagerDetail = false;
            pluginManagerPackages.clear();
        } else pluginManagerOpen = false;
        pluginManagerMessage.clear();
        settingsDisplayRefresh.store(true);
        return true;
    }

    if (!pluginManagerDetail && ((input.pressed && is_button(input, SurfaceButton::TopRight)) ||
                                 (input.pressed && is_button(input, SurfaceButton::Plus)) ||
                                 (input.pressed && is_button(input, SurfaceButton::Minus)))) {
        const int direction = is_button(input, SurfaceButton::Minus) ? -1 : 1;
        pluginManagerKind = (pluginManagerKind + direction + int(kinds.size())) % int(kinds.size());
        pluginManagerSelection = 0;
        pluginManagerMessage.clear();
        settingsDisplayRefresh.store(true);
        return true;
    }

    const auto& list = pluginManagerLists[size_t(pluginManagerKind)];
    if (is_control(input, SurfaceControl::Wheel) && input.delta) {
        if (pluginManagerDetail)
            pluginManagerPackage = std::clamp(pluginManagerPackage + input.delta, 0,
                                              std::max(0, pluginManagerPackages.size() - 1));
        else
            pluginManagerSelection = std::clamp(pluginManagerSelection + input.delta, 0,
                                               std::max(0, int(list.size()) - 1));
        settingsDisplayRefresh.store(true);
        return true;
    }

    if (!input.pressed) return true;
    const bool middle = is_button(input, SurfaceButton::TopMiddle);
    const bool push = is_button(input, SurfaceButton::WheelPush);
    if (!pluginManagerDetail && middle) {
        pluginManagerRequest = PluginManagerRequest::Catalog;
        pluginManagerCancel.store(false);
        pluginManagerMessage = "Scanning Sample Mods over USB…";
        pluginManagerTask = std::async(std::launch::async, [this] {
            return opensampl_plugins::fetchCatalog(pluginManagerCancel);
        });
    } else if (!pluginManagerDetail && push && !list.empty()) {
        pluginManagerDetail = true;
        pluginManagerPackage = 0;
        pluginManagerMessage.clear();
    } else if (pluginManagerDetail && !list.empty()) {
        const auto& entry = list[size_t(pluginManagerSelection)];
        if (middle && entry.canInstall) {
            pluginManagerRequest = PluginManagerRequest::Packages;
            pluginManagerCancel.store(false);
            pluginManagerMessage = "Finding release ZIPs…";
            pluginManagerTask = std::async(std::launch::async, [this, entry] {
                return opensampl_plugins::fetchPackages(entry, pluginManagerCancel);
            });
        } else if (is_button(input, SurfaceButton::TopRight) && !pluginManagerPackages.isEmpty()) {
            if (playing.load() || storageActivityInProgress()) {
                pluginManagerMessage = "Stop playback and wait for SD card activity.";
            } else {
                pluginManagerRequest = PluginManagerRequest::Install;
                pluginManagerCancel.store(false);
                pluginManagerMessage = "Downloading and checking the release…";
                const auto url = pluginManagerPackages[pluginManagerPackage].getProperty("url", {}).toString();
                pluginManagerTask = std::async(std::launch::async,
                    [this, card = sdRoot(), entry, url] {
                        return opensampl_plugins::installPackage(card, entry, url, pluginManagerCancel);
                    });
            }
        }
    }
    settingsDisplayRefresh.store(true);
    return true;
}

void OpenSamplApp::servicePluginManager() {
    std::lock_guard<std::recursive_mutex> lock(insertAutomationMutex);
    if (!pluginManagerTask.valid() ||
        pluginManagerTask.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) return;

    opensampl_plugins::Reply result;
    try {
        result = pluginManagerTask.get();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "SamplOS Plugin Manager: %s\n", error.what());
        result.error = "Plugin Manager operation failed.";
    }
    const auto request = pluginManagerRequest;
    pluginManagerRequest = PluginManagerRequest::None;
    pluginManagerMessage = pluginManagerCancel.load() && !result.installed ? "Cancelled." : result.error;
    if (pluginManagerCancel.load() && !result.installed) {
        settingsDisplayRefresh.store(true);
        return;
    }
    if (request == PluginManagerRequest::Catalog && result.error.isEmpty()) {
        for (auto& list : pluginManagerLists) list.clear();
        for (const auto& item : *result.data.getArray()) {
            const auto id = item.getProperty("id", {}).toString();
            const auto name = item.getProperty("name", {}).toString().trim().substring(0, 100);
            if (!entryId(id) || name.isEmpty()) continue;
            const auto kind = item.getProperty("kind", {}).toString();
            const int category = kind == "effect" ? 0 : kind == "instrument" ? 1 : 2;
            auto& list = pluginManagerLists[size_t(category)];
            if (list.size() >= 1000) continue;
            list.push_back({id, name, item.getProperty("maker", {}).toString().substring(0, 85),
                            item.getProperty("description", {}).toString().substring(0, 240),
                            item.getProperty("version", {}).toString().substring(0, 50),
                            item.getProperty("hosts", {}).toString().substring(0, 100),
                            category, bool(item.getProperty("canInstall", false)), item});
        }
        pluginManagerSelection = 0;
        if (std::all_of(pluginManagerLists.begin(), pluginManagerLists.end(), [](const auto& list) { return list.empty(); }))
            pluginManagerMessage = "No plug-ins found in the Sample Mods catalog.";
    } else if (request == PluginManagerRequest::Packages) {
        pluginManagerPackages.clear();
        pluginManagerPackage = 0;
        if (result.error.isEmpty()) {
            for (const auto& item : *result.data.getArray()) {
                if (pluginManagerPackages.size() >= 32) break;
                pluginManagerPackages.add(item);
            }
            if (pluginManagerPackages.isEmpty()) pluginManagerMessage = "See the creator's Sample Mods listing for a release.";
        }
    } else if (request == PluginManagerRequest::Install && result.installed) {
        if (pluginManagerKind == 0) {
            const auto loaded = externalKnobFx.refreshEffects(sdRoot());
            pluginManagerMessage = loaded ? "Ready in KnobFX and mixer inserts." :
                "Copied to SD. No new effect could be loaded.";
        } else pluginManagerMessage = "Copied to SD. Restart SamplOS to load instruments.";
        if (result.error.isNotEmpty()) pluginManagerMessage += " " + result.error;
    }
    settingsDisplayRefresh.store(true);
}

void OpenSamplApp::drawPluginManager(juce::Graphics& g) {
    using namespace opensampl_popup;
    const auto text = [&](const juce::String& line, int x, int y, int w, int h, float font, juce::Colour colour,
                          juce::Justification align = juce::Justification::centredLeft, int lines = 1) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(font, float(h))));
        g.drawFittedText(line, x, y, w, h, align, lines);
    };
    screen(g);
    text("Plugin Manager", 12, 5, 216, 25, 19, ink);
    const auto& list = pluginManagerLists[size_t(pluginManagerKind)];
    const bool busy = pluginManagerTask.valid();
    if (!pluginManagerDetail || list.empty()) {
        text(kinds[size_t(pluginManagerKind)], 12, 37, 175, 20, 14, accent);
        const auto count = juce::String(int(list.size()));
        text(list.empty() ? count : count + "  /  PUSH DETAILS", 184, 37, 124, 20, 9, muted,
             juce::Justification::centredRight);
        if (list.empty()) {
            card(g, {12, 65, 296, 124});
            text("Browse Sample Mods", 24, 79, 272, 25, 16, ink);
            text("Connect the MPC by USB and enable Internet Sharing to it on your computer.", 24, 111, 272, 42, 12, muted,
                 juce::Justification::centredLeft, 2);
            text("B2 Scan", 24, 157, 272, 19, 11, accent);
        } else {
            const int first = std::clamp(pluginManagerSelection - visibleRows + 1, 0,
                                         std::max(0, int(list.size()) - visibleRows));
            for (int i = first; i < std::min(int(list.size()), first + visibleRows); ++i) {
                const auto& row = list[size_t(i)];
                const bool focused = i == pluginManagerSelection;
                const int y = 60 + (i - first) * 27;
                g.setColour(focused ? selected : opensampl_popup::surface);
                g.fillRoundedRectangle(12.f, float(y), 296.f, 25.f, 4.f);
                text(row.name, 22, y + 1, 176, 23, 13, focused ? accent : ink);
                text(row.maker, 201, y + 1, 100, 23, 9, muted, juce::Justification::centredRight);
            }
        }
        text(busy ? "B1 CANCEL" : "B1 BACK", 12, 217, 82, 20, 10, muted);
        text("B2 SCAN", 114, 217, 87, 20, 10, busy ? muted : accent, juce::Justification::centred);
        text("B3 TYPE", 230, 217, 78, 20, 10, muted, juce::Justification::centredRight);
    } else {
        const auto& row = list[size_t(pluginManagerSelection)];
        text(row.name, 12, 40, 296, 25, 17, ink);
        text(row.maker + (row.version.isNotEmpty() ? "  /  " + row.version : ""), 12, 68, 296, 17, 11, muted);
        text(row.description, 12, 90, 296, 45, 11, ink, juce::Justification::centredLeft, 3);
        g.setColour(opensampl_popup::surface);
        g.fillRoundedRectangle(12.f, 143.f, 296.f, 45.f, 5.f);
        if (!pluginManagerPackages.isEmpty()) {
            text("Release ZIP  " + juce::String(pluginManagerPackage + 1) + " / " + juce::String(pluginManagerPackages.size()),
                 21, 145, 278, 16, 9, muted);
            text(pluginManagerPackages[pluginManagerPackage].getProperty("label", {}).toString(),
                 21, 164, 278, 17, 11, ink);
        } else {
            text(row.canInstall ? "B2 to find release ZIPs" : row.hosts.isNotEmpty() ? "Requires " + row.hosts :
                 "See the creator's Sample Mods listing.", 21, 148, 278, 34, 11, muted, juce::Justification::centredLeft, 2);
        }
        text(busy ? "B1 CANCEL" : "B1 BACK", 12, 217, 84, 20, 10, muted);
        if (row.canInstall) text("B2 RELEASES", 103, 217, 106, 20, 10, muted, juce::Justification::centred);
        if (!pluginManagerPackages.isEmpty())
            text("B3 INSTALL", 221, 217, 87, 20, 10, busy ? muted : accent, juce::Justification::centredRight);
    }
    text(pluginManagerMessage.isNotEmpty() ? pluginManagerMessage : "Catalog: Sample Mods / CC BY 4.0",
         12, 195, 296, 21, 9, pluginManagerMessage.isNotEmpty() ? accent : muted, juce::Justification::centredLeft, 2);
}
