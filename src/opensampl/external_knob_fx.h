// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "opensampl/knob_fx.h"
#include "opensampl/arranger_input_fx.h"
#include "opensampl/shared_fx_selection.h"
#include <juce_core/juce_core.h>
#include "surface/controls.h"
#include <atomic>
#include <iosfwd>
#include <memory>
#include <mutex>
#include <vector>

struct SamplOSEditorFrameV1;
struct SamplOSArrangementFrameV2;
namespace juce { class Graphics; }
struct AEffect;
struct SamplOSPerformanceV1;
struct SurfaceEvent;

namespace opensampl_knob_fx {

using opensampl_fx::externalInsertType;

class ExternalFx {
public:
    ExternalFx();
    ~ExternalFx();

    // Instruments are loaded at startup. New effects can be published by the service thread.
    void scan(const juce::File& storageRoot, int sampleRate, int blockSize);
    size_t refreshEffects(const juce::File& storageRoot);
    int64_t step(int64_t effect, int delta) const;
    juce::String name(int64_t effect) const;

    struct InsertParameters {
        std::array<float, 6> values {};
        bool edited = false;
        bool operator==(const InsertParameters& other) const noexcept {
            return edited == other.edited && values == other.values;
        }
    };
    // Each atomic word associates a normalized value with its plugin UID.
    // An audio block using an older assignment can only read that effect's values.
    struct KnobParameters {
        InsertParameters read(int64_t effect) const noexcept;
        void store(int64_t effect, const InsertParameters&) noexcept;

    private:
        std::array<std::atomic<uint64_t>, 6> slots {};
    };
    using InsertParameterStorage = std::array<std::atomic<float>, 20>;
    static InsertParameters readInsertParameters(const InsertParameterStorage&) noexcept;
    static InsertParameters readInsertParameters(const std::array<float, 20>&) noexcept;
    static void resetInsertParameters(InsertParameterStorage&) noexcept;
    bool handleMappedKnob(int type, InsertParameterStorage&, const SurfaceInput&, bool shift) const;
    bool handleMappedKnob(int type, std::array<float, 20>&, const SurfaceInput&, bool shift) const;

    struct Insert {
        int type = 0;
        float mix = 0.f;
        InsertParameters parameters;
    };
    using Inserts = std::array<Insert, opensampl_input_fx::inputSlots>;
    static constexpr size_t trackCount = 32;
    static constexpr size_t firstPad = trackCount;
    static constexpr size_t looperInput = firstPad + 128;
    static constexpr size_t looperPlayback = looperInput + 1;
    static constexpr size_t masterRack = looperPlayback + 1;
    static constexpr size_t rackCount = masterRack + 1;
    using RackTypes = std::array<std::array<int, opensampl_input_fx::inputSlots>, rackCount>;
    struct RackState;
    struct SavedChunk {
        size_t rack = 0, slot = 0;
        int type = 0;
        std::vector<uint8_t> bytes;
    };
    bool writePerformanceState(std::ostream&);
    static bool readPerformanceState(std::istream&, std::vector<SavedChunk>&);
    void restorePerformanceState(std::vector<SavedChunk>);
    void prepareRacks(const RackTypes& types, unsigned stopGeneration);
    std::shared_ptr<const RackState> rackState() const;
    static bool hasPerformanceRacks(const RackState*) noexcept;
    opensampl_input_fx::ExternalFrameInsert rackInsert(
        const RackState* state, size_t track, size_t slot, int type,
        const InsertParameters* parameters = nullptr) const noexcept;

    int stepInsert(int type, int delta, int builtIns = opensampl_fx::arrangerEffectCount) const;
    int insertAtPosition(int position) const;
    juce::String insertName(int type) const;
    bool drawInsertPanel(juce::Graphics&, int type, float mix, float tempo, bool bypassed,
                         size_t rack = rackCount, size_t slot = 0,
                         const SamplOSArrangementFrameV2* arrangement = nullptr) const;
    bool drawMappedKnobs(juce::Graphics&, int type, float mix, bool bypassed, bool shift,
                         const InsertParameters&) const;
    bool handleEditorControl(int type, size_t rack, size_t slot, const SurfaceInput&, bool shift) const;
    bool handlePerformance(int type, size_t rack, size_t slot, const SurfaceEvent&, bool shift);
    bool consumeCapturedPadRelease(const SurfaceEvent&);
    void clearPerformanceFocus();

