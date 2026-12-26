// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/opensampl_browser_search.h"
#include "opensampl/display_type.h"
#include "opensampl/popup_style.h"
#include "opensampl/sample_browser_index.h"
#include <utility>

struct BrowserSearchController::Impl {
    std::shared_ptr<const Results> results;
    std::future<Results> worker;
    std::shared_ptr<std::atomic<bool>> cancel;
    bool open = false, pending = false;
    bool forceRefresh = false;
    std::atomic<bool> editing {false};
    int row = 0;
    std::array<bool, 16> padConsumed {};
    opensampl_lyrics::Editor keyboard {64};
    juce::String query, error;
};

BrowserSearchController::BrowserSearchController(OpenSamplApp& owner)
    : app(owner), impl(std::make_unique<Impl>()) {}

BrowserSearchController::~BrowserSearchController() { shutdown(); }

bool BrowserSearchController::active() const { return impl->open; }
bool BrowserSearchController::editing() const {
    return impl->editing.load(std::memory_order_relaxed);
}
bool BrowserSearchController::pending() const { return impl->pending; }
bool BrowserSearchController::busy() const { return impl->worker.valid(); }
std::shared_ptr<const BrowserSearchController::Results> BrowserSearchController::results() const {
    return impl->results;
}
juce::String BrowserSearchController::query() const { return impl->query; }
void BrowserSearchController::requestRefresh() { impl->forceRefresh = true; }

void BrowserSearchController::shutdown() {
    if (impl->cancel) impl->cancel->store(true);
    if (impl->worker.valid()) impl->worker.wait();
}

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
            if (opensampl_browser::supportedAudio(file) || isKeygroupProgram(file))
                results.push_back({file, root});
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

void BrowserSearchController::audition(bool automatic, double rate) {
    if (!impl->results || impl->results->empty() ||
        (automatic && !app.browserAutoPreview.load())) return;
    const auto& item = (*impl->results)[size_t(impl->row)];
    app.requestFilePreview(item.file, rate,
        automatic ? OpenSamplApp::Clock::now() + std::chrono::milliseconds(80) : OpenSamplApp::Clock::time_point{},
        item.root);
}

void BrowserSearchController::close() {
    if (!impl->open) return;
    impl->open = impl->editing = impl->pending = false;
    if (impl->cancel) impl->cancel->store(true);
    impl->results.reset();
    impl->query.clear();
    impl->error.clear();
    if (app.page.load() == 5) app.requestFilePreview();
}

void BrowserSearchController::service() {
    std::lock_guard<std::recursive_mutex> guard(app.insertAutomationMutex);
    if (app.page.load() != 5 || app.sdDiskPaused.load()) close();
    if (impl->worker.valid() && impl->worker.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        Results results;
        juce::String failure;
        try {
            results = impl->worker.get();
        } catch (const std::exception&) {
            failure = "Could not search sample storage";
        }
        if (impl->open && !impl->pending && !impl->cancel->load()) {
            impl->results = std::make_shared<const Results>(std::move(results));
            impl->error = failure;
            impl->row = 0;
            if (!impl->editing) audition(true);
        }
    }
    if (impl->pending && !impl->worker.valid()) {
        impl->pending = false;
        impl->cancel = std::make_shared<std::atomic<bool>>(false);
        const bool refresh = std::exchange(impl->forceRefresh, false);
        try {
            impl->worker = std::async(std::launch::async, &OpenSamplApp::searchBrowserSamples,
                                      app.browserStorageRoots(), impl->query, impl->cancel,
                                      !app.browserForAudioTrack.load(), refresh);
        } catch (const std::system_error&) {
            impl->forceRefresh = refresh;
            impl->error = "Could not start sample search";
        }
    }
}

