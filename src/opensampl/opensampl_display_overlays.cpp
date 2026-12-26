// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/display_type.h"
#include "opensampl/popup_style.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>
#include "opensampl/opensampl_page_frame.h"

bool OpenSamplApp::drawDeviceOverlay(juce::Graphics& g) {
    constexpr bool fromStudio = false;
    if (smartKitController.active() && deviceDialog == DeviceDialog::None) { smartKitController.draw(g); return true; }
    if (page.load() == 1 && editTab.load() == 2 && padLayersOpen && deviceDialog == DeviceDialog::None) {
        drawPadLayers(g);
        return true;
    }
    if (page.load() == 5 && sampleMatchController.active() && deviceDialog == DeviceDialog::None) {
        sampleMatchController.draw(g);
        return true;
    }
    if (page.load() == 5 && browserSearchController.active() && deviceDialog == DeviceDialog::None) {
        browserSearchController.draw(g);
        return true;
    }
    if (page.load() == 5 && expansionBrowserOpen && deviceDialog == DeviceDialog::None) {
        drawExpansionBrowser(g);
        return true;
    }
    if (timeCorrectPattern >= 0 && deviceDialog == DeviceDialog::None) { drawTimeCorrect(g); return true; }
    if (clipEditor.active() && deviceDialog == DeviceDialog::None) { drawClipEditor(g); return true; }
    if (settingsOpen || manualOpen) drawingTab = 6;
    if (deviceDialog != DeviceDialog::None) {
        drawDeviceDialog(g);
        return true;
    }
    if (projectReplacementConfirm != ProjectReplacement::None) {
        opensampl_popup::screen(g);
        opensampl_popup::card(g, {10.f, 47.f, 300.f, 150.f});
        g.setColour(opensampl_popup::ink);
        g.setFont(juce::Font(opensampl_display::type(17.f)));
        g.drawText("Project has unsaved changes", 15, 66, 290, 25, juce::Justification::centred);
        g.setColour(opensampl_popup::muted);
        g.setFont(juce::Font(opensampl_display::type(12.f)));
        g.drawFittedText(projectReplacementConfirm == ProjectReplacement::New ?
                         juce::String("Start a new project?") : projectLoadTarget.getFileName(),
                         20, 109, 280, 22, juce::Justification::centred, 1);
        g.setColour(opensampl_popup::accent);
        g.drawFittedText("B1 SAVE & CONTINUE", 17, 158, 114, 22, juce::Justification::centred, 1);
        g.setColour(opensampl_popup::ink);
        g.drawText("B2 DISCARD", 130, 158, 88, 22, juce::Justification::centred);
        g.drawText("B3 CANCEL", 220, 158, 84, 22, juce::Justification::centred);
        return true;
    }
    std::shared_ptr<const Sample> normalizingSample;
    {
        std::lock_guard<std::recursive_mutex> lock(insertAutomationMutex);
        if (normalizeTarget) normalizingSample = normalizeTarget->sample;
    }
    if (normalizingSample) {
        opensampl_popup::screen(g);
        opensampl_popup::card(g, {12.f, 48.f, 296.f, 146.f});
        g.setColour(opensampl_popup::ink);
        g.setFont(juce::Font(opensampl_display::type(20.f)));
        g.drawText("Normalize sample?", 20, 65, 280, 27, juce::Justification::centred);
        g.setColour(opensampl_popup::muted);
        g.setFont(juce::Font(opensampl_display::type(13.f)));
        g.drawFittedText(normalizingSample->name, 22, 100, 276, 20,
                         juce::Justification::centred, 1);
        g.setFont(juce::Font(opensampl_display::type(10.f)));
        g.drawFittedText("Whole sample  /  New WAV at -0.1 dBFS", 22, 121, 276, 18,
                         juce::Justification::centred, 1);
        g.setColour(opensampl_popup::accent);
        g.drawText("B1 NORMALIZE", 25, 157, 124, 24, juce::Justification::centred);
        g.setColour(opensampl_popup::ink);
        g.drawText("B3 CANCEL", 171, 157, 124, 24, juce::Justification::centred);
        return true;
    }
    if (pendingArrangerPlacement) {
        const auto& incoming = *pendingArrangerPlacement;
        const int empty = emptyArrangerPlacementTrack(incoming.track);
        opensampl_popup::screen(g);
        opensampl_popup::card(g, {12.f, 42.f, 296.f, 157.f});
        const auto label = [&](const juce::String& text, int x, int y, int width, float font, juce::Colour colour) {
            g.setColour(colour);
            g.setFont(juce::Font(opensampl_display::type(font)));
            g.drawFittedText(text, x, y, width, 23, juce::Justification::centred, 1);
        };
        label("Clip already in this region", 20, 62, 280, 18.f, opensampl_popup::ink);
        label("Replace only the overlap?", 20, 94, 280, 13.f, opensampl_popup::muted);
        label(empty >= 0 ? "Or place on empty track " + juce::String(empty + 1) :
                          juce::String("No empty MIDI-capable track"), 20, 120, 280, 12.f, opensampl_popup::muted);
        label("B1 CANCEL", 18, 164, 84, 11.f, opensampl_popup::ink);
        label("B2 EMPTY TRACK", 102, 164, 116, 11.f, empty >= 0 ? opensampl_popup::ink : opensampl_popup::border);
        label("B3 REPLACE", 219, 164, 84, 11.f, opensampl_popup::accent);
        return true;
    }
    if (pianoPadPickerOpen.load() && page.load() == 2 && gridMode.load()) { drawPianoPadPicker(g); return true; }
    if (gridEditPattern >= 0) { drawGridEditTool(g); return true; }
    if (gridHumanizePattern >= 0) { drawGridHumanize(g); return true; }
    if (mixerPresetsController.isOpen()) { mixerPresetsController.draw(g); return true; }
    if (classicSongOpen.load() && page.load() == 7) { drawClassicSong(g); return true; }
    if (generateController.active()) {
        generateController.draw(g);
        return true;
    }
    if (manualOpen) {
        drawManual(g);
        return true;
    }
    if (page.load() == 4 && projectNaming.load() && !projectNamePresetsOpen.load() && !projectNameClearConfirm.load()) {
        drawProjectNameEditor(g);
        return true;
    }
    if (padMuteTargetsOpen) {
        drawPadMuteTargets(g);
        return true;
    }
    if (flattenController.active()) { flattenController.draw(g); return true; }
    if (sampleEditToolsOpen.load()) {
        drawSampleEditTools(g);
        return true;
    }
    if (rollingCapture.stage() != RollingCaptureController::Stage::Closed) {
        rollingCapture.draw(g);
        return true;
    }
    if (arrangerRoutingOpen && page.load() == 3 && arrangerMixerOpen.load()) {
        drawArrangerRouting(g);
        return true;
    }
    if (drumIconPickerOpen && page.load() == 2) {
        drawDrumIconPicker(g);
        return true;
    }
    if (arrangerAutomationCopy && page.load() == 7) { drawArrangerAutomationCopy(g); return true; }
    if (sectionEditorOpen) { drawSectionEditor(g); return true; }
    if (timingEditor != TimingEditor::Closed) {
        drawTimingMarkerEditor(g);
        return true;
    }
    if (lyricsOpen && !arrangerRecordWarning.load()) {
        drawLyrics(g);
        return true;
    }
    if (motherDuckyOpen) {
        drawMotherDucky(g);
        return true;
    }
    if (settingsOpen) {
        drawSettings(g);
        return true;
    }
    if (!fromStudio && page.load() == 3 && !arrangerMixerOpen.load() && !instrumentInsertsVisible()) {
        const auto instrument = std::atomic_load(&sequenceInstruments[size_t(activePattern.load())]);
        if (instrument) {
            drawingLayout = DisplayLayout::Main;
            drawingTab = mixerInserts.load() ? 4 : 3;
            drawInstrumentMixer(g, *instrument);
            return true;
        }
    }
    if (instrumentPage.load()) {
        drawInstrument(g);
        return true;
    }

    if (flexerOpen.load()) {
        drawFlexerPage(g);
        return true;
    }
    return page.load() == 7 && automationEditorOpen && drawAutomationPage(g);
}
