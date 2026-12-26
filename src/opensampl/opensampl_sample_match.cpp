// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/display_type.h"
#include "opensampl/popup_style.h"
#include "opensampl/sample_browser_files.h"

namespace {
using namespace opensampl_sample_match;

juce::String matchKey(int root, Tonality quality) {
    static constexpr const char* names[] = {"C","C#","D","Eb","E","F","F#","G","Ab","A","Bb","B"};
    return juce::String(names[std::clamp(root, 0, 11)]) +
        (quality == Tonality::Minor ? " min" : quality == Tonality::Major ? " maj" : "");
}
}

void OpenSamplApp::scanSampleMatches(juce::File folder, juce::File root,
                                    std::shared_ptr<const BrowserSearchResults> results,
                                    std::shared_ptr<SampleMatchScan> scan,
                                    std::shared_ptr<SampleMatchCache> cache) {
    struct Candidate {
        BrowserSearchItem sample;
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
    const auto found = [&](const BrowserSearchItem& sample, const Result& tags) {
        scan->examined.fetch_add(1, std::memory_order_relaxed);
        if (tags.bpm <= 0 || tags.root < 0) return;
        batch.push_back({sample.file, sample.root, tags});
        if (batch.size() >= 8) publish();
    };
    const auto consider = [&](const BrowserSearchItem& sample, juce::int64 bytes, juce::int64 modified) {
        const auto path = sample.file.getFullPathName();
        if (const auto cached = cache->find(path); cached != cache->end() &&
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
            consider(sample, sample.file.getSize(), sample.file.getLastModificationTime().toMilliseconds());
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
            consider({entry.getFile(), root}, entry.getFileSize(), entry.getModificationTime().toMilliseconds());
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
            decodeWav(item.sample.file, true, prefixFrames) : nullptr;
        if (sample) {
            const size_t frames = std::min(sample->frames(), size_t(sample->rate * 10));
            if (!tags.bpm) tags.bpm = opensampl_sample_analysis::detectBpm(
                opensampl_sample_analysis::findOnsets(sample->stereo, 0, frames, sample->rate), sample->rate);
            if (tags.bpm > 0 && tags.root < 0)
                opensampl_sample_analysis::detectKey(sample->stereo, 0, frames, sample->rate, tags);
        }
        if (cache->size() >= 24000) cache->erase(cache->begin());
        cache->insert_or_assign(item.sample.file.getFullPathName(), item.index);
        found(item.sample, tags);
        // Publish even sparse matches before a long scan finishes.
        if (!batch.empty() && scan->examined.load(std::memory_order_relaxed) % 12 == 0) publish();
    }
    publish();
    scan->finished.store(true, std::memory_order_release);
}

void OpenSamplApp::beginSampleMatch() {
    if (browserSearchController.active()) {
        const auto results = browserSearchController.results();
        if (!results || results->empty()) return;
    } else {
        if (browserDirectory == juce::File() && !browserEnter()) return;
        if (!browserDirectory.isDirectory() || !opensampl_browser::withinSource(browserDirectory, browserRoot)) return;
    }
    sampleMatchSearchResults = browserSearchController.active() ? browserSearchController.results() : nullptr;
    using GridScale = midi_grid::Scale;
    {
        std::lock_guard<std::mutex> guard(editMutex);
        const auto scale = midiEditor.scale;
        const bool chromatic = scale == GridScale::Chromatic;
        sampleMatchTarget.root = chromatic ? levelsRoot.load() : midiEditor.key;
        const bool minor = chromatic ? levelsMinor.load() :
            scale == GridScale::Minor || scale == GridScale::PentatonicMinor;
        sampleMatchTarget.tonality = minor ? Tonality::Minor : Tonality::Major;
    }
    sampleMatchTarget.bpm = int(std::lround(usesArrangerPlayback(5) ? bpm.load() : tempoForSequence(audibleSequence())));
    sampleMatchRoot = browserRoot;
    sampleMatchFolder = browserDirectory;
    sampleMatches.clear();
    sampleMatchRows.clear();
    sampleMatchRow = 0;
    sampleMatchOpen = sampleMatchStart = true;
    browserAssignmentNotice.store(0);
    audioClipImportError = nullptr;
    requestFilePreview();
}

void OpenSamplApp::closeSampleMatch() {
    if (!sampleMatchOpen) return;
    sampleMatchOpen = sampleMatchStart = false;
    sampleMatchSearchResults.reset();
    if (sampleMatchScan) sampleMatchScan->cancel.store(true);
    if (page.load() == 5) requestFilePreview();
}

void OpenSamplApp::filterSampleMatch() {
    const auto selected = sampleMatchRows.empty() ? juce::File{} :
        sampleMatches[sampleMatchRows[size_t(sampleMatchRow)]].file;
    struct Ranked { size_t index; int rank; };
    std::vector<Ranked> ranked;
    for (size_t i = 0; i < sampleMatches.size(); ++i)
        if (const auto match = score(sampleMatches[i].tags, sampleMatchTarget))
            ranked.push_back({i, match->rank()});
    std::sort(ranked.begin(), ranked.end(), [&](const auto& left, const auto& right) {
        if (left.rank != right.rank) return left.rank < right.rank;
        return sampleMatches[left.index].file.getFileName().compareNatural(
            sampleMatches[right.index].file.getFileName()) < 0;
    });
    sampleMatchRows.clear();
    sampleMatchRow = 0;
    for (const auto& match : ranked) {
        if (sampleMatches[match.index].file == selected) sampleMatchRow = int(sampleMatchRows.size());
        sampleMatchRows.push_back(match.index);
    }
}

void OpenSamplApp::auditionSampleMatch(bool automatic) {
    if (sampleMatchRows.empty() || (automatic && !browserAutoPreview.load())) return;
    const auto& sample = sampleMatches[sampleMatchRows[size_t(sampleMatchRow)]];
    if (opensampl_browser::withinSource(sample.file, sample.root))
        requestFilePreview(sample.file, 1.0,
            automatic ? Clock::now() + std::chrono::milliseconds(80) : Clock::time_point{}, sample.root);
}

void OpenSamplApp::serviceSampleMatch() {
    std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
    using namespace std::chrono_literals;
    if (page.load() != 5 || sdDiskPaused.load()) closeSampleMatch();
    if (sampleMatchWorker.valid() && sampleMatchWorker.wait_for(0ms) == std::future_status::ready) {
        try {
            sampleMatchWorker.get();
        } catch (const std::exception&) {
            sampleMatchScan->limited = true;
            sampleMatchScan->finished.store(true, std::memory_order_release);
        }
    }
    if (sampleMatchStart && !sampleMatchWorker.valid()) {
        sampleMatchStart = false;
        sampleMatchScan = std::make_shared<SampleMatchScan>();
        try {
            sampleMatchWorker = std::async(std::launch::async, &OpenSamplApp::scanSampleMatches,
                                         sampleMatchFolder, sampleMatchRoot, sampleMatchSearchResults,
                                         sampleMatchScan, sampleMatchCache);
        } catch (const std::system_error&) {
            sampleMatchScan->limited = true;
            sampleMatchScan->finished.store(true, std::memory_order_release);
        }
        sampleMatchRefresh = {};
    }
    if (!sampleMatchOpen || !sampleMatchScan || sampleMatchStart || Clock::now() < sampleMatchRefresh) return;
    sampleMatchRefresh = Clock::now() + 180ms;
    std::vector<SampleMatchEntry> batch;
    {
        std::lock_guard<std::mutex> lock(sampleMatchScan->mutex);
        batch.swap(sampleMatchScan->available);
    }
    if (batch.empty()) return;
    const bool firstResults = sampleMatchRows.empty();
    sampleMatches.insert(sampleMatches.end(), std::make_move_iterator(batch.begin()),
                         std::make_move_iterator(batch.end()));
    filterSampleMatch();
    if (firstResults) auditionSampleMatch(true);
}

bool OpenSamplApp::sampleMatchSurface(const SurfaceEvent& event) {
    if (event.pad >= 0 && event.pad < 16 && !event.midi.value &&
        std::exchange(sampleMatchPadConsumed[size_t(event.pad)], false)) return true;
    if (page.load() != 5) return false;
    if (!sampleMatchOpen) {
        if (browserSearchController.editing() ||
            (browserSearchController.active() && !browserSearchController.results()) ||
            !shiftHeld.load() || !event.input.pressed || !is_button(event.input, SurfaceButton::TopRight)) return false;
        beginSampleMatch();
        return true;
    }
    if (is_control(event.input, SurfaceControl::MainVolume)) return false;
    if (is_button(event.input, SurfaceButton::Shift)) {
        shiftHeld.store(event.input.pressed);
        return true;
    }
    if (event.syncing) return true;
    if (event.pad >= 0 && event.pad < 16 && (event.midi.status & 0xf0) == 0x90 && event.midi.value) {
        sampleMatchPadConsumed[size_t(event.pad)] = true;
        if (!browserForAudioTrack.load()) {
            const int pad = activeBank.load() * 16 + event.pad;
            browserDestinationPad.store(pad);
            selectedPad.store(pad);
            browserAssignmentNotice.store(0);
        }
        return true;
    }
    if (is_control(event.input, SurfaceControl::K1)) {
        const int root = std::min(11, int(event.input.value) * 12 / 128);
        if (std::exchange(sampleMatchTarget.root, root) != root) {
            filterSampleMatch();
            requestFilePreview();
            auditionSampleMatch(true);
        }
    } else if (is_control(event.input, SurfaceControl::K2)) {
        const auto mode = event.input.value >= 64 ? Tonality::Minor : Tonality::Major;
        if (std::exchange(sampleMatchTarget.tonality, mode) != mode) {
            filterSampleMatch();
            requestFilePreview();
            auditionSampleMatch(true);
        }
    } else if (is_control(event.input, SurfaceControl::K3)) {
        previewVolume.store(event.input.value / 127.f);
    } else if (is_control(event.input, SurfaceControl::Wheel) && !sampleMatchRows.empty()) {
        const int next = std::clamp(sampleMatchRow + event.input.delta, 0, int(sampleMatchRows.size()) - 1);
        if (std::exchange(sampleMatchRow, next) != next) auditionSampleMatch(true);
        browserAssignmentNotice.store(0);
        audioClipImportError = nullptr;
    } else if (event.input.pressed) {
        if (is_button(event.input, SurfaceButton::TopLeft)) closeSampleMatch();
        else if (is_button(event.input, SurfaceButton::Sample)) {
            closeSampleMatch();
            browserSearchController.close();
            browserForAudioTrack.store(false);
            playlistMode.store(false);
            page.store(0);
        } else if (is_button(event.input, SurfaceButton::Stop)) {
            requestFilePreview();
            return false;
        } else if (is_button(event.input, SurfaceButton::PadBank) && !browserForAudioTrack.load()) {
            const int bank = (activeBank.load() + (shiftHeld.load() ? 7 : 1)) % 8;
            activeBank.store(bank);
            browserDestinationPad.store(bank * 16 + browserDestinationPad.load() % 16);
            selectedPad.store(browserDestinationPad.load());
            browserAssignmentNotice.store(0);
        } else if (is_button(event.input, SurfaceButton::TopMiddle) && shiftHeld.load()) {
            const bool enabled = !browserAutoPreview.load();
            browserAutoPreview.store(enabled);
            if (enabled) auditionSampleMatch(false);
            else requestFilePreview();
        } else if (!sampleMatchRows.empty()) {
            const auto& sample = sampleMatches[sampleMatchRows[size_t(sampleMatchRow)]];
            if (!opensampl_browser::withinSource(sample.file, sample.root)) return true;
            if (is_button(event.input, SurfaceButton::TopMiddle) || is_button(event.input, SurfaceButton::Play))
                auditionSampleMatch(false);
            else if (is_button(event.input, SurfaceButton::TopRight) || is_button(event.input, SurfaceButton::WheelPush))
                queueBrowserFile(sample.file, sample.root);
        }
    }
    return true;
}

void OpenSamplApp::drawSampleMatch(juce::Graphics& g) {
    using namespace opensampl_popup;
    screen(g);
    const auto label = [&](const juce::String& value, int x, int y, int w, int h, float size,
                           juce::Colour colour) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.drawFittedText(value, x, y, w, h, juce::Justification::centredLeft, 1);
    };
    label("Match Samples", 12, 5, 296, 25, 18.f, ink);
    const bool arranger = browserForAudioTrack.load();
    const int pad = browserDestinationPad.load();
    const auto destination = arranger ? juce::String("Arranger") :
        "Pad " + juce::String::charToString(juce::juce_wchar('A' + pad / 16)) + juce::String(pad % 16 + 1);
    label(matchKey(sampleMatchTarget.root, sampleMatchTarget.tonality) + "  /  " +
          juce::String(sampleMatchTarget.bpm) + " BPM  /  " + destination, 12, 35, 296, 17, 13.f, accent);
    label(sampleMatchSearchResults ? "Search: " + browserSearchController.query() : sampleMatchFolder.getFileName(),
          12, 52, 166, 14, 10.f, muted);
    label(browserAutoPreview.load() ? "S+B2 Auto On" : "S+B2 Auto Off", 188, 52, 120, 14, 10.f, muted);

    constexpr int visible = 6;
    const int first = std::clamp(sampleMatchRow - 2, 0, std::max(0, int(sampleMatchRows.size()) - visible));
    for (int row = first; row < first + visible && row < int(sampleMatchRows.size()); ++row) {
        const auto& sample = sampleMatches[sampleMatchRows[size_t(row)]];
        const auto fit = score(sample.tags, sampleMatchTarget);
        const int y = 68 + (row - first) * 19;
        if (row == sampleMatchRow) {
            g.setColour(selected);
            g.fillRoundedRectangle(9.f, float(y), 302.f, 18.f, 3.f);
        }
        label(sample.file.getFileNameWithoutExtension(), 13, y, 186, 17, 11.f, ink);
        const auto tags = matchKey(sample.tags.root, sample.tags.tonality) + "  " + juce::String(sample.tags.bpm) +
            (fit && fit->halfOrDouble ? " *" : "");
        label(tags, 200, y, 106, 17, 10.f, accent);
    }
    const bool done = !sampleMatchStart && sampleMatchScan && sampleMatchScan->finished.load(std::memory_order_acquire);
    if (sampleMatchRows.empty()) label(done ? "No matches for this key and tempo" : "Looking for matches...",
                                       13, 100, 292, 22, 13.f, muted);
    juce::String status = juce::String(sampleMatchRows.size()) + " matches";
    if (!done) {
        const int checked = sampleMatchScan && !sampleMatchStart ? sampleMatchScan->examined.load() : 0;
        status += "  /  " + juce::String(checked) + " checked...";
    } else if (sampleMatchScan->limited) status += "  /  Narrow folder for a full scan";
    else status += "  /  * half or double tempo";
    if (arranger && audioClipImportError) status = audioClipImportError;
    if (const int loaded = browserAssignmentNotice.load(); !arranger && loaded)
        status = loaded > 0 ? "Loaded to " + destination : "Could not load audio";
    label(status, 12, 184, 296, 16, 10.f, muted);
    label("K1 Key   K2 Major/Minor   K3 Preview volume", 12, 200, 296, 14, 10.f, muted);
    label(arranger ? "B1 Back        B2 Preview        B3 Insert" : "B1 Back        B2 Preview        B3 Load",
          12, 216, 296, 18, 12.f, ink);
}
