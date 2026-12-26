// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/display_type.h"
#include "opensampl/opensampl_app.h"
#include "opensampl/arrangement_wav_loader.h"
#include "opensampl/popup_style.h"
#include "opensampl/sample_time_stretch.h"

namespace {
constexpr const char* tools[] = {"SILENCE", "FADE IN", "FADE OUT", "REVERSE", "PITCH", "GAIN"};
constexpr int pitchTool = 4, gainTool = 5;

bool renderClipPitch(const opensampl_stream::WavDescriptor& wav, int64_t start, int64_t end,
                     int semitones, std::vector<float>& output) {
    std::vector<float> input;
    const auto count = size_t(end - start);
    if (!opensampl_stream::readFrames(wav, start, count, input)) return false;
    if (!semitones) { output = std::move(input); return true; }
    output = opensampl_sample_stretch::render(input, wav.sampleRate, 1.0, semitones);
    if (output.size() != input.size()) return false;
    // Keep edits inside the selection and blend short seams at its edges.
    const size_t edge = std::min(count / 4, size_t(wav.sampleRate * .003));
    for (size_t i = 0; i < edge; ++i) {
        const float gain = float(i) / float(edge);
        for (size_t index : {i, count - i - 1}) {
            for (size_t ch = 0; ch < 2; ++ch) {
                const auto at = index * 2 + ch;
                output[at] = input[at] + (output[at] - input[at]) * gain;
            }
        }
    }
    return true;
}

uint32_t encodeClipPitch(float value, const opensampl_stream::WavDescriptor& wav) {
    value = std::isfinite(value) ? value : 0.f;
    if (wav.encoding == 3) {
        uint32_t result = 0;
        std::memcpy(&result, &value, sizeof(value));
        return result;
    }
    const auto scale = int64_t(1) << (wav.bits - 1);
    const auto pcm = std::clamp(std::llround(std::clamp(double(value), -1., 1.) * scale),
                                -static_cast<long long>(scale), static_cast<long long>(scale - 1));
    return uint32_t(wav.bits == 8 ? pcm + scale : pcm);
}

// Keep the original WAV representation and copy untouched frames byte for byte.
juce::File editClipWav(const opensampl_stream::WavDescriptor& wav, const juce::File& target,
                       int64_t start, int64_t end, int tool, int pitch, float gainScale) {
    std::vector<float> pitched;
    if (tool == pitchTool && !renderClipPitch(wav, start, end, pitch, pitched)) return {};
    juce::TemporaryFile temporary(target);
    const auto scratch = temporary.getFile();
    if (!juce::File(wav.path).copyFileTo(scratch)) return {};
    std::ifstream source(wav.path, std::ios::binary);
    std::fstream output(scratch.getFullPathName().toStdString(),
                        std::ios::binary | std::ios::in | std::ios::out);
    if (!source || !output) return {};
    std::array<unsigned char, 4096 * 8> block {};
    const auto address = [&](int64_t frame) {
        return std::streamoff(wav.dataOffset + uint64_t(frame) * wav.blockAlign);
    };
    output.seekp(address(start));
    for (auto frame = start; frame < end;) {
        const auto count = std::min<int64_t>(4096, end - frame);
        const auto bytes = std::streamsize(count * wav.blockAlign);
        source.seekg(address(tool == 3 ? end - (frame - start) - count : frame));
        if (!source.read(reinterpret_cast<char*>(block.data()), bytes)) return {};
        if (tool == 3) {
            for (int64_t i = 0; i < count / 2; ++i) {
                auto* left = block.data() + i * wav.blockAlign;
                std::swap_ranges(left, left + wav.blockAlign,
                                 block.data() + (count - 1 - i) * wav.blockAlign);
            }
        } else if (tool == pitchTool) {
            const int width = wav.bits / 8;
            for (int64_t i = 0; i < count; ++i) for (int ch = 0; ch < wav.channels; ++ch) {
                auto* dest = block.data() + i * wav.blockAlign + ch * width;
                const auto value = encodeClipPitch(pitched[size_t(frame + i - start) * 2 + ch], wav);
                for (int byte = 0; byte < width; ++byte)
                    dest[byte] = static_cast<unsigned char>(value >> (byte * 8));
            }
        } else {
            const int width = wav.bits / 8;
            for (int64_t i = 0; i < count; ++i) {
                const double phase = double(frame + i - start) / double(std::max<int64_t>(1, end - start - 1));
                const double gain = tool == gainTool ? gainScale : tool == 0 ? 0.0 : tool == 1 ? phase : 1.0 - phase;
                for (int ch = 0; ch < wav.channels; ++ch) {
                    auto* sample = block.data() + i * wav.blockAlign + ch * width;
                    uint32_t bits = 0;
                    for (int byte = 0; byte < width; ++byte)
                        bits |= uint32_t(sample[byte]) << (8 * byte);
                    if (wav.encoding == 3) {
                        float value = 0.f;
                        std::memcpy(&value, &bits, 4);
                        value = gain > 0.0 && std::isfinite(value) ? std::clamp(float(value * gain), -1.f, 1.f) : 0.f;
                        std::memcpy(&bits, &value, 4);
                    } else if (width == 1) {
                        bits = uint32_t(128 + std::clamp(std::lround((int(bits) - 128) * gain), -128L, 127L));
                    } else {
                        const int64_t modulus = int64_t(1) << wav.bits;
                        const int64_t signedValue = bits >= modulus / 2 ? int64_t(bits) - modulus : bits;
                        bits = uint32_t(std::clamp<int64_t>(std::llround(signedValue * gain),
                                                           -modulus / 2, modulus / 2 - 1));
                    }
                    for (int byte = 0; byte < width; ++byte)
                        sample[byte] = static_cast<unsigned char>(bits >> (8 * byte));
                }
            }
        }
        if (!output.write(reinterpret_cast<const char*>(block.data()), bytes)) return {};
        frame += count;
    }
    output.close();
    opensampl_stream::WavDescriptor check;
    if (!output || !opensampl_arrangement::describeWav(scratch.getFullPathName().toStdString(), check) ||
        check.frames() != wav.frames() || check.channels != wav.channels ||
        !temporary.overwriteTargetFileWithTemporary()) return {};
    return target;
}
}

