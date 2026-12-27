// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/external_knob_fx.h"
#include "opensampl/plugin_uid.h"
#include "opensampl/samplos_performance_api.h"
#include "runtime/app.h"
#include "opensampl/mpc_vst2_abi.h"
#include "opensampl/plugin_insert_panel.h"
#include "opensampl/plugin_editor_graphics.h"
#include "opensampl/shared_fx_selection.h"
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <iomanip>
#include <istream>
#include <mutex>
#include <ostream>
#if defined(__linux__)
#include <cstdlib>
#include <sys/statvfs.h>
#endif

namespace opensampl_knob_fx {
namespace {
constexpr size_t maxChunkBytes = SAMPLOS_MAX_PERFORMANCE_CHUNK_BYTES;
constexpr size_t maxProjectChunkBytes = 32u * 1024u * 1024u;

std::vector<uint8_t> copyChunk(AEffect* effect) {
    if (!effect || !(effect->flags & effFlagsProgramChunks)) return {};
    void* data = nullptr;
    const auto size = effect->dispatcher(effect, effGetChunk, 0, 0, &data, 0);
    if (size <= 0 || size > VstIntPtr(maxChunkBytes) || !data) return {};
    const auto* bytes = static_cast<const uint8_t*>(data);
    return {bytes, bytes + size};
}

// External inserts use the existing serialized per-slot EQ storage, which is
// otherwise idle for their type. The marker distinguishes older project rows
// that contain leftover EQ values from rows with explicit plugin settings.
constexpr float mappedInsertMarker = .78125f;
constexpr int64_t stutterzId = externalBase + 0x5374747a; // 'Sttz'
constexpr int stutterzMixParameter = 5;

struct MappedKnob {
    int index = -1;
    juce::String label;
    float initial = 0.f;
};

struct HostContext {
    int rate, blockSize;
    VstTimeInfo time {};
    bool rendering = false;
};

thread_local HostContext* host = nullptr;
thread_local ExternalFx::EffectTransport effectTransport;

class HostCall {
public:
    explicit HostCall(HostContext& context) : previous(host) { host = &context; }
    ~HostCall() { host = previous; }

private:
    HostContext* previous;
};

VstIntPtr callback(AEffect*, VstInt32 opcode, VstInt32 index, VstIntPtr value, void* ptr, float) {
    switch (opcode) {
        case audioMasterVersion: return 2400;
        case audioMasterGetSampleRate: return host ? host->rate : 0;
        case audioMasterGetBlockSize: return host ? host->blockSize : 0;
        case audioMasterGetCurrentProcessLevel: return host && host->rendering ? 2 : 1;
        case audioMasterGetTime: return host ? reinterpret_cast<VstIntPtr>(&host->time) : 0;
        case audioMasterVendorSpecific:
            if (uint32_t(index) == SAMPLOS_ARRANGEMENT_QUERY && ptr &&
                value >= VstIntPtr(sizeof(SamplOSArrangementV2)) && host && host->rendering &&
                effectTransport.arrangementEnd >= 0) {
                const SamplOSArrangementV2 info {sizeof(info), SAMPLOS_ARRANGEMENT_API_V2, 1024, 1,
                    effectTransport.arrangementEnd, effectTransport.arrangerCursor};
                std::memcpy(ptr, &info, sizeof(info));
                return 1;
            }
            return 0;
        case audioMasterGetVendorString:
        case audioMasterGetProductString:
            if (ptr) std::strcpy(static_cast<char*>(ptr), "SamplOS");
            return ptr != nullptr;
        case audioMasterCanDo:
            return ptr && std::strcmp(static_cast<const char*>(ptr), "sendVstTimeInfo") == 0 ? 1 : 0;
        default: return 0;
    }
}

struct StagedBundle {
    juce::File directory;

    ~StagedBundle() {
        if (directory.isDirectory()) directory.deleteRecursively();
    }

    juce::File executable(const juce::File& bundle, const juce::File& binary) {
#if defined(__linux__)
        struct statvfs mount {};
        if (::statvfs(binary.getFullPathName().toRawUTF8(), &mount) == 0 && (mount.f_flag & ST_NOEXEC)) {
            // The MPC mounts its card noexec. Map code from private RAM and keep the
            // SDK's relative paths to the manifest and read-only resources intact.
            char name[] = "/run/samplos-fx-XXXXXX";
            if (!::mkdtemp(name)) return {};
            directory = juce::File(name);
            const auto stagedBundle = directory.getChildFile(bundle.getFileName());
            const auto stagedBinary = stagedBundle.getChildFile(binary.getRelativePathFrom(bundle));
            if (!stagedBinary.getParentDirectory().createDirectory().wasOk() || !binary.copyFileTo(stagedBinary))
                return {};
            for (auto source = binary, staged = stagedBinary; source != bundle;
                 source = source.getParentDirectory(), staged = staged.getParentDirectory()) {
                for (const auto& asset : source.getParentDirectory().findChildFiles(
                         juce::File::findFilesAndDirectories, false)) {
                    if (asset != source && !asset.isSymbolicLink() &&
                        !asset.createSymbolicLink(staged.getSiblingFile(asset.getFileName()), false)) return {};
                }
            }
            return stagedBinary;
        }
#else
        (void) bundle;
#endif
        return binary;
    }
};

}

struct ExternalFx::Plugin {
    using Entry = AEffect* (*)(audioMasterCallback);
    struct Instance {
        enum class MixMode { Insert, Knob, StutterzFullWet };

        AEffect* effect = nullptr;
        HostContext context {};
        bool prepared = false;
        float wet = 0.f;
        float captureFade = 0.f;
        int quietCaptureFrames = 0;
        bool captureAudible = false;
        enum class CaptureRequest { Idle, Armed, Pending };
        CaptureRequest captureRequest = CaptureRequest::Idle;
        std::array<int, 2> retriggerParameters {{-1, -1}};
        std::vector<float> left, right;
        std::array<float, 6> appliedParameters {};
        bool parametersApplied = false;

        ~Instance() {
            if (!effect) return;
            HostCall call(context);
            if (prepared) {
                dispatch(effStopProcess);
                dispatch(effMainsChanged, 0);
            }
            dispatch(effClose);
        }

        void dispatch(int opcode, VstIntPtr value = 0, float option = 0.f) {
            effect->dispatcher(effect, opcode, 0, value, nullptr, option);
        }

        bool open(AEffect* (*entry)(audioMasterCallback), uint32_t uid, int rate, int frames, bool synth = false) {
            context = {rate, frames};
            context.time.sampleRate = rate;
            HostCall call(context);
            auto* candidate = entry(callback);
            if (!candidate || candidate->magic != kEffectMagic || !candidate->dispatcher) return false;
            effect = candidate;
            if (uint32_t(effect->uniqueID) != uid || !effect->processReplacing ||
                bool(effect->flags & effFlagsIsSynth) != synth || effect->numInputs != (synth ? 0 : 2) ||
                (effect->numOutputs != 1 && effect->numOutputs != 2)) return false;
            dispatch(effSetSampleRate, 0, float(rate));
            dispatch(effSetBlockSize, frames);
            dispatch(effOpen);
            if (effect->numPrograms > 0) dispatch(effSetProgram, 0);
            left.resize(size_t(frames));
            right.resize(size_t(frames));
            dispatch(effMainsChanged, 1);
            dispatch(effStartProcess);
            prepared = true;
            return true;
        }

