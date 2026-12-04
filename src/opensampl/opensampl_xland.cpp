// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/display_type.h"
#include "opensampl/opensampl_app.h"

namespace {
constexpr size_t sampleBudget = 144 * 1024 * 1024;
constexpr int mapLimit = 512;

// Calibrate at the source so pad, 16 Levels and Arranger playback share one level.
float presetOutputTrim(const opensampl_xland::Program& program) {
    opensampl_xland::Voice voice;
    std::array<float, 12> neutral;
    neutral.fill(.5f);
    float peak = 0.f;
    constexpr std::array<int, 7> auditionNotes {36, 48, 55, 60, 67, 72, 84};
    for (const int note : auditionNotes) {
        if (!voice.start(program, note, 105, float(audio_rate))) continue;
        for (unsigned frame = 0; frame < 8192; ++frame) {
            float left = 0.f, right = 0.f;
            if (!voice.mix(program, neutral.data(), false, left, right)) break;
            peak = std::max({peak, std::abs(left), std::abs(right)});
        }
    }
    // Limit makeup on unusually slow attacks and preserve factory layer balance.
    return std::clamp(.24f / std::max(peak, .001f), 1.f, 8.f);
}

bool safeRelative(const juce::String& path) {
    return path.isNotEmpty() && !path.startsWithChar('/') && !path.containsChar('\\') &&
        !path.contains(":") && !juce::StringArray::fromTokens(path, "/", "").contains("..");
}
}

