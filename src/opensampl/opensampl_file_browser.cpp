// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/sample_browser_files.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>

using opensampl_browser::browserAudio;
using opensampl_browser::browserWithin;

std::array<juce::File, 3> OpenSamplApp::browserStorageRoots() const {
    return {{juce::File("/content/Samples"),
             juce::File("/data/UserContent/Samples/User"), sdRoot()}};
}

namespace {
using opensampl_browser::browserAudio;
using opensampl_browser::browserWithin;

}

void OpenSamplApp::scanProjects() {
    // Keep the highlighted project across a save/rescan. A list refresh must
    // never jump the browser to its first item.
    const auto previous = projectSelectedFile();
    const int previousIndex = projectIndex.load();
    auto updated = std::make_shared<std::vector<juce::File>>();
    const auto root = sdRoot();
    if (projectDirectory.isDirectory() && browserWithin(projectDirectory, root)) {
        juce::Array<juce::File> found;
        projectDirectory.findChildFiles(found, juce::File::findFilesAndDirectories, false);
        for (const auto& f : found)
            if (!f.isSymbolicLink() && browserWithin(f, root) &&
                (f.isDirectory() || f.hasFileExtension("osampl;osproj"))) updated->push_back(f);
        std::sort(updated->begin(), updated->end(), [](const juce::File& a, const juce::File& b) {
            if (a.isDirectory() != b.isDirectory()) return a.isDirectory();
            return a.getFileName().compareIgnoreCase(b.getFileName()) < 0;
        });
    }
    int restored = std::clamp(previousIndex, 0, std::max(0, int(updated->size()) - 1));
    for (size_t i = 0; i < updated->size(); ++i) {
        if ((*updated)[i] == previous) { restored = int(i); break; }
    }
    std::atomic_store(&projectFiles, std::shared_ptr<const std::vector<juce::File>>(updated));
    projectIndex.store(restored);
}

juce::File OpenSamplApp::projectSelectedFile() const {
    const auto files = std::atomic_load(&projectFiles);
    const int i = projectIndex.load();
    return i >= 0 && size_t(i) < files->size() ? (*files)[size_t(i)] : juce::File();
}

bool OpenSamplApp::projectEnter() {
    const auto f = projectSelectedFile();
    if (!f.isDirectory() || f.isSymbolicLink() || !browserWithin(f, sdRoot())) return false;
    projectDirectory = f;
    scanProjects();
    return true;
}

bool OpenSamplApp::projectBack() {
    const auto root = sdRoot();
    if (projectDirectory == root) return false;
    projectDirectory = projectDirectory.getParentDirectory();
    if (!browserWithin(projectDirectory, root)) { projectDirectory = root; return false; }
    scanProjects();
    return true;
}

bool OpenSamplApp::projectPreviewAvailable() const {
    const auto f = projectSelectedFile();
    return f.existsAsFile() && f.getSiblingFile(f.getFileNameWithoutExtension()+".wav").existsAsFile();
}

void OpenSamplApp::scanBrowser() {
    auto updated = std::make_shared<std::vector<juce::File>>();
    if (browserDirectory == juce::File()) {
        for (const auto& root : browserStorageRoots()) updated->push_back(root);
    } else if (browserWithin(browserDirectory, browserRoot) && browserDirectory.isDirectory()) {
        juce::Array<juce::File> found;
        browserDirectory.findChildFiles(found, juce::File::findFilesAndDirectories, false);
        for (const auto& entry : found) {
            // Do not follow symbolic links out of the selected storage root.
            if (entry.isSymbolicLink() || !browserWithin(entry, browserRoot)) continue;
            if (entry.isDirectory() || browserAudio(entry) ||
                (!browserForAudioTrack.load() && isKeygroupProgram(entry))) updated->push_back(entry);
        }
        std::sort(updated->begin(), updated->end(), [](const juce::File& a, const juce::File& b) {
            if (a.isDirectory() != b.isDirectory()) return a.isDirectory();
            return a.getFileName().compareIgnoreCase(b.getFileName()) < 0;
        });
    }
    std::atomic_store(&browserFiles, std::shared_ptr<const std::vector<juce::File>>(updated));
    browserIndex.store(0);
}

