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

void OpenSamplApp::performProjectReplacement(ProjectReplacement action) {
    if (action == ProjectReplacement::New) {
        projectNewRequested.store(true);
    } else if (action == ProjectReplacement::Open) {
        projectOpenTrace("BUTTON OPEN " + projectLoadTarget.getFullPathName());
        projectLoadPercent.store(0);
        std::atomic_store(&projectLoadStage, std::make_shared<const juce::String>("Preparing project"));
        projectLoading.store(true, std::memory_order_release);
        loadRequested.store(true, std::memory_order_release);
    }
}

void OpenSamplApp::confirmProjectReplacement(ProjectReplacement action) {
    if (projectHasUnsavedChanges()) projectReplacementConfirm = action;
    else if (action == ProjectReplacement::Open) projectLoadConfirm.store(true);
    else if (action == ProjectReplacement::New) projectNewConfirm.store(true);
}
bool OpenSamplApp::projectSaveBusy() const {
    return projectSaveProgress.load(std::memory_order_acquire) >= 0 || saveRequested.load();
}

void OpenSamplApp::reportProjectSaveProgress(int progress) {
    if (projectSaveProgress.load(std::memory_order_relaxed) >= 0)
        projectSaveProgress.store(progress, std::memory_order_release);
}

void OpenSamplApp::drawProjectSaveProgress(juce::Graphics& g, int progress) const {
    const auto line = [&](const char* label, int y, int height, float size, juce::Colour colour) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.drawText(label, 20, y, 280, height, juce::Justification::centred);
    };
    opensampl_popup::screen(g);
    opensampl_popup::card(g, {12.f, 49.f, 296.f, 145.f});
    line("Saving Project", 63, 29, 19.f, opensampl_popup::ink);
    const char* stage = progress < 20 ? "Preparing project..." :
                        progress < 55 ? "Writing project data to SD..." :
                        progress < 60 ? "Updating project file..." :
                        progress < 65 ? "Preparing audio preview..." :
                        progress < 99 ? "Rendering audio preview..." : "Finishing preview...";
    line(stage, 102, 22, 13.f, opensampl_popup::muted);
    if (mixExportPreview.load()) line("STOP skips the preview", 162, 18, 10.f, opensampl_popup::muted);
    g.setColour(opensampl_popup::background);
    g.fillRoundedRectangle(30.f, 142.f, 260.f, 12.f, 4.f);
    g.setColour(opensampl_popup::red);
    g.fillRoundedRectangle(30.f, 142.f, 260.f * float(std::clamp(progress, 0, 99)) / 100.f, 12.f, 4.f);
}
