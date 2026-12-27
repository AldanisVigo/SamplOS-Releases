// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/plugin_artwork.h"

namespace {
bool entryId(const juce::String& id) {
    const auto section = id.upToFirstOccurrenceOf("/", false, false);
    const auto item = id.fromFirstOccurrenceOf("/", false, false);
    return (section == "knob-fx" || section == "plugins") && item.isNotEmpty() && item.length() <= 100 &&
        item.containsOnly("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-");
}
}

void OpenSamplApp::loadPluginArtwork() {
    if (pluginManagerArtworkUrls.isEmpty()) {
        pluginManagerArtwork = {};
        if (pluginManagerArtworkTask.valid()) pluginManagerArtworkCancel.store(true);
        return;
    }
    const auto index = std::clamp(pluginManagerArtworkIndex, 0, pluginManagerArtworkUrls.size() - 1);
    const auto url = pluginManagerArtworkUrls[index];
    if (pluginManagerArtworkTask.valid() && pluginManagerArtworkUrl == url) return;
    pluginManagerArtwork = {};
    const auto found = std::find_if(pluginManagerArtCache.begin(), pluginManagerArtCache.end(),
                                    [&](const auto& item) { return item.url == url; });
    if (found != pluginManagerArtCache.end()) {
        pluginManagerArtwork = found->image;
        std::rotate(found, found + 1, pluginManagerArtCache.end());
    }
    if (pluginManagerArtworkTask.valid()) {
        pluginManagerArtworkCancel.store(true);
        return;
    }
    if (pluginManagerArtwork.isValid()) return;
    pluginManagerArtworkUrl = url;
    pluginManagerArtworkCancel.store(false);
    pluginManagerArtworkTask = std::async(std::launch::async, [this, url] {
        return opensampl_plugins::fetchArtwork(url, pluginManagerArtworkCancel);
    });
}

