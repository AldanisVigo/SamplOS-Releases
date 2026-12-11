// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/display_type.h"
#include "opensampl/opensampl_app.h"
#include "opensampl/popup_style.h"
#include <vigobeatz-logo.h>

void OpenSamplApp::openAbout() {
    auto file = juce::File::getSpecialLocation(juce::File::currentExecutableFile).getSiblingFile("VERSION");
    if (!file.existsAsFile()) file = sampleStorageRoot().getChildFile("autorun/sample-base/VERSION");
    aboutVersion = {};
    if (file.existsAsFile() && file.getSize() <= 128)
        aboutVersion = file.loadFileAsString().trim().upToFirstOccurrenceOf(" ", false, false);
    aboutOpen = true;
    settingsDisplayRefresh.store(true);
}

void OpenSamplApp::drawAbout(juce::Graphics& g) {
    namespace style = opensampl_popup;
    style::screen(g);
    const auto text = [&](const juce::String& value, juce::Rectangle<int> bounds,
                          float size, juce::Colour colour, juce::Justification align) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.drawFittedText(value, bounds, align, 1);
    };

    text("About", {12, 5, 296, 24}, 20.f, style::ink, juce::Justification::centredLeft);
    style::card(g, {12.f, 46.f, 296.f, 130.f});
    static const auto logo = juce::ImageFileFormat::loadFrom(vigoBeatzLogo, sizeof(vigoBeatzLogo));
    g.setImageResamplingQuality(juce::Graphics::mediumResamplingQuality);
    g.drawImageWithin(logo, 22, 67, 90, 90, juce::RectanglePlacement::centred);

    text("SamplOS", {125, 65, 169, 29}, 23.f, style::ink, juce::Justification::centredLeft);
    text(aboutVersion.isNotEmpty() ? aboutVersion : "0.1.0 Beta", {125, 95, 169, 16},
         12.f, style::accent, juce::Justification::centredLeft);
    text("Developed by VigoBeatz", {125, 120, 169, 16}, 13.f, style::ink, juce::Justification::centredLeft);
    text("VigoBeatz Plugin Lab", {125, 139, 169, 16}, 11.f, style::muted, juce::Justification::centredLeft);
    text("mpcpluginlab.com/opensampl-os", {15, 183, 290, 20}, 12.f, style::accent, juce::Justification::centred);
    text("B1 SETTINGS", {10, 216, 110, 24}, 10.f, style::muted, juce::Justification::centredLeft);
}