bool BrowserSearchController::surface(const SurfaceEvent& event) {
    if (event.pad >= 0 && event.pad < 16 && ((event.midi.status & 0xf0) == 0x80 || !event.midi.value) &&
        std::exchange(impl->padConsumed[size_t(event.pad)], false)) return true;
    if (app.page.load() != 5) return false;
    const bool searchAction = app.shiftHeld.load() && event.input.pressed &&
        is_button(event.input, SurfaceButton::TopLeft);
    if (!impl->editing && searchAction) {
        impl->open = impl->editing = true;
        impl->keyboard.reset(impl->query.toStdString());
        app.browserAssignmentNotice.store(0);
        app.audioClipImportError = nullptr;
        app.requestFilePreview();
        return true;
    }
    if (!impl->open || is_control(event.input, SurfaceControl::MainVolume)) return false;
    if (is_button(event.input, SurfaceButton::Shift)) {
        app.shiftHeld.store(event.input.pressed);
        return true;
    }
    if (event.syncing) return true;
    if (event.pad >= 0 && event.pad < 16 && (event.midi.status & 0xf0) == 0x90 && event.midi.value) {
        impl->padConsumed[size_t(event.pad)] = true;
        if (impl->editing) impl->keyboard.tapPad(event.pad, OpenSamplApp::Clock::now(), false);
        else if (app.browserForAudioTrack.load() || app.shiftHeld.load())
            audition(false, std::exp2(double(event.pad - 7) / 12.0));
        else {
            const int pad = app.activeBank.load() * 16 + event.pad;
            app.browserDestinationPad.store(pad);
            app.selectedPad.store(pad);
            app.browserAssignmentNotice.store(0);
        }
        return true;
    }
    if (event.input.pressed && is_button(event.input, SurfaceButton::Sample)) {
        close();
        app.browserForAudioTrack.store(false);
        app.playlistMode.store(false);
        app.page.store(0);
        return true;
    }
    if (impl->editing) {
        if (is_control(event.input, SurfaceControl::Wheel)) impl->keyboard.move(event.input.delta);
        if (!event.input.pressed) return true;
        if (is_button(event.input, SurfaceButton::Erase)) impl->keyboard.erase();
        if (is_button(event.input, SurfaceButton::TopMiddle)) impl->keyboard.reset();
        if (is_button(event.input, SurfaceButton::TopLeft)) {
            impl->editing = false;
            if (impl->query.isEmpty()) close();
        } else if (is_button(event.input, SurfaceButton::TopRight) || is_button(event.input, SurfaceButton::WheelPush)) {
            impl->query = juce::String::fromUTF8(impl->keyboard.text.c_str()).trim();
            if (impl->query.isEmpty()) {
                close();
                return true;
            }
            impl->editing = false;
            impl->error.clear();
            impl->results.reset();
            impl->pending = true;
            if (impl->cancel) impl->cancel->store(true);
        }
        return true;
    }
    if (is_control(event.input, SurfaceControl::K1)) {
        const bool enabled = event.input.value >= 64;
        if (enabled != app.browserAutoPreview.exchange(enabled)) {
            if (enabled) audition(false);
            else app.requestFilePreview();
        }
    } else if (is_control(event.input, SurfaceControl::K3)) {
        app.previewVolume.store(event.input.value / 127.f);
    } else if (is_control(event.input, SurfaceControl::Wheel) && impl->results && !impl->results->empty()) {
        const int next = std::clamp(impl->row + event.input.delta, 0, int(impl->results->size()) - 1);
        if (std::exchange(impl->row, next) != next) audition(true);
        app.browserAssignmentNotice.store(0);
        app.audioClipImportError = nullptr;
    } else if (event.input.pressed) {
        if (is_button(event.input, SurfaceButton::TopLeft)) close();
        else if (is_button(event.input, SurfaceButton::Stop)) {
            app.requestFilePreview();
            return false;
        } else if (is_button(event.input, SurfaceButton::PadBank) && !app.browserForAudioTrack.load()) {
            const int bank = (app.activeBank.load() + (app.shiftHeld.load() ? 7 : 1)) % 8;
            app.activeBank.store(bank);
            app.browserDestinationPad.store(bank * 16 + app.browserDestinationPad.load() % 16);
            app.selectedPad.store(app.browserDestinationPad.load());
            app.browserAssignmentNotice.store(0);
        } else if (is_button(event.input, SurfaceButton::TopMiddle) || is_button(event.input, SurfaceButton::Play)) {
            audition(false);
        } else if (impl->results && !impl->results->empty() &&
                   (is_button(event.input, SurfaceButton::TopRight) || is_button(event.input, SurfaceButton::WheelPush))) {
            const auto& item = (*impl->results)[size_t(impl->row)];
            app.queueBrowserFile(item.file, item.root);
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

void BrowserSearchController::draw(juce::Graphics& g) {
    using namespace opensampl_popup;
    screen(g);
    const auto label = [&](const juce::String& value, int x, int y, int w, int h, float size, juce::Colour colour) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.drawFittedText(value, x, y, w, h, juce::Justification::centredLeft, 1);
    };
    if (impl->editing) {
        app.drawBrowserKeypad(g, impl->keyboard, "Search Samples & Keygroups");
        return;
    }
    label("Search Samples & Keygroups", 12, 5, 296, 25, 18.f, ink);
    label(impl->query, 12, 35, 204, 19, 13.f, accent);
    const bool arranger = app.browserForAudioTrack.load();
    const int pad = app.browserDestinationPad.load();
    const auto destination = arranger ? juce::String("Arranger") :
        "Pad " + juce::String::charToString(juce::juce_wchar('A' + pad / 16)) + juce::String(pad % 16 + 1);
    label(destination, 230, 35, 77, 19, 12.f, muted);
    const int count = impl->results ? int(impl->results->size()) : 0;
    constexpr int visible = 6;
    const int first = std::clamp(impl->row - 2, 0, std::max(0, count - visible));
    for (int index = first; index < std::min(count, first + visible); ++index) {
        const auto& item = (*impl->results)[size_t(index)];
        const int y = 57 + (index - first) * 19;
        if (index == impl->row) {
            g.setColour(selected);
            g.fillRoundedRectangle(9.f, float(y), 302.f, 18.f, 3.f);
        }
        const auto name = (item.file.hasFileExtension("xpm") ? "[KG] " : "") + item.file.getFileNameWithoutExtension();
        label(name, 13, y, 292, 17, 12.f, ink);
    }
    if (!count) {
        const auto status = impl->error.isNotEmpty() ? impl->error :
            impl->results ? juce::String("No matching samples or keygroups") : juce::String("Searching sample storage...");
        label(status, 13, 91, 292, 24, 13.f, muted);
    }
    if (count) {
        const auto& item = (*impl->results)[size_t(impl->row)];
        const auto path = item.file.getParentDirectory().getRelativePathFrom(item.root.getParentDirectory());
        label(path, 12, 171, 294, 13, 9.f, muted);
    }
    juce::String status = count ? juce::String(impl->row + 1) + " / " + juce::String(count) + " results" : juce::String{};
    if (arranger && app.audioClipImportError) status = app.audioClipImportError;
    if (const int loaded = app.browserAssignmentNotice.load(); !arranger && loaded)
        status = loaded > 0 ? "Loaded to " + destination : "Could not load file";
    label(status, 12, 184, 296, 14, 10.f, accent);
    label("S+B1 Edit search      S+B3 Match results", 12, 199, 296, 14, 10.f, muted);
    label(arranger ? "B1 Back       B2 Preview       B3 Insert" : "B1 Back       B2 Preview       B3 Load",
          12, 215, 296, 18, 12.f, ink);
}
