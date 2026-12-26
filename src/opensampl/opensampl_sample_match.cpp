// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/opensampl_sample_match.h"
#include "opensampl/display_type.h"
#include "opensampl/popup_style.h"
#include "opensampl/sample_browser_files.h"
#include <utility>

namespace {
using namespace opensampl_sample_match;

struct SampleMatchEntry {
    juce::File file, root;
    opensampl_sample_analysis::Result tags;
};
struct SampleMatchCacheEntry {
    juce::int64 bytes = 0, modified = 0;
    opensampl_sample_analysis::Result tags;
};

juce::String matchKey(int root, Tonality quality) {
    static constexpr const char* names[] = {"C","C#","D","Eb","E","F","F#","G","Ab","A","Bb","B"};
    return juce::String(names[std::clamp(root, 0, 11)]) +
        (quality == Tonality::Minor ? " min" : quality == Tonality::Major ? " maj" : "");
}
}

struct SampleMatchController::Scan {
    std::atomic<bool> cancel {false}, finished {false};
    std::atomic<int> examined {0};
    std::mutex mutex;
    std::vector<SampleMatchEntry> available;
    bool limited = false;
};

struct SampleMatchController::Cache {
    std::map<juce::String, SampleMatchCacheEntry> entries;
};

struct SampleMatchController::Impl {
    std::shared_ptr<Cache> cache = std::make_shared<Cache>();
    std::shared_ptr<Scan> scan;
    std::future<void> worker;
    juce::File folder, root;
    std::shared_ptr<const BrowserSearchController::Results> searchResults;
    opensampl_sample_match::Target target;
    std::vector<SampleMatchEntry> matches;
    std::vector<size_t> rows;
    std::array<bool, 16> padConsumed {};
    OpenSamplApp::Clock::time_point refresh {};
    int row = 0;
    bool open = false, start = false;
};

SampleMatchController::SampleMatchController(OpenSamplApp& owner)
    : app(owner), impl(std::make_unique<Impl>()) {}

SampleMatchController::~SampleMatchController() { shutdown(); }

bool SampleMatchController::active() const { return impl->open; }

void SampleMatchController::shutdown() {
    if (impl->scan) impl->scan->cancel.store(true);
    if (impl->worker.valid()) impl->worker.wait();
}

void SampleMatchController::scanSampleMatches(
        juce::File folder, juce::File root,
        std::shared_ptr<const BrowserSearchController::Results> results,
        std::shared_ptr<Scan> scan, std::shared_ptr<Cache> cache) {
    struct Candidate {
        SampleMatchEntry sample;
        SampleMatchCacheEntry index;
    };
    std::vector<Candidate> analyze;
    std::vector<SampleMatchEntry> batch;
    const auto publish = [&] {
        std::lock_guard<std::mutex> guard(scan->mutex);
        scan->available.insert(scan->available.end(), std::make_move_iterator(batch.begin()),
                               std::make_move_iterator(batch.end()));
        batch.clear();
    };
    const auto found = [&](const SampleMatchEntry& sample, const Result& tags) {
        scan->examined.fetch_add(1, std::memory_order_relaxed);
        if (tags.bpm <= 0 || tags.root < 0) return;
        batch.push_back({sample.file, sample.root, tags});
        if (batch.size() >= 8) publish();
    };
    const auto consider = [&](const SampleMatchEntry& sample, juce::int64 bytes, juce::int64 modified) {
        const auto path = sample.file.getFullPathName();
        if (const auto cached = cache->entries.find(path); cached != cache->entries.end() &&
                cached->second.bytes == bytes && cached->second.modified == modified) {
            found(sample, cached->second.tags);
            return;
        }
        const auto tags = filenameTags(sample.file.getFileNameWithoutExtension().toStdString());
        if (tags.root >= 0 && tags.bpm > 0) found(sample, tags);
        else analyze.push_back({sample, {bytes, modified, tags}});
    };
    if (results) {
        for (const auto& sample : *results) {
            if (scan->cancel.load(std::memory_order_relaxed)) break;
            if (!opensampl_browser::supportedAudio(sample.file) ||
                !opensampl_browser::withinSource(sample.file, sample.root) || !sample.file.existsAsFile()) continue;
            consider({sample.file, sample.root, {}}, sample.file.getSize(),
                     sample.file.getLastModificationTime().toMilliseconds());
        }
    } else if (opensampl_browser::withinSource(folder, root)) {
        constexpr int maxFiles = 12000;
        int files = 0;
        opensampl_browser::visitSamples(folder, scan->cancel, true, [&](const auto& entry) {
            if (files == maxFiles) {
                scan->limited = true;
                return false;
            }
            ++files;
            consider({entry.getFile(), root, {}}, entry.getFileSize(),
                     entry.getModificationTime().toMilliseconds());
            return true;
        });
    }
    publish();
    // Index named loops first, then fill in files whose tags need analysis.
    for (auto& item : analyze) {
        if (scan->cancel.load(std::memory_order_relaxed)) break;
        auto& tags = item.index.tags;
        constexpr size_t prefixFrames = 10 * 48000;
        const auto sample = opensampl_browser::withinSource(item.sample.file, item.sample.root) ?
            OpenSamplApp::decodeWav(item.sample.file, true, prefixFrames) : nullptr;
        if (sample) {
            const size_t frames = std::min(sample->frames(), size_t(sample->rate * 10));
            if (!tags.bpm) tags.bpm = opensampl_sample_analysis::detectBpm(
                opensampl_sample_analysis::findOnsets(sample->stereo, 0, frames, sample->rate), sample->rate);
            if (tags.bpm > 0 && tags.root < 0)
                opensampl_sample_analysis::detectKey(sample->stereo, 0, frames, sample->rate, tags);
        }
        if (cache->entries.size() >= 24000) cache->entries.erase(cache->entries.begin());
        cache->entries.insert_or_assign(item.sample.file.getFullPathName(), item.index);
        found(item.sample, tags);
        // Publish even sparse matches before a long scan finishes.
        if (!batch.empty() && scan->examined.load(std::memory_order_relaxed) % 12 == 0) publish();
    }
    publish();
    scan->finished.store(true, std::memory_order_release);
}