bool OpenSamplApp::openClipEditor() {
    const auto* clip = playlist.find(playlistSelected.load());
    if (!clip || clip->kind != opensampl_playlist::Kind::Audio || selectedInsertAutomationClip) return false;
    if (clipEditorWaveform.valid()) return true;
    clipEditor = {};
    clipEditor.id = clip->id;
    clipEditor.source = clip->source;
    clipEditor.rate = clip->playbackRate;
    clipEditor.gainDb = clip->gain > 0.f ? std::clamp(int(std::lround(20. * std::log10(clip->gain))), -60, 18) : -60;
    if (editTakeActive() || playing.load()) {
        clipEditor.status = "Stop transport to edit";
        return true;
    }
    if (clip->loop) {
        clipEditor.gainOnly = true;
        clipEditor.tool = gainTool;
        clipEditor.status = "Turn off clip looping for waveform tools";
        return true;
    }
    opensampl_stream::WavDescriptor wav;
    if (!opensampl_arrangement::describeWav(clip->source, wav)) {
        clipEditor.status = "Source WAV unavailable";
        return true;
    }
    const double framesPerTick = 60.0 * wav.sampleRate / (1024.0 * std::max(1.f, bpm.load()));
    const double begin = opensampl_playlist::audioSourceTick(*clip, 0.0);
    clipEditor.first = std::clamp<int64_t>(std::ceil(begin * framesPerTick), 0, wav.frames());
    clipEditor.last = std::clamp<int64_t>(
        std::ceil((begin + clip->length * clip->playbackRate) * framesPerTick),
        clipEditor.first, wav.frames());
    clipEditor.start = clipEditor.first;
    clipEditor.end = clipEditor.last;
    clipEditor.offset = clipEditor.first;
    if (clipEditor.first == clipEditor.last) {
        clipEditor.status = "No audio in clip bounds";
        return true;
    }
    loadWaveEditorPeaks();
    return true;
}

