// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include "opensampl/lyrics_editor.h"
#include <juce_core/juce_core.h>
#include <memory>
#include <vector>

namespace opensampl {

struct ProjectBrowserState {
    juce::File projectCurrentFile;
    std::shared_ptr<const std::vector<juce::File>> projectFiles = std::make_shared<const std::vector<juce::File>>();
    std::atomic<int> projectIndex {0};
    std::atomic<bool> projectNaming {false};
    std::atomic<bool> projectOverwriteConfirm {false};
    std::atomic<bool> projectLoadConfirm {false};
    std::atomic<bool> projectNewConfirm {false};
    int projectReturnPage = 0;
    std::atomic<bool> projectPreviewEnabled {false};
    std::atomic<bool> projectNewRequested {false};
    juce::File projectLoadTarget;
    enum class ProjectReplacement { None, Open, New };
    ProjectReplacement projectReplacementConfirm = ProjectReplacement::None;
    ProjectReplacement projectAfterSave = ProjectReplacement::None;

    std::atomic<bool> projectDeleteConfirm {false};
    std::atomic<bool> projectDeleteRequested {false};
    juce::File projectDeleteTarget;

    std::atomic<bool> projectOverwriteRequested {false};
    juce::File projectOverwriteTarget;
    opensampl_lyrics::Editor projectNameEditor {64};
    std::array<bool,16> projectNameConsumedPads {};

    bool shutdownInProgress = false;
    std::atomic<bool> projectNameClearConfirm {false};
    std::atomic<bool> projectNamePresetsOpen {false};
    std::atomic<int> projectPresetCategory {0};
    std::atomic<int> projectPresetIndex {0};
    std::atomic<bool> projectPresetChooseCategory {true};
    juce::String projectNameDraft {"NEW PROJECT"};
    std::atomic<bool> projectRescanRequested {false};

    std::shared_ptr<const juce::String> projectOperationMessage;
    std::atomic<bool> projectOperationVisible {false};
    std::atomic<bool> projectLoading {false};
    std::atomic<int> projectLoadPercent {0};
    std::shared_ptr<const juce::String> projectLoadStage;
    std::shared_ptr<const juce::String> projectLoadFailure;
    std::atomic<bool> saveRequested {false};
    std::atomic<int> projectSaveProgress {-1}; // -1 idle, 0..99 during a requested save

    std::atomic<bool> loadRequested {false};

    std::atomic<bool> projectCollectRequested {false};
    juce::File collectedProjectFolder;

    enum class RecoveryAction { None, Recover, Discard };
    RecoveryAction recoveryAction = RecoveryAction::None;
    std::atomic<bool> recoveryPrompt {false};
    bool recoveryChecked = false;
    std::chrono::steady_clock::time_point nextRecoveryCheck {};

    std::atomic<bool> projectPreviewRenderFailed {false};
};

} // namespace opensampl