void SampleMatchController::begin() {
    if (app.browserSearchController.active()) {
        const auto results = app.browserSearchController.results();
        if (!results || results->empty()) return;
    } else {
        if (app.browserDirectory == juce::File() && !app.browserEnter()) return;
        if (!app.browserDirectory.isDirectory() || !opensampl_browser::withinSource(app.browserDirectory, app.browserRoot)) return;
    }
    impl->searchResults = app.browserSearchController.active() ? app.browserSearchController.results() : nullptr;
    using GridScale = midi_grid::Scale;
    {
        std::lock_guard<std::mutex> guard(app.editMutex);
        const auto scale = app.midiEditor.scale;
        const bool chromatic = scale == GridScale::Chromatic;
        impl->target.root = chromatic ? app.levelsRoot.load() : app.midiEditor.key;
        const bool minor = chromatic ? app.levelsMinor.load() :
            scale == GridScale::Minor || scale == GridScale::PentatonicMinor;
        impl->target.tonality = minor ? Tonality::Minor : Tonality::Major;
    }
    impl->target.bpm = int(std::lround(app.usesArrangerPlayback(5) ? app.bpm.load() : app.tempoForSequence(app.audibleSequence())));
    impl->root = app.browserRoot;
    impl->folder = app.browserDirectory;
    impl->matches.clear();
    impl->rows.clear();
    impl->row = 0;
    impl->open = impl->start = true;
    app.browserAssignmentNotice.store(0);
    app.audioClipImportError = nullptr;
    app.requestFilePreview();
}

void SampleMatchController::close() {
    if (!impl->open) return;
    impl->open = impl->start = false;
    impl->searchResults.reset();
    if (impl->scan) impl->scan->cancel.store(true);
    if (app.page.load() == 5) app.requestFilePreview();
}

void SampleMatchController::filter() {
    const auto selected = impl->rows.empty() ? juce::File{} :
        impl->matches[impl->rows[size_t(impl->row)]].file;
    struct Ranked { size_t index; int rank; };
    std::vector<Ranked> ranked;
    for (size_t i = 0; i < impl->matches.size(); ++i)
        if (const auto match = score(impl->matches[i].tags, impl->target))
            ranked.push_back({i, match->rank()});
    std::sort(ranked.begin(), ranked.end(), [&](const auto& left, const auto& right) {
        if (left.rank != right.rank) return left.rank < right.rank;
        return impl->matches[left.index].file.getFileName().compareNatural(
            impl->matches[right.index].file.getFileName()) < 0;
    });
    impl->rows.clear();
    impl->row = 0;
    for (const auto& match : ranked) {
        if (impl->matches[match.index].file == selected) impl->row = int(impl->rows.size());
        impl->rows.push_back(match.index);
    }
}

void SampleMatchController::audition(bool automatic) {
    if (impl->rows.empty() || (automatic && !app.browserAutoPreview.load())) return;
    const auto& sample = impl->matches[impl->rows[size_t(impl->row)]];
    if (opensampl_browser::withinSource(sample.file, sample.root))
        app.requestFilePreview(sample.file, 1.0,
            automatic ? OpenSamplApp::Clock::now() + std::chrono::milliseconds(80) : OpenSamplApp::Clock::time_point{},
            sample.root);
}