        void applyParameters(const std::array<MappedKnob, 6>& mapping,
                             const InsertParameters& parameters) noexcept {
            if (!parameters.edited && !parametersApplied) return;
            HostCall call(context);
            for (size_t i = 0; i < mapping.size(); ++i) {
                const auto& knob = mapping[i];
                if (knob.index < 0) continue;
                const float value = parameters.edited ? parameters.values[i] : knob.initial;
                if ((!parametersApplied && value != knob.initial) ||
                    (parametersApplied && value != appliedParameters[i]))
                    effect->setParameter(effect, knob.index, value);
                appliedParameters[i] = value;
            }
            parametersApplied = parameters.edited;
        }

        void retriggerOnEngage(const float* leftInput, const float* rightInput, int frames, float amount) noexcept {
            if (retriggerParameters.front() < 0) return;
            if (amount <= 2.f / 127.f) {
                captureRequest = CaptureRequest::Armed;
                return;
            }
            if (amount < 8.f / 127.f) return;
            if (captureRequest == CaptureRequest::Armed) captureRequest = CaptureRequest::Pending;
            if (captureRequest != CaptureRequest::Pending) return;
            for (int frame = 0; frame < frames; ++frame) {
                const float peak = std::max(std::abs(leftInput[frame]), std::abs(rightInput[frame]));
                if (!std::isfinite(peak) || peak <= .0005f) continue;
                // Stutterz treats a change in either direction as one trigger.
                for (const int parameter : retriggerParameters) {
                    const float previous = effect->getParameter(effect, parameter);
                    effect->setParameter(effect, parameter, previous < .5f ? 1.f : 0.f);
                }
                captureRequest = CaptureRequest::Idle;
                return;
            }
        }

        void render(float* dryL, float* dryR, int frames, float amount, float tempo, bool playing,
                    MixMode mode = MixMode::Insert) noexcept {
            const bool fullyDry = amount == 0.f && wet == 0.f;
            if (frames <= 0 || frames > context.blockSize || (fullyDry && mode == MixMode::Insert)) return;
            std::copy_n(dryL, frames, left.data());
            std::copy_n(dryR, frames, right.data());
            float* audio[] {left.data(), right.data()};
            context.time.tempo = tempo;
            context.time.flags = kVstTempoValid | (playing ? kVstTransportPlaying : 0);
            if (effectTransport.valid) {
                context.time.tempo = effectTransport.tempo;
                context.time.ppqPos = effectTransport.ppq;
                context.time.barStartPos = effectTransport.barStart;
                context.time.timeSigNumerator = effectTransport.numerator;
                context.time.timeSigDenominator = effectTransport.denominator;
                context.time.flags = kVstTempoValid | kVstPpqPosValid | kVstBarsValid | kVstTimeSigValid;
                if (effectTransport.playing) context.time.flags |= kVstTransportPlaying;
                if (effectTransport.looping) {
                    context.time.cycleStartPos = effectTransport.loopStart;
                    context.time.cycleEndPos = effectTransport.loopEnd;
                    context.time.flags |= kVstCyclePosValid | kVstTransportCycleActive;
                }
            }
            {
                HostCall call(context);
                context.rendering = true;
                retriggerOnEngage(dryL, dryR, frames, amount);
                effect->processReplacing(effect, audio, audio, frames);
                context.rendering = false;
            }
            context.time.samplePos += frames;

            const bool protectCapture = mode == MixMode::StutterzFullWet;
            if (protectCapture) {
                const auto audible = [frames](const auto& channel) {
                    return std::any_of(channel.begin(), channel.begin() + frames, [](float sample) {
                        return std::isfinite(sample) && std::abs(sample) > 1.e-5f;
                    });
                };
                // Keep short breaks in the stutter. Return to dry if the
                // plugin keeps returning silence while it waits for a capture.
                if (audible(left) || (effect->numOutputs == 2 && audible(right))) {
                    captureAudible = true;
                    quietCaptureFrames = 0;
                } else if (captureAudible) {
                    quietCaptureFrames += frames;
                    if (quietCaptureFrames >= context.rate / 20) captureAudible = false;
                }
            } else {
                captureAudible = false;
                quietCaptureFrames = 0;
                captureFade = 0.f;
            }
            const float captureTarget = captureAudible ? 1.f : 0.f;
            if (fullyDry) {
                captureFade = captureTarget;
                return;
            }

            const float slew = 200.f / float(context.rate);
            for (int frame = 0; frame < frames; ++frame) {
                wet += (amount - wet) * slew;
                if (protectCapture) captureFade += (captureTarget - captureFade) * slew;
                const float mix = protectCapture ? wet * captureFade : wet;
                const float l = left[size_t(frame)];
                const float r = (effect->numOutputs == 1 ? left : right)[size_t(frame)];
                if (std::isfinite(l) && std::isfinite(r)) {
                    dryL[frame] += (std::clamp(l, -8.f, 8.f) - dryL[frame]) * mix;
                    dryR[frame] += (std::clamp(r, -8.f, 8.f) - dryR[frame]) * mix;
                }
            }
            if (amount == 0.f && wet < 0.0001f) wet = 0.f;
        }
    };

    int64_t id = 0;
    struct InstrumentPreset {
        juce::String name;
        std::array<float, instrumentParameters> values {};
    };
    std::array<MappedKnob, 6> mapping {};
    bool mappedControls = false;
    int stutterzMixSlot = -1;

    bool usesMappedInsertControls() const noexcept {
        return mappedControls && !editor && !performance && !panel.background.isValid();
    }
    std::vector<juce::String> parameters;
    std::vector<InstrumentPreset> presets;
    juce::String name, shortName;
    PluginInsertPanel panel;
    StagedBundle staged;
    juce::DynamicLibrary library;
    Entry entry = nullptr;
    const SamplOSEditorV1* editor = nullptr;
    const SamplOSPerformanceV1* performance = nullptr;
    mutable std::array<Instance, knobCount> instances;
    mutable std::array<std::unique_ptr<InstrumentVoice>, 12> voices;
    mutable std::mutex editorMutex;
    mutable std::unique_ptr<InstrumentVoice> instrumentEditor;
};

struct ExternalFx::InstrumentVoice : Plugin::Instance {
    // One display-safe snapshot: sequence + 1, MIDI note, then peak level.
    std::atomic<uint32_t> activity {0};
    int sequence = -1;
    unsigned activityFrames = 0;
    float activityPeak = 0;
    bool busy = false, released = false;
    int note = 0, quiet = 0, releaseFrames = 0;

