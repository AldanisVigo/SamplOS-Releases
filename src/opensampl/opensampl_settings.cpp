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

std::array<std::atomic<bool>*, 4> OpenSamplApp::settingsValues() {
    return {{&metronomeEnabled, &countInEnabled, &recordQuantizeEnabled, &fullLevelEnabled}};
}

juce::File OpenSamplApp::displayTextPreference() const {
    const auto root = sdRoot();
    const auto folder = root.getChildFile("SamplOS");
    const auto file = folder.getChildFile("Display Text.txt");
    if (!root.isDirectory() || root.isSymbolicLink() || folder.isSymbolicLink() || file.isSymbolicLink()) return {};
    return file;
}

void OpenSamplApp::serviceDisplayTextPreference() {
    if (!displayTextSaveRequested.exchange(false)) return;
    const auto file = displayTextPreference();
    if (file == juce::File() || !file.getParentDirectory().createDirectory()) return;
    juce::TemporaryFile temporary(file);
    if (temporary.getFile().replaceWithText(largeDisplayText.load() ? "Large" : "Standard"))
        temporary.overwriteTargetFileWithTemporary();
}

int OpenSamplApp::settingsRowCount() const {
    return int(settingsRows.size()) + (settingsMidiExpanded ? int(settingsMidiRows.size()) : 0);
}

int OpenSamplApp::settingsRowAt(int index) const {
    static_assert(settingsRows[settingsMidiGroupIndex] == settingsMidiGroupRow);
    if (settingsMidiExpanded && index > settingsMidiGroupIndex) {
        const int child = index - settingsMidiGroupIndex - 1;
        if (child < int(settingsMidiRows.size())) return settingsMidiRows[size_t(child)];
        index -= int(settingsMidiRows.size());
    }
    return settingsRows[size_t(index)];
}

int OpenSamplApp::settingsFirstRow() const {
    return std::clamp(settingsSelection - settingsVisibleRows + 1, 0,
                      settingsRowCount() - settingsVisibleRows);
}

