// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/remote_protocol.h"
#include "opensampl/sequencer_row_labels.h"
#include "opensampl/shared_arranger_fx_parameters.h"
#include "opensampl/shared_fx_parameters.h"
#include <string_view>
#include <sys/utsname.h>


using namespace opensampl_remote;

bool OpenSamplApp::legacyRemoteUnavailable() {
    static const bool unavailable = [] {
        struct utsname kernel {};
        return uname(&kernel) == 0 && std::string_view(kernel.release) == "6.18.59-imb-2026-10-26-rt9";
    }();
    return unavailable;
}

ScreenMirrorMode OpenSamplApp::screen_mirror() const {
    return {!legacyRemoteUnavailable() && remoteMode.load(std::memory_order_relaxed) != 0, 640, 480, 30};
}

void OpenSamplApp::remoteButton(unsigned button, bool pressed, uint64_t timestamp) {
    if (button >= size_t(SurfaceButton::Count)) return;
    const uint32_t bit = 1u << button;
    if (bool(remoteButtonsHeld & bit) == pressed) return;
    remoteButtonsHeld ^= bit;
    const MidiEvent event {uint8_t(pressed ? 0x90 : 0x80),
        surface_buttons[button].number, uint8_t(pressed ? 127 : 0)};
    surface({event, surface_input(event), -1, false, timestamp});
}

void OpenSamplApp::remotePad(unsigned pad, uint8_t velocity, uint64_t timestamp) {
    if (pad >= surface_pad_notes.size()) return;
    const uint32_t bit = 1u << pad;
    if (bool(remotePadsHeld & bit) == (velocity != 0)) return;
    remotePadsHeld ^= bit;
    const MidiEvent event {uint8_t(velocity ? 0x99 : 0x89), surface_pad_notes[pad], velocity};
    surface({event, {}, int(pad), false, timestamp});
}

void OpenSamplApp::remotePointerRelease() {
    if (remotePointerPad >= 0) remotePad(unsigned(remotePointerPad), 0);
    if (remotePointerButton >= 0) remoteButton(unsigned(remotePointerButton), false);
    remotePointerPad = remotePointerButton = -1;
    remoteFaderBottom = 0;
}

void OpenSamplApp::releaseRemoteControls() {
    remotePointerRelease();
    for (unsigned pad = 0; pad < surface_pad_notes.size(); ++pad)
        if (remotePadsHeld & (1u << pad)) remotePad(pad, 0);
    for (unsigned button = 0; button < size_t(SurfaceButton::Count); ++button)
        if (button != size_t(SurfaceButton::Shift) && (remoteButtonsHeld & (1u << button)))
            remoteButton(button, false);
    remoteButton(unsigned(SurfaceButton::Shift), false);
}

void OpenSamplApp::endRemoteSession() {
    releaseRemoteControls();
    remoteAddress.clear();
    remotePaired.store(false);
    remoteToken = 0;
    remoteAckPending = false;
}

void OpenSamplApp::midi_lost() {
    externalMidiPanic.store(true, std::memory_order_release);
    endRemoteSession();
}

void OpenSamplApp::remoteControl(SurfaceControl control, uint8_t value, uint64_t timestamp) {
    const MidiEvent event {0xb0, surface_controls[size_t(control)].number, value};
    surface({event, surface_input(event), -1, false, timestamp});
}

void OpenSamplApp::remotePointerMove(int x, int y, uint64_t timestamp) {
    std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
    if (x < 0 || x >= 320 || y < 0 || y >= 240 || !remoteFaderBottom) return;
    const int layoutY = std::max(0, displayContentY(y));
    const int value = std::clamp((remoteFaderBottom - layoutY) * 127 /
        (remoteFaderBottom - remoteFaderTop), 0, 127);
    remoteControl(SurfaceControl::Fader, uint8_t(value), timestamp);
}

