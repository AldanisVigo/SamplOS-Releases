// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/display_type.h"
#include "opensampl/popup_style.h"

void OpenSamplApp::filterExpansions() {
    expansionRows.clear();
    expansionRow = 0;
    juce::StringArray tokens;
    tokens.addTokens(expansionQuery.trim(), " \t", "");
    const auto matches = [&](const juce::String& text) {
        return std::all_of(tokens.begin(), tokens.end(), [&](const auto& token) {
            return text.containsIgnoreCase(token);
        });
    };
    if (expansionPack < 0) {
        for (size_t i = 0; i < expansionPacks.size(); ++i) {
            const auto& pack = expansionPacks[i];
            if (matches(pack.name) || std::any_of(pack.kits.begin(), pack.kits.end(), [&](const auto& kit) {
                return matches(pack.name + " " + kit.name);
            })) expansionRows.push_back(int(i));
        }
        return;
    }
    const auto& pack = expansionPacks[size_t(expansionPack)];
    for (size_t i = 0; i < pack.kits.size(); ++i)
        if (matches(pack.name + " " + pack.kits[i].name)) expansionRows.push_back(int(i));
}

void OpenSamplApp::selectExpansionMedia(bool audition, bool load) {
    ++expansionRevision;
    expansionPending.reset();
    clearExpansionPadPreview();
    requestFilePreview();
    if (expansionRows.empty()) {
        if (!expansionScanRequested && !expansionScan.valid()) expansionStatus.clear();
        expansionArtwork = {};
        expansionArtworkFile = juce::File();
        return;
    }
    const int index = expansionRows[size_t(expansionRow)];
    const auto& pack = expansionPacks[size_t(expansionPack >= 0 ? expansionPack : index)];
    const bool newCover = expansionArtworkFile != pack.artwork;
    if (newCover) expansionArtwork = {};
    ExpansionRequest request;
    request.root = expansionRoot;
    request.pack = pack.folder;
    request.artwork = newCover || !expansionArtwork.isValid() ? pack.artwork : juce::File();
    request.revision = expansionRevision;
    request.sequence = activePattern.load();
    request.destinationPad = browserDestinationPad.load();
    request.load = load;
    if (expansionPack >= 0) {
        const auto& kit = pack.kits[size_t(index)];
        request.program = kit.program;
        request.preview = kit.preview;
        request.audition = !load && audition;
        expansionPadUnavailable = kit.keygroup;
        if (!load && !kit.keygroup) {
            expansionPadPreparation = request;
            expansionPadPreparation->audition = false;
            expansionPadPreparation->artwork = juce::File();
            expansionPadPreparation->preparePads = true;
            expansionPadPrepareAfter = Clock::now() + std::chrono::milliseconds(150);
        }
    }
    expansionLoading = load;
    expansionStatus = load ? "Loading kit..." : request.audition ? "Reading preview..." : juce::String{};
    if (request.artwork != juce::File() || request.audition || request.load)
        expansionPending = std::move(request);
    else if (newCover) expansionArtworkFile = pack.artwork;
}

void OpenSamplApp::closeExpansionBrowser() {
    if (!expansionBrowserOpen) return;
    requestFilePreview();
    expansionBrowserOpen = expansionSearchOpen = expansionConfirm = expansionLoading = false;
    expansionScanRequested = expansionScanForceRefresh = false;
    expansionPending.reset();
    clearExpansionPadPreview();
    ++expansionRevision;
}