std::shared_ptr<const opensampl_xland::Program> OpenSamplApp::loadXLandProgram(int index, juce::String* error) {
    using namespace opensampl_xland;
    const auto notice = [&](const char* message) { if (error) *error = message; };
    notice("INVALID PRESET OR SAMPLE MAP");
    std::lock_guard<std::mutex> lock(xlandLibraryLock);
    if (index < 0 || index >= int(programCount)) return {};
    if (!xlandStreamStarted) xlandStreamStarted = xlandStream->startDynamic();
    if (!xlandStreamStarted) return {};
    const auto existing = xlandPrograms[size_t(index)].lock();
    xlandResidentPrograms.erase(std::remove_if(xlandResidentPrograms.begin(), xlandResidentPrograms.end(),
        [](const auto& program) { return program.use_count() == 1; }), xlandResidentPrograms.end());
    if (existing) return existing;
    const auto root = sampleStorageRoot().getChildFile("OpenSampl/Instruments/XLand");
    const auto catalog = root.getChildFile("library.json");
    if (!catalog.existsAsFile()) { notice("XLAND LIBRARY MISSING FROM SD"); return {}; }
    if (catalog.getSize() <= 0 || catalog.getSize() > 6 * 1024 * 1024) return {};
    if (xlandCatalog.isVoid() || xlandCatalogStamp != catalog.getLastModificationTime()) {
        xlandCatalog = juce::JSON::parse(catalog);
        xlandCatalogStamp = catalog.getLastModificationTime();
    }
    const auto presets = xlandCatalog.getProperty("presets", {}).getArray();
    const auto maps = xlandCatalog.getProperty("instruments", {}).getArray();
    if (!presets || !maps || presets->size() != int(sdPresetCount) || maps->size() != 84) return {};
    const bool expansion = size_t(index) >= sdPresetCount;
    const auto config = expansion ? juce::var{} : presets->getReference(index).getProperty("parameters", {});
    if (!expansion && !config.isObject()) return {};

    size_t bytes = 0;
    for (auto it = xlandAudio.begin(); it != xlandAudio.end();) {
        if (const auto pcm = it->second.pcm.lock()) {
            bytes += pcm->pcm.size() * sizeof(int16_t);
            ++it;
        } else it = xlandAudio.erase(it);
    }
    const auto loadRegions = [&](int slot) -> std::shared_ptr<const std::vector<Region>> {
        if (slot < 1 || slot > maps->size()) return {};
        if (auto existing = xlandRegions[size_t(slot - 1)].lock()) return existing;
        const auto path = maps->getReference(slot - 1).getProperty("map", {}).toString();
        if (!safeRelative(path)) return {};
        const auto file = root.getChildFile(path);
        if (file.getSize() <= 0 || file.getSize() > 256 * 1024) return {};
        const auto lines = juce::StringArray::fromLines(file.loadFileAsString());
        if (lines.isEmpty() || lines[0] != "XPAND3-INSTRUMENT-1") return {};
        auto regions = std::make_shared<std::vector<Region>>();
        for (const auto& line : lines) {
            if (line.startsWithChar('#') || !line.containsChar('\t')) continue;
            const auto fields = juce::StringArray::fromTokens(line, "\t", "");
            if ((fields.size() != 9 && fields.size() != 10) || regions->size() >= mapLimit ||
                !safeRelative(fields[8])) return {};
            const auto wav = file.getSiblingFile(fields[8]);
            const auto key = wav.getFullPathName().toStdString();
            auto& cached = xlandAudio[key];
            auto pcm = cached.pcm.lock();
            if (!pcm) {
                if (wav.getSize() <= 0) { notice("XLAND SAMPLE FILE MISSING"); return {}; }
                const auto audio = decodeWav(wav, false, opensampl_stream::WavAttackCache::kAttackFrames);
                if (!audio || audio->frames() < 2) { notice("XLAND SAMPLE FILE UNREADABLE"); return {}; }
                auto packed = std::make_shared<Audio>();
                const auto& source = audio->source;
                packed->channels = source.channels;
                packed->source = std::make_shared<const opensampl_stream::WavDescriptor>(
                    opensampl_stream::WavDescriptor{key, source.dataOffset, source.dataBytes, source.encoding,
                        source.channels, source.bits, source.blockAlign, source.sampleRate});
                if (!packed->source->valid()) return {};
                if (audio->frames() * packed->channels * sizeof(int16_t) > sampleBudget - bytes) {
                    notice("XLAND ATTACK CACHE FULL");
                    return {};
                }
                packed->pcm.resize(audio->frames() * packed->channels);
                for (size_t frame = 0; frame < audio->frames(); ++frame)
                    for (unsigned channel = 0; channel < packed->channels; ++channel) {
                        const float value = audio->stereo[2 * frame + channel];
                        packed->pcm[frame * packed->channels + channel] =
                            int16_t(std::lround(std::clamp(value * 32768.f, -32768.f, 32767.f)));
                    }
                pcm = std::move(packed);
                bytes += pcm->pcm.size() * sizeof(int16_t);
                cached = {pcm, audio->rate};
            }
            Region zone;
            zone.audio = std::move(pcm);
            zone.rate = cached.rate;
            zone.root = std::clamp(fields[0].getIntValue(), 0, 127);
            zone.low = std::clamp(fields[1].getIntValue(), 0, 127);
            zone.high = std::clamp(fields[2].getIntValue(), zone.low, 127);
            zone.velocityLow = std::clamp(fields[3].getIntValue(), 1, 127);
            zone.velocityHigh = std::clamp(fields[4].getIntValue(), zone.velocityLow, 127);
            zone.loopStart = size_t(std::max(0, fields[5].getIntValue()));
            zone.loopEnd = size_t(std::max(0, fields[6].getIntValue()));
            if (zone.loopEnd > zone.audio->frames() - 1 ||
                zone.loopStart + 16 >= zone.loopEnd) zone.loopStart = zone.loopEnd = 0;
            zone.gain = std::clamp(fields[7].getFloatValue(), 0.f, 4.f);
            zone.tune = fields.size() == 10 ? std::clamp(fields[9].getFloatValue(), -100.f, 100.f) : 0.f;
            regions->push_back(std::move(zone));
        }
        if (regions->empty()) return {};
        xlandRegions[size_t(slot - 1)] = regions;
        return regions;
    };
    auto program = std::make_shared<Program>();
    program->master = std::pow(10.f, std::clamp(float(config.getProperty("master", -6.f)), -60.f, 0.f) / 20.f);
    for (size_t i = 0; i < program->layers.size(); ++i) {
        auto& layer = program->layers[i];
        if (expansion) {
            const auto& layers = expansionPrograms[size_t(index) - sdPresetCount].layers;
            if (i >= layers.size() || layers[i].slot == 0) continue;
            const auto& recipe = layers[i];
            layer.enabled = layer.samples = true;
            layer.regions = loadRegions(recipe.slot);
            if (!layer.regions) return {};
            layer.name = maps->getReference(recipe.slot - 1).getProperty("name", {}).toString().toStdString();
            layer.low = recipe.low;
            layer.high = recipe.high;
            layer.pitch = recipe.pitch;
            layer.cutoff = recipe.cutoff;
            layer.attack = recipe.attack;
            layer.decay = recipe.decay;
            layer.sustain = recipe.sustain * .01f;
            layer.release = recipe.release;
            const float gain = std::pow(10.f, recipe.level / 20.f);
            layer.left = gain * std::sqrt(.5f * (1.f - recipe.pan * .01f));
            layer.right = gain * std::sqrt(.5f * (1.f + recipe.pan * .01f));
            continue;
        }
        const auto prefix = juce::String::charToString(juce::juce_wchar('a' + i)) + "_";
        const auto get = [&](const char* key, float fallback = 0.f) {
            const float value = float(config.getProperty(juce::Identifier(prefix + key), fallback));
            return std::isfinite(value) ? value : fallback;
        };
        layer.enabled = get("on") >= .5f;
        if (!layer.enabled) continue;
        layer.samples = get("source") >= .5f;
        layer.oneShot = layer.samples && get("oneshot") >= .5f;
        layer.tone = std::clamp(int(get("sound")), 0, 11);
        layer.low = std::clamp(int(get("low")), 0, 127);
        layer.high = std::clamp(int(get("high", 127)), layer.low, 127);
        layer.pitch = std::clamp(get("semi") + get("fine") * .01f, -25.f, 25.f);
        layer.velocity = std::clamp(get("velocity", 80) * .01f, 0.f, 1.f);
        layer.cutoff = std::clamp(get("cutoff", 16000), 80.f, 16000.f);
        layer.attack = std::clamp(get("attack", 5), 1.f, 4000.f);
        layer.decay = std::clamp(get("decay", 900), 20.f, 5000.f);
        layer.sustain = std::clamp(get("sustain", 65) * .01f, 0.f, 1.f);
        layer.release = std::clamp(get("release", 350), 10.f, 5000.f);
        const float gain = std::pow(10.f, std::clamp(get("level", -6), -60.f, 0.f) / 20.f);
        const float pan = std::clamp(get("pan") * .01f, -1.f, 1.f);
        layer.left = gain * std::sqrt(.5f * (1.f - pan));
        layer.right = gain * std::sqrt(.5f * (1.f + pan));
        if (layer.samples) {
            const int slot = std::clamp(int(get("sample")), 0, 84);
            layer.regions = loadRegions(slot);
            if (!layer.regions) return {};
            layer.name = maps->getReference(slot - 1).getProperty("name", {}).toString().toStdString();
        } else {
            constexpr const char* tones[] {"Velvet EP", "Crystal Bell", "Drawbar Organ",
                "Warm Pad", "Synth Strings", "Soft Brass", "Round Bass", "Silk Pluck",
                "Analog Lead", "Air Flute", "Vowel Pad", "Metal Keys"};
            layer.name = tones[layer.tone];
        }
    }
    program->outputTrim = presetOutputTrim(*program);
    xlandResidentPrograms.push_back(program);
    xlandPrograms[size_t(index)] = program;
    return program;
}