void OpenSamplApp::remotePointerPress(int x, int y, uint64_t timestamp, bool localMouse) {
    if (x < 0 || x >= 320 || y < 0 || y >= 240) return;
    std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
    remotePointerRelease();
    if (shutdownInProgress || projectLoading.load() || projectSaveBusy() ||
        mixExportActive.load() || mixExportRequested.load()) return;
    if (localMouse && y >= navigationTop && y < navigationBottom &&
        displayLayout.load(std::memory_order_acquire) != DisplayLayout::Overlay && !recoveryPrompt.load()) {
        const int tab = (navigationTabs * (x + 1) - 1) / 320;
        if (tab == 2 || tab == 6) {
            if (tab == 2 && page.load() == 7) return;
            const bool shifted = shiftHeld.exchange(true);
            const unsigned shortcut = tab == 2 ? 11 : 7;
            remotePad(shortcut, 127, timestamp);
            remotePad(shortcut, 0, timestamp);
            shiftHeld.store(shifted);
        } else {
            constexpr SurfaceButton buttons[] = {SurfaceButton::Sample, SurfaceButton::Seq,
                SurfaceButton::Count, SurfaceButton::Mute, SurfaceButton::PadFx,
                SurfaceButton::SampleSelect, SurfaceButton::Count};
            remoteButton(unsigned(buttons[tab]), true, timestamp);
            remoteButton(unsigned(buttons[tab]), false, timestamp);
        }
        return;
    }
    if (page.load() == 7 && displayLayout.load(std::memory_order_acquire) == DisplayLayout::Page &&
        y >= navigationTop && y < navigationBottom &&
        (navigationTabs * (x + 1) - 1) / 320 == 5) {
        remoteButton(unsigned(SurfaceButton::SampleSelect), true, timestamp);
        remoteButton(unsigned(SurfaceButton::SampleSelect), false, timestamp);
        return;
    }
    y = displayContentY(y);
    if (y < 0) return;

    namespace routing = opensampl_routing;
    int button = -1;
    int pad = -1;
    const int pg = page.load();
    const auto softKey = [](int index) { return int(SurfaceButton::TopLeft) + index; };
    const int push = int(SurfaceButton::WheelPush);
    const auto third = [&] { return std::min(2, x / 107); };
    const auto in = [&](int left, int top, int width, int height) {
        return x >= left && x < left + width && y >= top && y < top + height;
    };
    const auto padGrid = [&](int left, int top, int dx, int dy, int w, int h) {
        if (!in(left, top, 4 * dx, 4 * dy) || (x - left) % dx >= w || (y - top) % dy >= h) return -1;
        return (3 - (y - top) / dy) * 4 + (x - left) / dx;
    };
    const auto fader = [&](int top, int bottom) {
        remoteFaderTop = top;
        remoteFaderBottom = bottom;
        const int value = std::clamp((bottom - y) * 127 / (bottom - top), 0, 127);
        remoteControl(SurfaceControl::Fader, uint8_t(value), timestamp);
    };
    const auto browserRow = [&](int count, int selected) {
        const int visible = pg == 5 ? soundBrowserVisibleRows : browserVisibleRows;
        if (!count || !in(15, browserRowsTop, 288, browserRowHeight * visible)) return -1;
        const int first = std::clamp(selected - visible / 2, 0, std::max(0, count - visible));
        const int row = first + (y - browserRowsTop) / browserRowHeight;
        return row < count ? row : -1;
    };

    if (smartKitController.active() && deviceDialog == DeviceDialog::None) {
        if (smartKitController.review())
            pad = padGrid(12, 64, 75, 32, 70, 28);
        if (pad < 0 && in(12, 208, 296, 22)) button = softKey(third());
    } else if (timeCorrectPattern >= 0 && deviceDialog == DeviceDialog::None) {
        if (in(16, 151, 288, 30)) button = softKey(x < 160 ? 0 : 2);
    } else if (flattenController.active() && deviceDialog == DeviceDialog::None) {
        if (in(12, 177, 296, 33)) button = softKey(third());
    } else if (sectionEditorOpen && deviceDialog == DeviceDialog::None) {
        if (in(12, 200, 296, 32)) button = softKey(third());
    } else if (clipEditor.active() && deviceDialog == DeviceDialog::None) {
        if (in(12, 200, 296, 32)) button = softKey(third());
    } else if (projectReplacementConfirm != ProjectReplacement::None && deviceDialog == DeviceDialog::None) {
        if (in(17, 158, 287, 22)) button = softKey(x < 131 ? 0 : x < 220 ? 1 : 2);
    } else if (normalizeTarget && deviceDialog == DeviceDialog::None) {
        if (in(25, 157, 124, 24)) button = softKey(0);
        else if (in(171, 157, 124, 24)) button = softKey(2);
    } else if (deviceDialog == DeviceDialog::Power) {
        if (in(15, 166, 290, 26)) button = softKey(third());
    } else if (deviceDialog == DeviceDialog::Card) {
        if (in(15, 209, 115, 23)) button = softKey(0);
        else if (in(170, 209, 136, 24)) button = softKey(1);
    } else if (projectOperationVisible.load()) {
        if (in(24, 184, 272, 26)) button = softKey(0);
    } else if (arrangerTrackDeleteTarget >= 0) {
        if (in(24, 151, 272, 18)) button = softKey(x < 160 ? 0 : 2);
    } else if (generateController.active()) {
        if (generateController.promptOpen()) {
            pad = padGrid(12, 141, 75, 20, 71, 17);
            if (pad < 0 && y >= 220) button = softKey(x < 60 ? 0 : x < 127 ? 1 : 2);
        } else if (generateController.confirmOpen() && y >= 190 && y < 225)
            button = softKey(x < 140 ? 0 : 1);
        else if (y >= 190 && y < 225 && x < 110) button = softKey(0);
    } else if (manualOpen) {
        button = manualButtonAt(x, y);
    } else if (aboutOpen) {
        if (in(10, 216, 110, 24)) button = softKey(0);
    } else if (settingsOpen) {
        if (usbHostDialog) {
            if (in(17, 193, 286, 34)) button = softKey(std::clamp((x - 17) / 96, 0, 2));
        } else if (returnToStockConfirm && in(12, 168, 296, 50))
            button = softKey(x < 160 ? 0 : 2);
        else if (!returnToStockConfirm && in(12, 33, 296, 16)) button = softKey(third());
        else if (!returnToStockConfirm && in(12, 54, 296, settingsVisibleRows * 30) && (y - 54) % 30 < 27) {
            settingsSelection = (y - 54) / 30 + settingsFirstRow();
            button = softKey(1);
        }
    } else if (instrumentPage.load()) {
        const int mode = instrumentPage.load();
        const auto instrument = std::atomic_load(&sequenceInstruments[size_t(activePattern.load())]);
        if (mode == 1 && in(12, 56, 296, 156) && (y - 56) % 52 < 45) {
            const int first = std::clamp(instrumentChoice.load() - 1, 0, instrumentBrowserCount() - 3);
            instrumentChoice.store(first + (y - 56) / 52);
            button = push;
        } else if ((mode == 4 || (mode == 3 && instrument &&
                    instrument->type == opensampl_instruments::Instrument::XLand)) &&
                   in(8, 52, 304, 140) && (y - 52) % 20 < 18) {
            const int count = int(opensampl_instruments::presetCount(opensampl_instruments::Instrument::XLand));
            const int first = std::clamp(instrumentPresetChoice.load() - 3, 0, count - 7);
            instrumentPresetChoice.store(first + (y - 52) / 20);
            button = push;
        } else if (mode == 2 && instrument && instrument->type == opensampl_instruments::Instrument::XLand &&
                   in(8, 52, 304, 132) && (y - 52) % 33 < 29) {
            instrumentParameter.store(((y - 52) / 33) * 3);
        } else if (mode == 3 && instrument && in(12, 58, 296, 147) && (y - 58) % 21 < 19) {
            const int count = int(opensampl_instruments::presetCount(instrument->type));
            const int first = std::clamp(instrumentPresetChoice.load() - 3, 0, std::max(0, count - 7));
            const int index = first + (y - 58) / 21;
            if (index < count) {
                instrumentPresetChoice.store(index);
                button = push;
            }
        } else if (y >= 213) button = softKey(third());
    } else if (classicSongOpen.load() && pg == 7) {
        if (classicSongView == SongView::List) {
            if (in(12, 211, 296, 22)) button = softKey(third());
            else if (!playing.load() && in(10, 60, 300, 126)) {
                const int first = std::clamp(classicSongRow - 2, 0, std::max(0, int(classicSong.size()) - 6));
                const int row = first + (y - 60) / 21;
                if (row < int(classicSong.size())) classicSongRow = row;
            }
        } else if (classicSongView == SongView::Picker) {
            pad = padGrid(sequenceGridX, sequenceGridY, sequenceGridDX, sequenceGridDY,
                          sequenceGridW, sequenceGridH);
            if (in(12, 222, 112, 18)) button = softKey(0);
            else if (in(199, 222, 107, 18)) button = int(SurfaceButton::PadBank);
        } else if (in(12, 206, 296, 25)) {
            button = softKey(third());
        }
    } else if (arrangerRecordWarning.load()) {
        if (in(20, 170, 280, 25)) button = softKey(x < 113 ? 0 : x < 207 ? 1 : 2);
    } else if (lyricsOpen) {
        if (in(12, 41, 60, 15)) button = softKey(0);
        else if (in(84, 41, 57, 15)) button = softKey(1);
        else if (!lyricsReadMode) pad = padGrid(12, 154, 75, 20, 71, 17);
    } else if (padMuteTargetsOpen.load()) {
        pad = padGrid(sampleToolsX, sampleToolsY, sampleToolsDX, sampleToolsDY, sampleToolsW, sampleToolsH);
        if (pad < 0 && in(13, 213, 88, 15)) button = softKey(0);
        else if (pad < 0 && in(217, 213, 86, 15)) button = int(SurfaceButton::PadBank);
    } else if (sampleEditToolsOpen.load()) {
        pad = padGrid(sampleToolsX, sampleToolsY, sampleToolsDX, sampleToolsDY, sampleToolsW, sampleToolsH);
        if (pad < 0 && in(13, 213, 88, 15)) button = softKey(0);
    } else if (rollingCapture.stage() != RollingCaptureController::Stage::Closed) {
        pad = padGrid(13, 90, 75, 26, 69, 22);
        if (pad < 0 && in(13, 204, 293, 25))
            button = third() == 2 && rollingCapture.stage() == RollingCaptureController::Stage::Select ?
                int(SurfaceButton::PadBank) : softKey(third());
    } else if (timingEditor != TimingEditor::Closed) {
        if (timingEditor == TimingEditor::Marker) {
            if (markerDeleteConfirm && in(14, 160, 292, 35))
                button = softKey(x < 160 ? 0 : 1);
            else if (!markerDeleteConfirm) {
                pad = padGrid(12, 143, 75, 20, 71, 17);
                if (in(14, 43, 182, 20)) button = softKey(x < 107 ? 0 : 1);
                else if (in(214, 43, 94, 20) && (shiftHeld.load() || arrangerMarkers.count(editingMarkerBar))) button = softKey(2);
            }
        } else {
            if (in(12, 58, 296, 42)) timingField = 0;
            else if (in(12, 107, 296, 42)) timingField = 1;
            else if (in(14, 207, 292, 22)) button = softKey(third());
        }
    } else if (drumIconPickerOpen) {
        if (in(12, 59, 296, 148)) {
            const int choice = (y - 59) / 37 * 4 + (x - 12) / 75;
            if (choice < int(opensampl_grid_labels::drumIconNames.size())) {
                drumIconChoice = choice;
                button = softKey(1);
            }
        } else if (in(12, 215, 296, 15)) button = softKey(x < 152 ? 0 : 1);
    } else if (arrangerRoutingOpen) {
        if (in(12, 36, 94, 15)) button = softKey(0);
        else if (in(13, 127, 294, 50)) {
            const int send = std::clamp((x - 13) / 75, 0, 3);
            const auto control = send == 3 ? SurfaceControl::Fader : SurfaceControl(int(SurfaceControl::K1) + send);
            remoteControl(control, uint8_t(std::clamp((176 - y) * 127 / 49, 0, 127)), timestamp);
        }
    } else if (knobFxOpen.load()) {
        if (knobFxDelete) {
            if (in(17, 143, 286, 18)) button = softKey(x < 70 ? 0 : 2);
        } else if (knobFxEditing.load()) {
            if (in(17, 163, 286, 19) && x < 55) button = softKey(0);
            else if (in(185, 143, 100, 16)) button = softKey(2);
        } else {
            if (in(16, 75, 291, 83)) knobFxSelected = (x - 16) / 97;
            else if (in(17, 174, 151, 14)) button = softKey(x < 53 ? 0 : x < 89 ? 1 : 2);
            else if (in(170, 174, 133, 14)) button = int(x < 254 ? SurfaceButton::SeqRecord : SurfaceButton::Stop);
        }
    } else if (sequenceSelector.load()) {
        if (sequenceDeleteTarget >= 0) {
            if (in(20, 153, 280, 18)) button = softKey(x < 100 ? 0 : 2);
        } else pad = padGrid(sequenceGridX, sequenceGridY, sequenceGridDX, sequenceGridDY,
                             sequenceGridW, sequenceGridH);
    } else if (pg == 4 && projectNaming.load()) {
        if (projectNamePresetsOpen.load() || projectNameClearConfirm.load()) {
            if (in(18, 151, 280, 32) && projectNameClearConfirm.load()) button = softKey(x < 78 ? 1 : 0);
            else if (in(18, 198, 280, 18)) button = softKey(0);
        } else {
            pad = padGrid(12, 143, 75, 20, 71, 17);
            if (in(12, 34, 185, 16)) button = softKey(x < 105 ? 0 : 2);
        }
    } else if (pg == 4 && (projectLoadConfirm.load() || projectDeleteConfirm.load() ||
                          projectNewConfirm.load() || projectOverwriteConfirm.load())) {
        if (in(18, 174, 280, 26)) {
            if (projectLoadConfirm.load()) button = softKey(x < 95 ? 1 : 0);
            else if (projectNewConfirm.load()) button = softKey(x < 66 ? 1 : 0);
            else if (projectDeleteConfirm.load()) button = softKey(x < 84 ? 1 : 0);
            else button = softKey(x < 111 ? 2 : 0);
        }
    } else if (automationEditorOpen) {
        if (in(10, 209, 110, 25)) button = softKey(0);
    } else if (flexerOpen.load()) {
        if (y >= 23 && y < 46 && x < 160) button = softKey(x * 6 / 320);
    } else if (pg == 3 && !arrangerMixerOpen.load() && !mixerInserts.load() &&
               std::atomic_load(&sequenceInstruments[size_t(activePattern.load())])) {
        if (in(30, 96, 50, 95)) fader(96, 190);
        if (in(12, 216, 80, 18)) button = softKey(0);
        if (in(178, 216, 130, 18)) button = softKey(1);
    } else if (x >= 159 && (pg == 7 ? y >= arrangerControlsTop : (y >= 45 && y < 66))) {
        button = softKey(std::min(2, (x - 159) / 53));
    } else if (pg == 0) {
        if (y >= navigationTop && y < navigationBottom) {
            const int tab = (navigationTabs * (x + 1) - 1) / 320;
            if (tab == 2 || tab == 6) {
                const bool previousShift = shiftHeld.exchange(true);
                const unsigned shortcut = tab == 2 ? 11 : 7;
                remotePad(shortcut, 127, timestamp);
                remotePad(shortcut, 0, timestamp);
                shiftHeld.store(previousShift);
                return;
            }
            constexpr SurfaceButton tabs[] = {SurfaceButton::Count, SurfaceButton::Seq,
                SurfaceButton::Count, SurfaceButton::Mute, SurfaceButton::PadFx,
                SurfaceButton::TopRight, SurfaceButton::Count};
            if (tabs[tab] != SurfaceButton::Count) button = int(tabs[tab]);
        } else pad = homePadAt(x, y);
        if (pad < 0 && in(11, 74, 28, 55)) fader(78, 124);
    } else if (pg == 2 && x >= 9 && x < 309 && y >= 85 && y < 213) {
        const int rows = gridVisibleRows.load();
        const int row = (y - 85) / (128 / rows);
        if (row >= rows || (!gridMode.load() && gridLanePage.load() * 8 + row >= 16)) return;
        gridRow.store(row);
        if (x >= 53) {
            const int zoom = gridZoom.load(), span = zoom * 16;
            const int tick = gridCursor.load() / span * span + (x - 53) / 16 * zoom;
            if (tick >= sequenceLengthTicks(activePattern.load()) / 16) return;
            gridCursor.store(tick);
            button = push;
        }
    } else if (pg == 3) {
        const bool arranger = arrangerMixerOpen.load();
        if (mixerInsertEditorOpen() && !arrangerFxDetailOpen.load() && in(12, 92, 296, 108)) {
            auto& slot = mixerInsertEditorChannel() == 32 ? arrangerInputFxSlot : arrangerChannelFxSlot;
            slot.store(slot.load() / 4 * 4 + (y - 92) / 27);
            button = push;
        } else if (!arranger && !instrumentInsertsVisible() && mixerInserts.load() && !insertDetail.load() && in(12, 81, 296, 108)) {
            insertSlot.store(insertSlot.load() / 4 * 4 + (y - 81) / 27);
            button = push;
        } else if (mixerInsertEditorOpen() && arrangerFxDetailOpen.load() &&
                   in(12, 90, 296, 150)) {
            const int channel = mixerInsertEditorChannel();
            const bool input = channel == 32;
            const auto slot = size_t((input ? arrangerInputFxSlot : arrangerChannelFxSlot).load());
            const int type = input ? arrangerInputFxType[slot].load() :
                arrangerChannelFxType[mixerInsertEditorIndex(channel)][slot].load();
            if (type == opensampl_fx::arrangerPitchEffect) {
                if (in(12, 223, 296, 11)) {
                    button = softKey(x < 99 ? 0 : x < 221 ? 1 : 2);
                } else if (in(12, 164, 296, 59)) {
                    const int column = std::clamp((x - 8) / 103, 0, 2);
                    const int cell = column + (shiftHeld.load() ? 3 : 0);
                    arrangerFxParameter.store(opensampl_pitch::panelParameters[size_t(cell)]);
                }
            } else if (type != 9 && type != 2 && type != opensampl_fx::arrangerTapeEffect && in(30, 134, 260, 81)) {
                const int column = std::clamp((x - 11) / 99, 0, 2);
                const int target = arrangerFxParameter.load() / 3 * 3 + column;
                if (target < opensampl_fx::arrangerParameterCount(type)) arrangerFxParameter.store(target);
            }
        } else if (!arranger && !instrumentInsertsVisible() && mixerInserts.load() && insertDetail.load() && in(30, 134, 260, 81)) {
            const auto padIndex = size_t(selectedPad.load());
            const auto slot = size_t(insertSlot.load());
            const int type = insertType[padIndex][slot].load();
            if (type != 4 && type != 15) {
                const int column = std::clamp((x - 11) / 99, 0, 2);
                const int target = insertParameter.load() / 3 * 3 + column;
                if (target < opensampl_fx::parameterCount(type)) insertParameter.store(target);
            }
        } else if (arranger && !arrangerInputInsertsOpen.load() && in(9, 89, 302, 138)) {
            const int position = routing::position(arrangerMixerChannel.load());
            const int first = position < 40 ? position / 8 * 8 : position < 44 ? 40 : 44;
            const int strip = first == 40 ? (x - 28) / 76 : (x - 9) / 38;
            if (strip < (first < 40 ? 8 : first == 40 ? 4 : 3)) {
                arrangerMixerChannel.store(routing::channelAt(first + strip));
                if (y >= 103 && y <= 195) fader(103, 195);
                else if (y >= 214) button = softKey(1);
            }
        } else if (!arranger && !mixerInserts.load() && (mixerTab.load() == 1 || mixerTab.load() == 2) &&
                   in(9, 71, 302, 136)) {
            const int first = selectedPad.load() / 8 * 8;
            selectPadMixerPad(first + (x - 9) / 38);
            if (y >= 82 && y <= 195) fader(82, 195);
        }
    } else if (pg == 4 || pg == 5) {
        auto& index = pg == 4 ? projectIndex : browserIndex;
        const auto entries = pg == 4 ? std::atomic_load(&projectFiles) : std::atomic_load(&browserFiles);
        const int row = browserRow(int(entries->size()), index.load());
        if (row >= 0) {
            if (row == index.load()) button = push;
            else changeParameter(row - index.load());
        }
    } else if (pg == 6 && in(9, 69, 302, 121)) {
        button = push;
    } else if (pg == 7 && in(9, 89 - arrangerTimelineLift, 298, 150)) {
        const int timelineY = y + arrangerTimelineLift;
        const int barWidth = std::clamp(playlistPixelsPerBar.load(), 16, 66);
        const bool following = !arrangerMultiCopyOpen && playing.load() && arrangerFollowPlayhead.load();
        const int anchor = following ? int(midiAbsoluteTick.load() / projectBarTicks()) : playlistCursorBar.load();
        const int firstBar = std::max(0, anchor - 2);
        const auto trackRows = arrangerTimelineRows();
        const int rows = std::min(int(trackRows.size()), std::clamp(playlistVisibleTracks.load(), 2, 8));
        const int cursorRow = arrangerTimelineRowIndex(trackRows, playlistTrack.load());
        const int firstTrack = std::clamp(cursorRow - (rows - 1), 0, int(trackRows.size()) - rows);
        const bool flexerLane = !flexerTakes.empty() || !flexerEvents.empty() ||
            flexerPerformanceRecording || flexerLaneSelected;
        const auto takes = std::atomic_load(&knobFxPlayback);
        const int laneY = flexerLane ? 198 : 218;
        if (!takes->empty() && timelineY >= laneY && timelineY < laneY + 19) {
            const int64_t tick = int64_t(firstBar) * projectBarTicks() +
                int64_t(std::max(0, x - 43)) * projectBarTicks() / barWidth;
            knobFxTake = 0;
            for (size_t i = 0; i < takes->size(); ++i)
                if (tick >= (*takes)[i].start && tick < (*takes)[i].end) knobFxTake = int(i);
            knobFxPoint = 0;
            knobFxLaneSelected = knobFxEditorFromLane = true;
            flexerLaneSelected = false;
            knobFxOpen.store(true);
            knobFxEditing.store(true);
            return;
        }
        const int height = (133 - (flexerLane ? 22 : 0) - (takes->empty() ? 0 : 20)) / rows;
        if (localMouse && beginArrangerMouse(x, timelineY, firstBar, barWidth, firstTrack, rows, height)) return;
        if (timelineY >= 106) {
            const int row = (timelineY - 106) / height;
            if (row >= rows) return;
            const int track = trackRows[size_t(firstTrack + row)];
            const int previous = playlistTrack.exchange(track);
            flexerLaneSelected = knobFxLaneSelected = false;
            if (x < 43 && previous == track && toggleArrangerFolder()) return;
        }
        if (x >= 43) {
            playlistCursorBar.store(std::clamp(firstBar + (x - 43) / barWidth, 0, 255));
            playlistFineOffset.store(0);
            if (timelineY >= 106) button = push;
        }
    } else if (pg == 9) {
        pad = padGrid(10, 96, 78, 29, 73, 25);
    }
    if (pad >= 0 && !(remotePadsHeld & (1u << pad))) {
        remotePointerPad = pad;
        remotePad(unsigned(pad), 100, timestamp);
    } else if (button >= 0 && !(remoteButtonsHeld & (1u << button))) {
        remotePointerButton = button;
        remoteButton(unsigned(button), true, timestamp);
    }
}

