// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/display_type.h"
#include "opensampl/opensampl_app.h"
#include "opensampl/opensampl_smart_kit.h"
#include "opensampl/popup_style.h"
#include "opensampl/sequencer_row_labels.h"

namespace {
constexpr const char* hitNames[] = {"Kick", "Snare", "Hat", "Perc", "Bass", "Music", "Vocal"};
constexpr const char* modeNames[] = {"Drums", "Bass", "Melodic", "Vocals", "Full", "Chromatic"};
constexpr uint32_t hitColors[] = {0xfffc586b, 0xfff7a36b, 0xff69c6ec, 0xffb599ed, 0xff79ceab, 0xffe1cb77, 0xffe88cba};
using DrumIcon = opensampl_grid_labels::DrumIcon;
constexpr DrumIcon hitIcons[] = {DrumIcon::Kick, DrumIcon::Snare, DrumIcon::ClosedHat, DrumIcon::Sample, DrumIcon::Sample, DrumIcon::Sample, DrumIcon::Sample};
constexpr size_t capacity = 16;

struct Candidate {
    size_t start, end;
    int category;
    float score;
    std::array<float, 12> signature;
    int midi = -1;
    double playbackRatio = 1.0;
};

std::vector<Candidate> findDrumHits(const std::vector<float>& stereo, int rate, int sensitivity,
                                   const std::atomic<bool>& cancel) {
    const auto frames = stereo.size() / 2;
    const auto hop = size_t(std::max(1, rate / 250));
    if (rate < 8000 || frames < hop * 4) return {};
    struct Analysis { float peak = 0.f, power = 0.f, low = 0.f, high = 0.f; };
    std::vector<Analysis> envelope((frames + hop - 1) / hop);
    std::array<float, 2> low {}, mid {};
    float maximum = 0.f;
    for (size_t i = 0; i < frames; ++i) {
        if (i % 4096 == 0 && cancel.load()) return {};
        auto& window = envelope[i / hop];
        for (size_t ch = 0; ch < 2; ++ch) {
            const float x = stereo[i * 2 + ch];
            low[ch] += std::min(.99f, 750.f / rate) * (x - low[ch]);
            mid[ch] += std::min(.99f, 10500.f / rate) * (x - mid[ch]);
            window.peak = std::max(window.peak, std::abs(x));
            window.power += x * x;
            window.low += low[ch] * low[ch];
            const auto high = x - mid[ch];
            window.high += high * high;
        }
        maximum = std::max(maximum, window.peak);
    }
    if (maximum < .008f) return {};
    std::vector<size_t> attacks;
    float floor = 0.f;
    const float threshold = std::max(.005f, maximum * (.125f - .022f * sensitivity));
    for (size_t i = 0; i < envelope.size(); ++i) {
        const float peak = envelope[i].peak;
        const float prior = i ? envelope[i - 1].peak : 0.f;
        if (peak >= threshold && peak > std::max(prior * 1.25f, floor * (3.f - sensitivity * .22f)) &&
            (attacks.empty() || i >= attacks.back() + 11)) attacks.push_back(i);
        floor += .09f * (peak - floor);
    }
    std::vector<Candidate> candidates;
    for (size_t n = 0; n < attacks.size(); ++n) {
        if (cancel.load()) return {};
        const auto attack = attacks[n];
        const auto next = n + 1 < attacks.size() ? attacks[n + 1] : envelope.size();
        const auto cap = std::min(next, attack + 190);
        auto last = cap;
        const float tailGate = std::max(.003f, envelope[attack].peak * .045f);
        while (last > attack + 3 && envelope[last - 1].peak < tailGate) --last;
        const auto begin = (attack > 0 ? attack - 1 : 0) * hop;
        const auto end = std::min(frames, last * hop);
        if (end - begin < size_t(rate / 100)) continue;
        float peak = 0.f, power = 0.f, lowPower = 0.f, highPower = 0.f;
        for (auto i = attack; i < last; ++i) {
            peak = std::max(peak, envelope[i].peak);
            if (i < attack + 12) {
                power += envelope[i].power;
                lowPower += envelope[i].low;
                highPower += envelope[i].high;
            }
        }
        if (power < .0001f || peak < threshold) continue;
        const float bass = lowPower / power, high = highPower / power;
        const int category = bass > .45f ? 0 : high > .53f ? 2 : high > .15f && bass < .29f ? 1 : 3;
        Candidate hit {begin, end, category, peak, {}};
        hit.signature[0] = std::min(bass, 1.f);
        hit.signature[1] = std::min(high, 1.f);
        hit.signature[2] = float(last - attack) / 190.f;
        for (size_t i = 3; i < hit.signature.size(); ++i) {
            const auto position = attack + (last - attack - 1) * (i - 3) / (hit.signature.size() - 4);
            hit.signature[i] = envelope[position].peak / peak;
        }
        candidates.push_back(hit);
    }
    std::stable_sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
        return a.score > b.score;
    });
    std::vector<Candidate> result;
    // Give each detected category a slot before ranking remaining candidates.
    for (int pass = 0; pass < 2; ++pass) {
        std::array<bool, 4> present {};
        for (const auto& hit : candidates) {
            if (pass == 0 && present[size_t(hit.category)]) continue;
            const bool repeated = std::any_of(result.begin(), result.end(), [&](const auto& old) {
                if (old.category != hit.category) return false;
                float difference = 0.f;
                for (size_t i = 0; i < hit.signature.size(); ++i) {
                    const float d = old.signature[i] - hit.signature[i];
                    difference += d * d;
                }
                return difference < .095f;
            });
            if (!repeated) {
                result.push_back(hit);
                present[size_t(hit.category)] = true;
            }
            if (result.size() == capacity) break;
        }
        if (result.size() == capacity) break;
    }
    std::stable_sort(result.begin(), result.end(), [](const auto& a, const auto& b) {
        return a.category < b.category;
    });
    return result;
}

