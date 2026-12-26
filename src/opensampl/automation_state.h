// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include "opensampl/arranger_routing.h"
#include <cstdint>
#include <vector>

namespace opensampl {

struct AutomationState {
    // Experimental live insert automation: UI/service-thread owned, not audio callback.
    struct InsertAutomationPoint {
        int64_t tick = 0;
        uint8_t channel = 0, slot = 0, parameter = 0;
        float value = 0.f;
    };
    // An automation region is an editable timeline object; points remain the
    // playback source, so the existing audio engine is unchanged.
    struct InsertAutomationClip {
        uint64_t id = 0;
        int64_t start = 0, end = 0;
        uint8_t channel = 0, slot = 0, parameter = 0;
    };
    std::vector<InsertAutomationClip> insertAutomationClips;
    uint64_t nextInsertAutomationClipId = 1;
    uint64_t selectedInsertAutomationClip = 0;
    bool automationEditorOpen = false;
    int automationEditorZoom = 0;
    bool automationEditorReplaceRecording = false;
    int64_t automationEditorLastWriteTick = -1;
    float automationEditorLastWriteValue = 0.f;
    int automationEditorK1 = -1, automationEditorK2 = -1, automationEditorK3 = -1, automationEditorFader = -1;
    uint64_t automationTakeFirstClipId = 1;
    int automationK1Last = -1;
    int automationK2Last = -1;
    int automationK3Last = -1;
    int64_t selectedAutomationPointTick = -1;
    mutable std::recursive_mutex insertAutomationMutex;
    std::vector<InsertAutomationPoint> insertAutomationPoints;
    bool insertAutomationArmed = false;
    int64_t insertAutomationLastTick = -1;
};

} // namespace opensampl