void OpenSamplApp::midi(const MidiPortInfo& port, const MidiPacket& packet) {
    if (port.surface) return;
    if (port.driver != "MIDI Gadget") {
        if (!studioMode.load()) receiveExternalMidi(port, packet);
        return;
    }
    if (studioMode.load()) {
        using ControllerOp = opensampl_controller::Op;
        const auto* bytes = packet.bytes.data();
        if (const auto state = opensampl_controller::decode(bytes, packet.size)) {
            switch (state->op) {
                case ControllerOp::State:
                    studioPlaying.store(state->playing);
                    studioTick.store(state->tick);
                    studioConnected.store(true);
                    studioDeadline = Clock::now() + std::chrono::seconds(1);
                    break;
                case ControllerOp::View:
                    if (studioView.exchange(state->tick) != state->tick) studioGrabbedClip.store(0);
                    break;
                case ControllerOp::MixerTrack: studioMixerTrack.store(std::min(31u, state->tick)); break;
                case ControllerOp::Select:
                    if (studioSelection.exchange(state->tick) != state->tick) {
                        studioGrabbedClip.store(0);
                        studioPlacement.reset();
                        if (const auto clips = std::atomic_load(&studioClips);
                            clips && state->tick && state->tick <= clips->count) {
                            const auto meter = meters[size_t(studioMeter.load())];
                            const auto& clip = clips->clips[state->tick - 1];
                            studioCursorTrack.store(std::min(31, int(clip.track)));
                            studioCursorBar.store(std::min(255, int(clip.position / (4096 * meter.beats / meter.unit))));
                        }
                    }
                    break;
                case ControllerOp::Tempo: studioTempo.store(state->tick); break;
                case ControllerOp::Meter: studioMeter.store(state->tick); break;
                case ControllerOp::Mix: studioMixer[state->tick & 31].store(state->tick >> 5); break;
                case ControllerOp::Peaks: studioPeaks[state->tick & 31].store(state->tick >> 5); break;
                case ControllerOp::PatternLength: studioPatternLength.store(state->tick); break;
                case ControllerOp::Begin: studioClipsIncoming.begin(state->tick); break;
                case ControllerOp::NotesBegin: studioNotesIncoming.begin(state->tick); break;
                case ControllerOp::Commit:
                    if (const auto* next = studioClipsIncoming.commit(state->tick)) {
                        if (!std::atomic_load(&studioClips)) {
                            const auto id = studioSelection.load();
                            if (id && id <= next->count) {
                                const auto& clip = next->clips[id - 1];
                                const auto meter = meters[size_t(studioMeter.load())];
                                studioCursorTrack.store(std::min(31, int(clip.track)));
                                studioCursorBar.store(std::min(255, int(clip.position / (4096 * meter.beats / meter.unit))));
                            }
                        }
                        std::atomic_store(&studioClips, std::make_shared<const opensampl_controller::Snapshot>(*next));
                        studioClipAck = opensampl_controller::Message{ControllerOp::Ack, false, state->tick};
                    }
                    break;
                case ControllerOp::NotesCommit:
                    if (const auto* next = studioNotesIncoming.commit(state->tick)) {
                        std::atomic_store(&studioNotes, std::make_shared<const opensampl_controller::Snapshot>(*next));
                        studioNoteAck = opensampl_controller::Message{ControllerOp::NotesAck, false, state->tick};
                    }
                    break;
                default: break;
            }
            displayInputChanged.store(true, std::memory_order_release);
        } else if (const auto clip = opensampl_controller::decodeClip(bytes, packet.size)) {
            studioClipsIncoming.add(*clip);
        } else if (const auto note = opensampl_controller::decodeClip(bytes, packet.size, ControllerOp::Note)) {
            studioNotesIncoming.add(*note);
        }
        return;
    }
    if (packet.size == 1 && packet.bytes[0] >= 0xf8) {
        receiveMidiClock(port, packet, Clock::now());
        return;
    }
    // USB-C carries normal MIDI channel messages alongside Remote SysEx.
    if (packet.size == 3 && packet.bytes[0] < 0xf0) {
        receiveExternalMidi(port, packet);
        return;
    }
    if (legacyRemoteUnavailable() || !remoteMode.load()) return;
    Message message {};
    if (!decode(packet, message)) return;
    const auto now = Clock::now();
    if (remoteToken && now >= remoteDeadline) endRemoteSession();
    if (message.op == Op::Hello) {
        if (remoteToken && (remoteToken != message.token || remoteAddress != port.address)) return;
        remoteToken = message.token;
        remoteAddress = port.address;
        remoteDeadline = now + std::chrono::milliseconds(1500);
        remotePaired.store(true);
        remoteAckPending = true;
        return;
    }
    if (!remoteToken || message.token != remoteToken || remoteAddress != port.address) return;
    if (message.op == Op::Bye) { endRemoteSession(); return; }
    if (message.op == Op::Release) { releaseRemoteControls(); return; }
    if (remoteMode.load() != 2) return;
    const auto& args = message.args;
    switch (message.op) {
        case Op::Button:
            if (args[1] <= 1) remoteButton(args[0], args[1] != 0, packet.timestamp_ns);
            break;
        case Op::Pad: remotePad(args[0], args[1], packet.timestamp_ns); break;
        case Op::Control:
            if (args[0] < size_t(SurfaceControl::Count)) {
                remoteControl(SurfaceControl(args[0]), args[1], packet.timestamp_ns);
            }
            break;
        case Op::PointerDown:
            remotePointerPress(args[0] | (args[1] << 7), args[2] | (args[3] << 7), packet.timestamp_ns);
            break;
        case Op::PointerMove:
            remotePointerMove(args[0] | (args[1] << 7), args[2] | (args[3] << 7), packet.timestamp_ns);
            break;
        case Op::PointerUp: remotePointerRelease(); break;
        default: break;
    }
}