std::vector<Candidate> findBassNotes(const std::vector<float>& stereo, int rate, int sensitivity,
                                    const std::atomic<bool>& cancel) {
    if (rate < 8000) return {};
    // Downsample for pitch detection only. Copy the final hits from the original stereo stem.
    const int step = rate / 2500;
    const float analysisRate = float(rate) / step;
    std::vector<float> signal(stereo.size() / (2 * size_t(step)));
    std::array<float, 2> channelEnergy {};
    for (size_t i = 0; i < stereo.size() / 2; ++i) {
        if (i % 4096 == 0 && cancel.load()) return {};
        for (size_t ch = 0; ch < 2; ++ch) channelEnergy[ch] += stereo[2*i+ch] * stereo[2*i+ch];
    }
    // Use one channel for analysis so out-of-phase stereo bass remains detectable.
    const size_t channel = channelEnergy[1] > channelEnergy[0] ? 1 : 0;
    float peak = 0.f;
    for (size_t i = 0; i < signal.size(); ++i) {
        for (int j = 0; j < step; ++j) signal[i] += stereo[2 * (i * step + j) + channel];
        signal[i] /= step;
        peak = std::max(peak, std::abs(signal[i]));
    }
    const float gate = std::max(.003f, peak * (.12f - .021f * sensitivity));
    const int minLag = int(analysisRate / 320.f), maxLag = int(analysisRate / 27.f);
    const int window = int(analysisRate * .058f), hop = int(analysisRate * .014f);
    std::vector<float> correlations(size_t(maxLag + 1));
    std::array<Candidate, 128> best {};
    int note = -1, hits = 0;
    size_t begin = 0, last = 0;
    float score = 0.f;
    const auto finish = [&] {
        if (hits >= 4 && score > best[size_t(note)].score) {
            const size_t end = std::min(last * size_t(step), begin * size_t(step) + size_t(rate));
            best[size_t(note)] = {begin * size_t(step), end, 4, score, {}, note};
        }
    };
    for (size_t pos = 0; pos + size_t(window + maxLag) <= signal.size(); pos += hop) {
        if (cancel.load()) return {};
        const float* x = signal.data() + pos;
        float power = 0.f, mean = 0.f;
        for (int i = 0; i < window; ++i) mean += x[i];
        mean /= window;
        for (int i = 0; i < window; ++i) power += (x[i] - mean) * (x[i] - mean);
        int midi = -1;
        float confidence = 0.f;
        const float loudness = std::sqrt(power / window);
        if (loudness >= gate) {
            for (int lag = minLag; lag <= maxLag; ++lag) {
                float otherMean = 0.f, otherPower = 0.f, cross = 0.f;
                for (int i = 0; i < window; ++i) otherMean += x[i + lag];
                otherMean /= window;
                for (int i = 0; i < window; ++i) {
                    const float y = x[i + lag] - otherMean;
                    otherPower += y * y;
                    cross += (x[i] - mean) * y;
                }
                correlations[size_t(lag)] = cross / std::sqrt(std::max(power * otherPower, 1.e-12f));
            }
            for (int lag = minLag + 1; lag < maxLag; ++lag) {
                const float mid = correlations[size_t(lag)];
                const float left = correlations[size_t(lag - 1)], right = correlations[size_t(lag + 1)];
                if (mid < .80f || mid < left || mid <= right) continue;
                const float refined = lag + .5f * (left - right) / (left + right - 2.f * mid);
                const float pitch = 69.f + 12.f * std::log2(analysisRate / (refined * 440.f));
                midi = int(std::round(pitch));
                if (midi < 20 || midi > 64 || std::abs(pitch - midi) > .35f) midi = -1;
                confidence = mid;
                break;
            }
        }
        if (midi != note) {
            finish();
            note = midi;
            begin = pos;
            hits = 0;
            score = 0.f;
        }
        if (note >= 0) {
            ++hits;
            last = pos + size_t(window);
            score = std::max(score, confidence * loudness);
        }
    }
    finish();
    std::vector<Candidate> result;
    for (const auto& hit : best) if (hit.score > 0.f) result.push_back(hit);
    std::stable_sort(result.begin(), result.end(), [](const auto& a, const auto& b) { return a.score > b.score; });
    if (result.size() > capacity) result.resize(capacity);
    std::sort(result.begin(), result.end(), [](const auto& a, const auto& b) { return a.midi < b.midi; });
    return result;
}