void OpenSamplApp::openPadWaveEditor() {
    if (clipEditorWaveform.valid() || clipEditJob.valid() || clipEditorPreview.valid()) return;
    clipEditor = {};
    clipEditor.pad = std::clamp(selectedPad.load(), 0, 127);
    clipEditor.sequence = activePattern.load();
    clipEditor.previewPage = page.load();
    if (editTakeActive() || captureState.load() != 0) {
        clipEditor.status = "Stop recording to edit";
        return;
    }
    if (playing.exchange(false)) {
        arrangerSeekTick.store(-1);
        stopMonitorRequested.store(true, std::memory_order_relaxed);
        silenceMixFxRequested.store(true, std::memory_order_release);
        stopGeneration.fetch_add(1, std::memory_order_release);
    }
    std::atomic_store(&previewRequested, std::shared_ptr<const PreviewRequest>{});
    std::atomic_store(&previewPublished, std::shared_ptr<const PreviewVoice>{});
    const auto& slot = slots[size_t(clipEditor.pad)];
    const auto sample = std::atomic_load(&slot.sample);
    opensampl_stream::WavDescriptor wav;
    if (!sample || !opensampl_arrangement::describeWav(sample->path.toStdString(), wav)) {
        clipEditor.status = "No source WAV on this pad";
        return;
    }
    clipEditor.padSource = sample;
    clipEditor.source = wav.path;
    const auto frames = int64_t(wav.frames());
    clipEditor.first = std::clamp<int64_t>(int64_t(double(slot.start.load()) * frames), 0, frames);
    clipEditor.last = std::clamp<int64_t>(int64_t(double(slot.end.load()) * frames), clipEditor.first, frames);
    clipEditor.start = clipEditor.offset = clipEditor.first;
    clipEditor.end = clipEditor.last;
    if (clipEditor.start < clipEditor.end) loadWaveEditorPeaks();
    else clipEditor.status = "No audio in pad trim range";
}

void OpenSamplApp::loadWaveEditorPeaks() {
    opensampl_stream::WavDescriptor wav;
    if (!opensampl_arrangement::describeWav(clipEditor.source, wav)) return;
    const auto first = clipEditor.first, span = clipEditor.last - first;
    clipEditorWaveform = std::async(std::launch::async, [wav, first, span] {
        std::array<float, 1024> peaks {};
        std::ifstream input(wav.path, std::ios::binary);
        std::array<unsigned char, 8> frame {};
        for (size_t i = 0; i < peaks.size(); ++i) {
            for (int n = 0; n < 8; ++n) {
                const auto at = first + (int64_t(i * 8 + n) * span) / (peaks.size() * 8);
                input.seekg(std::streamoff(wav.dataOffset + at * wav.blockAlign));
                if (!input.read(reinterpret_cast<char*>(frame.data()), wav.blockAlign)) return peaks;
                for (int ch = 0; ch < wav.channels; ++ch)
                    peaks[i] = std::max(peaks[i], std::abs(opensampl_stream::decode(
                        frame.data() + ch * (wav.bits / 8), wav.encoding, wav.bits)));
            }
        }
        return peaks;
    });
}