bool OpenSamplApp::expansionBrowserSurface(const SurfaceEvent& event) {
    if (event.pad >= 0 && event.pad < 16 &&
        ((event.midi.status & 0xf0) == 0x80 || !event.midi.value) &&
        std::exchange(expansionPadsConsumed[size_t(event.pad)], false)) {
        const int pad = std::exchange(expansionHeldPad[size_t(event.pad)], -1);
        if (pad >= 0) queueExpansionPad({expansionRevision, uint8_t(pad), 0});
        return true;
    }
    if (page.load() != 5) {
        closeExpansionBrowser();
        return false;
    }
    if (!expansionBrowserOpen) {
        if (sampleMatchController.active() || browserSearchController.active() || !shiftHeld.load() || !event.input.pressed || browserForAudioTrack.load() ||
            !is_button(event.input, SurfaceButton::TopMiddle)) return false;
        expansionBrowserOpen = true;
        expansionPack = -1;
        expansionPreviewBank = 0;
        expansionQuery.clear();
        expansionPacks.clear();
        expansionRows.clear();
        expansionArtwork = {};
        expansionArtworkFile = juce::File();
        expansionRoot = sdRoot().getChildFile("Expansions");
        expansionStatus = "Checking expansion index...";
        expansionScanRequested = true;
        requestFilePreview();
        return true;
    }
    if (is_control(event.input, SurfaceControl::MainVolume)) return false;
    if (is_button(event.input, SurfaceButton::Shift)) {
        shiftHeld.store(event.input.pressed);
        return true;
    }
    if (event.syncing) return true;
    if (event.pad >= 0 && event.pad < 16 && (event.midi.status & 0xf0) == 0x90 && event.midi.value) {
        expansionPadsConsumed[size_t(event.pad)] = true;
        if (expansionSearchOpen) expansionSearch.tapPad(event.pad, Clock::now(), false);
        else if (!expansionConfirm && !expansionLoading && expansionPack >= 0) auditionExpansionPad(event);
        return true;
    }
    if (event.input.pressed && is_button(event.input, SurfaceButton::Sample)) {
        closeExpansionBrowser();
        page.store(0);
        return true;
    }
    if (event.input.pressed && is_button(event.input, SurfaceButton::Stop)) {
        if (!expansionLoading) {
            expansionConfirm = false;
            selectExpansionMedia(false);
        }
        return false;
    }
    if (expansionLoading) {
        if (event.input.pressed && is_button(event.input, SurfaceButton::TopLeft)) {
            selectExpansionMedia(false);
            expansionStatus = "Load canceled";
        }
        return true;
    }
    if (expansionSearchOpen) {
        if (is_control(event.input, SurfaceControl::Wheel)) expansionSearch.move(event.input.delta);
        if (!event.input.pressed) return true;
        if (is_button(event.input, SurfaceButton::Erase)) expansionSearch.erase();
        if (is_button(event.input, SurfaceButton::TopMiddle)) expansionSearch.reset();
        if (is_button(event.input, SurfaceButton::TopLeft)) {
            expansionSearchOpen = false;
            selectExpansionMedia(false);
        }
        if (is_button(event.input, SurfaceButton::TopRight) || is_button(event.input, SurfaceButton::WheelPush)) {
            expansionQuery = juce::String::fromUTF8(expansionSearch.text.c_str()).trim();
            expansionSearchOpen = false;
            filterExpansions();
            selectExpansionMedia(browserAutoPreview.load());
        }
        return true;
    }
    if (expansionConfirm) {
        if (!event.input.pressed) return true;
        if (is_button(event.input, SurfaceButton::TopLeft)) expansionConfirm = false;
        if (is_button(event.input, SurfaceButton::TopRight)) {
            expansionConfirm = false;
            if (editTakeActive() || captureState.load() != 0)
                expansionStatus = "Stop recording before loading a kit";
            else if (std::atomic_load(&sequenceInstruments[size_t(activePattern.load())]))
                expansionStatus = "Select a drum sequence first";
            else selectExpansionMedia(false, true);
        }
        return true;
    }
    if (is_control(event.input, SurfaceControl::K3)) {
        previewVolume.store(event.input.value / 127.f);
        return true;
    }
    if (is_control(event.input, SurfaceControl::K1)) {
        const bool enabled = event.input.value >= 64;
        if (enabled != browserAutoPreview.exchange(enabled)) selectExpansionMedia(enabled);
        return true;
    }
    if (is_control(event.input, SurfaceControl::Wheel) && !expansionRows.empty()) {
        const int next = std::clamp(expansionRow + event.input.delta, 0, int(expansionRows.size()) - 1);
        if (next != expansionRow) {
            expansionRow = next;
            selectExpansionMedia(browserAutoPreview.load());
        }
        return true;
    }
    if (!event.input.pressed) return true;
    if (is_button(event.input, SurfaceButton::PadBank) && expansionPack >= 0) {
        expansionPreviewBank = (expansionPreviewBank.load() + (shiftHeld.load() ? 7 : 1)) % 8;
        return true;
    }
    if (is_button(event.input, SurfaceButton::TopLeft)) {
        if (expansionPack < 0) closeExpansionBrowser();
        else {
            const int previous = std::exchange(expansionPack, -1);
            filterExpansions();
            const auto it = std::find(expansionRows.begin(), expansionRows.end(), previous);
            if (it != expansionRows.end()) expansionRow = int(it - expansionRows.begin());
            selectExpansionMedia(false);
        }
    } else if (is_button(event.input, SurfaceButton::TopMiddle) &&
               (expansionPack < 0 || shiftHeld.load())) {
        expansionSearch.reset(expansionQuery.toStdString());
        expansionSearchOpen = true;
        ++expansionRevision;
        expansionPending.reset();
        clearExpansionPadPreview();
        requestFilePreview();
    } else if (expansionPack < 0 && shiftHeld.load() && is_button(event.input, SurfaceButton::TopRight)) {
        expansionPacks.clear();
        expansionRows.clear();
        selectExpansionMedia(false);
        expansionStatus = "Rebuilding expansion index...";
        expansionScanRequested = expansionScanForceRefresh = true;
        browserSearchController.requestRefresh();
    } else if (is_button(event.input, SurfaceButton::TopRight) ||
               is_button(event.input, SurfaceButton::WheelPush)) {
        if (expansionRows.empty()) return true;
        if (expansionPack < 0) {
            expansionPack = expansionRows[size_t(expansionRow)];
            filterExpansions();
            selectExpansionMedia(browserAutoPreview.load());
        } else expansionConfirm = true;
    } else if (expansionPack >= 0 && (is_button(event.input, SurfaceButton::TopMiddle) ||
                                      is_button(event.input, SurfaceButton::Play))) {
        selectExpansionMedia(true);
    }
    return true;
}

