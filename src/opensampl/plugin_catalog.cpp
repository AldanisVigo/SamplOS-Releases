// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/plugin_catalog.h"
#include "opensampl/plugin_http.h"

namespace opensampl_plugins {
namespace {
constexpr auto catalogUrl = "https://samplemods.com/catalog.json";
constexpr size_t maximumCatalog = 4 * 1024 * 1024;
constexpr size_t maximumRelease = 2 * 1024 * 1024;

juce::String value(const juce::var& object, const char* key) {
    return object.getProperty(key, {}).toString();
}

bool includes(const juce::var& values, const juce::String& item) {
    if (const auto* list = values.getArray())
        return std::any_of(list->begin(), list->end(), [&](const auto& value) { return value.toString() == item; });
    return false;
}

bool compatibleHost(const juce::var& item) {
    const auto raw = item.getProperty("hosts", {});
    if (const auto* hosts = raw.getArray())
        return std::any_of(hosts->begin(), hosts->end(), [](const auto& value) {
            const auto name = value.toString();
            return name.equalsIgnoreCase("samplos") || name.equalsIgnoreCase("opensampl");
        });
    return false;
}

bool githubRepo(const juce::String& repo) {
    const auto parts = juce::StringArray::fromTokens(repo, "/", "");
    return parts.size() == 2 && std::all_of(parts.begin(), parts.end(), [](const auto& name) {
        return name.isNotEmpty() && name != "." && name != ".." &&
            name.containsOnly("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-");
    });
}

bool directZip(const juce::String& url) {
    const auto host = httpsHost(url);
    const auto path = url.upToFirstOccurrenceOf("?", false, false);
    return path.endsWithIgnoreCase(".zip") &&
        (host == "raw.githubusercontent.com" || (host == "github.com" && path.contains("/releases/download/")));
}

bool portable(const juce::String& name) {
    static const juce::StringArray excluded {"source", "sources", "desktop", "mac", "macos", "darwin",
        "win", "windows", "win64", "x64", "x86", "arm32", "armv7", "au", "vst3"};
    const auto parts = juce::StringArray::fromTokens(name.toLowerCase(), "._ -", "");
    return name.endsWithIgnoreCase(".zip") && std::none_of(parts.begin(), parts.end(), [](const auto& item) {
        return excluded.contains(item);
    });
}

void addPackage(juce::Array<juce::var>& options, const juce::String& url, const juce::String& label) {
    if (options.size() >= 32 || !directZip(url) ||
        std::any_of(options.begin(), options.end(), [&](const auto& option) { return value(option, "url") == url; })) return;
    auto object = std::make_unique<juce::DynamicObject>();
    object->setProperty("url", url);
    object->setProperty("label", label.substring(0, 100));
    options.add(juce::var(object.release()));
}

Reply fetchJSON(const juce::String& url, const juce::StringArray& hosts, size_t limit,
                const std::atomic<bool>& cancel) {
    Reply result;
    const UsbInternet usb(cancel);
    if (usb.error().isNotEmpty()) { result.error = usb.error(); return result; }
    juce::MemoryBlock bytes;
    result.error = downloadHttps(url, hosts, &usb, limit, [&](const char* data, size_t size) {
        bytes.append(data, size);
        return true;
    }, cancel);
    if (result.error.isEmpty() && juce::JSON::parse(bytes.toString(), result.data).failed())
        result.error = "The catalog returned invalid JSON.";
    return result;
}
} // namespace

juce::Array<juce::var> catalogEntries(const juce::var& feed) {
    juce::Array<juce::var> entries;
    const auto* raw = feed.getArray();
    if (!raw) return entries;
    juce::StringArray seen;
    for (const auto& item : *raw) {
        const auto section = value(item, "section");
        const auto id = value(item, "id");
        const auto key = section + "/" + id;
        const auto name = value(item, "name").trim();
        if ((section != "knob-fx" && section != "plugins") || id.isEmpty() || id.length() > 100 ||
            !id.containsOnly("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-") ||
            name.isEmpty() || seen.contains(key)) continue;
        seen.add(key);
        const auto tags = item.getProperty("tags", {});
        const bool effect = section == "knob-fx";
        const bool instrument = includes(tags, "instrument");
        const auto release = item.getProperty("latest_release", {});
        juce::StringArray hosts;
        const auto hostNames = item.getProperty("host_names", {});
        if (const auto* names = hostNames.getArray())
            for (const auto& host : *names) hosts.add(host.toString());
        auto row = std::make_unique<juce::DynamicObject>();
        row->setProperty("id", key);
        row->setProperty("name", name.substring(0, 100));
        row->setProperty("kind", effect ? "effect" : instrument ? "instrument" : "plugin");
        row->setProperty("maker", value(item, "author").substring(0, 85));
        row->setProperty("description", value(item, "description").substring(0, 450));
        row->setProperty("version", release.getProperty("label", item.getProperty("version", {})).toString().substring(0, 50));
        row->setProperty("hosts", hosts.joinIntoString(", ").substring(0, 100));
        for (const auto* key : {"thumbs", "screenshots", "tags"})
            row->setProperty(key, item.getProperty(key, {}));
        for (const auto* key : {"firmware_label", "license", "price"})
            row->setProperty(key, value(item, key).substring(0, 45));
        row->setProperty("canInstall", (effect || (instrument && compatibleHost(item))) && value(item, "price") != "paid");
        row->setProperty("downloads", item.getProperty("downloads", {}));
        row->setProperty("repo", item.getProperty("repo", {}));
        row->setProperty("tag", release.getProperty("tag", {}));
        row->setProperty("releasePrefix", item.getProperty("release_prefix", {}));
        entries.add(juce::var(row.release()));
    }
    struct ByName {
        int compareElements(const juce::var& a, const juce::var& b) const {
            return value(a, "name").compareIgnoreCase(value(b, "name"));
        }
    } byName;
    entries.sort(byName, true);
    return entries;
}

juce::Array<juce::var> packageOptions(const Entry& entry, const juce::var& releaseAssets) {
    juce::Array<juce::var> options;
    if (!entry.canInstall) return options;
    const auto downloads = entry.release.getProperty("downloads", {});
    if (const auto* list = downloads.getArray())
        for (const auto& download : *list) {
            const auto url = value(download, "url");
            const auto label = value(download, "label");
            addPackage(options, url, label.isNotEmpty() ? label : url.fromLastOccurrenceOf("/", false, false));
        }
    if (!options.isEmpty()) return options;
    const auto repo = value(entry.release, "repo");
    if (!githubRepo(repo)) return options;
    const auto prefix = "https://github.com/" + repo + "/releases/download/";
    if (const auto* assets = releaseAssets.getArray())
        for (const auto& asset : *assets) {
            const auto url = value(asset, "browser_download_url");
            const auto name = value(asset, "name");
            if (url.startsWithIgnoreCase(prefix) && portable(name)) addPackage(options, url, name);
        }
    return options;
}

Reply fetchCatalog(const std::atomic<bool>& cancel) {
    auto result = fetchJSON(catalogUrl, {"samplemods.com"}, maximumCatalog, cancel);
    if (result.error.isNotEmpty()) return result;
    if (!result.data.isArray()) return {"The Sample Mods catalog format changed.", {}, 0};
    result.data = juce::var(catalogEntries(result.data));
    return result;
}

Reply fetchPackages(const Entry& entry, const std::atomic<bool>& cancel) {
    auto options = packageOptions(entry);
    const auto repo = value(entry.release, "repo");
    const auto tag = value(entry.release, "tag");
    const auto prefix = value(entry.release, "releasePrefix");
    if (!options.isEmpty() || !entry.canInstall || !githubRepo(repo) || tag.isEmpty() ||
        tag.length() > 180 || !tag.startsWith(prefix)) return {{}, juce::var(options), 0};
    const auto api = "https://api.github.com/repos/" + repo + "/releases/tags/" + juce::URL::addEscapeChars(tag, false, true);
    auto result = fetchJSON(api, {"api.github.com"}, maximumRelease, cancel);
    if (result.error.isEmpty()) result.data = juce::var(packageOptions(entry, result.data.getProperty("assets", {})));
    return result;
}

} // namespace opensampl_plugins