    void midi(int status, int key, int velocity) noexcept {
        VstMidiEvent event {};
        event.type = kVstMidiType;
        event.byteSize = sizeof event;
        event.midiData[0] = char(status);
        event.midiData[1] = char(key);
        event.midiData[2] = char(velocity);
        VstEvents events {};
        events.numEvents = 1;
        events.events[0] = reinterpret_cast<VstEvent*>(&event);
        HostCall call(context);
        effect->dispatcher(effect, effProcessEvents, 0, 0, &events, 0.f);
    }
};

struct ExternalFx::RackState {
    RackTypes types {};
    const EffectCatalog* catalog = nullptr;
    bool hasPerformance = false;
    std::array<std::array<std::shared_ptr<Plugin::Instance>, opensampl_input_fx::inputSlots>, rackCount> instances;
};

ExternalFx::ExternalFx() = default;
ExternalFx::~ExternalFx() = default;

void ExternalFx::scan(const juce::File& storageRoot, int rate, int frames) {
    sampleRate = rate;
    blockSize = frames;
    scanPlugins(storageRoot, true);
}

size_t ExternalFx::refreshEffects(const juce::File& storageRoot) {
    return scanPlugins(storageRoot, false);
}

size_t ExternalFx::scanPlugins(const juce::File& storageRoot, bool includeInstruments) {
    const auto root = storageRoot.getChildFile("VST2 Plugins");
    if (!root.isDirectory() || root.isSymbolicLink()) return 0;
    const auto previousCount = ownedEffects.size();
    const auto rate = sampleRate;
    const auto frames = blockSize;
    auto folders = root.findChildFiles(juce::File::findDirectories, false);
    std::sort(folders.begin(), folders.end(), [](const auto& a, const auto& b) {
        return a.getFileName() < b.getFileName();
    });
    constexpr size_t maxPlugins = 64;
    for (const auto& folder : folders) {

        const auto manifest = folder.getChildFile("plugin.json");
        if (folder.isSymbolicLink() || manifest.isSymbolicLink() || !manifest.existsAsFile() ||
            manifest.getSize() > 65536) continue;
        const auto json = juce::JSON::parse(manifest);
        if (!json.isObject()) continue;
        const auto kind = json.getProperty("kind", "instrument").toString();
        const auto isInstrument = json.getProperty("isInstrument", {});
        const bool synth = isInstrument.isBool() ? bool(isInstrument) : kind.equalsIgnoreCase("instrument");
        if (!isInstrument.isBool() && !synth && !kind.equalsIgnoreCase("effect")) continue;
        if (synth && !includeInstruments) continue;
        auto& catalog = synth ? instruments : ownedEffects;
        if (catalog.size() >= (synth ? 16 : maxPlugins)) continue;
        const auto uidText = opensampl_plugins::normalizeUid(json.getProperty("uid", {}).toString()).toStdString();
        if (uidText.size() != 4 || !std::all_of(uidText.begin(), uidText.end(), [](unsigned char ch) {
            return ch >= 33 && ch <= 126;
        })) continue;
        uint32_t uid = 0;
        for (unsigned char ch : uidText) uid = (uid << 8) | ch;
        const int64_t id = externalBase + uid;
        if (std::any_of(catalog.begin(), catalog.end(), [id](const auto& plugin) {
            return plugin->id == id;
        })) continue;
        const auto name = json.getProperty("name", {}).toString().trim();
        const auto* properties = json.getDynamicObject();
        const auto path = json.getProperty(properties->hasProperty("file64") || properties->hasProperty("file32")
                                            ? "file64" : "file", {}).toString();
        if (name.isEmpty() || path.isEmpty() || juce::File::isAbsolutePath(path)) continue;
        const auto binary = folder.getChildFile(path);
        if (!binary.isAChildOf(folder) || !binary.existsAsFile()) continue;
        bool linked = false;
        for (auto part = binary; part != folder; part = part.getParentDirectory())
            linked |= part.isSymbolicLink();
        if (linked) continue;

        auto plugin = std::make_unique<Plugin>();
        plugin->id = id;
        plugin->name = name;
        plugin->shortName = json.getProperty("shortName", {}).toString().trim().substring(0, 12);
        if (plugin->shortName.isEmpty()) plugin->shortName = name.substring(0, 12);
        const auto executable = plugin->staged.executable(folder, binary);
        if (!executable.existsAsFile() || !plugin->library.open(executable.getFullPathName())) {
            std::fprintf(stderr, "SamplOS FX: could not open %s\n", name.toRawUTF8());
            continue;
        }
        plugin->entry = reinterpret_cast<Plugin::Entry>(plugin->library.getFunction("VSTPluginMain"));
        if (const auto query = reinterpret_cast<SamplOSQueryEditor>(
                plugin->library.getFunction(SAMPLOS_EDITOR_QUERY_SYMBOL))) {
            const auto* editor = query(SAMPLOS_EDITOR_API_V1);
            if (editor && editor->size >= offsetof(SamplOSEditorV1, control) &&
                editor->version == SAMPLOS_EDITOR_API_V1 && editor->render)
                plugin->editor = editor;
        }
        if (!synth) {
            const auto query = reinterpret_cast<SamplOSQueryPerformance>(
                plugin->library.getFunction(SAMPLOS_PERFORMANCE_QUERY_SYMBOL));
            if (query) {
                const auto* api = query(SAMPLOS_PERFORMANCE_API_V1);
                if (api && api->size >= sizeof(*api) &&
                    api->version == SAMPLOS_PERFORMANCE_API_V1 && api->event)
                    plugin->performance = api;
            }
        }
        if (synth) {
            if (!plugin->entry || !std::all_of(plugin->voices.begin(), plugin->voices.end(), [&](auto& voice) {
                voice = std::make_unique<InstrumentVoice>();
                return voice->open(plugin->entry, uid, rate, frames, true);
            })) continue;
            auto* effect = plugin->voices.front()->effect;
            const int params = effect->getParameter && effect->setParameter
                ? std::clamp(effect->numParams, 0, int(instrumentParameters)) : 0;
            HostCall call(plugin->voices.front()->context);
            for (int index = 0; index < params; ++index) {
                char label[256] {};
                effect->dispatcher(effect, effGetParamName, index, 0, label, 0.f);
                label[sizeof(label) - 1] = 0;
                plugin->parameters.emplace_back(juce::String::fromUTF8(label));
            }
            const int count = std::clamp(effect->numPrograms, 1, 128);
            for (int index = 0; index < count; ++index) {
                auto& preset = plugin->presets.emplace_back();
                char label[256] {};
                if (effect->numPrograms > 0) {
                    effect->dispatcher(effect, effSetProgram, 0, index, nullptr, 0.f);
                    effect->dispatcher(effect, effGetProgramName, 0, 0, label, 0.f);
                }
                label[sizeof(label) - 1] = 0;
                preset.name = *label ? juce::String::fromUTF8(label) : "Preset " + juce::String(index + 1);
                for (int param = 0; param < params; ++param) {
                    const float value = effect->getParameter(effect, param);
                    preset.values[size_t(param)] = std::isfinite(value) ? std::clamp(value, 0.f, 1.f) : 0.f;
                }
            }
            if (effect->numPrograms > 0) effect->dispatcher(effect, effSetProgram, 0, 0, nullptr, 0.f);
            if (plugin->editor) {
                auto editor = std::make_unique<InstrumentVoice>();
                if (editor->open(plugin->entry, uid, rate, frames, true))
                    plugin->instrumentEditor = std::move(editor);
            }
            std::fprintf(stderr, "SamplOS instrument: loaded %s\n", name.toRawUTF8());
            catalog.push_back(std::move(plugin));
            continue;
        }
        if (!plugin->entry || !std::all_of(plugin->instances.begin(), plugin->instances.end(), [&](auto& instance) {
            return instance.open(plugin->entry, uid, rate, frames);
        })) {
            std::fprintf(stderr, "SamplOS FX: incompatible effect %s\n", name.toRawUTF8());
            continue;
        }
        plugin->panel = PluginInsertPanel::load(folder);
        auto& probe = plugin->instances.front();
        auto* effect = probe.effect;
        if (effect->getParameter && effect->setParameter) {
            const auto primary = json.getProperty("knobs", {});
            const auto shifted = json.getProperty("shiftKnobs", {});
            const bool implicit = !properties->hasProperty("knobs") && !properties->hasProperty("shiftKnobs");
            HostCall call(probe.context);
            for (size_t i = 0; i < plugin->mapping.size(); ++i) {
                const auto* bank = (i < 3 ? primary : shifted).getArray();
                const int slot = int(i % 3);
                const auto item = bank && slot < bank->size() ? (*bank)[slot] : juce::var{};
                const auto parameter = item.getProperty("parameter", {});
                const int index = implicit ? int(i) : parameter.isInt() ? int(parameter) : -1;
                if (index < 0 || index >= effect->numParams) continue;
                auto& knob = plugin->mapping[i];
                knob.index = index;
                knob.label = item.getProperty("label", {}).toString().trim().substring(0, 24);
                if (knob.label.isEmpty()) {
                    char name[256] {};
                    effect->dispatcher(effect, effGetParamName, index, 0, name, 0.f);
                    name[sizeof(name) - 1] = 0;
                    knob.label = juce::String::fromUTF8(name).trim().substring(0, 24);
                    if (knob.label.isEmpty()) knob.label = "Param " + juce::String(index + 1);
                }
                const float initial = effect->getParameter(effect, index);
                knob.initial = std::isfinite(initial) ? std::clamp(initial, 0.f, 1.f) : 0.f;
                plugin->mappedControls = true;
                if (id == stutterzId && index == stutterzMixParameter)
                    plugin->stutterzMixSlot = int(i);
            }
        }
        if (id == stutterzId && effect->getParameter && effect->setParameter) {
            std::array<int, 2> retriggers {{-1, -1}};
            HostCall call(probe.context);
            for (int index = 0; index < std::min(effect->numParams, 128); ++index) {
                char label[256] {};
                effect->dispatcher(effect, effGetParamName, index, 0, label, 0.f);
                label[sizeof(label) - 1] = 0;
                if (std::strcmp(label, "Retrig G") == 0) retriggers[0] = index;
                if (std::strcmp(label, "Retrig F") == 0) retriggers[1] = index;
            }
            if (retriggers[0] >= 0 && retriggers[1] >= 0)
                for (auto& instance : plugin->instances) instance.retriggerParameters = retriggers;
        }
        std::fprintf(stderr, "SamplOS FX: loaded %s\n", name.toRawUTF8());
        catalog.push_back(std::move(plugin));
    }
    const auto byName = [](const auto& a, const auto& b) {
        return a->name.compareIgnoreCase(b->name) < 0;
    };
    if (includeInstruments) std::stable_sort(instruments.begin(), instruments.end(), byName);
    if (ownedEffects.size() != previousCount) {
        auto next = std::make_unique<EffectCatalog>();
        next->reserve(ownedEffects.size());
        for (const auto& plugin : ownedEffects) next->push_back(plugin.get());
        std::stable_sort(next->begin(), next->end(), byName);
        const auto* view = next.get();
        effectViews.push_back(std::move(next));
        publishedEffects.store(view, std::memory_order_release);
    }
    return ownedEffects.size() - previousCount;
}

const ExternalFx::EffectCatalog& ExternalFx::effects() const noexcept {
    return *publishedEffects.load(std::memory_order_acquire);
}

const ExternalFx::Plugin* ExternalFx::find(int64_t effect) const noexcept {
    if (effect < externalBase) return nullptr;
    for (const auto* plugin : effects())
        if (plugin->id == effect) return plugin;
    return nullptr;
}

int64_t ExternalFx::step(int64_t effect, int delta) const {
    const auto& plugins = effects();
    const int count = Count + int(plugins.size());
    int index = effect < Count ? int(effect) : Off;
    for (size_t i = 0; i < plugins.size(); ++i)
        if (plugins[i]->id == effect) index = Count + int(i);
    index = (index + delta % count + count) % count;
    return index < Count ? index : plugins[size_t(index - Count)]->id;
}

juce::String ExternalFx::name(int64_t effect) const {
    if (effect >= Off && effect < Count) return names[effect];
    if (const auto* plugin = find(effect)) return plugin->shortName;
    return "Missing FX";
}

bool ExternalFx::active(const std::array<Setting, knobCount>& settings) const noexcept {
    return std::any_of(settings.begin(), settings.end(), [&](const auto& setting) {
        return setting.target == master && find(setting.effect);
    });
}

void ExternalFx::process(const std::array<Setting, knobCount>& settings,
                         const std::array<KnobParameters, knobCount>& storage,
                         float* left, float* right, int frames, float tempo,
                         bool playing) noexcept {
    for (size_t i = 0; i < settings.size(); ++i) {
        if (settings[i].target != master) continue;
        const auto* plugin = find(settings[i].effect);
        if (!plugin) continue;
        auto& instance = plugin->instances[i];
        auto mode = Plugin::Instance::MixMode::Knob;
        if (plugin->mappedControls) {
            const auto parameters = storage[i].read(settings[i].effect);
            instance.applyParameters(plugin->mapping, parameters);
            if (plugin->stutterzMixSlot >= 0) {
                const auto slot = size_t(plugin->stutterzMixSlot);
                const float mix = parameters.edited ? parameters.values[slot] : plugin->mapping[slot].initial;
                if (mix >= 1.f) mode = Plugin::Instance::MixMode::StutterzFullWet;
            }
        }
        // Capture and onset detection need to keep receiving input while the mix is dry.
        instance.render(left, right, frames, settings[i].amount / 127.f, tempo, playing, mode);
    }
}

void ExternalFx::prepareRacks(const RackTypes& types, unsigned stopGeneration) {
    // Reclaim snapshots on the service thread after all audio callbacks have released them.
    retiredRacks.erase(std::remove_if(retiredRacks.begin(), retiredRacks.end(), [](const auto& retired) {
        return retired.use_count() == 1;
    }), retiredRacks.end());
    const auto previous = std::atomic_load(&publishedRacks);
    std::lock_guard<std::mutex> chunkLock(chunkMutex);
    const bool reset = preparedStopGeneration != stopGeneration || replaceChunks;
    const auto* catalog = &effects();
    if (previous && previous->types == types && previous->catalog == catalog && !reset) return;
    preparedStopGeneration = stopGeneration;
    auto next = std::make_shared<RackState>();
    next->types = types;
    next->catalog = catalog;
    for (size_t track = 0; track < types.size(); ++track)
        for (size_t slot = 0; slot < types[track].size(); ++slot) {
            const int type = types[track][slot];
            if (!type) continue;
            auto& instance = next->instances[track][slot];
            const auto* plugin = find(externalBase + type);
            if (!plugin) continue;
            if ((!reset || (plugin->performance && !replaceChunks)) &&
                previous && previous->types[track][slot] == type && previous->instances[track][slot]) {
                instance = previous->instances[track][slot];
            } else {
                auto prepared = std::make_shared<Plugin::Instance>();
                if (!prepared->open(plugin->entry, uint32_t(type), sampleRate, blockSize)) continue;
                if (plugin->performance) {
                    std::vector<uint8_t> bytes;
                    if (replaceChunks) {
                        const auto found = std::find_if(pendingChunks.begin(), pendingChunks.end(),
                            [&](const SavedChunk& c) { return c.rack == track && c.slot == slot && c.type == type; });
                        if (found != pendingChunks.end()) bytes = found->bytes;
                    } else if (previous && previous->types[track][slot] == type && previous->instances[track][slot]) {
                        bytes = copyChunk(previous->instances[track][slot]->effect);
                    }
                    if (!bytes.empty())
                        prepared->effect->dispatcher(prepared->effect, effSetChunk, 0,
                                                     VstIntPtr(bytes.size()), bytes.data(), 0);
                }
                instance = std::move(prepared);
            }
            next->hasPerformance |= instance && plugin->performance;
        }
    replaceChunks = false;
    pendingChunks.clear();
    if (previous) retiredRacks.push_back(previous);
    std::atomic_store(&publishedRacks, std::shared_ptr<const RackState>(std::move(next)));
}

bool ExternalFx::writePerformanceState(std::ostream& out) {
    const std::lock_guard<std::mutex> lock(chunkMutex);
    std::vector<SavedChunk> chunks;
    if (replaceChunks) {
        chunks = pendingChunks;
    } else if (const auto state = rackState()) {
        for (size_t rack = 0; rack < rackCount; ++rack)
            for (size_t slot = 0; slot < state->types[rack].size(); ++slot) {
                const int type = state->types[rack][slot];
                const auto* plugin = find(externalBase + type);
                const auto& instance = state->instances[rack][slot];
                if (!plugin || !plugin->performance || !instance) continue;
                auto bytes = copyChunk(instance->effect);
                if (!bytes.empty()) chunks.push_back({rack, slot, type, std::move(bytes)});
            }
    }
    size_t totalBytes=0;
    for (const auto& chunk : chunks)
        if ((totalBytes+=chunk.bytes.size())>maxProjectChunkBytes) return false;
    if (chunks.empty()) return true;
    constexpr char hex[] = "0123456789abcdef";
    out << "PERFORMANCE_INSERTS_V1 " << chunks.size() << '\n';
    for (const auto& chunk : chunks) {
        out << chunk.rack << ' ' << chunk.slot << ' ' << chunk.type << ' ';
        for (const uint8_t byte : chunk.bytes) out << hex[byte >> 4] << hex[byte & 15];
        out << '\n';
    }
    return bool(out);
}

bool ExternalFx::readPerformanceState(std::istream& in, std::vector<SavedChunk>& chunks) {
    constexpr auto slots = opensampl_input_fx::inputSlots;
    std::array<std::array<bool, slots>, rackCount> seen {};
    size_t count = 0, totalBytes = 0;
    if (!(in >> count) || count > rackCount * slots) return false;
    for (size_t i = 0; i < count; ++i) {
        SavedChunk chunk;
        std::string hex;
        if (!(in >> chunk.rack >> chunk.slot >> chunk.type >> std::setw(maxChunkBytes * 2 + 1) >> hex) ||
            chunk.rack >= rackCount || chunk.slot >= slots ||
            !externalInsertType(chunk.type) || seen[chunk.rack][chunk.slot] ||
            hex.empty() || hex.size() > maxChunkBytes * 2 || hex.size() % 2 != 0) return false;
        totalBytes += hex.size() / 2;
        if (totalBytes > maxProjectChunkBytes) return false;
        for (size_t j = 0; j < hex.size(); j += 2) {
            const auto digit = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                return -1;
            };
            const int hi = digit(hex[j]), low = digit(hex[j + 1]);
            if (hi < 0 || low < 0) return false;
            chunk.bytes.push_back(uint8_t((hi << 4) | low));
        }
        seen[chunk.rack][chunk.slot] = true;
        chunks.push_back(std::move(chunk));
    }
    return true;
}