void OpenSamplApp::serviceExpansionBrowser() {
    std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
    if (sdDiskPaused.load()) closeExpansionBrowser();
    // Retain retired PCM until neither playback nor the LED thread references it.
    expansionRetiredPadKits.erase(std::remove_if(expansionRetiredPadKits.begin(), expansionRetiredPadKits.end(),
        [](const auto& kit) { return kit.use_count() == 1; }), expansionRetiredPadKits.end());
    using namespace std::chrono_literals;
    if (expansionScan.valid() && expansionScan.wait_for(0s) == std::future_status::ready) {
        std::vector<ExpansionPack> packs;
        bool failed = false;
        try {
            packs = expansionScan.get();
        } catch (const std::exception&) {
            failed = true;
        }
        if (expansionBrowserOpen && !expansionScanRequested) {
            expansionPacks = std::move(packs);
            filterExpansions();
            selectExpansionMedia(false);
            if (failed) expansionStatus = "Could not read expansions";
            else if (expansionPacks.empty()) expansionStatus = "Copy expansion folders to SD / Expansions";
        }
    }
    if (expansionScanRequested && !expansionScan.valid()) {
        expansionScanRequested = false;
        const bool refresh = std::exchange(expansionScanForceRefresh, false);
        try {
            expansionScan = std::async(std::launch::async, &OpenSamplApp::scanExpansions, expansionRoot, refresh);
        } catch (const std::system_error&) {
            expansionStatus = "Could not start expansion search";
        }
    }
    if (expansionMediaJob.valid() && expansionMediaJob.wait_for(0s) == std::future_status::ready) {
        ExpansionMedia result;
        try {
            result = expansionMediaJob.get();
        } catch (const std::exception&) {
            result.status = "Could not read kit media";
        }
        const auto request = std::exchange(expansionInFlight, std::nullopt);
        if (expansionBrowserOpen && page.load() == 5 && request && request->revision == expansionRevision) {
            if (!request->preparePads) expansionStatus = result.status;
            if (request->preparePads) {
                expansionPadUnavailable = !result.kit;
                if (result.kit) {
                    auto preview = std::make_shared<const ExpansionPadKit>(
                        ExpansionPadKit{request->revision, std::move(result.kit)});
                    std::atomic_store(&expansionPadKit, std::move(preview));
                    if (const auto hit = std::exchange(expansionWaitingPad, std::nullopt)) {
                        expansionStatus.clear();
                        queueExpansionPad(*hit);
                        if (std::find(expansionHeldPad.begin(), expansionHeldPad.end(), hit->pad) ==
                            expansionHeldPad.end()) queueExpansionPad({hit->revision, hit->pad, 0});
                    }
                } else {
                    expansionWaitingPad.reset();
                    expansionStatus = result.status;
                }
            }
            if (request->artwork != juce::File()) {
                expansionArtwork = std::move(result.artwork);
                expansionArtworkFile = request->artwork;
            }
            if (result.preview && !expansionWaitingPad) {
                auto published = std::make_shared<PreviewRequest>();
                published->voice.sample = std::move(result.preview);
                published->voice.end = published->voice.sample->frames();
                std::atomic_store(&previewRequested, std::shared_ptr<const PreviewRequest>(std::move(published)));
            }
            if (request->load) {
                selectExpansionMedia(false);
                expansionStatus = result.status;
                const int sequence = request->sequence;
                if (sequence != activePattern.load() || editTakeActive() || captureState.load() != 0 ||
                    std::atomic_load(&sequenceInstruments[size_t(sequence)])) {
                    expansionStatus = "Destination sequence changed";
                } else if (result.keygroup) {
                    const unsigned pad = unsigned(request->destinationPad);
                    if (installKeygroup(pad, sequence, std::move(result.keygroup))) {
                        activeBank.store(int(pad / 16));
                        expansionStatus = "Keygroup loaded  /  16 LEVELS PITCH to play";
                    } else expansionStatus = "Could not load keygroup to selected pad";
                } else if (result.kit) {
                    EditHistoryScope history(*this);
                    auto& destination = sequenceKits[size_t(sequence)];
                    if (!destination) captureSoundKit(sequence);
                    auto& inserts = sequenceInsertKits[size_t(sequence)];
                    int firstPad = -1;
                    for (size_t pad = 0; pad < result.kit->size(); ++pad) {
                        auto& imported = (*result.kit)[pad];
                        if (!imported.sample) continue;
                        if (firstPad < 0) firstPad = int(pad);
                        imported.padColour = (*destination)[pad].padColour;
                        (*destination)[pad] = std::move(imported);
                        if (inserts) (*inserts)[pad] = {};
                        solo[pad].store(false);
                    }
                    stopGeneration.fetch_add(1, std::memory_order_release);
                    for (auto& pad : held) pad.store(false, std::memory_order_release);
                    restoreSoundKit(sequence);
                    publishSequenceSoundKit(sequence);
                    if (firstPad >= 0) {
                        activeBank.store(firstPad / 16);
                        selectedPad.store(firstPad);
                    }
                    expansionStatus = juce::String(result.pads) + " pads loaded" +
                        (result.layeredPads ? "  /  " + juce::String(result.layeredPads) + " layered" : juce::String{});
                    notice.store(3);
                }
            }
        }
    }
    if (!expansionPending && !expansionMediaJob.valid() && expansionPadPreparation &&
        !expansionSearchOpen && !expansionConfirm && Clock::now() >= expansionPadPrepareAfter)
        expansionPending = std::exchange(expansionPadPreparation, std::nullopt);
    if (expansionPending && !expansionMediaJob.valid()) {
        expansionInFlight = std::exchange(expansionPending, std::nullopt);
        try {
            expansionMediaJob = std::async(std::launch::async, &OpenSamplApp::readExpansion, *expansionInFlight);
        } catch (const std::system_error&) {
            expansionPadUnavailable = expansionInFlight->preparePads;
            expansionLoading = false;
            expansionStatus = "Could not start kit reader";
            expansionInFlight.reset();
        }
    }
}

