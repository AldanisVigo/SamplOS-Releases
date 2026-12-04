// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "opensampl/knob_fx.h"
#include "opensampl/arranger_input_fx.h"
#include "opensampl/shared_fx_selection.h"
#include <juce_core/juce_core.h>
#include "surface/controls.h"
#include <memory>
#include <vector>

struct SamplOSEditorFrameV1;
namespace juce { class Graphics; }
struct AEffect;

namespace opensampl_knob_fx {

using opensampl_fx::externalInsertType;

class ExternalFx {
public:
    ExternalFx();
    ~ExternalFx();

    // The catalog is fixed at startup. Track instances are prepared on the service thread.
    void scan(const juce::File& storageRoot, int sampleRate, int blockSize);
    int64_t step(int64_t effect, int delta) const;
    juce::String name(int64_t effect) const;

    struct Insert {
        int type = 0;
        float mix = 0.f;
    };
    using Inserts = std::array<Insert, opensampl_input_fx::inputSlots>;
    static constexpr size_t trackCount = 32;
    static constexpr size_t firstPad = trackCount;
    static constexpr size_t looperInput = firstPad + 128;
    static constexpr size_t looperPlayback = looperInput + 1;
    static constexpr size_t rackCount = looperPlayback + 1;
    using RackTypes = std::array<std::array<int, opensampl_input_fx::inputSlots>, rackCount>;
    struct RackState;
    void prepareRacks(const RackTypes& types, unsigned stopGeneration);
    std::shared_ptr<const RackState> rackState() const;
    opensampl_input_fx::ExternalFrameInsert rackInsert(
        const RackState* state, size_t track, size_t slot, int type) const noexcept;

    int stepInsert(int type, int delta, int builtIns = opensampl_fx::arrangerEffectCount) const;
    int insertAtPosition(int position) const;
    juce::String insertName(int type) const;
    bool drawInsertPanel(juce::Graphics&, int type, float mix, int tempo, bool bypassed, size_t rack = rackCount, size_t slot = 0) const;
    bool handleEditorControl(int type, size_t rack, size_t slot, const SurfaceInput&, bool shift) const;
    static constexpr size_t instrumentParameters = 35;
    struct InstrumentVoice;
    bool drawInstrumentPanel(juce::Graphics&, uint32_t uid, const float* values, const SamplOSEditorFrameV1&) const;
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
    InstrumentVoice* startInstrument(uint32_t uid, int note, int velocity, const float* values) noexcept;
    static void syncInstrument(InstrumentVoice*, const float* previous, const float* values) noexcept;
    static void releaseInstrument(InstrumentVoice*) noexcept;
    static void stopInstrument(InstrumentVoice*&) noexcept;
    static bool renderInstrument(InstrumentVoice*, float& l, float& r, float tempo, bool playing) noexcept;

    bool active(const Inserts&) const noexcept;
    void process(const Inserts&, float* left, float* right, int frames, float tempo, bool playing) noexcept;

    bool active(const std::array<Setting, knobCount>&) const noexcept;
    void process(const std::array<Setting, knobCount>&, float* left, float* right,
                 int frames, float tempo, bool playing) noexcept;

private:
    struct Plugin;
    const Plugin* find(int64_t effect) const noexcept;
    static AEffect* editorEffect(const Plugin&, const RackState*, int type, size_t rack, size_t slot);
    const Plugin* findInstrument(uint32_t uid) const noexcept;
    std::vector<std::unique_ptr<Plugin>> plugins, instruments;
    std::shared_ptr<const RackState> publishedRacks;
    std::vector<std::shared_ptr<const RackState>> retiredRacks;
    int sampleRate = 0, blockSize = 0;
    unsigned preparedStopGeneration = 0;
};

} // namespace opensampl_knob_fx
