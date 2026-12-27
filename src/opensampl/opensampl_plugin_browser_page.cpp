// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/display_type.h"
#include "opensampl/popup_style.h"

namespace {
constexpr std::array<const char*, 3> kinds {"Knob FX + Inserts", "Instruments", "Other Plug-ins"};
constexpr int visibleRows = 5;
}

void OpenSamplApp::drawPluginManager(juce::Graphics& g) {
    using namespace opensampl_popup;
    using View = PluginManagerView;
    const auto text = [&](const juce::String& line, int x, int y, int w, int h, float font, juce::Colour colour,
                          juce::Justification align = juce::Justification::centredLeft, int lines = 1) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(font, float(h))));
        g.drawFittedText(line, x, y, w, h, align, lines);
    };
    const auto& list = pluginManagerLists[size_t(pluginManagerKind)];
    const auto view = pluginManagerView;
    const bool busy = pluginManagerTask.valid();
    const auto footer = [&](const char* left, const char* middle, const char* right) {
        text(busy ? "B1 CANCEL" : left, 12, 217, 84, 20, 10, muted);
        text(middle, 103, 217, 114, 20, 10, busy ? muted : accent, juce::Justification::centred);
        text(right, 222, 217, 86, 20, 10, busy ? muted : ink, juce::Justification::centredRight);
    };
    const auto status = [&](const juce::String& hint) {
        text(pluginManagerMessage.isNotEmpty() ? pluginManagerMessage : hint, 12, 195, 296, 21, 10,
            pluginManagerMessage.isNotEmpty() ? accent : muted, juce::Justification::centredLeft, 2);
    };
    const auto art = [&](juce::Rectangle<int> box) {
        g.setColour(juce::Colour(0xff0d0c0f));
        g.fillRoundedRectangle(box.toFloat(), 5.f);
        if (pluginManagerArtwork.isValid()) {
            juce::Graphics::ScopedSaveState clip(g);
            g.reduceClipRegion(box.reduced(3));
            g.drawImageWithin(pluginManagerArtwork, box.getX() + 3, box.getY() + 3,
                              box.getWidth() - 6, box.getHeight() - 6, juce::RectanglePlacement::centred);
        } else {
            text(pluginManagerArtworkTask.valid() ? "Loading preview…" : "Preview unavailable",
                 box.getX() + 7, box.getY(), box.getWidth() - 14, box.getHeight(), 11, muted,
                 juce::Justification::centred);
        }
        g.setColour(border);
        g.drawRoundedRectangle(box.toFloat().reduced(.5f), 5.f, 1.f);
    };

    screen(g);
    if (view == View::Catalog || list.empty()) {
        text("Plugin Manager", 12, 5, 296, 25, 19, ink);
        text(kinds[size_t(pluginManagerKind)], 12, 37, 175, 20, 14, accent);
        const auto count = juce::String(int(list.size()));
        text(list.empty() ? count : count + "  /  PUSH DETAILS", 184, 37, 124, 20, 9, muted,
             juce::Justification::centredRight);
        if (list.empty()) {
            card(g, {12, 65, 296, 124});
            text("Browse Sample Mods", 24, 79, 272, 25, 16, ink);
            text("Connect the MPC by USB and enable Internet Sharing to it on your computer.", 24, 111, 272, 42, 12, muted,
                 juce::Justification::centredLeft, 2);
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
                text(row.maker, 201, y + 1, 100, 23, 10, muted, juce::Justification::centredRight);
            }
        }
        status("Sample Mods catalog / CC BY 4.0");
        footer("B1 BACK", "B2 SCAN", "B3 TYPE");
        return;
    }

    const auto& entry = list[size_t(pluginManagerSelection)];
    const auto media = !pluginManagerArtworkUrls.isEmpty();
    const auto firmware = entry.release.getProperty("firmware_label", {}).toString();
    juce::StringArray terms;
    const auto tags = entry.release.getProperty("tags", {});
    if (const auto* items = tags.getArray()) {
        for (const auto& tag : *items) {
            const auto term = tag.toString().substring(0, 25);
            if (term.isNotEmpty() && term != "knob-fx" && term != "effect" && term != "vst" && term != "vst2")
                terms.addIfNotAlreadyThere(term);
        }
    }
    const auto destinations = [&](int y) {
        if (entry.kind != 0) {
            text(entry.hosts.isNotEmpty() && !entry.canInstall ? "Requires " + entry.hosts :
                 juce::String(kinds[size_t(pluginManagerKind)]), 12, y, 204, 19, 10, muted);
            return;
        }
        const auto badge = [&](const char* label, float x, float width) {
            g.setColour(selected);
            g.fillRoundedRectangle(x, float(y), width, 18.f, 4.f);
            text(label, int(x), y, int(width), 18, 10, ink, juce::Justification::centred);
        };
        badge("KNOB FX", 12.f, 59.f);
        badge("MIXER INSERT", 77.f, 86.f);
    };
    text(entry.name, 12, 5, 292, 25, 19, ink);
    if (view != View::Gallery) {
        text(entry.maker, 12, 37, 195, 22, 13, accent);
        text(entry.version, 209, 37, 99, 22, 11, muted, juce::Justification::centredRight);
    }
    const char* releases = entry.canInstall ? "B2 RELEASES" : "";

    if (view == View::Overview) {
        if (media) art({12, 62, 150, 103});
        const int x = media ? 171 : 12;
        text(entry.description, x, 63, 308 - x, 102, 13, ink, juce::Justification::topLeft, 7);
        destinations(173);
        const auto label = media ? juce::String("PUSH IMAGE") : firmware;
        text(label, 173, 172, 135, 20, 10, muted, juce::Justification::centredRight);
        status(terms.isEmpty() ? juce::String("Artwork via Sample Mods") : terms.joinIntoString("  ·  "));
        footer("B1 BACK", releases, "B3 ABOUT");
    } else if (view == View::Gallery) {
        art({12, 38, 296, 151});
        status("Image " + juce::String(pluginManagerArtworkIndex + 1) + " / " +
               juce::String(pluginManagerArtworkUrls.size()) +
               (pluginManagerArtworkUrls.size() > 1 ? "   •   Turn encoder" : ""));
        footer("B1 BACK", releases, "B3 ABOUT");
    } else if (view == View::About) {
        constexpr int descriptionY = 62, descriptionHeight = 81;
        juce::AttributedString description;
        description.setWordWrap(juce::AttributedString::WordWrap::byWord);
        description.append(entry.description, juce::Font(opensampl_display::type(13.f, 17.f)), ink);
        juce::TextLayout layout;
        layout.createLayout(description, 296.f);
        pluginManagerDescriptionLimit = std::max(0, int(std::ceil(layout.getHeight())) - descriptionHeight);
        const int offset = std::clamp(pluginManagerDescriptionOffset, 0, pluginManagerDescriptionLimit);
        {
            juce::Graphics::ScopedSaveState clip(g);
            g.reduceClipRegion(12, descriptionY, 296, descriptionHeight);
            layout.draw(g, {12.f, float(descriptionY - offset), 296.f, layout.getHeight()});
        }
        juce::StringArray facts;
        if (firmware.isNotEmpty()) facts.add(firmware);
        const auto price = entry.release.getProperty("price", {}).toString().replaceCharacter('-', ' ');
        if (price.isNotEmpty()) facts.add(price == "free" ? "Free" : price);
        const auto licence = entry.release.getProperty("license", {}).toString();
        if (licence.isNotEmpty()) facts.add(licence);
        text(facts.joinIntoString("  •  "), 12, 145, 296, 21, 11, accent);
        destinations(171);
        status(pluginManagerDescriptionLimit ? juce::String("Turn encoder to read more.") :
                                               juce::String("Sample Mods catalog / CC BY 4.0"));
        footer("B1 BACK", releases, "B3 OVERVIEW");
    } else {
        text("Release ZIPs", 12, 64, 296, 24, 15, ink);
        if (!pluginManagerPackages.isEmpty()) {
            const int first = std::clamp(pluginManagerPackage - 3, 0, std::max(0, pluginManagerPackages.size() - 4));
            for (int i = first; i < std::min(pluginManagerPackages.size(), first + 4); ++i) {
                const int y = 90 + (i - first) * 25;
                const bool focused = i == pluginManagerPackage;
                g.setColour(focused ? selected : opensampl_popup::surface);
                g.fillRoundedRectangle(12.f, float(y), 296.f, 23.f, 4.f);
                text(pluginManagerPackages[i].getProperty("label", {}).toString(), 22, y, 276, 22, 12,
                     focused ? accent : ink);
            }
        }
        status(pluginManagerPackages.size() > 1 ? "Turn encoder to choose a release." : juce::String());
        footer("B1 BACK", "B2 REFRESH", !pluginManagerPackages.isEmpty() ? "B3 INSTALL" : "");
    }
}