std::vector<Candidate> findPhrases(const std::vector<float>& audio, int rate, int sensitivity, int category,
                                   const std::atomic<bool>& cancel) {
    if (rate < 8000) return {};
    const size_t hop = size_t(rate / 100);
    const size_t frames = audio.size() / 2;
    std::vector<float> levels((frames + hop - 1) / hop);
    for (size_t i = 0; i < frames; ++i) {
        if (i % 4096 == 0 && cancel.load()) return {};
        const float l = audio[2*i], r = audio[2*i+1];
        levels[i / hop] += (l*l + r*r) * .5f;
    }
    if (levels.empty()) return {};
    for (auto& level : levels) level = std::sqrt(level / hop);
    const float peak = *std::max_element(levels.begin(), levels.end());
    const float gate = std::max(.005f, peak * (.17f - sensitivity * .028f));
    const size_t maximum = category == 6 ? 220 : 160;
    std::vector<Candidate> candidates;
    for (size_t i = 0; i < levels.size();) {
        if (cancel.load()) return {};
        if (levels[i] < gate) { ++i; continue; }
        const size_t begin = i++;
        size_t last = begin;
        float loudest = levels[begin], energy = loudest;
        while (i < levels.size() && i - begin < maximum && i - last <= 8) {
            const float level = levels[i];
            if (i - begin >= 16 && level > gate * 2 && level > levels[i - 1] * 2.7f) break;
            if (level >= gate * .65f) last = i;
            loudest = std::max(loudest, level);
            energy += level;
            ++i;
        }
        if (last - begin < 9) continue;
        Candidate hit {(begin ? begin - 1 : 0) * hop, std::min(frames, (last + 2) * hop),
                       category, energy / float(i - begin), {}};
        hit.signature[0] = float(last - begin) / maximum;
        for (size_t j = 1; j < hit.signature.size(); ++j)
            hit.signature[j] = levels[begin + (last - begin) * (j - 1) / (hit.signature.size() - 2)] / loudest;
        candidates.push_back(hit);
    }
    std::stable_sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) { return a.score > b.score; });
    std::vector<Candidate> result;
    for (const auto& hit : candidates) {
        const bool duplicate = std::any_of(result.begin(), result.end(), [&](const auto& other) {
            float distance = 0.f;
            for (size_t i = 0; i < hit.signature.size(); ++i) {
                const float delta = hit.signature[i] - other.signature[i];
                distance += delta * delta;
            }
            return distance < .045f;
        });
        if (!duplicate) result.push_back(hit);
        if (result.size() == capacity) break;
    }
    return result;
}