bool OpenSamplApp::browserSelectedAudio() const {
    const auto files = std::atomic_load(&browserFiles);
    if (files->empty()) return false;
    const int index = browserIndex.load();
    return index >= 0 && size_t(index) < files->size() &&
           browserDirectory != juce::File() && browserAudio((*files)[size_t(index)]) &&
           browserWithin((*files)[size_t(index)], browserRoot);
}

bool OpenSamplApp::browserEnter() {
    const auto files = std::atomic_load(&browserFiles);
    const int index = browserIndex.load();
    if (index < 0 || size_t(index) >= files->size()) return false;
    const auto target = (*files)[size_t(index)];
    if (!target.isDirectory() || target.isSymbolicLink()) return false;
    if (browserDirectory == juce::File()) {
        bool recognized = false;
        for (const auto& root : browserStorageRoots()) if (target == root) recognized = true;
        if (!recognized) return false;
        browserRoot = target;
    } else if (!browserWithin(target, browserRoot)) return false;
    browserDirectory = target;
    scanBrowser();
    return true;
}

void OpenSamplApp::openBrowser(bool forAudioTrack) {
    const int previousPage = page.load();
    closeExpansionBrowser();
    sampleMatchController.close();
    browserSearchController.close();
    if (previousPage != 5) browserReturnPage = previousPage;
    browserForAudioTrack.store(forAudioTrack);
    if (!forAudioTrack) browserDestinationPad.store(selectedPad.load());
    browserAssignmentNotice.store(0);
    audioClipImportError = nullptr;
    playlistMode.store(usesArrangerPlayback(5), std::memory_order_release);
    scanBrowser();
    page.store(5);
}

bool OpenSamplApp::importArrangerAudio(const juce::File& file, int track, int64_t tick, bool looperExport, unsigned maxSeconds) {
    audioClipImportError = "INVALID CLIP POSITION OR SOURCE";
    if (tick < 0 || file.isSymbolicLink()) return false;
    if (file.hasFileExtension("mp3")) {
        audioClipImportError = "COULD NOT DECODE MP3 (15 MIN LIMIT)";
        const auto decoded = decodeMp3(file, false, 0, maxMp3SampleSeconds);
        if (!decoded) return false;
        const auto directory = sdRoot().getChildFile("SamplOS/Imported Audio");
        audioClipImportError = "COULD NOT WRITE IMPORTED WAV";
        if (!opensampl_browser::withinSource(directory, sdRoot()) || !directory.createDirectory()) return false;
        const auto target = directory.getNonexistentChildFile(file.getFileNameWithoutExtension(), ".wav", false);
        juce::TemporaryFile temporary(target);
        if (!writeFloatWav(temporary.getFile(), decoded->stereo.data(), decoded->frames(), uint32_t(decoded->rate)) ||
            !temporary.overwriteTargetFileWithTemporary()) return false;
        if (importArrangerAudio(target, track, tick, looperExport, maxMp3SampleSeconds)) return true;
        target.deleteFile();
        return false;
    }
    opensampl_stream::WavDescriptor source;
    const auto path = file.getFullPathName().toStdString();
    if (!opensampl_arrangement::describeWav(path, source, &audioClipImportError)) return false;
    if (!looperExport && source.frames() > uint64_t(source.sampleRate) * maxSeconds) {
        audioClipImportError = maxSeconds == maxMp3SampleSeconds ?
            "AUDIO EXCEEDS 15 MINUTE LIMIT" : "WAV EXCEEDS 5 MINUTE LIMIT";
        return false;
    }
    const double beats = double(source.frames()) * double(std::max(1.f, bpm.load())) /
                         (60.0 * double(source.sampleRate));
    opensampl_playlist::Clip clip;
    clip.kind = opensampl_playlist::Kind::Audio;
    clip.source = path;
    clip.position = tick;
    clip.length = clip.sourceLength = clip.loopLength = std::max<int64_t>(1, std::llround(beats * 1024.0));
    std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
    const bool occupiedAtPlayhead = std::any_of(playlist.clips().begin(), playlist.clips().end(),
        [track, tick, looperExport](const auto& existing) {
            return existing.track == track && (looperExport ||
                (tick >= existing.position && tick - existing.position < existing.length));
        });
    const bool needsAudioTrack = arrangerTrackType(track) != 2 || occupiedAtPlayhead;
    if (needsAudioTrack) {
        const int after = track >= 0 && track < arrangerTrackCount ? track : -1;
        track = -1;
        for (int offset = 1; offset <= arrangerTrackCount; ++offset) {
            const int candidate = (after + offset) % arrangerTrackCount;
            const bool emptyAudioTrack = looperExport && arrangerTrackType(candidate) == 2 &&
                std::none_of(playlist.clips().begin(), playlist.clips().end(),
                    [candidate](const auto& existing) { return existing.track == candidate; });
            if (candidate != after && (emptyAudioTrack || unusedArrangerTrack(candidate))) {
                track = candidate;
                break;
            }
        }
        if (track < 0) {
            audioClipImportError = "NO FREE ARRANGER TRACK";
            return false;
        }
    }
    clip.track = track;
    EditHistoryScope history(*this);
    const auto id = playlist.add(std::move(clip));
    if (!id) { audioClipImportError = "INVALID AUDIO CLIP"; return false; }
    if (needsAudioTrack) playlistTrackTypes[size_t(track)].store(2);
    flexerLaneSelected = knobFxLaneSelected = false;
    playlistTrack.store(track);
    playlistCursorBar.store(int(std::clamp<int64_t>(tick / projectBarTicks(), 0, 255)));
    playlistFineOffset.store(int(tick % projectBarTicks()));
    selectedInsertAutomationClip = 0;
    playlistSelected.store(id);
    publishPlaylist();
    return true;
}