void OpenSamplApp::requestPluginReleases() {
    pluginManagerView = PluginManagerView::Releases;
    pluginManagerMessage = "Finding release ZIPs…";
    if (pluginManagerArtworkTask.valid()) {
        pluginManagerArtworkCancel.store(true);
        pluginManagerReleasePending = true;
        return;
    }
    pluginManagerReleasePending = false;
    const auto& list = pluginManagerLists[size_t(pluginManagerKind)];
    const auto entry = list[size_t(pluginManagerSelection)];
    pluginManagerRequest = PluginManagerRequest::Packages;
    pluginManagerCancel.store(false);
    pluginManagerTask = std::async(std::launch::async, [this, entry] {
        return opensampl_plugins::fetchPackages(entry, pluginManagerCancel);
    });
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
    const auto refresh = [&] { settingsDisplayRefresh.store(true); };
    const bool back = input.pressed && is_button(input, SurfaceButton::TopLeft);
    if (pluginManagerTask.valid()) {
        if (back) {
            pluginManagerCancel.store(true);
            pluginManagerMessage = "Cancelling…";
            refresh();
        }
        return true;
    }

    using View = PluginManagerView;
    auto& view = pluginManagerView;
    if (back) {
        pluginManagerReleasePending = false;
        pluginManagerMessage.clear();
        if (view == View::Catalog) pluginManagerOpen = false;
        else if (view == View::Overview) {
            view = View::Catalog;
            pluginManagerArtworkCancel.store(true);
            pluginManagerPackages.clear();
        } else view = View::Overview;
        refresh();
        return true;
    }

    const auto& list = pluginManagerLists[size_t(pluginManagerKind)];
    const bool middle = input.pressed && is_button(input, SurfaceButton::TopMiddle);
    const bool right = input.pressed && is_button(input, SurfaceButton::TopRight);
    const bool push = input.pressed && is_button(input, SurfaceButton::WheelPush);
    const int wheel = is_control(input, SurfaceControl::Wheel) ? input.delta : 0;
    if (view == View::Catalog) {
        if (right || (input.pressed && (is_button(input, SurfaceButton::Plus) || is_button(input, SurfaceButton::Minus)))) {
            const int direction = is_button(input, SurfaceButton::Minus) ? -1 : 1;
            const int count = int(pluginManagerLists.size());
            pluginManagerKind = (pluginManagerKind + direction + count) % count;
            pluginManagerSelection = 0;
            pluginManagerMessage.clear();
        } else if (wheel) {
            pluginManagerSelection = std::clamp(pluginManagerSelection + wheel, 0, std::max(0, int(list.size()) - 1));
        } else if (middle && !pluginManagerArtworkTask.valid()) {
            pluginManagerRequest = PluginManagerRequest::Catalog;
            pluginManagerCancel.store(false);
            pluginManagerMessage = "Scanning Sample Mods over USB…";
            pluginManagerTask = std::async(std::launch::async, [this] {
                return opensampl_plugins::fetchCatalog(pluginManagerCancel);
            });
        } else if (push && !list.empty()) {
            view = View::Overview;
            pluginManagerPackage = 0;
            pluginManagerArtworkIndex = 0;
            pluginManagerArtwork = {};
            pluginManagerArtworkUrls = opensampl_plugins::artworkUrls(list[size_t(pluginManagerSelection)].release);
            pluginManagerMessage.clear();
            loadPluginArtwork();
        }
        refresh();
        return true;
    }

    if (list.empty()) return true;
    const auto& entry = list[size_t(pluginManagerSelection)];
    if (middle && entry.canInstall) {
        requestPluginReleases();
    } else if (view == View::Releases) {
        if (wheel) {
            pluginManagerPackage = std::clamp(pluginManagerPackage + wheel, 0, std::max(0, pluginManagerPackages.size() - 1));
        } else if (right && !pluginManagerReleasePending && !pluginManagerPackages.isEmpty()) {
            if (playing.load() || storageActivityInProgress()) {
                pluginManagerMessage = "Stop playback and wait for SD card activity.";
            } else {
                pluginManagerRequest = PluginManagerRequest::Install;
                pluginManagerCancel.store(false);
                pluginManagerMessage = "Downloading and checking the release…";
                const auto url = pluginManagerPackages[pluginManagerPackage].getProperty("url", {}).toString();
                pluginManagerTask = std::async(std::launch::async, [this, card = sdRoot(), entry, url] {
                    return opensampl_plugins::installPackage(card, entry, url, pluginManagerCancel);
                });
            }
        }
    } else if (right) {
        view = view == View::About ? View::Overview : View::About;
        pluginManagerDescriptionOffset = 0;
        pluginManagerDescriptionLimit = 0;
    } else if (push && !pluginManagerArtworkUrls.isEmpty()) {
        view = view == View::Gallery ? View::Overview : View::Gallery;
    } else if (wheel && view == View::About) {
        pluginManagerDescriptionOffset = std::clamp(pluginManagerDescriptionOffset + 15 * wheel, 0,
                                                    pluginManagerDescriptionLimit);
    } else if (wheel && view == View::Gallery && !pluginManagerArtworkUrls.isEmpty()) {
        const int next = std::clamp(pluginManagerArtworkIndex + wheel, 0, pluginManagerArtworkUrls.size() - 1);
        if (next != pluginManagerArtworkIndex) {
            pluginManagerArtworkIndex = next;
            loadPluginArtwork();
        }
    }
    refresh();
    return true;
}

void OpenSamplApp::servicePluginManager() {
    std::lock_guard<std::recursive_mutex> lock(insertAutomationMutex);
    if (pluginManagerArtworkTask.valid() &&
        pluginManagerArtworkTask.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready) {
        const auto url = std::exchange(pluginManagerArtworkUrl, {});
        const bool cancelled = pluginManagerArtworkCancel.load();
        juce::Image image;
        try {
            image = pluginManagerArtworkTask.get();
        } catch (const std::exception& error) {
            std::fprintf(stderr, "SamplOS Plugin Manager artwork: %s\n", error.what());
        }
        if (image.isValid()) {
            if (pluginManagerArtCache.size() >= 12) pluginManagerArtCache.erase(pluginManagerArtCache.begin());
            pluginManagerArtCache.push_back({url, image});
        }
        const auto view = pluginManagerView;
        const auto wanted = pluginManagerArtworkIndex >= 0 && pluginManagerArtworkIndex < pluginManagerArtworkUrls.size()
            ? pluginManagerArtworkUrls[pluginManagerArtworkIndex] : juce::String();
        if (pluginManagerReleasePending) requestPluginReleases();
        else if (view != PluginManagerView::Catalog && view != PluginManagerView::Releases) {
            if (url == wanted && !cancelled) pluginManagerArtwork = image;
            else loadPluginArtwork();
        }
        settingsDisplayRefresh.store(true);
    }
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
                            item.getProperty("description", {}).toString().substring(0, 450),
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
