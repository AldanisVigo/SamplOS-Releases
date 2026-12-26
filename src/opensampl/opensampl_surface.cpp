// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"

void OpenSamplApp::surfaceImpl(const SurfaceEvent& event) {
    std::lock_guard<std::recursive_mutex> automationGuard(insertAutomationMutex);
    if (recoveryPrompt.load()) {
        if (event.input.pressed && is_button(event.input, SurfaceButton::TopLeft))
            recoveryAction = RecoveryAction::Recover;
        else if (event.input.pressed && is_button(event.input, SurfaceButton::TopRight))
            recoveryAction = RecoveryAction::Discard;
        return;
    }
    if (arrangerAutomationCopySurface(event)) return;
    if (exportOptionsOpen.load()) {
        if (is_button(event.input, SurfaceButton::Shift)) shiftHeld.store(event.input.pressed);
        if (!event.input.pressed) return;
        const bool mix = is_button(event.input, SurfaceButton::TopLeft);
        const bool tracks = is_button(event.input, SurfaceButton::TopMiddle);
        if (mix || tracks) {
            alignedExport.store(tracks, std::memory_order_relaxed);
            mixExportCancel.store(false, std::memory_order_relaxed);
            mixExportRequested.store(true, std::memory_order_release);
            exportOptionsOpen.store(false);
        } else if (is_button(event.input, SurfaceButton::TopRight) || is_button(event.input, SurfaceButton::Stop)) {
            exportOptionsOpen.store(false);
        }
        return;
    }
    const bool trimStartKnob = is_control(event.input, SurfaceControl::K1);
    const bool trimKnob = trimStartKnob || is_control(event.input, SurfaceControl::K2);
    const int trimValue = int(event.input.value);
    const int previousTrimValue = trimKnob ?
        std::exchange(trimKnobPosition[trimStartKnob ? 0 : 1], trimValue) : -1;
    const int previousChopK3 = is_control(event.input, SurfaceControl::K3) ?
        std::exchange(chopK3Last, trimValue) : -1;

    if (surfaceOpeningDialogs(event)) return;
    if (surfaceFlexer(event)) return;
    if (surfaceBrowserAndChopDialogs(event)) return;
    if (surfaceMixerNavigation(event)) return;
    if (surfaceSequenceSelector(event)) return;
    if (surfaceSampleEditor(event, trimStartKnob, trimValue, previousTrimValue, previousChopK3)) return;
    if (surfacePads(event)) return;
    if (surfaceGlobalControls(event)) return;
    if (surfaceArrangerControls(event)) return;
    if (surfaceMixerControls(event)) return;
    if (surfacePageControls(event, trimStartKnob, trimKnob, trimValue, previousTrimValue)) return;
    if (event.input.kind != SurfaceInput::Kind::Button || !event.input.pressed) return;
    if (surfacePageButtons(event)) return;
    surfaceButtonAction(event);
}