void ExternalFx::restorePerformanceState(std::vector<SavedChunk> chunks) {
    const std::lock_guard<std::mutex> lock(chunkMutex);
    pendingChunks = std::move(chunks);
    replaceChunks = true;
}

std::shared_ptr<const ExternalFx::RackState> ExternalFx::rackState() const {
    return std::atomic_load(&publishedRacks);
}

bool ExternalFx::hasPerformanceRacks(const RackState* state) noexcept {
    return state && state->hasPerformance;
}

opensampl_input_fx::ExternalFrameInsert ExternalFx::rackInsert(
    const RackState* state, size_t track, size_t slot, int type,
    const InsertParameters* parameters) const noexcept {
    if (!state || !type || track >= rackCount || slot >= opensampl_input_fx::inputSlots ||
        type != state->types[track][slot] || !state->instances[track][slot]) return {};
    auto* instance = state->instances[track][slot].get();
    if (parameters)
        if (const auto* plugin = find(externalBase + type); plugin && plugin->usesMappedInsertControls())
            instance->applyParameters(plugin->mapping, *parameters);
    return {instance,
        [](void* context, float& left, float& right, float mix, float tempo, bool playing) noexcept {
            static_cast<Plugin::Instance*>(context)->render(&left, &right, 1, mix, tempo, playing);
        }};
}