void SampleMatchController::service() {
    std::lock_guard<std::recursive_mutex> guard(app.insertAutomationMutex);
    using namespace std::chrono_literals;
    if (app.page.load() != 5 || app.sdDiskPaused.load()) close();
    if (impl->worker.valid() && impl->worker.wait_for(0ms) == std::future_status::ready) {
        try {
            impl->worker.get();
        } catch (const std::exception&) {
            impl->scan->limited = true;
            impl->scan->finished.store(true, std::memory_order_release);
        }
    }
    if (impl->start && !impl->worker.valid()) {
        impl->start = false;
        impl->scan = std::make_shared<Scan>();
        try {
            impl->worker = std::async(std::launch::async, &SampleMatchController::scanSampleMatches,
                                      impl->folder, impl->root, impl->searchResults,
                                      impl->scan, impl->cache);
        } catch (const std::system_error&) {
            impl->scan->limited = true;
            impl->scan->finished.store(true, std::memory_order_release);
        }
        impl->refresh = {};
    }
    if (!impl->open || !impl->scan || impl->start || OpenSamplApp::Clock::now() < impl->refresh) return;
    impl->refresh = OpenSamplApp::Clock::now() + 180ms;
    std::vector<SampleMatchEntry> batch;
    {
        std::lock_guard<std::mutex> lock(impl->scan->mutex);
        batch.swap(impl->scan->available);
    }
    if (batch.empty()) return;
    const bool firstResults = impl->rows.empty();
    impl->matches.insert(impl->matches.end(), std::make_move_iterator(batch.begin()),
                         std::make_move_iterator(batch.end()));
    filter();
    if (firstResults) audition(true);
}

bool SampleMatchController::surface(const SurfaceEvent& event) {
    if (event.pad >= 0 && event.pad < 16 && !event.midi.value &&
        std::exchange(impl->padConsumed[size_t(event.pad)], false)) return true;
    if (app.page.load() != 5) return false;
    if (!impl->open) {
        if (app.browserSearchController.editing() ||
            (app.browserSearchController.active() && !app.browserSearchController.results()) ||
            !app.shiftHeld.load() || !event.input.pressed || !is_button(event.input, SurfaceButton::TopRight)) return false;
        begin();
        return true;
    }
    if (is_control(event.input, SurfaceControl::MainVolume)) return false;
    if (is_button(event.input, SurfaceButton::Shift)) {
        app.shiftHeld.store(event.input.pressed);
        return true;
    }
    if (event.syncing) return true;
    if (event.pad >= 0 && event.pad < 16 && (event.midi.status & 0xf0) == 0x90 && event.midi.value) {
        impl->padConsumed[size_t(event.pad)] = true;
        if (!app.browserForAudioTrack.load()) {
            const int pad = app.activeBank.load() * 16 + event.pad;
            app.browserDestinationPad.store(pad);
            app.selectedPad.store(pad);
            app.browserAssignmentNotice.store(0);
        }
        return true;
    }
    if (is_control(event.input, SurfaceControl::K1)) {
        const int root = std::min(11, int(event.input.value) * 12 / 128);
        if (std::exchange(impl->target.root, root) != root) {
            filter();
            app.requestFilePreview();
            audition(true);
        }
    } else if (is_control(event.input, SurfaceControl::K2)) {
        const auto mode = event.input.value >= 64 ? Tonality::Minor : Tonality::Major;
        if (std::exchange(impl->target.tonality, mode) != mode) {
            filter();
            app.requestFilePreview();
            audition(true);
        }
    } else if (is_control(event.input, SurfaceControl::K3)) {
        app.previewVolume.store(event.input.value / 127.f);
    } else if (is_control(event.input, SurfaceControl::Wheel) && !impl->rows.empty()) {
        const int next = std::clamp(impl->row + event.input.delta, 0, int(impl->rows.size()) - 1);
        if (std::exchange(impl->row, next) != next) audition(true);
        app.browserAssignmentNotice.store(0);
        app.audioClipImportError = nullptr;
    } else if (event.input.pressed) {
        if (is_button(event.input, SurfaceButton::TopLeft)) close();
        else if (is_button(event.input, SurfaceButton::Sample)) {
            close();
            app.browserSearchController.close();
            app.browserForAudioTrack.store(false);
            app.playlistMode.store(false);
            app.page.store(0);
        } else if (is_button(event.input, SurfaceButton::Stop)) {
            app.requestFilePreview();
            return false;
        } else if (is_button(event.input, SurfaceButton::PadBank) && !app.browserForAudioTrack.load()) {
            const int bank = (app.activeBank.load() + (app.shiftHeld.load() ? 7 : 1)) % 8;
            app.activeBank.store(bank);
            app.browserDestinationPad.store(bank * 16 + app.browserDestinationPad.load() % 16);
            app.selectedPad.store(app.browserDestinationPad.load());
            app.browserAssignmentNotice.store(0);
        } else if (is_button(event.input, SurfaceButton::TopMiddle) && app.shiftHeld.load()) {
            const bool enabled = !app.browserAutoPreview.load();
            app.browserAutoPreview.store(enabled);
            if (enabled) audition(false);
            else app.requestFilePreview();
        } else if (!impl->rows.empty()) {
            const auto& sample = impl->matches[impl->rows[size_t(impl->row)]];
            if (!opensampl_browser::withinSource(sample.file, sample.root)) return true;
            if (is_button(event.input, SurfaceButton::TopMiddle) || is_button(event.input, SurfaceButton::Play))
                audition(false);
            else if (is_button(event.input, SurfaceButton::TopRight) || is_button(event.input, SurfaceButton::WheelPush))
                app.queueBrowserFile(sample.file, sample.root);
        }
    }
    return true;
}

