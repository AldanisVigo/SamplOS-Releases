// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/display_type.h"
#include "opensampl/popup_style.h"
#include "opensampl/sample_browser_index.h"

OpenSamplApp::BrowserSearchResults OpenSamplApp::searchBrowserSamples(
        std::array<juce::File, 3> roots, juce::String query,
        const std::shared_ptr<std::atomic<bool>>& cancel, bool includeKeygroups, bool refresh) {
    BrowserSearchResults results;
    juce::StringArray words;
    words.addTokens(query.trim(), " \t\n\r", "");
    words.removeEmptyStrings();
    if (words.isEmpty()) return results;

    const auto& sd = roots.back();
    if (refresh && sd.isDirectory()) {
        const auto cache = opensampl_browser::sampleIndexFile(sd);
        if (opensampl_browser::withinSource(cache, sd)) cache.deleteFile();
    }

    const auto matches = [&](const juce::File& file) {
        const auto name = file.getFileNameWithoutExtension();
        return (opensampl_browser::supportedAudio(file) || includeKeygroups) &&
            std::all_of(words.begin(), words.end(), [&](const auto& word) {
                return name.containsIgnoreCase(word);
            });
    };
    for (const auto& root : roots) {
        if (cancel->load(std::memory_order_relaxed)) break;
        if (!root.isDirectory() || root.isSymbolicLink()) continue;
        const auto collect = [&](const juce::File& file, bool indexed) {
            if (!matches(file)) return true;
            if (indexed && (!opensampl_browser::withinSource(file, root) || !file.existsAsFile())) return false;
            if (opensampl_browser::supportedAudio(file) || isKeygroupProgram(file)) results.push_back({file, root});
            return true;
        };
        if (root == sd) {
            const auto beginning = results.size();
            if (refresh || !opensampl_browser::readSampleIndex(root, *cancel, [&](const auto& file) {
                    return collect(file, true);
                })) {
                results.resize(beginning);
                if (!cancel->load(std::memory_order_relaxed))
                    opensampl_browser::scanSampleIndex(root, *cancel, [&](const auto& file) {
                        return collect(file, false);
                    });
            }
        } else {
            opensampl_browser::visitSamples(root, *cancel, false, [&](const auto& entry) {
                return collect(entry.getFile(), false);
            }, includeKeygroups);
        }
    }
    if (cancel->load(std::memory_order_relaxed)) return {};
    std::sort(results.begin(), results.end(), [](const auto& left, const auto& right) {
        const int byName = left.file.getFileName().compareNatural(right.file.getFileName());
        return byName != 0 ? byName < 0 : left.file.getFullPathName() < right.file.getFullPathName();
    });
    results.erase(std::unique(results.begin(), results.end(), [](const auto& left, const auto& right) {
        return left.file == right.file;
    }), results.end());
    return results;
}

void OpenSamplApp::auditionBrowserSearch(bool automatic, double rate) {
    if (!browserSearchResults || browserSearchResults->empty() ||
        (automatic && !browserAutoPreview.load())) return;
    const auto& item = (*browserSearchResults)[size_t(browserSearchRow)];
    requestFilePreview(item.file, rate,
        automatic ? Clock::now() + std::chrono::milliseconds(80) : Clock::time_point{}, item.root);
}

void OpenSamplApp::closeBrowserSearch() {
    if (!browserSearchOpen) return;
    browserSearchOpen = browserSearchEditing = browserSearchPending = false;
    if (browserSearchCancel) browserSearchCancel->store(true);
    browserSearchResults.reset();
    browserSearchQuery.clear();
    browserSearchError.clear();
    if (page.load() == 5) requestFilePreview();
}

void OpenSamplApp::serviceBrowserSearch() {
    std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
    if (page.load() != 5 || sdDiskPaused.load()) closeBrowserSearch();
    if (browserSearchWorker.valid() && browserSearchWorker.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        BrowserSearchResults results;
        juce::String failure;
        try {
            results = browserSearchWorker.get();
        } catch (const std::exception&) {
            failure = "Could not search sample storage";
        }
        if (browserSearchOpen && !browserSearchPending && !browserSearchCancel->load()) {
            browserSearchResults = std::make_shared<const BrowserSearchResults>(std::move(results));
            browserSearchError = failure;
            browserSearchRow = 0;
            if (!browserSearchEditing) auditionBrowserSearch(true);
        }
    }
    if (browserSearchPending && !browserSearchWorker.valid()) {
        browserSearchPending = false;
        browserSearchCancel = std::make_shared<std::atomic<bool>>(false);
        const bool refresh = std::exchange(browserSearchForceRefresh, false);
        try {
            browserSearchWorker = std::async(std::launch::async, &OpenSamplApp::searchBrowserSamples,
                                             browserStorageRoots(), browserSearchQuery, browserSearchCancel, !browserForAudioTrack.load(), refresh);
        } catch (const std::system_error&) {
            browserSearchForceRefresh = refresh;
            browserSearchError = "Could not start sample search";
        }
    }
}