bool OpenSamplApp::settingsSurface(const SurfaceEvent& event) {
    if (usbHostSurface(event)) return true;
    if (pluginManagerOpen) return pluginManagerSurface(event);
    constexpr int shortcutPad = 7;
    const auto kind = event.midi.status & 0xf0;
    const bool padDown = kind == 0x90 && event.midi.value > 0;
    const bool padUp = kind == 0x80 || (kind == 0x90 && !event.midi.value);
    if (event.pad >= 0 && event.pad < 16 && padUp && settingsPadConsumed[size_t(event.pad)]) {
        settingsPadConsumed[size_t(event.pad)] = false;
        return true;
    }
    if (event.pad == shortcutPad && padDown && shiftHeld.load()) {
        settingsPadConsumed[shortcutPad] = true;
        settingsOpen = !settingsOpen;
        aboutOpen = false;
        settingsDisplayRefresh.store(true);
        returnToStockConfirm = false;
        return true;
    }
    if (!settingsOpen) return false;
    const auto values = settingsValues();
    const auto toggle = [&](int index) {
        settingsSelection = index;
        auto& value = *values[size_t(index)];
        value.store(!value.load());
        settingsDisplayRefresh.store(true);
    };
    if (is_button(event.input, SurfaceButton::Shift)) {
        shiftHeld.store(event.input.pressed);
        return true;
    }
    if (event.pad >= 0 && event.pad < 16) {
        if (padDown) {
            settingsPadConsumed[size_t(event.pad)] = true;
            if (shiftHeld.load() && !returnToStockConfirm && !aboutOpen) {
                if (event.pad == 11) { // SHIFT+Pad 12: Arranger
                    settingsOpen = false;
                    instrumentPage.store(0);
                    page.store(7);
                    return true;
                }
                if (event.pad == 3) toggle(1); // Count-In
                if (event.pad == 9) toggle(2); // Record Quantize
                if (event.pad == 0) toggle(3); // Full Level
            }
        }
        if (padUp) return false;
        return true;
    }
    if (is_button(event.input, SurfaceButton::Play) || is_button(event.input, SurfaceButton::Stop))
        return false;
    if (aboutOpen) {
        if (event.input.pressed && is_button(event.input, SurfaceButton::TopLeft)) {
            aboutOpen = false;
            settingsDisplayRefresh.store(true);
        }
        return !is_control(event.input, SurfaceControl::MainVolume);
    }
    if (returnToStockConfirm) {
        if (event.input.pressed && is_button(event.input, SurfaceButton::TopLeft))
            returnToStockConfirm = false;
        else if (event.input.pressed && is_button(event.input, SurfaceButton::TopRight))
            exitRequested.store(true, std::memory_order_release);
        return true;
    }
    const auto move = [&](int offset) {
        settingsSelection = std::clamp(settingsSelection + offset, 0, settingsRowCount() - 1);
    };
    if (!event.syncing && is_control(event.input, SurfaceControl::Wheel)) {
        move(event.input.delta);
    } else if (event.input.kind == SurfaceInput::Kind::Button) {
        if (!event.input.pressed) return false;
        if (is_button(event.input, SurfaceButton::TopLeft))
            settingsOpen = false;
        else if (is_button(event.input, SurfaceButton::TopRight))
            returnToStockConfirm = true;
        else if (shiftHeld.load() && is_button(event.input, SurfaceButton::TapTempo)) toggle(0);
        else if (is_button(event.input, SurfaceButton::Plus)) move(1);
        else if (is_button(event.input, SurfaceButton::Minus)) move(-1);
        else if (is_button(event.input, SurfaceButton::TopMiddle) || is_button(event.input, SurfaceButton::WheelPush)) {
            const int row = settingsRowAt(settingsSelection);
            if (row == settingsMidiGroupRow) {
                settingsMidiExpanded = !settingsMidiExpanded;
                settingsDisplayRefresh.store(true);
            } else if (row == settingsUsbHostRow ||
                (usbHost.busy() && (row == settingsCardRow ||
                 row == settingsRemoteRow ||
                 row == settingsStudioRow))) {
                usbHostDialog = true;
                usbHostDeviceScroll = 0;
                settingsDisplayRefresh.store(true);
            } else if (row == settingsCardRow) {
                remoteMode.store(0, std::memory_order_release);
                settingsDisplayRefresh.store(true);
                deviceDialog = DeviceDialog::Card;
                deviceMessage.clear();
            } else if (row == settingsRemoteRow) {
                remoteMode.store(uint8_t((remoteMode.load() + 1) % 3));
                settingsDisplayRefresh.store(true);
            } else if (row == settingsStudioRow) {
                if (!playing.load() && !recording.load() && !editTakeActive() &&
                    !projectLoading.load() && !projectSaveBusy() && !mixExportActive.load()) {
                    remoteMode.store(0, std::memory_order_release);
                    studioShift = false;
                    studioHeartbeat = {};
                    studioCommand.reset();
                    studioConnected.store(false);
                    studioSelection.store(0);
                    studioGrabbedClip.store(0);
                    studioCursorBar.store(0);
                    studioCursorTrack.store(0);
                    studioPlacement.reset();
                    studioMixerTrack.store(0);
                    studioPixelsPerBar.store(playlistPixelsPerBar.load());
                    studioVisibleTracks.store(playlistVisibleTracks.load());
                    studioClipAck.reset();
                    studioNoteAck.reset();
                    std::atomic_store(&studioClips, std::shared_ptr<const opensampl_controller::Snapshot>{});
                    std::atomic_store(&studioNotes, std::shared_ptr<const opensampl_controller::Snapshot>{});
                    studioMode.store(true, std::memory_order_release);
                    settingsOpen = false;
                }
            } else if (row == settingsMidiClockRow) {
                midiClockEnabled.store(!midiClockEnabled.load(), std::memory_order_release);
                midiClockRunning.store(false, std::memory_order_release);
                if (playing.load() || recording.load()) stopSequencerTransport();
                settingsDisplayRefresh.store(true);
            } else if (row == settingsMidiOutRow) {
                midiOutRoute.store(MidiRoute((unsigned(midiOutRoute.load()) + 1) % 3), std::memory_order_release);
                settingsDisplayRefresh.store(true);
            } else if (row == settingsLiveMidiRow) {
                liveMidiOutEnabled.store(!liveMidiOutEnabled.load(), std::memory_order_release);
                settingsDisplayRefresh.store(true);
            } else if (row == settingsMidiChannelRow) {
                const unsigned channel = midiOutChannel.load();
                midiOutChannel.store(shiftHeld.load() ? (channel + 14) % 16 + 1 : channel % 16 + 1,
                                     std::memory_order_release);
                settingsDisplayRefresh.store(true);
            } else if (row == settingsPluginManagerRow) {
                pluginManagerOpen = true;
                pluginManagerView = PluginManagerView::Catalog;
                pluginManagerMessage.clear();
                settingsDisplayRefresh.store(true);
            } else if (row == settingsManualRow) openManual();
            else if (row == settingsAboutRow) openAbout();
            else if (row == settingsTextSizeRow) {
                largeDisplayText.store(!largeDisplayText.load());
                displayTextSaveRequested.store(true);
                settingsDisplayRefresh.store(true);
            } else if (row == settingsUsbOutputRow) {
                const bool enable = !usbInterfaceOutputEnabled.load();
                usbInterfaceOutputEnabled.store(enable);
                if (enable && usbHost.phase() != UsbHostSession::Phase::Active) {
                    usbHostDialog = true;
                    usbHostDeviceScroll = 0;
                }
                settingsDisplayRefresh.store(true);
            }
            else if (row == settingsGenerateRow) {
                settingsOpen = false;
                generateController.open();
            } else toggle(row);
        }
    }
    return true;
}
void OpenSamplApp::drawSettings(juce::Graphics& g) {
    if (pluginManagerOpen) {
        drawPluginManager(g);
        return;
    }
    if (usbHostDialog) {
        drawUsbHost(g);
        return;
    }
    if (aboutOpen) {
        drawAbout(g);
        return;
    }
    const auto ink = opensampl_popup::ink, muted = opensampl_popup::muted;
    const auto accent = opensampl_popup::accent, panel = opensampl_popup::surface;
    const auto text = [&](const juce::String& value, int x, int y, int w, int h, float font, juce::Colour colour,
                          juce::Justification align = juce::Justification::centredLeft) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(font, float(h))));
        g.drawFittedText(value, x, y, w, h, align, 1);
    };
    static constexpr std::array<const char*,4> labels {{"Metronome", "Count-in", "Record quantize", "Full-level pads"}};
    static constexpr std::array<const char*,4> details {{
        "Play a click during transport", "One bar before sequence recording",
        "Snap new notes to the current grid", "Play pads at full velocity"
    }};
    opensampl_popup::screen(g);
    if (returnToStockConfirm) {
        text("Return to stock MPC?", 15, 58, 290, 33, 22, ink);
        text("Save your work before leaving SamplOS.", 15, 106, 290, 21, 12, muted);
        text("B1 CANCEL", 15, 173, 130, 24, 13, muted);
        text("B3 RETURN", 175, 173, 130, 24, 13, accent, juce::Justification::centredRight);
        return;
    }
    text("Settings", 12, 6, 296, 25, 20, ink);
    text("B1 BACK", 12, 33, 78, 16, 10, muted);
    text("B2 / PUSH TOGGLE", 98, 33, 125, 16, 10, accent);
    text("B3 STOCK", 230, 33, 78, 16, 10, muted, juce::Justification::centredRight);
    const auto values = settingsValues();
    const int first = settingsFirstRow();
    for (int index = first; index < first + settingsVisibleRows; ++index) {
        const int i = settingsRowAt(index);
        const int y = 54 + (index - first) * 30;
        const bool selected = index == settingsSelection;
        g.setColour(selected ? opensampl_popup::selected : panel);
        g.fillRoundedRectangle(12.f, float(y), 296.f, 27.f, 5.f);
        const bool midiChild = std::find(settingsMidiRows.begin(), settingsMidiRows.end(), i) != settingsMidiRows.end();
        if (midiChild) {
            g.setColour(muted.withAlpha(.55f));
            g.drawVerticalLine(24, float(y), float(y + (i == settingsLiveMidiRow ? 14 : 30)));
            g.drawHorizontalLine(y + 13, 24.f, 32.f);
        }
        if (i == settingsMidiGroupRow) {
            text(settingsMidiExpanded ? "-" : "+", 16, y + 1, 14, 24, 14, accent,
                 juce::Justification::centred);
            text("MIDI", 35, y + 1, 210, 15, 14, selected ? accent : ink);
            text("Clock, output and live playing", 35, y + 15, 210, 11, 9, muted);
            text(settingsMidiExpanded ? "COLLAPSE" : "EXPAND", 236, y + 1, 64, 24, 10,
                 muted, juce::Justification::centred);
        } else if (i == settingsUsbOutputRow) {
            const bool enabled = usbInterfaceOutputEnabled.load();
            const auto state = usbInterfaceOutputStatus.load();
            text("USB Interface Playback", 22, y + 1, 222, 15, 14, selected ? accent : ink);
            text(!enabled ? "Stereo master to a USB audio interface" :
                 usbHost.phase() != UsbHostSession::Phase::Active ? "USB Host must be started first" :
                 state == UsbStreamState::Running ? "Sending stereo master" :
                 state == UsbStreamState::Failed ? "Interface unavailable" : "Waiting for interface",
                 22, y + 15, 225, 11, 9, muted);
            text(enabled ? "ON" : "OFF", 255, y + 1, 42, 24, 10, enabled ? accent : muted, juce::Justification::centred);
        } else if (i == settingsLiveMidiRow) {
            const bool enabled = liveMidiOutEnabled.load();
            text("Live MIDI Out", 36, y + 1, 206, 15, 14, selected ? accent : ink);
            text(enabled && midiOutRoute.load() == MidiRoute::Off ? "Choose a MIDI Out destination" :
                 "Send pads and 16 Levels while you play", 36, y + 15, 225, 11, 9, muted);
            text(enabled ? "ON" : "OFF", 247, y + 1, 51, 24, 10, accent, juce::Justification::centred);
        } else if (i == settingsMidiClockRow || i == settingsMidiOutRow || i == settingsMidiChannelRow) {
            const bool clock = i == settingsMidiClockRow;
            const bool channel = i == settingsMidiChannelRow;
            const auto route = midiOutRoute.load();
            const double tempo = midiClock.incomingTempo();
            const bool enabled = midiClockEnabled.load();
            text(clock ? "MIDI Clock In" : channel ? "MIDI Out Channel" : "MIDI Out",
                 36, y + 1, 206, 15, 14, selected ? accent : ink);
            text(clock ? (!enabled ? "Follow USB-C clock and transport" :
                tempo > 0. ? juce::String(tempo, 1) + " BPM  |  USB-C" : "Waiting for USB clock") :
                channel ? "B2 increases  |  SHIFT + B2 decreases" : "Send sequenced notes to external gear",
                 36, y + 15, 225, 11, 9, muted);
            text(clock ? (enabled ? "USB-C" : "OFF") : channel ? juce::String(midiOutChannel.load()) :
                route == MidiRoute::Usb ? "USB-C" : route == MidiRoute::Din ? "TRS" : "OFF",
                 247, y + 1, 51, 24, 10, accent, juce::Justification::centred);
        } else if (i == settingsTextSizeRow) {
            text("Text Size", 22, y + 1, 220, 15, 14, selected ? accent : ink);
            text("Bigger labels and brighter text", 22, y + 15, 220, 11, 9, muted);
            text(largeDisplayText.load() ? "LARGE" : "STANDARD", 231, y + 1, 71, 24, 10,
                 accent, juce::Justification::centred);
        } else if (i == settingsUsbHostRow) {
            text("USB Host", 22, y + 1, 220, 15, 14, selected ? accent : ink);
            text("Connected devices and USB host controls", 22, y + 15, 225, 11, 9, muted);
            text(usbHost.phase() == UsbHostSession::Phase::Active ? "ON" : "OPEN", 255, y + 1, 42, 24, 10, accent,
                 juce::Justification::centred);
        } else if (i == settingsStudioRow) {
            text("Studio Controller", 22, y + 1, 220, 15, 14, selected ? accent : ink);
            text("Stop transport before entering", 22, y + 15, 225, 11, 9, muted);
            text("ENTER", 255, y + 1, 42, 24, 10, accent, juce::Justification::centred);
        } else if (i == settingsAboutRow) {
            text("About", 22, y + 1, 220, 15, 14, selected ? accent : ink);
            text("VigoBeatz, version and website", 22, y + 15, 225, 11, 9, muted);
            text("OPEN", 255, y + 1, 42, 24, 10, accent, juce::Justification::centred);
        } else if (i == settingsGenerateRow) {
            text("Generate Sample", 22, y + 1, 220, 15, 14, selected ? accent : ink);
            text("Create an offline one-shot for the selected pad", 22, y + 15, 225, 11, 9, muted);
            text("OPEN", 255, y + 1, 42, 24, 10, accent, juce::Justification::centred);
        } else if (i == settingsPluginManagerRow) {
            text("Plugin Manager", 22, y + 1, 220, 15, 14, selected ? accent : ink);
            text("Browse Sample Mods and install over USB", 22, y + 15, 225, 11, 9, muted);
            text("OPEN", 255, y + 1, 42, 24, 10, accent, juce::Justification::centred);
        } else if (i == settingsManualRow) {
            text("User Manual", 22, y + 1, 220, 15, 14, selected ? accent : ink);
            text("Illustrated workflows and shortcuts", 22, y + 15, 225, 11, 9, muted);
            text("OPEN", 255, y + 1, 42, 24, 10, accent, juce::Justification::centred);
        } else if (i == settingsRemoteRow) {
            const auto mode = remoteMode.load();
            const bool network = legacyRemoteUnavailable();
            text(network ? "USB Network Remote" : "USB Screen Sharing",
                 22, y + 1, 220, 15, 14, selected ? accent : ink);
            const auto state = static_cast<MirrorState>(session().mirror.state.load());
            const bool failed = !network && mode && state == MirrorState::Failed;
            const bool viewerOpen = !mode && session().mirror.held.load();
            text(network ? (mode && !networkRemoteListening.load() ? "Waiting for USB network" :
                            mode ? "http://192.168.155.1:8080" : "Browser over USB networking") :
                 failed ? "Could not start the USB webcam" :
                 viewerOpen ? "Close the viewer to finish" :
                 mode ? "mpcpluginlab.com/remote" : "Mirror the MPC to Mac or PC",
                 22, y + 15, 222, 11, 9, muted);
            static constexpr const char* modes[] = {"OFF", "VIEW", "CONTROL"};
            text(failed ? "FAILED" : modes[mode],
                 231, y + 1, 71, 24, 9, mode && !failed ? accent : muted, juce::Justification::centred);
        } else if (i == settingsCardRow) {
            text("SD Card Access", 22, y + 1, 229, 16, 14, selected ? accent : ink);
            text("Open the card on a computer over USB-C", 22, y + 16, 240, 12, 9, muted);
            text("OPEN", 255, y + 2, 42, 26, 10, accent, juce::Justification::centred);
        } else {
            const bool enabled = values[i]->load();
            text(labels[i], 22, y + 1, 229, 16, 14, selected ? accent : ink);
            text(details[i], 22, y + 16, 229, 12, 9, muted);
            g.setColour(enabled ? accent : juce::Colour(0xff162025));
            g.fillRoundedRectangle(251.f, float(y + 5), 52.f, 21.f, 5.f);
            text(enabled ? "ON" : "OFF", 251, y + 2, 52, 26, 11, enabled ? panel : muted,
                 juce::Justification::centred);
        }
    }
    g.setColour(muted);
    const float rowCount = float(settingsRowCount());
    g.fillRoundedRectangle(311.f, 54.f + 180.f * float(first) / rowCount, 3.f,
                           180.f * settingsVisibleRows / rowCount, 1.5f);
}