juce::String pitchName(int midi) {
    constexpr const char* pitchClasses[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    return juce::String(pitchClasses[midi % 12]) + juce::String(midi / 12 - 1);
}
}

SmartKitController::SmartKitController(OpenSamplApp& owner) : app(owner) {}

SmartKitController::~SmartKitController() { shutdown(); }

bool SmartKitController::busy() const {
    return smartKitAnalysis.valid() || smartKitSave.valid();
}

void SmartKitController::stemCanceled() { close(); }

void SmartKitController::stemFailed(const juce::String& message) {
    smartKitStage = SmartKitStage::Setup;
    smartKitStatus = message;
}

void SmartKitController::stemCompleted(std::array<std::shared_ptr<const opensampl::Sample>, 4> samples) {
    smartKitStems = std::move(samples);
    startAnalysis();
}

int SmartKitController::stemMask() const {
    constexpr int masks[] = {2, 4, 8, 1, 15, 4};
    return masks[size_t(smartKitMode)];
}

void SmartKitController::open() {
    smartKitPad = std::clamp(app.selectedPad.load(), 0, 127);
    smartKitSequence = app.activePattern.load();
    smartKitStatus.clear();
    smartKitStage = SmartKitStage::Setup;
    smartKitPadLights.store(0);
}

void SmartKitController::startAnalysis() {
    smartKitHits.clear();
    smartKitPadLights.store(0);
    smartKitCancel->store(false);
    smartKitStatus = "Finding usable samples";
    smartKitStage = SmartKitStage::Analyzing;
    try {
        smartKitAnalysis = std::async(std::launch::async, [stems = smartKitStems,
            sensitivity = smartKitSensitivity, mode = smartKitMode, cancel = smartKitCancel] {
            std::vector<SmartHit> hits;
            std::array<std::vector<Candidate>, 4> candidates;
            for (size_t i = 0; i < stems.size(); ++i) {
                if (!stems[i]) continue;
                const auto& source = *stems[i];
                const int rate = int(source.rate);
                auto& notes = candidates[i];
                if (i == 1) notes = findDrumHits(source.stereo, rate, sensitivity, *cancel);
                else if (i == 2) notes = findBassNotes(source.stereo, rate, sensitivity, *cancel);
                else notes = findPhrases(source.stereo, rate, sensitivity, i == 0 ? 6 : 5, *cancel);
                if (cancel->load()) return std::vector<SmartHit>{};
            }
            if (mode == SmartKitMode::Chromatic && !candidates[2].empty()) {
                auto& notes = candidates[2];
                const auto root = *std::max_element(notes.begin(), notes.end(),
                    [](const auto& a, const auto& b) { return a.score < b.score; });
                notes.clear();
                for (int semitone = 0; semitone < int(capacity); ++semitone) {
                    auto note = root;
                    note.midi = root.midi + semitone;
                    note.playbackRatio = std::exp2(semitone / 12.0);
                    notes.push_back(note);
                }
            }
            // Allocate one pad per stem per pass so one loud source cannot fill a Full kit.
            std::array<int, std::size(hitNames)> counts {};
            for (size_t rank = 0; rank < capacity && hits.size() < capacity; ++rank) {
                for (const size_t stem : {1u, 2u, 3u, 0u}) {
                    if (cancel->load()) return std::vector<SmartHit>{};
                    if (rank >= candidates[stem].size()) continue;
                    const auto& hit = candidates[stem][rank];
                    const auto& source = *stems[stem];
                    const int rate = int(source.rate);
                    auto sample = std::make_shared<opensampl::Sample>();
                    sample->rate = source.rate;
                    const auto name = juce::String(hitNames[hit.category]);
                    sample->name = hit.midi >= 0 ? name + " " + pitchName(hit.midi) :
                        name + " " + juce::String(++counts[hit.category]);
                    const size_t length = hit.end - hit.start;
                    if (hit.playbackRatio == 1.0) {
                        sample->stereo.assign(source.stereo.begin() + ptrdiff_t(hit.start * 2),
                                              source.stereo.begin() + ptrdiff_t(hit.end * 2));
                    } else {
                        sample->stereo.resize(2 * size_t(length / hit.playbackRatio));
                        for (size_t i = 0; i < sample->frames(); ++i) {
                            const double position = i * hit.playbackRatio;
                            const size_t left = size_t(position);
                            const size_t right = std::min(left + 1, length - 1);
                            for (size_t ch = 0; ch < 2; ++ch) {
                                const float a = source.stereo[2 * (hit.start + left) + ch];
                                const float b = source.stereo[2 * (hit.start + right) + ch];
                                sample->stereo[2*i+ch] = a + float(position - left) * (b - a);
                            }
                        }
                    }
                    const auto edge = std::min(sample->frames() / 4, size_t(rate / 500));
                    for (size_t i = 0; i < edge; ++i) {
                        const float gain = float(i) / float(edge);
                        for (size_t ch = 0; ch < 2; ++ch) {
                            sample->stereo[2 * i + ch] *= gain;
                            sample->stereo[2 * (sample->frames() - i - 1) + ch] *= gain;
                        }
                    }
                    SmartHit preview {sample, hit.category, {}};
                    for (size_t i = 0; i < sample->frames(); ++i) {
                        const auto bin = i * preview.peaks.size() / sample->frames();
                        preview.peaks[bin] = std::max({preview.peaks[bin], std::abs(sample->stereo[i * 2]),
                                                      std::abs(sample->stereo[i * 2 + 1])});
                    }
                    hits.push_back(std::move(preview));
                    if (hits.size() == capacity) break;
                }
            }
            return hits;
        });
    } catch (const std::exception&) {
        smartKitStatus = "Could not start hit analysis";
        smartKitStage = SmartKitStage::Setup;
    }
}