void OpenSamplApp::serviceXLandLoad() {
    if (!xlandLoad.valid() || xlandLoad.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    std::shared_ptr<const opensampl_xland::Program> program;
    try { program = xlandLoad.get(); } catch (const std::exception&) {}
    const size_t sequence = size_t(xlandLoadSequence);
    const auto previous = std::atomic_load(&sequenceInstruments[sequence]);
    const bool stale = previous != xlandPrevious || xlandDiscard;
    xlandPrevious.reset();
    if (stale) return;
    if (!program) {
        xlandStatus = xlandLoadError.isEmpty() ? "XLAND PRESET COULD NOT LOAD" : xlandLoadError;
        return;
    }
    EditHistoryScope history(*this);
    const int destination = activePattern.load() == int(sequence) &&
        (!previous || previous->type != opensampl_instruments::Instrument::XLand ||
         previous->presetIndex != xlandLoadPreset ||
         (xlandLoadControls && previous->controls != *xlandLoadControls))
        ? instrumentChangeSequence(int(sequence)) : int(sequence);
    if (destination < 0) {
        xlandStatus = "NO FREE SEQUENCE";
        return;
    }
    auto assignment = std::make_shared<InstrumentAssignment>();
    assignment->type = opensampl_instruments::Instrument::XLand;
    assignment->presetIndex = xlandLoadPreset;
    if (previous && previous->type == assignment->type) assignment->mixerInserts = previous->mixerInserts;
    assignment->controls.fill(.5f);
    assignment->controls[opensampl_instruments::outputControl] = previous &&
        previous->type == assignment->type ? previous->controls[opensampl_instruments::outputControl] : .8f;
    if (xlandLoadControls) assignment->controls = *xlandLoadControls;
    assignment->xland = std::move(program);
    std::atomic_store(&sequenceInstruments[size_t(destination)], std::shared_ptr<const InstrumentAssignment>(assignment));
    sequenceCreated[size_t(destination)].store(true);
    xlandStatus.clear();
    if (activePattern.load() == destination && (instrumentPage.load() == 3 || instrumentPage.load() == 4 || instrumentPage.load() == 5)) {
        instrumentParameter.store(0);
        instrumentPage.store(2);
    }
}

void OpenSamplApp::requestXLandLoad(int sequence, int preset, std::optional<opensampl_instruments::Controls> controls) {
    serviceXLandLoad();
    if (xlandLoad.valid()) return;
    xlandLoadSequence = sequence;
    xlandLoadPreset = preset;
    xlandLoadControls = controls;
    xlandPrevious = std::atomic_load(&sequenceInstruments[size_t(sequence)]);
    xlandDiscard = false;
    xlandStatus = "LOADING XLAND PRESET...";
    xlandLoadError.clear();
    try {
        xlandLoad = std::async(std::launch::async, [this, preset] { return loadXLandProgram(preset, &xlandLoadError); });
    } catch (const std::exception&) {
        xlandStatus = "COULD NOT START PRESET LOAD";
    }
}

void OpenSamplApp::drawXLand(juce::Graphics& g, const InstrumentAssignment* assignment, int mode) {
    using namespace opensampl_instruments;
    if (assignment && assignment->type != Instrument::XLand) assignment = nullptr;
    const juce::Colour faceplate(0xffb9c0a6), border(0xff4b5543), screen(0xff182619),
        green(0xffb5f28e), muted(0xffa0b492), ink(0xff253322);
    const auto text = [&](const juce::String& value, int x, int y, int width, int height,
                          float size, juce::Colour color) {
        g.setColour(color);
        g.setFont(juce::Font(opensampl_display::type(juce::Font::getDefaultMonospacedFontName(),
                                              size, juce::Font::plain)));
        g.drawFittedText(value, x, y, width, height, juce::Justification::centredLeft, 1);
    };
    const auto panel = [&](int x, int y, int width, int height, juce::Colour fill) {
        g.setColour(fill);
        g.fillRect(x, y, width, height);
        g.setColour(border);
        g.drawRect(x, y, width, height);
    };

    g.fillAll(faceplate);
    panel(5, 5, 310, 42, screen);
    text("XLAND!", 11, 8, 109, 21, 19.f, green);
    text("FOUR-PART PERFORMANCE", 114, 9, 190, 15, 10.f, green);
    text("SEQ " + juce::String(activePattern.load() + 1), 11, 29, 102, 13, 10.f, muted);
    text(assignment ? presetName(Instrument::XLand, size_t(assignment->presetIndex)) : "SD FACTORY BANK",
         114, 28, 192, 14, 10.f, muted);

    if (mode == 3 || mode == 4) {
        const int selected = instrumentPresetChoice.load();
        const int count = int(presetCount(Instrument::XLand));
        const int first = std::clamp(selected - 3, 0, count - 7);
        for (int row = 0; row < 7; ++row) {
            const int preset = first + row, y = 52 + row * 20;
            panel(8, y, 304, 18, preset == selected ? juce::Colour(0xff3a5634) : screen);
            text(juce::String(preset + 1).paddedLeft('0', 3), 14, y, 36, 18, 10.f, muted);
            text(presetName(Instrument::XLand, size_t(preset)), 51, y, 202, 18, 11.f, green);
            text(presetCategory(Instrument::XLand, size_t(preset)), 255, y, 54, 18, 8.f, muted);
        }
        text(xlandStatus.isEmpty() ? "WHEEL SELECT     +/-  STEP" : xlandStatus, 10, 196, 300, 15, 10.f, ink);
        text("B1 BACK             PUSH / B3 LOAD", 10, 217, 303, 16, 10.f, ink);
        return;
    }
    if (!assignment) return;

    const int selected = std::clamp(instrumentParameter.load() / 3, 0, 3);
    const auto& controls = assignment->controls;
    for (int i = 0; i < 4; ++i) {
        const int y = 52 + i * 33;
        const auto* layer = assignment->xland ? &assignment->xland->layers[size_t(i)] : nullptr;
        const auto* values = controls.data() + 3 * i;
        panel(8, y, 304, 29, i == selected ? juce::Colour(0xffdae2c7) : faceplate);
        panel(12, y + 4, 107, 21, screen);
        const auto letter = juce::String::charToString(juce::juce_wchar('A' + i));
        text(letter, 17, y + 4, 13, 21, 12.f, green);
        text(layer && layer->enabled ? juce::String(layer->name) : juce::String("OFF"),
             33, y + 4, 83, 21, 9.f, layer && layer->enabled ? green : muted);
        text("LVL " + juce::String(juce::roundToInt(values[0] * 100)), 126, y, 61, 29, 10.f, ink);
        text("PAN " + juce::String(juce::roundToInt(200 * values[1] - 100)), 187, y, 60, 29, 10.f, ink);
        text("TONE " + juce::String(juce::roundToInt(values[2] * 100)), 249, y, 62, 29, 10.f, ink);
    }
    const auto status = !xlandStatus.isEmpty() ? xlandStatus : !assignment->xland ? "XLAND LIBRARY UNAVAILABLE" :
        "K1 LEVEL   K2 PAN   K3 TONE  /  OUT " + juce::String(juce::roundToInt(controls[outputControl] * 100));
    text(status, 10, 190, 303, 22, 10.f, ink);
    text("B1 BACK   B2 FACTORY   SHIFT+B3 USER", 10, 217, 303, 16, 10.f, ink);
}