void SampleMatchController::draw(juce::Graphics& g) {
    using namespace opensampl_popup;
    screen(g);
    const auto label = [&](const juce::String& value, int x, int y, int w, int h, float size,
                           juce::Colour colour) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.drawFittedText(value, x, y, w, h, juce::Justification::centredLeft, 1);
    };
    label("Match Samples", 12, 5, 296, 25, 18.f, ink);
    const bool arranger = app.browserForAudioTrack.load();
    const int pad = app.browserDestinationPad.load();
    const auto destination = arranger ? juce::String("Arranger") :
        "Pad " + juce::String::charToString(juce::juce_wchar('A' + pad / 16)) + juce::String(pad % 16 + 1);
    label(matchKey(impl->target.root, impl->target.tonality) + "  /  " +
          juce::String(impl->target.bpm) + " BPM  /  " + destination, 12, 35, 296, 17, 13.f, accent);
    label(impl->searchResults ? "Search: " + app.browserSearchController.query() : impl->folder.getFileName(),
          12, 52, 166, 14, 10.f, muted);
    label(app.browserAutoPreview.load() ? "S+B2 Auto On" : "S+B2 Auto Off", 188, 52, 120, 14, 10.f, muted);

    constexpr int visible = 6;
    const int first = std::clamp(impl->row - 2, 0, std::max(0, int(impl->rows.size()) - visible));
    for (int row = first; row < first + visible && row < int(impl->rows.size()); ++row) {
        const auto& sample = impl->matches[impl->rows[size_t(row)]];
        const auto fit = score(sample.tags, impl->target);
        const int y = 68 + (row - first) * 19;
        if (row == impl->row) {
            g.setColour(selected);
            g.fillRoundedRectangle(9.f, float(y), 302.f, 18.f, 3.f);
        }
        label(sample.file.getFileNameWithoutExtension(), 13, y, 186, 17, 11.f, ink);
        const auto tags = matchKey(sample.tags.root, sample.tags.tonality) + "  " + juce::String(sample.tags.bpm) +
            (fit && fit->halfOrDouble ? " *" : "");
        label(tags, 200, y, 106, 17, 10.f, accent);
    }
    const bool done = !impl->start && impl->scan && impl->scan->finished.load(std::memory_order_acquire);
    if (impl->rows.empty()) label(done ? "No matches for this key and tempo" : "Looking for matches...",
                                  13, 100, 292, 22, 13.f, muted);
    juce::String status = juce::String(impl->rows.size()) + " matches";
    if (!done) {
        const int checked = impl->scan && !impl->start ? impl->scan->examined.load() : 0;
        status += "  /  " + juce::String(checked) + " checked...";
    } else if (impl->scan->limited) status += "  /  Narrow folder for a full scan";
    else status += "  /  * half or double tempo";
    if (arranger && app.audioClipImportError) status = app.audioClipImportError;
    if (const int loaded = app.browserAssignmentNotice.load(); !arranger && loaded)
        status = loaded > 0 ? "Loaded to " + destination : "Could not load audio";
    label(status, 12, 184, 296, 16, 10.f, muted);
    label("K1 Key   K2 Major/Minor   K3 Preview volume", 12, 200, 296, 14, 10.f, muted);
    label(arranger ? "B1 Back        B2 Preview        B3 Insert" : "B1 Back        B2 Preview        B3 Load",
          12, 216, 296, 18, 12.f, ink);
}