void SmartKitController::startSave() {
    if (smartKitHits.empty() || app.editTakeActive() || app.playing.load() || app.storageActivityInProgress()) return;
    smartKitTarget = app.freeArrangerSequence();
    if (smartKitTarget < 0) { smartKitStatus = "No free sequence"; return; }
    const auto root = app.sampleStorageRoot();
    if (!root.isDirectory()) { smartKitStatus = "SD card unavailable"; return; }
    const auto folder = root.getChildFile("SamplOS/SmartKits");
    const auto name = (juce::String(modeNames[size_t(smartKitMode)]) + " Kit ") + juce::Uuid().toString();
    smartKitStage = SmartKitStage::Saving;
    smartKitStatus = "Saving kit to SD";
    smartKitCancel->store(false);
    try {
        smartKitSave = std::async(std::launch::async, [folder, name, hits = smartKitHits, cancel = smartKitCancel] {
            const auto staging = folder.getChildFile("." + name);
            const auto final = folder.getChildFile(name);
            if (!staging.createDirectory()) return juce::File();
            struct Cleanup {
                juce::File folder;
                ~Cleanup() { if (folder.isDirectory()) folder.deleteRecursively(); }
            } cleanup {staging};
            juce::int64 bytes = 4096;
            for (const auto& hit : hits) bytes += juce::int64(hit.sample->frames()) * 8 + 44;
            if (staging.getBytesFreeOnVolume() < bytes) return juce::File();
            juce::String manifest = "SAMPLOS_SMARTKIT 1\n";
            for (size_t index = 0; index < hits.size(); ++index) {
                if (cancel->load()) return juce::File();
                const auto& hit = hits[index];
                const auto filename = hit.sample->name + ".wav";
                const auto file = staging.getChildFile(filename);
                if (!OpenSamplApp::writeFloatWav(file, hit.sample->stereo.data(), hit.sample->frames(), uint32_t(hit.sample->rate)))
                    return juce::File();
                manifest += juce::String(int(index + 1)) + "\t" + juce::String(hit.category) + "\t" + filename + "\n";
            }
            if (cancel->load() || !staging.getChildFile("kit.tsv").replaceWithText(manifest) ||
                !staging.moveFileTo(final)) return juce::File();
            return final;
        });
    } catch (const std::exception&) {
        smartKitStage = SmartKitStage::Review;
        smartKitStatus = "Could not start kit save";
    }
}