bool OpenSamplApp::clipEditorSurface(const SurfaceEvent& event) {
    if (!clipEditor.active() || deviceDialog != DeviceDialog::None || shutdownInProgress ||
        is_control(event.input, SurfaceControl::MainVolume)) return false;
    const auto midiKind = event.midi.status & 0xf0;
    if ((event.pad >= 0 && (midiKind == 0x80 || (midiKind == 0x90 && !event.midi.value))) ||
        (!event.input.pressed && is_button(event.input, SurfaceButton::NoteRepeat))) return false;
    if (is_button(event.input, SurfaceButton::Shift)) shiftHeld.store(event.input.pressed);
    auto& editor = clipEditor;
    if (editor.pad >= 0 && (is_button(event.input, SurfaceButton::Play) ||
                            is_button(event.input, SurfaceButton::Stop))) {
        if (event.input.pressed) {
            std::shared_ptr<const PreviewVoice> voice;
            if (is_button(event.input, SurfaceButton::Play) && editor.padSource)
                voice = std::make_shared<const PreviewVoice>(
                    PreviewVoice{editor.padSource, 0, editor.padSource->frames(), 1.0, false,
                                 editor.previewPage, -1.f, -1.f, 1.f, editor.pad});
            std::atomic_store(&previewPublished, std::move(voice));
        }
        return true;
    }
    if (clipEditJob.valid() || clipEditorPreview.valid()) return true;
    const auto width = [&] { return std::max<int64_t>(1, (editor.last - editor.first) >> editor.zoom); };
    int delta = event.input.delta;
    for (int knob = 0; knob < 3; ++knob) {
        if (is_control(event.input, SurfaceControl(int(SurfaceControl::K1) + knob))) {
            const int value = event.input.value;
            const int last = std::exchange(editor.knobs[size_t(knob)], value);
            delta = last < 0 ? 0 : value - last;
            break;
        }
    }
    if (event.input.pressed && (is_button(event.input, SurfaceButton::TopLeft) ||
                                is_button(event.input, SurfaceButton::SampleSelect))) {
        std::atomic_store(&previewRequested, std::shared_ptr<const PreviewRequest>{});
        std::atomic_store(&previewPublished, std::shared_ptr<const PreviewVoice>{});
        editor = {};
        return true;
    }
    if (!editor.gainOnly && editor.end <= editor.start) return true;
    if (!editor.gainOnly && event.input.pressed && is_button(event.input, SurfaceButton::WheelPush) && shiftHeld.load())
        editor.tool = (editor.tool + 1) % int(std::size(tools));
    if (!event.syncing && delta) {
        const auto step = shiftHeld.load() ? 1 : std::max<int64_t>(1, width() / 128);
        if (is_control(event.input, SurfaceControl::K1))
            editor.start = std::clamp(editor.start + delta * step, editor.first, editor.end - 1);
        if (is_control(event.input, SurfaceControl::K3))
            editor.end = std::clamp(editor.end + delta * step, editor.start + 1, editor.last);
        if (is_control(event.input, SurfaceControl::K2)) {
            const int previousZoom = editor.zoom;
            const auto oldWidth = width();
            const auto markerOffset = editor.start - editor.offset;
            const double anchor = markerOffset >= 0 && markerOffset < oldWidth ?
                double(markerOffset) / double(oldWidth) : .5;
            editor.zoom = std::clamp(editor.zoom + delta, 0, 16);
            if (previousZoom != editor.zoom) {
                const auto newWidth = width();
                const auto inset = std::min(newWidth - 1, int64_t(std::llround(anchor * double(newWidth))));
                editor.offset = editor.start - inset;
            }
        }
        if (is_control(event.input, SurfaceControl::Wheel)) {
            if (editor.tool == pitchTool && shiftHeld.load()) {
                editor.pitch = std::clamp(editor.pitch + delta, -24, 24);
                editor.status.clear();
            } else if (editor.tool == gainTool && shiftHeld.load()) {
                editor.gainDb = std::clamp(editor.gainDb + delta, -60, 18);
                editor.status.clear();
            } else editor.offset += delta * std::max<int64_t>(1, width() / 16);
        }
        editor.offset = std::clamp(editor.offset, editor.first, editor.last - width());
    }
    if (!event.input.pressed) return true;
    const bool preview = is_button(event.input, SurfaceButton::TopMiddle);
    const bool apply = is_button(event.input, SurfaceButton::TopRight);
    if (apply && editor.tool == gainTool && editor.pad < 0) {
        if (const auto* clip = playlist.find(editor.id); clip && clip->source == editor.source) {
            auto edited = *clip;
            edited.gain = editor.gainDb == -60 ? 0.f : std::pow(10.f, editor.gainDb / 20.f);
            if (edited.gain != clip->gain) {
                EditHistoryScope history(*this);
                if (playlist.update(editor.id, edited)) publishPlaylist();
            }
            std::atomic_store(&previewPublished, std::shared_ptr<const PreviewVoice>{});
            editor.status = "Clip gain applied";
        }
        return true;
    }
    if (preview && editor.pad >= 0 && editor.padSource) {
        std::atomic_store(&previewPublished, std::make_shared<const PreviewVoice>(
            PreviewVoice{editor.padSource, size_t(editor.start), size_t(editor.end), 1.0, false,
                         editor.previewPage, -1.f, -1.f, 1.f, editor.pad}));
        return true;
    }
    if (preview && editor.gainOnly) return true;
    if (preview || apply) {
        if (clipEditorWaveform.valid()) return true;
        opensampl_stream::WavDescriptor wav;
        if (!opensampl_arrangement::describeWav(editor.source, wav)) {
            editor.status = "Source WAV unavailable";
            return true;
        }
        const auto count = editor.end - editor.start;
        const bool pitching = editor.tool == pitchTool && editor.pitch != 0;
        if (editor.tool == pitchTool && !preview && !pitching) {
            editor.status = "Set a pitch offset first";
            return true;
        }
        if (pitching && (count < 64 || count > 1440000 ||
            double(count) * std::max(1., std::exp2(editor.pitch / 12.)) > wav.sampleRate * 60.)) {
            editor.status = "Choose a shorter pitch range (min 64 frames)";
            return true;
        }
        const auto gainScale = editor.tool != gainTool ? 1.f :
            editor.gainDb == -60 ? 0.f : std::pow(10.f, editor.gainDb / 20.f);
        if (preview) {
            if (count > 1440000) { editor.status = "Shorten selection for preview"; return true; }
            editor.status = "Preparing preview";
            clipEditorPreview = std::async(std::launch::async, [wav, start = editor.start, count, pitch = pitching ? editor.pitch : 0,
                gainScale, tool = editor.tool] {
                auto sample = std::make_shared<Sample>();
                sample->rate = wav.sampleRate;
                const bool loaded = pitch ?
                    renderClipPitch(wav, start, start + count, pitch, sample->stereo) :
                    opensampl_stream::readFrames(wav, start, size_t(count), sample->stereo);
                if (!loaded)
                    return std::shared_ptr<const Sample>{};
                if (tool == gainTool)
                    for (auto& value : sample->stereo) value *= gainScale;
                return std::shared_ptr<const Sample>(sample);
            });
        } else {
            const auto directory = sampleStorageRoot().getChildFile(
                editor.pad >= 0 ? "SamplOS/Pad Edits" : "SamplOS/Clip Edits");
            const auto target = directory.getChildFile(juce::Uuid().toString() + ".wav");
            editor.status = "Writing edited WAV";
            clipEditJob = std::async(std::launch::async, [this, wav, target, start = editor.start, end = editor.end,
                tool = editor.tool, pitch = editor.pitch, gainScale, padEdit = editor.pad >= 0] {
                if (!target.getParentDirectory().createDirectory()) return WaveEditResult{};
                auto file = editClipWav(wav, target, start, end, tool, pitch, gainScale);
                auto sample = padEdit && file.existsAsFile() ? decodeProjectPadWav(file) : nullptr;
                return WaveEditResult{std::move(file), std::move(sample)};
            });
        }
    } else if (shiftHeld.load() && (is_button(event.input, SurfaceButton::Minus) ||
                                    is_button(event.input, SurfaceButton::Plus))) {
        if (!clipEditorWaveform.valid()) {
            editUndoRequests.push_back(is_button(event.input, SurfaceButton::Plus));
            if (editor.pad >= 0) {
                sampleEditToolsOpen.store(false);
                page.store(0);
            }
            editor = {};
            std::atomic_store(&previewPublished, std::shared_ptr<const PreviewVoice>{});
        }
    }
    return true;
}