void OpenSamplApp::midi_output(MidiOutput& out, Clock::time_point now) {
    serviceMidiLink(out, now);
    using opensampl_controller::Op;
    if (studioMode.load() || studioExitPending) {
        if (studioConnected.load() && now >= studioDeadline) {
            studioConnected.store(false);
            studioCommand.reset();
            studioPlacement.reset();
            displayInputChanged.store(true, std::memory_order_release);
        }
        const auto& ports = out.ports();
        const auto usb = std::find_if(ports.begin(), ports.end(), [](const auto& port) {
            return port.driver == "MIDI Gadget" && port.output;
        });
        const auto sendStudio = [&](opensampl_controller::Message message) {
            if (usb == ports.end()) return false;
            MidiPacket packet;
            const auto bytes = opensampl_controller::encode(message);
            std::copy(bytes.begin(), bytes.end(), packet.bytes.begin());
            packet.size = bytes.size();
            return out.send(usb->address, packet);
        };
        if (studioExitPending) {
            sendStudio({Op::Exit});
            studioExitPending = false;
        } else {
            if (studioCommand && sendStudio(*studioCommand)) studioCommand.reset();
            if (studioPlacement && sendStudio(*studioPlacement)) studioPlacement.reset();
            if (studioClipAck && sendStudio(*studioClipAck)) studioClipAck.reset();
            if (studioNoteAck && sendStudio(*studioNoteAck)) studioNoteAck.reset();
            if (now >= studioHeartbeat) {
                sendStudio({Op::Ready});
                studioHeartbeat = now + std::chrono::milliseconds(250);
            }
        }
    }
    if (!remoteToken) return;
    const auto mode = remoteMode.load();
    if (!mode) {
        out.send(remoteAddress, acknowledge(remoteToken, 0));
        endRemoteSession();
        return;
    }
    if (now >= remoteDeadline) { endRemoteSession(); return; }
    if (mode != 2 && (remoteButtonsHeld || remotePadsHeld || remoteFaderBottom)) releaseRemoteControls();
    if (!remoteAckPending) return;
    remoteAckPending = false;
    out.send(remoteAddress, acknowledge(remoteToken, mode));
}