int ExternalFx::stepInsert(int type, int delta, int builtIns) const {
    const auto& plugins = effects();
    const int count = builtIns + int(plugins.size());
    int index = externalInsertType(type) ? 0 : std::clamp(type, 0, builtIns - 1);
    if (externalInsertType(type))
        for (size_t i = 0; i < plugins.size(); ++i)
            if (plugins[i]->id == externalBase + type) index = builtIns + int(i);
    index = (index + delta % count + count) % count;
    return index < builtIns ? index : int(plugins[size_t(index - builtIns)]->id - externalBase);
}

int ExternalFx::insertAtPosition(int position) const {
    const auto& plugins = effects();
    constexpr int builtIns = opensampl_fx::arrangerEffectCount;
    const int index = std::clamp(position, 0, 127) * (builtIns + int(plugins.size()) - 1) / 127;
    return index < builtIns ? index : int(plugins[size_t(index - builtIns)]->id - externalBase);
}

juce::String ExternalFx::insertName(int type) const {
    if (const auto* plugin = find(externalBase + type)) return plugin->name;
    return "Missing FX";
}

ExternalFx::InsertParameters ExternalFx::KnobParameters::read(int64_t effect) const noexcept {
    InsertParameters parameters;
    if (effect < externalBase) return parameters;
    const auto uid = uint32_t(effect - externalBase);
    for (size_t i = 0; i < slots.size(); ++i) {
        const auto word = slots[i].load(std::memory_order_relaxed);
        if (word >> 32 != uid) return {};
        const auto bits = uint32_t(word);
        std::memcpy(&parameters.values[i], &bits, sizeof(bits));
    }
    parameters.edited = true;
    return parameters;
}

void ExternalFx::KnobParameters::store(int64_t effect, const InsertParameters& parameters) noexcept {
    for (size_t i = 0; i < slots.size(); ++i) {
        uint64_t word = 0;
        if (effect >= externalBase && parameters.edited) {
            uint32_t bits;
            std::memcpy(&bits, &parameters.values[i], sizeof(bits));
            word = (uint64_t(effect - externalBase) << 32) | bits;
        }
        slots[i].store(word, std::memory_order_relaxed);
    }
}