    bool hasKnobFxParameters(int64_t effect) const noexcept;
    bool knobFxParameterInfo(int64_t effect, size_t slot, juce::String& label, float& value) const;
    void editKnobFxParameter(int64_t effect, KnobParameters&, const SurfaceInput&, bool shift) const;
    static constexpr size_t instrumentParameters = 35;
    struct InstrumentVoice;
    bool drawInstrumentPanel(juce::Graphics&, uint32_t uid, int sequence, const float* values, const SamplOSEditorFrameV1&) const;
    bool instrumentHasActivity(uint32_t uid, int sequence) const noexcept;
    size_t instrumentCount() const noexcept;
    uint32_t instrumentId(size_t index) const noexcept;
    int instrumentIndex(uint32_t uid) const noexcept;
    juce::String instrumentName(uint32_t uid) const;
    size_t instrumentParameterCount(uint32_t uid) const noexcept;
    juce::String instrumentParameterName(uint32_t uid, size_t index) const;
    int instrumentPresetCount(uint32_t uid) const noexcept;
    juce::String instrumentPresetName(uint32_t uid, int preset) const;
    void instrumentDefaults(uint32_t uid, int preset, float* values) const noexcept;
    std::shared_ptr<InstrumentVoice> makeInstrumentPreview(uint32_t uid, const float* values) const;
    static void previewInstrumentNote(InstrumentVoice&, int note, int velocity) noexcept;
    InstrumentVoice* startInstrument(uint32_t uid, int note, int velocity, const float* values, int sequence = -1) noexcept;
    static void syncInstrument(InstrumentVoice*, const float* previous, const float* values) noexcept;
    static void releaseInstrument(InstrumentVoice*) noexcept;
    static void stopInstrument(InstrumentVoice*&) noexcept;
    static bool renderInstrument(InstrumentVoice*, float& l, float& r, float tempo, bool playing) noexcept;

    struct EffectTransport {
        bool valid = false;
        bool playing = false;
        bool looping = false;
        double ppq = 0, tempo = 120, barStart = 0, loopStart = 0, loopEnd = 0;
        int numerator = 4, denominator = 4;
        int64_t arrangementEnd = -1;
        int64_t arrangerCursor = 0;
    };
    // Published by the render thread immediately before insert processing.
    static void setEffectTransport(const EffectTransport&) noexcept;

    bool active(const Inserts&) const noexcept;
    void process(const Inserts&, float* left, float* right, int frames, float tempo, bool playing) noexcept;

    bool active(const std::array<Setting, knobCount>&) const noexcept;
    void process(const std::array<Setting, knobCount>&,
                 const std::array<KnobParameters, knobCount>&, float* left, float* right,
                 int frames, float tempo, bool playing) noexcept;

private:
    struct Plugin;
    using EffectCatalog = std::vector<const Plugin*>;
    size_t scanPlugins(const juce::File& storageRoot, bool includeInstruments);
    const EffectCatalog& effects() const noexcept;
    bool editMappedKnob(int64_t effect, InsertParameters&, const SurfaceInput&, bool shift) const;
    const Plugin* find(int64_t effect) const noexcept;
    static AEffect* editorEffect(const RackState*, int type, size_t rack, size_t slot);
    const Plugin* findInstrument(uint32_t uid) const noexcept;
    std::vector<std::unique_ptr<Plugin>> ownedEffects, instruments;
    // Hold every published view until the host stops. A view is published only
    // when new effects are added, so the number of views is bounded by the catalog cap.
    const EffectCatalog emptyEffects;
    std::atomic<const EffectCatalog*> publishedEffects {&emptyEffects};
    std::vector<std::unique_ptr<const EffectCatalog>> effectViews;
    std::shared_ptr<const RackState> publishedRacks;
    std::vector<std::shared_ptr<const RackState>> retiredRacks;
    std::mutex chunkMutex;
    bool replaceChunks = false;
    std::vector<SavedChunk> pendingChunks;
    std::shared_ptr<const RackState> performanceRack;
    AEffect* performanceEffect = nullptr;
    const SamplOSPerformanceV1* performanceApi = nullptr;
    uint16_t capturedPads = 0, performanceHeldPads = 0;
    int sampleRate = 0, blockSize = 0;
    unsigned preparedStopGeneration = 0;
};

} // namespace opensampl_knob_fx
