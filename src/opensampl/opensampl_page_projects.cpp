// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/project_name_presets.h"
#include "opensampl/popup_style.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>
#include "opensampl/opensampl_page_frame.h"

using opensampl_project::projectPresetCategories;

void OpenSamplApp::drawProjectsPage(const PageFrame& frame) {
    const auto& paint = frame.paint;
    auto& g = paint.g;
    const auto fg = paint.fg;
    const auto dim = paint.dim;
    const auto accent = paint.accent;
    if (projectDeleteConfirm.load() || projectLoadConfirm.load() || projectNewConfirm.load() ||
        projectOverwriteConfirm.load() || projectNaming.load())
        opensampl_popup::card(g, {9.f, 69.f, 302.f, 153.f});
    if (projectDeleteConfirm.load()) {
        paint.text("DELETE PROJECT?",18,106,280,22,15,accent);
        paint.text(projectDeleteTarget.getFileName(),18,134,280,18,11,fg);
        paint.text("THIS CANNOT BE UNDONE",18,159,280,16,11,accent);
        paint.text("B2 DELETE       B1 BACK",18,181,280,17,11,fg);
    } else if (projectLoadConfirm.load()) {
        paint.text("OPEN SELECTED PROJECT?",18,110,280,22,14,accent);
        paint.text(projectLoadTarget.getFileName(),18,140,280,20,11,fg);
        paint.text("Unsaved changes will be replaced.",18,160,280,15,10,dim);
        paint.text("B2 OPEN       B1 BACK",18,178,280,18,10,fg);
    } else if (projectNewConfirm.load()) {
        paint.text("CREATE EMPTY PROJECT?",18,110,280,22,14,accent);
        paint.text("UNSAVED CHANGES WILL BE LOST",18,140,280,20,10,fg);
        paint.text("B2 NEW       B1 BACK",18,176,280,18,10,fg);
    } else if (projectOverwriteConfirm.load()) {
        paint.text("OVERWRITE PROJECT?",18,110,280,22,15,accent);
        paint.text(projectOverwriteTarget.getFileName(),18,140,280,20,11,fg);
        paint.text("B3 OVERWRITE       B1 BACK",18,176,280,18,11,fg);
    } else if (projectNaming.load()) {
        if (projectNameClearConfirm.load()) {
            paint.text("CLEAR ENTIRE NAME?",18,108,280,20,14,accent);
            paint.text("B2 CLEAR / B1 BACK",18,155,280,17,11,fg);
        } else if (projectNamePresetsOpen.load()) {
            const auto& cat=projectPresetCategories[size_t(projectPresetCategory.load())];
            paint.text("NAME PRESETS",18,102,280,19,13,accent);
            paint.text("CATEGORY: " + juce::String(cat.label),18,125,280,18,11,projectPresetChooseCategory.load()?accent:fg);
            paint.text("PRESET: " + juce::String(cat.names[size_t(projectPresetIndex.load())]),18,150,280,18,11,projectPresetChooseCategory.load()?fg:accent);
            paint.text("PUSH SELECT  +/- CATEGORY/PRESET",18,181,285,13,9,dim);
            paint.text("B1 BACK",18,201,280,13,10,fg);
        }
    } else {
        const auto projects = std::atomic_load(&projectFiles);
        const auto location = projectDirectory.isDirectory() ? projectDirectory.getFileName() : juce::String("PROJECTS");
        drawFileList(paint, false, *projects, projectIndex.load(), location, "NO PROJECTS  |  SHIFT+B2 NEW",
            [](const juce::File& file) {
                return file.isDirectory() ? file.getFileName() : file.getFileNameWithoutExtension();
            });
        const int previewY = browserRowsTop + browserVisibleRows * browserRowHeight + 4;
        paint.text(projectPreviewEnabled.load() ? "AUTO PREVIEW ON" : "AUTO PREVIEW OFF",
             18, previewY, 138, 13, 10, accent);
        const char* previewMessage = "";
        if (!projects->empty() && !projectPreviewAvailable()) previewMessage = "NO PREVIEW WAV";
        else {
            switch (projectPreviewStatus.load()) {
                case ProjectPreviewStatus::Reading: previewMessage = "READING PREVIEW"; break;
                case ProjectPreviewStatus::Ready: previewMessage = "PREVIEW READY"; break;
                case ProjectPreviewStatus::Unreadable: previewMessage = "CANNOT READ PREVIEW"; break;
                case ProjectPreviewStatus::Silent: previewMessage = "SILENT PREVIEW"; break;
                case ProjectPreviewStatus::Idle: break;
            }
        }
        paint.text(previewMessage, 160, previewY, 145, 13, 9, dim);
        paint.text("ERASE: DELETE",18,215,284,11,9,accent);
    }
}
