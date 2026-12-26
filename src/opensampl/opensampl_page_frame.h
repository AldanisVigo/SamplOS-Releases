// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "opensampl/opensampl_app.h"
#include "opensampl/page_painter.h"

struct OpenSamplApp::PageFrame {
    const opensampl_display::PagePainter& paint;
    bool fromStudio;
    int pg, pad, bank;
    const std::shared_ptr<const std::vector<juce::File>>& files;
    const std::shared_ptr<const opensampl_controller::Snapshot>& studioArrangement;
    const std::shared_ptr<const opensampl_controller::Snapshot>& studioNoteData;
    uint64_t studioId;
    int repeatSelection = 0;
};