bool OpenSamplApp::browserSearchSurface(const SurfaceEvent& event) {
    if (event.pad >= 0 && event.pad < 16 && ((event.midi.status & 0xf0) == 0x80 || !event.midi.value) &&
        std::exchange(browserSearchPadConsumed[size_t(event.pad)], false)) return true;
    if (page.load() != 5) return false;
    const bool searchAction = shiftHeld.load() && event.input.pressed && is_button(event.input, SurfaceButton::TopLeft);
    if (!browserSearchEditing && searchAction) {
        browserSearchOpen = browserSearchEditing = true;
        browserSearchKeyboard.reset(browserSearchQuery.toStdString());
        browserAssignmentNotice.store(0);
        audioClipImportError = nullptr;
        requestFilePreview();
        return true;
    }
    if (!browserSearchOpen || is_control(event.input, SurfaceControl::MainVolume)) return false;
    if (is_button(event.input, SurfaceButton::Shift)) {
        shiftHeld.store(event.input.pressed);
        return true;
    }
    if (event.syncing) return true;
    if (event.pad >= 0 && event.pad < 16 && (event.midi.status & 0xf0) == 0x90 && event.midi.value) {
        browserSearchPadConsumed[size_t(event.pad)] = true;
        if (browserSearchEditing) browserSearchKeyboard.tapPad(event.pad, Clock::now(), false);
        else if (browserForAudioTrack.load() || shiftHeld.load())
            auditionBrowserSearch(false, std::exp2(double(event.pad - 7) / 12.0));
        else {
            const int pad = activeBank.load() * 16 + event.pad;
            browserDestinationPad.store(pad);
            selectedPad.store(pad);
            browserAssignmentNotice.store(0);
        }
        return true;
    }
    if (event.input.pressed && is_button(event.input, SurfaceButton::Sample)) {
        closeBrowserSearch();
        browserForAudioTrack.store(false);
        playlistMode.store(false);
        page.store(0);
        return true;
    }
    if (browserSearchEditing) {
        if (is_control(event.input, SurfaceControl::Wheel)) browserSearchKeyboard.move(event.input.delta);
        if (!event.input.pressed) return true;
        if (is_button(event.input, SurfaceButton::Erase)) browserSearchKeyboard.erase();
        if (is_button(event.input, SurfaceButton::TopMiddle)) browserSearchKeyboard.reset();
        if (is_button(event.input, SurfaceButton::TopLeft)) {
            browserSearchEditing = false;
            if (browserSearchQuery.isEmpty()) closeBrowserSearch();
        } else if (is_button(event.input, SurfaceButton::TopRight) || is_button(event.input, SurfaceButton::WheelPush)) {
            browserSearchQuery = juce::String::fromUTF8(browserSearchKeyboard.text.c_str()).trim();
            if (browserSearchQuery.isEmpty()) {
                closeBrowserSearch();
                return true;
            }
            browserSearchEditing = false;
            browserSearchError.clear();
            browserSearchResults.reset();
            browserSearchPending = true;
            if (browserSearchCancel) browserSearchCancel->store(true);
        }
        return true;
    }
    if (is_control(event.input, SurfaceControl::K1)) {
        const bool enabled = event.input.value >= 64;
        if (enabled != browserAutoPreview.exchange(enabled)) {
            if (enabled) auditionBrowserSearch(false);
            else requestFilePreview();
        }
    } else if (is_control(event.input, SurfaceControl::K3)) {
        previewVolume.store(event.input.value / 127.f);
    } else if (is_control(event.input, SurfaceControl::Wheel) && browserSearchResults && !browserSearchResults->empty()) {
        const int next = std::clamp(browserSearchRow + event.input.delta, 0, int(browserSearchResults->size()) - 1);
        if (std::exchange(browserSearchRow, next) != next) auditionBrowserSearch(true);
        browserAssignmentNotice.store(0);
        audioClipImportError = nullptr;
    } else if (event.input.pressed) {
        if (is_button(event.input, SurfaceButton::TopLeft)) closeBrowserSearch();
        else if (is_button(event.input, SurfaceButton::Stop)) {
            requestFilePreview();
            return false;
        } else if (is_button(event.input, SurfaceButton::PadBank) && !browserForAudioTrack.load()) {
            const int bank = (activeBank.load() + (shiftHeld.load() ? 7 : 1)) % 8;
            activeBank.store(bank);
            browserDestinationPad.store(bank * 16 + browserDestinationPad.load() % 16);
            selectedPad.store(browserDestinationPad.load());
            browserAssignmentNotice.store(0);
        } else if (is_button(event.input, SurfaceButton::TopMiddle) || is_button(event.input, SurfaceButton::Play)) {
            auditionBrowserSearch(false);
        } else if (browserSearchResults && !browserSearchResults->empty() &&
                   (is_button(event.input, SurfaceButton::TopRight) || is_button(event.input, SurfaceButton::WheelPush))) {
            const auto& item = (*browserSearchResults)[size_t(browserSearchRow)];
            queueBrowserFile(item.file, item.root);
        }
    }
    return true;
}