void OpenSamplApp::serviceClipEditor() {
    std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
    const auto ready = [](auto& job) {
        return job.valid() && job.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    };
    if (ready(clipEditorWaveform)) clipEditor.peaks = clipEditorWaveform.get();
    if (ready(clipEditorPreview)) {
        std::shared_ptr<const Sample> sample;
        try { sample = clipEditorPreview.get(); } catch (const std::exception&) {}
        clipEditor.status = sample ? "Previewing selection" : "Preview failed";
        if (sample) {
            const size_t frames = sample->frames();
            std::atomic_store(&previewPublished, std::make_shared<const PreviewVoice>(
                PreviewVoice{std::move(sample), 0, frames, clipEditor.rate, false, clipEditor.previewPage}));
        }
    }
    if (!ready(clipEditJob)) return;
    WaveEditResult result;
    try { result = clipEditJob.get(); } catch (const std::exception&) {}
    const auto& file = result.file;
    if (clipEditor.pad >= 0) {
        const auto pad = size_t(clipEditor.pad);
        auto& slot = slots[pad];
        if (!result.sample || activePattern.load() != clipEditor.sequence ||
            std::atomic_load(&slot.sample) != clipEditor.padSource || editTakeActive() || playing.load()) {
            if (file.existsAsFile()) file.deleteFile();
            clipEditor.status = "Pad edit failed";
            return;
        }
        {
            EditHistoryScope history(*this);
            std::atomic_store(&slot.sample, result.sample);
            captureSoundKitPad(clipEditor.sequence, unsigned(pad));
            publishTypedDrumKit();
        }
        std::atomic_store(&previewPublished, std::shared_ptr<const PreviewVoice>{});
        clipEditor.padSource = std::move(result.sample);
        clipEditor.source = file.getFullPathName().toStdString();
        clipEditor.status = "Pad edit applied";
        loadWaveEditorPeaks();
        return;
    }
    const auto* current = playlist.find(clipEditor.id);
    if (!file.existsAsFile() || !current || current->source != clipEditor.source || editTakeActive() || playing.load()) {
        if (file.existsAsFile()) file.deleteFile();
        clipEditor.status = "Clip edit failed";
        return;
    }
    const auto id = current->id;
    auto edited = *current;
    edited.source = file.getFullPathName().toStdString();
    {
        EditHistoryScope history(*this);
        if (!playlist.update(id, edited)) {
            file.deleteFile();
            clipEditor.status = "Clip edit failed";
            return;
        }
        publishPlaylist();
    }
    std::atomic_store(&previewPublished, std::shared_ptr<const PreviewVoice>{});
    playlistSelected.store(id);
    const auto previous = clipEditor;
    openClipEditor();
    clipEditor.start = previous.start;
    clipEditor.end = previous.end;
    clipEditor.offset = previous.offset;
    clipEditor.zoom = previous.zoom;
    clipEditor.tool = previous.tool;
    clipEditor.knobs = previous.knobs;
    clipEditor.pitch = previous.pitch;
    clipEditor.status = "Edit applied";
}