bool ExternalFx::hasKnobFxParameters(int64_t effect) const noexcept {
    const auto* plugin = find(effect);
    return plugin && plugin->mappedControls;
}

bool ExternalFx::knobFxParameterInfo(int64_t effect, size_t slot, juce::String& label, float& value) const {
    const auto* plugin = find(effect);
    if (!plugin || slot >= plugin->mapping.size()) return false;
    const auto& knob = plugin->mapping[slot];
    if (knob.index < 0) return false;
    label = knob.label;
    value = knob.initial;
    return true;
}

void ExternalFx::editKnobFxParameter(int64_t effect, KnobParameters& storage,
                                     const SurfaceInput& input, bool shift) const {
    auto parameters = storage.read(effect);
    if (editMappedKnob(effect, parameters, input, shift) && parameters.edited)
        storage.store(effect, parameters);
}

ExternalFx::InsertParameters ExternalFx::readInsertParameters(const InsertParameterStorage& storage) noexcept {
    InsertParameters parameters;
    parameters.edited = storage.back().load(std::memory_order_acquire) == mappedInsertMarker;
    if (parameters.edited)
        for (size_t i = 0; i < parameters.values.size(); ++i)
            parameters.values[i] = storage[i].load(std::memory_order_relaxed);
    return parameters;
}

ExternalFx::InsertParameters ExternalFx::readInsertParameters(const std::array<float, 20>& storage) noexcept {
    InsertParameters parameters;
    parameters.edited = storage.back() == mappedInsertMarker;
    if (parameters.edited)
        std::copy_n(storage.begin(), parameters.values.size(), parameters.values.begin());
    return parameters;
}

void ExternalFx::resetInsertParameters(InsertParameterStorage& storage) noexcept {
    storage.back().store(0.f, std::memory_order_release);
}

bool ExternalFx::handleMappedKnob(int type, InsertParameterStorage& storage,
                                  const SurfaceInput& input, bool shift) const {
    const auto* plugin = find(externalBase + type);
    if (!plugin || !plugin->usesMappedInsertControls()) return false;
    auto parameters = readInsertParameters(storage);
    if (!editMappedKnob(externalBase + type, parameters, input, shift)) return false;
    if (parameters.edited) {
        for (size_t i = 0; i < parameters.values.size(); ++i)
            storage[i].store(parameters.values[i], std::memory_order_relaxed);
        storage.back().store(mappedInsertMarker, std::memory_order_release);
    }
    return true;
}

bool ExternalFx::handleMappedKnob(int type, std::array<float, 20>& storage,
                                  const SurfaceInput& input, bool shift) const {
    const auto* plugin = find(externalBase + type);
    if (!plugin || !plugin->usesMappedInsertControls()) return false;
    auto parameters = readInsertParameters(storage);
    if (!editMappedKnob(externalBase + type, parameters, input, shift)) return false;
    if (parameters.edited) {
        std::copy(parameters.values.begin(), parameters.values.end(), storage.begin());
        storage.back() = mappedInsertMarker;
    }
    return true;
}

bool ExternalFx::editMappedKnob(int64_t effect, InsertParameters& parameters,
                                const SurfaceInput& input, bool shift) const {
    const auto* plugin = find(effect);
    if (!plugin || !plugin->mappedControls) return false;
    constexpr std::array controls {SurfaceControl::K1, SurfaceControl::K2, SurfaceControl::K3};
    for (size_t i = 0; i < controls.size(); ++i) {
        if (!is_control(input, controls[i])) continue;
        const int index = plugin->mapping[i + (shift ? 3 : 0)].index;
        if (index < 0) return true;
        const float value = std::clamp(int(input.value), 0, 127) / 127.f;
        for (size_t j = 0; j < plugin->mapping.size(); ++j) {
            const auto& knob = plugin->mapping[j];
            if (knob.index == index) parameters.values[j] = value;
            else if (!parameters.edited) parameters.values[j] = knob.initial;
        }
        parameters.edited = true;
        return true;
    }
    return false;
}

bool ExternalFx::drawMappedKnobs(juce::Graphics& g, int type, float mix, bool bypassed, bool shift,
                                  const InsertParameters& parameters) const {
    const auto* plugin = find(externalBase + type);
    if (!plugin || !plugin->usesMappedInsertControls()) return false;
    juce::Graphics::ScopedSaveState state(g);
    g.setColour(juce::Colour(0xff171d23));
    g.fillRoundedRectangle(10.f, 73.f, 300.f, 130.f, 6.f);
    const auto text = [&](const juce::String& value, int x, int y, int width, float size, juce::Colour colour,
                          juce::Justification alignment = juce::Justification::centredLeft) {
        g.setColour(colour);
        g.setFont(juce::Font(juce::FontOptions(size, juce::Font::bold)));
        g.drawFittedText(value, x, y, width, 18, alignment, 1);
    };
    const auto ink = juce::Colour(0xfff6ecd8), dim = juce::Colour(0xff9cacaf);
    const auto accent = juce::Colour(0xfff4bf66);
    text(plugin->name, 18, 88, 284, 16, ink);
    for (size_t i = 0; i < 3; ++i) {
        const size_t slot = i + (shift ? 3 : 0);
        const auto& knob = plugin->mapping[slot];
        const int x = 18 + 96 * int(i);
        text("K" + juce::String(int(i + 1)) + "  " + (knob.index >= 0 ? knob.label : "-"),
             x, 116, 89, 11, dim);
        if (knob.index < 0) continue;
        const float value = parameters.edited ? parameters.values[slot] : knob.initial;
        text(juce::String(juce::roundToInt(value * 100.f)) + "%", x, 138, 89, 14, accent);
    }
    text("FADER MIX " + juce::String(juce::roundToInt(mix * 100.f)) + "%", 18, 170, 112, 10, ink);
    if (std::any_of(plugin->mapping.begin() + 3, plugin->mapping.end(), [](const auto& knob) { return knob.index >= 0; }))
        text("SHIFT BANK", 130, 170, 65, 10, shift ? accent : dim);
    text(bypassed ? "B3 ENABLE" : "B3 BYPASS", 201, 170, 101, 10, ink, juce::Justification::centredRight);
    return true;
}

bool ExternalFx::drawInsertPanel(juce::Graphics& g, int type, float mix, float tempo, bool bypassed,
                                 size_t rack, size_t slot, const SamplOSArrangementFrameV2* arrangement) const {
    const auto* plugin = find(externalBase + type);
    if (plugin && plugin->editor) {
        const auto state = rackState();
        auto* effect = editorEffect(state.get(), type, rack, slot);
        if (effect) {
            juce::Graphics::ScopedSaveState saved(g);
            g.reduceClipRegion(0, 73, 320, 135);
            PluginEditorGraphics graphics(g);
            const SamplOSEditorFrameV1 frame {sizeof(SamplOSEditorFrameV1), bypassed, mix, float(tempo), {}, 0, 0};
            if (plugin->performance && arrangement) {
                auto extended = *arrangement;
                extended.base = frame;
                extended.base.size = sizeof(extended);
                plugin->editor->render(effect, &graphics.table, &extended.base);
            } else plugin->editor->render(effect, &graphics.table, &frame);
            return true;
        }
    }
    return plugin && plugin->panel.draw(g, mix, tempo, bypassed);
}