void OpenSamplApp::drawExpansionBrowser(juce::Graphics& g) {
    using namespace opensampl_popup;
    screen(g);
    const auto label = [&](const juce::String& value, int x, int y, int w, int h, float size,
                           juce::Colour colour) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.drawFittedText(value, x, y, w, h, juce::Justification::centredLeft, 1);
    };
    if (expansionSearchOpen) {
        drawBrowserKeypad(g, expansionSearch, "Search Expansions & Programs");
        return;
    }
    const bool inPack = expansionPack >= 0;
    const auto title = inPack ? expansionPacks[size_t(expansionPack)].name : juce::String("MPC Expansions");
    label(title, 12, 8, 296, 25, 18.f, ink);
    if (expansionQuery.isNotEmpty()) label("Search: " + expansionQuery, 12, 34, 296, 16, 11.f, accent);
    if (expansionArtwork.isValid())
        g.drawImageWithin(expansionArtwork, 12, 56, 112, 112, juce::RectanglePlacement::centred);
    else {
        g.setColour(opensampl_popup::surface);
        g.fillRoundedRectangle(12.f, 56.f, 112.f, 112.f, 4.f);
        label("No artwork", 32, 101, 82, 20, 12.f, muted);
    }
    constexpr int visible = 6;
    const int first = std::clamp(expansionRow - 2, 0, std::max(0, int(expansionRows.size()) - visible));
    for (int row = first; row < first + visible && row < int(expansionRows.size()); ++row) {
        const int index = expansionRows[size_t(row)];
        const auto* program = inPack ? &expansionPacks[size_t(expansionPack)].kits[size_t(index)] : nullptr;
        const auto name = program ? (program->keygroup ? "[KG] " : "") + program->name :
            expansionPacks[size_t(index)].name;
        const int y = 53 + (row - first) * 20;
        if (row == expansionRow) {
            g.setColour(selected);
            g.fillRoundedRectangle(131.f, float(y), 177.f, 18.f, 3.f);
        }
        label(name, 136, y, 167, 18, 12.f, row == expansionRow ? ink : muted);
    }
    if (expansionRows.empty() && expansionStatus.isEmpty())
        label("No matches", 136, 61, 167, 20, 13.f, muted);
    label(expansionStatus, 12, 177, 296, 18, 11.f, accent);
    const bool keygroup = inPack && !expansionRows.empty() &&
        expansionPacks[size_t(expansionPack)].kits[size_t(expansionRows[size_t(expansionRow)])].keygroup;
    label(keygroup ? juce::String("Keygroup  /  K3 Volume  /  S+B2 Search") : inPack ? "Pads: audition bank " + juce::String::charToString(juce::juce_wchar('A' + expansionPreviewBank.load())) +
                   "   /   K3 Volume   /   S+B2 Search" : juce::String("S+B3 Refresh index   /   SAMPLE to Main"),
          12, 195, 296, 16, 10.f, muted);
    label(expansionLoading ? "B1 Cancel load" : keygroup ? "B1 Back    B2 Preview    B3 Load keygroup" :
          inPack ? "B1 Back      B2 Preview      B3 Load kit" :
          "B1 Back      B2 Search      B3 Open",
          12, 214, 296, 19, 13.f, ink);
    if (expansionConfirm) {
        card(g, {13.f, 63.f, 294.f, 113.f});
        const int pad = browserDestinationPad.load();
        label(keygroup ? "Load keygroup to pad " + juce::String::charToString('A' + pad / 16) +
                         juce::String(pad % 16 + 1) + "?" :
                         "Load kit into Seq " + juce::String(activePattern.load() + 1) + "?",
              25, 77, 268, 24, 16.f, ink);
        label(keygroup ? "Play it with 16 Levels Pitch or MIDI." : "Replaces the pads mapped by this kit.",
              25, 105, 268, 18, 12.f, muted);
        label("B1 Cancel                   B3 Load", 25, 140, 265, 20, 13.f, accent);
    }
}