void OpenSamplApp::drawClipEditor(juce::Graphics& g) {
    auto& e = clipEditor;
    opensampl_popup::screen(g);
    opensampl_popup::card(g, {6.f, 7.f, 308.f, 226.f});
    const auto label = [&](const juce::String& value, int x, int y, int w, float size, juce::Colour color) {
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.setColour(color);
        g.drawFittedText(value, x, y, w, 20, juce::Justification::centredLeft, 1);
    };
    label(e.pad >= 0 ? "Pad Wave Edit" : "Audio Clip Editor", 16, 13, 200, 17.f, opensampl_popup::ink);
    const auto toolLabel = e.tool == pitchTool ?
        juce::String("PITCH ") + (e.pitch > 0 ? "+" : "") + juce::String(e.pitch) + " ST" :
        e.tool == gainTool ? (e.gainDb == -60 ? juce::String("GAIN MUTE") :
            "GAIN " + juce::String(e.gainDb) + " dB") : juce::String(tools[e.tool]);
    label(toolLabel, 219, 13, 82, 12.f, opensampl_popup::accent);
    if (e.tool == pitchTool || e.tool == gainTool)
        label(e.tool == pitchTool ? "SHIFT + WHEEL PITCH   /   SHIFT + PUSH TOOL" :
              e.pad >= 0 ? "SHIFT + WHEEL GAIN   /   SELECTION" : "SHIFT + WHEEL GAIN   /   WHOLE CLIP", 16, 36, 286, 11.f, opensampl_popup::muted);
    const auto length = e.last - e.first;
    if (length > 0) {
        const double width = std::max<int64_t>(1, length >> e.zoom);
        const auto xAt = [&](int64_t frame) { return float(16.0 + 288.0 * (frame - e.offset) / width); };
        const float left = std::clamp(xAt(e.start), 16.f, 304.f);
        const float right = std::clamp(xAt(e.end), 16.f, 304.f);
        g.setColour(opensampl_popup::accent.withAlpha(0.17f));
        g.fillRect(left, 61.f, right - left, 83.f);
        g.setColour(opensampl_popup::ink);
        for (int x = 0; x < 288; ++x) {
            const auto at = e.offset - e.first + double(x) * width / 288.0;
            const float peak = e.peaks[std::min<size_t>(e.peaks.size() - 1, size_t(at * e.peaks.size() / length))] * 39.f;
            g.drawVerticalLine(16 + x, 102.f - peak, 103.f + peak);
        }
        g.setColour(opensampl_popup::accent);
        g.drawVerticalLine(int(left), 61.f, 144.f);
        g.drawVerticalLine(int(right), 61.f, 144.f);
        label("START " + juce::String(e.start - e.first) + "   END " + juce::String(e.end - e.first) +
              "   ZOOM " + juce::String(1 << e.zoom) + "x", 16, 147, 288, 11.f, opensampl_popup::ink);
    }
    label(e.status.isEmpty() ? "K1 START   K2 ZOOM   K3 END   S+PUSH TOOL" : e.status,
          16, 174, 288, 11.f, opensampl_popup::muted);
    label("B1 BACK", 16, 205, 80, 12.f, opensampl_popup::ink);
    if (length > 0) {
        label("B2 PREVIEW", 107, 205, 95, 12.f, opensampl_popup::ink);
    }
    if (length > 0 || e.gainOnly) label("B3 APPLY", 221, 205, 82, 12.f, opensampl_popup::accent);
}