void SmartKitController::close() {
    smartKitStage = SmartKitStage::Closed;
    smartKitPadLights.store(-1);
    smartKitStems = {};
    smartKitHits.clear();
    std::atomic_store(&app.previewPublished, std::shared_ptr<const OpenSamplApp::PreviewVoice>{});
}

void SmartKitController::shutdown() {
    smartKitCancel->store(true);
    if (smartKitAnalysis.valid()) smartKitAnalysis.wait();
    if (smartKitSave.valid()) {
        try {
            const auto folder = smartKitSave.get();
            if (folder.isDirectory()) folder.deleteRecursively();
        } catch (const std::exception&) {}
    }
    smartKitAnalysis = {};
    smartKitSave = {};
}

void SmartKitController::service() {
    const auto ready = [](auto& job) {
        return job.valid() && job.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    };
    if (ready(smartKitAnalysis)) {
        try { smartKitHits = smartKitAnalysis.get(); }
        catch (const std::exception&) {
            smartKitStage = SmartKitStage::Setup;
            smartKitStatus = "Hit analysis failed";
            return;
        }
        if (smartKitCancel->load()) { close(); return; }
        smartKitStage = SmartKitStage::Review;
        smartKitPadLights.store(int(smartKitHits.size()));
        smartKitStatus = smartKitHits.empty() ? "No confidently identified hits" : juce::String();
    }
    if (!ready(smartKitSave)) return;
    juce::File folder;
    try { folder = smartKitSave.get(); } catch (const std::exception&) {}
    if (smartKitCancel->load()) {
        if (folder.isDirectory()) folder.deleteRecursively();
        close();
        return;
    }
    if (!folder.isDirectory()) {
        smartKitStage = SmartKitStage::Review;
        smartKitStatus = "Kit save failed; check SD space";
        return;
    }
    if (app.activePattern.load() != smartKitSequence || app.freeArrangerSequence() != smartKitTarget ||
        app.editTakeActive() || app.playing.load()) {
        smartKitStage = SmartKitStage::Review;
        smartKitStatus = "Kit saved; sequence changed";
        return;
    }
    auto kit = std::make_unique<OpenSamplApp::SoundKit>();
    for (size_t i = 0; i < smartKitHits.size(); ++i) {
        const auto& hit = smartKitHits[i];
        auto sample = std::make_shared<opensampl::Sample>(*hit.sample);
        const auto file = folder.getChildFile(sample->name + ".wav");
        sample->name = file.getFileName();
        sample->path = file.getFullPathName();
        sample->source = {44, uint64_t(sample->frames()) * 8, 3, 2, 32, 8, uint32_t(sample->rate)};
        (*kit)[i].sample = std::move(sample);
        (*kit)[i].drumIcon = int(hitIcons[hit.category]);
    }
    OpenSamplApp::EditHistoryScope history(app);
    app.sequenceKits[size_t(smartKitTarget)] = std::move(kit);
    app.sequenceInsertKits[size_t(smartKitTarget)] = std::make_unique<OpenSamplApp::InsertKit>();
    app.chooseSequence(smartKitTarget);
    app.publishSequenceSoundKit(smartKitTarget);
    app.publishTypedDrumKit();
    close();
    app.sampleEditToolsOpen.store(false);
    app.page.store(0);
}