AEffect* ExternalFx::editorEffect(const RackState* state,
                                  int type, size_t rack, size_t slot) {
    if (slot >= opensampl_input_fx::inputSlots) return nullptr;
    if (rack == rackCount) rack = masterRack;
    if (!state || rack >= rackCount || state->types[rack][slot] != type) return nullptr;
    const auto& instance = state->instances[rack][slot];
    return instance ? instance->effect : nullptr;
}

bool ExternalFx::handleEditorControl(int type, size_t rack, size_t slot,
                                     const SurfaceInput& input, bool shift) const {
    uint32_t control = 0;
    if (is_control(input, SurfaceControl::K1)) control = SAMPLOS_CONTROL_K1;
    else if (is_control(input, SurfaceControl::K3)) control = SAMPLOS_CONTROL_K3;
    else if (is_control(input, SurfaceControl::Fader)) control = SAMPLOS_CONTROL_FADER;
    else if (is_control(input, SurfaceControl::Wheel) && input.delta != 0) control = SAMPLOS_CONTROL_ENCODER;
    else if (is_button(input, SurfaceButton::TopMiddle)) control = SAMPLOS_CONTROL_B2;
    if (!control) return false;

    const auto* plugin = find(externalBase + type);
    if (!plugin || !plugin->editor || plugin->editor->size < sizeof(SamplOSEditorV1) ||
        !plugin->editor->control) return false;
    const auto state = rackState();
    auto* effect = editorEffect(state.get(), type, rack, slot);
    if (!effect) return false;
    const SamplOSControlEventV1 event {
        sizeof(SamplOSControlEventV1), control, shift, input.pressed, input.value / 127.f, input.delta
    };
    return plugin->editor->control(effect, &event) != 0;
}

void ExternalFx::clearPerformanceFocus() {
    if (!performanceEffect) return;
    const SamplOSPerformanceEventV1 event {sizeof(event), SAMPLOS_PERF_FOCUS_LOST, 0, 0, 0, 0};
    performanceApi->event(performanceEffect, &event);
    performanceEffect = nullptr;
    performanceApi = nullptr;
    performanceHeldPads = 0;
    performanceRack.reset();
}

bool ExternalFx::consumeCapturedPadRelease(const SurfaceEvent& input) {
    if (input.pad < 0 || input.pad >= 16) return false;
    const auto kind = input.midi.status & 0xf0;
    const bool release = kind == 0x80 || (kind == 0x90 && input.midi.value == 0);
    const auto bit = uint16_t(1u << input.pad);
    if (!release || !(capturedPads & bit)) return false;
    capturedPads &= uint16_t(~bit);
    if (performanceEffect && (performanceHeldPads & bit)) {
        performanceHeldPads &= uint16_t(~bit);
        const SamplOSPerformanceEventV1 event {
            sizeof(event), SAMPLOS_PERF_PAD, 0, 0, uint32_t(input.pad), 0
        };
        performanceApi->event(performanceEffect, &event);
    }
    return true;
}

bool ExternalFx::handlePerformance(int type, size_t rack, size_t slot,
                                   const SurfaceEvent& input, bool shift) {
    if (input.syncing) return false;
    const auto* plugin = find(externalBase + type);
    const auto state = rackState();
    auto* effect = plugin && plugin->performance
        ? editorEffect(state.get(), type, rack, slot) : nullptr;
    if (effect != performanceEffect) {
        clearPerformanceFocus();
        if (effect) {
            performanceRack = state;
            performanceEffect = effect;
            performanceApi = plugin->performance;
            const SamplOSPerformanceEventV1 opened {sizeof(opened), SAMPLOS_PERF_FOCUS_OPEN, 0, 0, 0, 0};
            performanceApi->event(effect, &opened);
        }
    }
    if (!effect) return false;

    uint32_t control = 0;
    bool pressed = input.input.pressed;
    float value = input.input.value / 127.f;
    const auto kind = input.midi.status & 0xf0;
    const bool pad = input.pad >= 0 && input.pad < 16 && kind == 0x90 && input.midi.value;
    if (pad) {
        if (shift) return false;
        control = SAMPLOS_PERF_PAD;
        pressed = true;
        value = input.midi.value / 127.f;
    } else if (is_button(input.input, SurfaceButton::SampleRecord)) control = SAMPLOS_PERF_SAMPLE_RECORD;
    else if (is_button(input.input, SurfaceButton::WheelPush)) control = SAMPLOS_PERF_ENCODER_PRESS;
    else if (is_button(input.input, SurfaceButton::Erase)) control = SAMPLOS_PERF_ERASE;
    else if (is_control(input.input, SurfaceControl::K2) && !shift) control = SAMPLOS_PERF_K2;
    else if (is_button(input.input, SurfaceButton::Minus)) control = SAMPLOS_PERF_MINUS;
    else if (is_button(input.input, SurfaceButton::Plus)) control = SAMPLOS_PERF_PLUS;
    if (!control) return false;
    const SamplOSPerformanceEventV1 event {
        sizeof(event), control, pressed, shift, pad ? uint32_t(input.pad) : 0u, value
    };
    const bool consumed = performanceApi->event(effect, &event) != 0;
    if (pad && consumed) {
        const auto bit = uint16_t(1u << input.pad);
        capturedPads |= bit;
        performanceHeldPads |= bit;
    }
    return consumed;
}

bool ExternalFx::drawInstrumentPanel(juce::Graphics& g, uint32_t uid, int sequence, const float* values,
                                     const SamplOSEditorFrameV1& frame) const {
    const auto* plugin = findInstrument(uid);
    if (!plugin || !plugin->instrumentEditor) return false;
    // The editor uses a dedicated instance so display updates never touch audio voices.
    std::lock_guard<std::mutex> lock(plugin->editorMutex);
    auto* voice = plugin->instrumentEditor.get();
    syncInstrument(voice, nullptr, values);
    juce::Graphics::ScopedSaveState saved(g);
    g.reduceClipRegion(0, 39, 320, 169);
    PluginEditorGraphics graphics(g);
    SamplOSInstrumentActivityV1 extended{};
    extended.base = frame;
    extended.base.size = sizeof(extended);
    for (const auto& audioVoice : plugin->voices) {
        const uint32_t packed = audioVoice->activity.load(std::memory_order_relaxed);
        if (int(packed >> 15) != sequence + 1) continue;
        const auto note = (packed >> 8) & 127u;
        const auto level = uint8_t(packed & 255u);
        extended.note_level[note] = std::max(extended.note_level[note], level);
    }
    plugin->editor->render(voice->effect, &graphics.table, &extended.base);
    return true;
}

bool ExternalFx::instrumentHasActivity(uint32_t uid, int sequence) const noexcept {
    const auto* plugin = findInstrument(uid);
    if (!plugin || !plugin->instrumentEditor) return false;
    return std::any_of(plugin->voices.begin(), plugin->voices.end(), [sequence](const auto& voice) {
        const auto packed = voice->activity.load(std::memory_order_relaxed);
        return int(packed >> 15) == sequence + 1 && (packed & 255u) != 0;
    });
}

size_t ExternalFx::instrumentCount() const noexcept { return instruments.size(); }