void OpenSamplApp::drawBrowserKeypad(juce::Graphics& g, const opensampl_lyrics::Editor& editor,
                                     const juce::String& title) {
    using namespace opensampl_popup;
    screen(g);
    g.setColour(ink);
    g.setFont(juce::Font(opensampl_display::type(18.f)));
    g.drawFittedText(title, 12, 5, 296, 25, juce::Justification::centredLeft, 1);
    drawKeypadInput(g, editor, "Type a keyword with the pads", {12, 47, 296, 31}, 15.f, accent);
    drawPhoneKeypad(g, 112, false);
    g.setColour(ink);
    g.setFont(juce::Font(opensampl_display::type(12.f)));
    g.drawFittedText("B1 Cancel         B2 Clear         B3 Search", 12, 212, 296, 20,
                     juce::Justification::centredLeft, 1);
}

void OpenSamplApp::drawBrowserSearch(juce::Graphics& g) {
    using namespace opensampl_popup;
    screen(g);
    const auto label = [&](const juce::String& value, int x, int y, int w, int h, float size, juce::Colour colour) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.drawFittedText(value, x, y, w, h, juce::Justification::centredLeft, 1);
    };
    if (browserSearchEditing) {
        drawBrowserKeypad(g, browserSearchKeyboard, "Search Samples & Keygroups");
        return;
    }
    label("Search Samples & Keygroups", 12, 5, 296, 25, 18.f, ink);
    label(browserSearchQuery, 12, 35, 204, 19, 13.f, accent);
    const bool arranger = browserForAudioTrack.load();
    const int pad = browserDestinationPad.load();
    const auto destination = arranger ? juce::String("Arranger") :
        "Pad " + juce::String::charToString(juce::juce_wchar('A' + pad / 16)) + juce::String(pad % 16 + 1);
    label(destination, 230, 35, 77, 19, 12.f, muted);
    const int count = browserSearchResults ? int(browserSearchResults->size()) : 0;
    constexpr int visible = 6;
    const int first = std::clamp(browserSearchRow - 2, 0, std::max(0, count - visible));
    for (int index = first; index < std::min(count, first + visible); ++index) {
        const auto& item = (*browserSearchResults)[size_t(index)];
        const int y = 57 + (index - first) * 19;
        if (index == browserSearchRow) {
            g.setColour(selected);
            g.fillRoundedRectangle(9.f, float(y), 302.f, 18.f, 3.f);
        }
        const auto name = (item.file.hasFileExtension("xpm") ? "[KG] " : "") + item.file.getFileNameWithoutExtension();
        label(name, 13, y, 292, 17, 12.f, ink);
    }
    if (!count) {
        const auto status = browserSearchError.isNotEmpty() ? browserSearchError :
            browserSearchResults ? juce::String("No matching samples or keygroups") : juce::String("Searching sample storage...");
        label(status, 13, 91, 292, 24, 13.f, muted);
    }
    if (count) {
        const auto& item = (*browserSearchResults)[size_t(browserSearchRow)];
        const auto path = item.file.getParentDirectory().getRelativePathFrom(item.root.getParentDirectory());
        label(path, 12, 171, 294, 13, 9.f, muted);
    }
    juce::String status = count ? juce::String(browserSearchRow + 1) + " / " + juce::String(count) + " results" : juce::String{};
    if (arranger && audioClipImportError) status = audioClipImportError;
    if (const int loaded = browserAssignmentNotice.load(); !arranger && loaded)
        status = loaded > 0 ? "Loaded to " + destination : "Could not load file";
    label(status, 12, 184, 296, 14, 10.f, accent);
    label("S+B1 Edit search      S+B3 Match results", 12, 199, 296, 14, 10.f, muted);
    label(arranger ? "B1 Back       B2 Preview       B3 Insert" : "B1 Back       B2 Preview       B3 Load",
          12, 215, 296, 18, 12.f, ink);
}