bool SmartKitController::surface(const SurfaceEvent& event) {
    const int pad = event.pad;
    const auto kind = event.midi.status & 0xf0;
    const bool padEvent = pad >= 0 && pad < 16;
    const bool release = kind == 0x80 || (kind == 0x90 && !event.midi.value);
    if (padEvent && release && std::exchange(smartKitConsumed[size_t(pad)], false)) return true;
    if (smartKitStage == SmartKitStage::Closed) return false;
    if (is_control(event.input, SurfaceControl::MainVolume) ||
        is_button(event.input, SurfaceButton::Stop) ||
        (!event.input.pressed && is_button(event.input, SurfaceButton::NoteRepeat))) return false;
    if (is_button(event.input, SurfaceButton::Shift)) app.shiftHeld.store(event.input.pressed);
    if (padEvent && release) return false;
    if (padEvent && kind == 0x90 && event.midi.value) {
        smartKitConsumed[size_t(pad)] = true;
        if (smartKitStage == SmartKitStage::Review && size_t(pad) < smartKitHits.size()) {
            const auto& sample = smartKitHits[size_t(pad)].sample;
            std::atomic_store(&app.previewRequested, std::shared_ptr<const OpenSamplApp::PreviewRequest>{});
            std::atomic_store(&app.previewPublished, std::make_shared<const OpenSamplApp::PreviewVoice>(
                OpenSamplApp::PreviewVoice{sample, 0, sample->frames(), 1.0, false, app.page.load()}));
        }
        return true;
    }
    if (!event.syncing && is_control(event.input, SurfaceControl::Wheel) &&
        (smartKitStage == SmartKitStage::Setup || smartKitStage == SmartKitStage::Review))
        smartKitSensitivity = std::clamp(smartKitSensitivity + event.input.delta, 0, 4);
    if (!event.input.pressed) return true;
    if (is_button(event.input, SurfaceButton::TopLeft)) {
        if (smartKitStage == SmartKitStage::Separating) app.stemCancel.store(true);
        else if (smartKitStage == SmartKitStage::Analyzing || smartKitStage == SmartKitStage::Saving) {
            smartKitCancel->store(true);
            smartKitStatus = "Canceling";
        } else close();
    } else if (is_button(event.input, SurfaceButton::TopMiddle) && smartKitStage == SmartKitStage::Setup) {
        smartKitMode = SmartKitMode((int(smartKitMode) + 1) % int(SmartKitMode::Count));
        smartKitStatus.clear();
    } else if (is_button(event.input, SurfaceButton::TopMiddle) && smartKitStage == SmartKitStage::Review) {
        std::atomic_store(&app.previewPublished, std::shared_ptr<const OpenSamplApp::PreviewVoice>{});
        startAnalysis();
    } else if (is_button(event.input, SurfaceButton::TopRight)) {
        if (smartKitStage == SmartKitStage::Setup) {
            if (app.storageActivityInProgress() || app.playing.load() || app.editTakeActive()) smartKitStatus = "Stop playback first";
            else if (app.selectedPad.load() == smartKitPad && app.activePattern.load() == smartKitSequence) {
                app.startStemSeparation(true);
                if (app.stemTask.valid()) smartKitStage = SmartKitStage::Separating;
                else smartKitStatus = app.stemStatus;
            }
        } else if (smartKitStage == SmartKitStage::Review) startSave();
    }
    return true;
}