uint32_t ExternalFx::instrumentId(size_t index) const noexcept {
    return index < instruments.size() ? uint32_t(instruments[index]->id - externalBase) : 0;
}

int ExternalFx::instrumentIndex(uint32_t uid) const noexcept {
    for (size_t index = 0; index < instruments.size(); ++index)
        if (instrumentId(index) == uid) return int(index);
    return -1;
}

const ExternalFx::Plugin* ExternalFx::findInstrument(uint32_t uid) const noexcept {
    const int index = instrumentIndex(uid);
    return index < 0 ? nullptr : instruments[size_t(index)].get();
}

juce::String ExternalFx::instrumentName(uint32_t uid) const {
    if (const auto* plugin = findInstrument(uid)) return plugin->name;
    return "Missing instrument";
}

size_t ExternalFx::instrumentParameterCount(uint32_t uid) const noexcept {
    if (const auto* plugin = findInstrument(uid)) return plugin->parameters.size();
    return 0;
}

juce::String ExternalFx::instrumentParameterName(uint32_t uid, size_t index) const {
    if (const auto* plugin = findInstrument(uid); plugin && index < plugin->parameters.size())
        return plugin->parameters[index];
    return {};
}

int ExternalFx::instrumentPresetCount(uint32_t uid) const noexcept {
    if (const auto* plugin = findInstrument(uid)) return int(plugin->presets.size());
    return 0;
}

juce::String ExternalFx::instrumentPresetName(uint32_t uid, int preset) const {
    if (const auto* plugin = findInstrument(uid); plugin && preset >= 0 && size_t(preset) < plugin->presets.size())
        return plugin->presets[size_t(preset)].name;
    return {};
}

void ExternalFx::instrumentDefaults(uint32_t uid, int preset, float* values) const noexcept {
    if (const auto* plugin = findInstrument(uid); plugin && preset >= 0 && size_t(preset) < plugin->presets.size())
        std::copy_n(plugin->presets[size_t(preset)].values.begin(), plugin->parameters.size(), values);
}

std::shared_ptr<ExternalFx::InstrumentVoice> ExternalFx::makeInstrumentPreview(
        uint32_t uid, const float* values) const {
    const auto* plugin = findInstrument(uid);
    if (!plugin) return {};
    auto voice = std::make_shared<InstrumentVoice>();
    if (!voice->open(plugin->entry, uid, sampleRate, blockSize, true)) return {};
    syncInstrument(voice.get(), nullptr, values);
    return voice;
}

void ExternalFx::previewInstrumentNote(InstrumentVoice& voice, int note, int velocity) noexcept {
    voice.midi(velocity ? 0x90 : 0x80, note, velocity);
}

ExternalFx::InstrumentVoice* ExternalFx::startInstrument(uint32_t uid, int note, int velocity,
                                                         const float* values, int sequence) noexcept {
    const auto* plugin = findInstrument(uid);
    if (!plugin) return nullptr;
    for (const auto& slot : plugin->voices) {
        auto& voice = *slot;
        if (voice.busy) continue;
        voice.busy = true;
        voice.released = false;
        voice.note = note;
        voice.sequence = sequence;
        voice.activity.store(0, std::memory_order_relaxed);
        voice.activityFrames = 0;
        voice.activityPeak = 0;
        voice.quiet = voice.releaseFrames = 0;
        voice.context.time.samplePos = 0;
        syncInstrument(&voice, nullptr, values);
        voice.midi(0x90, note, velocity);
        return &voice;
    }
    return nullptr;
}

void ExternalFx::syncInstrument(InstrumentVoice* voice, const float* previous, const float* values) noexcept {
    if (!voice || !voice->effect->getParameter || !voice->effect->setParameter) return;
    HostCall call(voice->context);
    const int count = std::clamp(voice->effect->numParams, 0, int(instrumentParameters));
    for (int index = 0; index < count; ++index)
        if (!previous || previous[index] != values[index])
            voice->effect->setParameter(voice->effect, index, values[index]);
}

void ExternalFx::releaseInstrument(InstrumentVoice* voice) noexcept {
    if (!voice || voice->released) return;
    voice->released = true;
    voice->midi(0x80, voice->note, 0);
}

void ExternalFx::stopInstrument(InstrumentVoice*& voice) noexcept {
    if (!voice) return;
    releaseInstrument(voice);
    voice->midi(0xb0, 120, 0);
    float left = 0.f, right = 0.f;
    renderInstrument(voice, left, right, float(voice->context.time.tempo), false);
    voice->activity.store(0, std::memory_order_relaxed);
    voice->busy = false;
    voice = nullptr;
}

bool ExternalFx::renderInstrument(InstrumentVoice* voice, float& l, float& r, float tempo, bool playing) noexcept {
    if (!voice) return false;
    float audio[2] {};
    float* outputs[] {&audio[0], &audio[1]};
    auto& context = voice->context;
    context.time.tempo = tempo;
    context.time.flags = kVstTempoValid | (playing ? kVstTransportPlaying : 0);
    {
        HostCall call(context);
        context.rendering = true;
        voice->effect->processReplacing(voice->effect, nullptr, outputs, 1);
        context.rendering = false;
    }
    ++context.time.samplePos;
    l = std::isfinite(audio[0]) ? std::clamp(audio[0], -8.f, 8.f) : 0.f;
    const float right = voice->effect->numOutputs == 1 ? audio[0] : audio[1];
    r = std::isfinite(right) ? std::clamp(right, -8.f, 8.f) : 0.f;
    if (voice->sequence >= 0) {
        voice->activityPeak = std::max(voice->activityPeak, std::max(std::abs(l), std::abs(r)));
        if (++voice->activityFrames == 128) {
            const auto level = unsigned(std::clamp(voice->activityPeak * 1024.f, 0.f, 255.f));
            const auto packed = (unsigned(voice->sequence + 1) << 15) |
                (unsigned(voice->note) << 8) | level;
            voice->activity.store(packed, std::memory_order_relaxed);
            voice->activityFrames = 0;
            voice->activityPeak = 0;
        }
    }
    if (!voice->released) return true;
    voice->quiet = std::max(std::abs(l), std::abs(r)) < .00001f ? voice->quiet + 1 : 0;
    return ++voice->releaseFrames < context.rate * 10 && voice->quiet < context.rate / 20;
}

void ExternalFx::setEffectTransport(const EffectTransport& transport) noexcept {
    effectTransport = transport;
}

bool ExternalFx::active(const Inserts& inserts) const noexcept {
    return std::any_of(inserts.begin(), inserts.end(), [&](const auto& insert) {
        return externalInsertType(insert.type) && find(externalBase + insert.type);
    });
}

void ExternalFx::process(const Inserts& inserts, float* left, float* right,
                         int frames, float tempo, bool playing) noexcept {
    const auto state = rackState();
    if (!state) return;
    for (size_t i = 0; i < inserts.size(); ++i) {
        const auto& insert = inserts[i];
        const auto* plugin = find(externalBase + insert.type);
        if (!plugin || state->types[masterRack][i] != insert.type) continue;
        if (const auto& instance = state->instances[masterRack][i]) {
            if (plugin->usesMappedInsertControls()) instance->applyParameters(plugin->mapping, insert.parameters);
            instance->render(left, right, frames, insert.mix, tempo, playing);
        }
    }
}

} // namespace opensampl_knob_fx