void OpenSamplApp::browserOpenOrLoad() {
    if (browserEnter()) return;
    const auto files = std::atomic_load(&browserFiles);
    const size_t index = size_t(browserIndex.load());
    if (index >= files->size() || browserDirectory == juce::File()) return;
    queueBrowserFile((*files)[index]);
}

void OpenSamplApp::queueBrowserFile(const juce::File& file) {
    queueBrowserFile(file, browserRoot);
}

void OpenSamplApp::queueBrowserFile(const juce::File& file, const juce::File& sourceRoot) {
    if (!opensampl_browser::withinSource(file, sourceRoot)) return;
    const bool keygroup = !browserForAudioTrack.load() && isKeygroupProgram(file);
    if (!browserAudio(file) && !keygroup) return;
    if (browserForAudioTrack.load()) {
        const int64_t tick = playing.load() ? midiAbsoluteTick.load() :
            int64_t(playlistCursorBar.load()) * projectBarTicks() + playlistFineOffset.load();
        audioClipImportRequest = AudioClipImportRequest{file, playlistTrack.load(), tick};
        audioClipImportError = nullptr;
        return;
    }
    const int pad = browserDestinationPad.load();
    if (browserAssignments.size() >= 16) {
        browserAssignmentNotice.store(-pad - 1);
        return;
    }
    browserAssignments.push_back({pad, activePattern.load(), file, sourceRoot});
}

bool OpenSamplApp::browserBack() {
    if (browserDirectory == juce::File()) {
        if (page.load() != 5) return false;
        browserForAudioTrack.store(false);
        playlistMode.store(usesArrangerPlayback(browserReturnPage), std::memory_order_release);
        page.store(browserReturnPage);
        return true;
    }
    if (browserDirectory == browserRoot) {
        browserDirectory = juce::File();
        browserRoot = juce::File();
    } else {
        const auto parent = browserDirectory.getParentDirectory();
        if (!browserWithin(parent, browserRoot)) return false;
        browserDirectory = parent;
    }
    scanBrowser();
    return true;
}