void SmartKitController::draw(juce::Graphics& g) {
    using namespace opensampl_popup;
    screen(g);
    card(g, {5.f, 6.f, 310.f, 228.f});
    const auto text = [&](const juce::String& value, int x, int y, int w, int h, float size, juce::Colour color) {
        g.setColour(color);
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.drawFittedText(value, x, y, w, h, juce::Justification::centredLeft, 1);
    };
    text("SmartKit  /  " + juce::String(modeNames[size_t(smartKitMode)]), 14, 10, 292, 26, 19.f, ink);
    const bool review = smartKitStage == SmartKitStage::Review;
    const auto source = std::atomic_load(&app.slots[size_t(smartKitPad)].sample);
    text(review ? juce::String(int(smartKitHits.size())) + " hits  /  Bank A  /  Tap pad to preview" :
         source ? source->name : juce::String("No source sample"), 14, 38, 292, 17, 11.f, muted);
    if (review) {
        for (int pad = 0; pad < 16; ++pad) {
            const int x = 12 + pad % 4 * 75, y = 64 + (3 - pad / 4) * 32;
            const auto* hit = size_t(pad) < smartKitHits.size() ? &smartKitHits[size_t(pad)] : nullptr;
            const auto color = hit ? juce::Colour(hitColors[hit->category]) : muted;
            g.setColour(color.withAlpha(.14f));
            g.fillRoundedRectangle(float(x), float(y), 70.f, 28.f, 4.f);
            text(juce::String(pad + 1), x + 4, y + 1, 22, 12, 9.f, color);
            if (hit) {
                text(hit->sample->name, x + 4, y + 12, 65, 14, 11.f, ink);
                g.setColour(color.withAlpha(.7f));
                for (size_t i = 0; i < hit->peaks.size(); ++i) {
                    const float peak = std::min(3.f, hit->peaks[i] * 4.f);
                    g.drawVerticalLine(x + 39 + int(i), y + 7.f - peak, y + 8.f + peak);
                }
            }
        }
    } else if (smartKitStage == SmartKitStage::Separating) {
        const auto live = std::atomic_load(&app.stemLiveMessage);
        text(app.stemCancel.load() ? juce::String("Canceling") : live ? *live : app.stemStatus,
             14, 91, 292, 31, 14.f, ink);
        text(juce::String(app.stemProgress.load()) + "%", 14, 129, 292, 27, 13.f, accent);
    } else if (smartKitStage == SmartKitStage::Setup) {
        constexpr const char* descriptions[] = {
            "Find distinct drum hits in the selected trim.",
            "Find stable notes in the separated bass stem.",
            "Slice phrases from the separated music stem.",
            "Slice phrases from the separated vocals.",
            "Build a kit from all four separated stems.",
            "Map a detected bass note across 16 semitones."
        };
        text(descriptions[size_t(smartKitMode)], 14, 93, 292, 27, 12.f, ink);
        text("Creates a new sequence with up to 16 hits.", 14, 126, 292, 27, 12.f, muted);
    }
    if (smartKitStatus.isNotEmpty()) text(smartKitStatus, 14, 191, 292, 15, 10.f, ink);
    else if (review || smartKitStage == SmartKitStage::Setup)
        text("Wheel sensitivity " + juce::String(smartKitSensitivity + 1) + "/5", 14, 191, 292, 15, 10.f, muted);
    text("B1 CANCEL", 14, 210, 91, 17, 11.f, accent);
    if (review) {
        text("B2 REGENERATE", 103, 210, 113, 17, 11.f, ink);
        if (!smartKitHits.empty()) text("B3 CREATE KIT", 220, 210, 91, 17, 11.f, accent);
    } else if (smartKitStage == SmartKitStage::Setup) {
        text("B2 MODE", 103, 210, 113, 17, 11.f, ink);
        text("B3 ANALYZE", 222, 210, 89, 17, 11.f, accent);
    }
}
