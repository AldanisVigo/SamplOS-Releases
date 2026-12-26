// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "opensampl/arranger_input_fx.h"
#include "opensampl/external_knob_fx.h"
#include "opensampl/instrument_library.h"
#include "opensampl/keygroup_voice.h"
#include "opensampl/midi_link.h"
#include "opensampl/sample.h"
#include "opensampl/sample_lfo.h"
#include "opensampl/shared_fx_dynamics.h"

namespace opensampl {

enum class PadNoteOrigin : uint8_t { Sequence, Levels, External, Other };

// Per-voice DSP and gate state. The kits supply the immutable controls captured
// at note-on, independent of which pad or sequence the operator edits next.
template<class SoundKit, class InsertKit, size_t padInsertSlots>
struct SampleVoice {
    double lfoBeats = 0.;
    int lfoSequence = -1;
    opensampl_sample_lfo::Settings lfo;
    opensampl_sample_lfo::PadClock lfoOrigin;
    opensampl_sample_lfo::LowPass lfoFilter;
    float notePan = 0.f;
    std::shared_ptr<const Sample> sample;
    std::shared_ptr<const opensampl_instruments::Assignment> instrument;
    opensampl_knob_fx::ExternalFx::InstrumentVoice* pluginVoice = nullptr;
    triad3::Engine synth;
    opensampl_xland::Voice xland;
    int instrumentSequence = -1, synthNote = 60, synthLevelKey = -1;
    size_t externalPort = 0;
    int externalChannel = 0, externalNote = -1;
    bool externalGateReleased = false;
    bool synthReleased = false;
    int synthRecordOnset = -1, synthRecordPattern = -1, levelRecordPitch = 60;
    uint64_t synthRecordClip = 0;
    double synthRecordAge = 0., synthRecordTempo = 120.;
    double position = 0.0;
    double increment = 1.0;
    double glideTarget = 1.0, glideFactor = 1.0;
    size_t sampleLoopBegin = 0, sampleLoopEnd = 0, sampleLoopCrossfade = 0;
    bool nativeKeygroup = false;
    opensampl_keygroup::Envelope keygroupEnvelope;
    bool keygroupPedalHeld = false;
    int externalInputTrack = -1;
    opensampl_midi_link::TrackInput::Port externalInputSource = opensampl_midi_link::TrackInput::Off;
    double keygroupBend = 1.0;
    double noteEndAge = -1.0;
    unsigned glideFrames = 0;
    unsigned layerIndex = 0;
    PadNoteOrigin noteOrigin = PadNoteOrigin::Other;
    size_t end = 0;
    size_t begin = 0;
    bool reverse = false;
    bool sequenced = false;
    bool chop = false;
    bool extraLayer = false;
    uint32_t layerStrike = 0;
    bool progressionVoice = false; // 16 Levels progression voice budget
    int arrangerTrack = -1; // -1: direct pad/sequence bus; 0..31: Arranger channel
    uint64_t arrangerClipId = 0; // source clip identity for independent fades
    int64_t songSegmentStart = -1;
    unsigned pad = 0;
    int soundSequence = -1;
    unsigned gatePad = 0;
    int articulation = 0, articulationHits = 0;
    int articulationPeriod = 0, articulationNext = 0;
    bool articulationGate = false;
    std::shared_ptr<const opensampl_input_fx::PadEq6> sampleEq6;
    std::array<opensampl_input_fx::Biquad, 6> sampleEq6Bands {};
    int muteGroup = 0, muteGroupSequence = -1, muteGroupFade = -1;
    std::shared_ptr<const SoundKit> soundKit;
    std::shared_ptr<const InsertKit> insertKit;
    // EQ belongs to the sounding voice, not the shared pad number.
    std::array<float,3> sequenceEqGains {1.0f,1.0f,1.0f};
    double durationSeconds = -1.0; // MIDI note gate; negative means sample-defined duration
    double releaseStarted = -1.0;
    float releaseLevel = 0.0f;
    float gain = 0.0f;
    bool active = false;
    float lastLeft = 0.f, lastRight = 0.f;
    int lastTrack = -1, lastInstrumentBus = -1;
    double age = 0.0;
    float eqLpL = 0, eqLpR = 0, eqHpL = 0, eqHpR = 0;
    // Sequence-owned insert coefficients and filter memory. Never share
    // these between concurrent voices using the same pad number.
    std::array<float,padInsertSlots> fxFilterL {}, fxFilterR {};
    std::array<float,padInsertSlots> fxEnvelope {}, fxSlowEnvelope {};
    std::array<float,padInsertSlots> fxLowL {}, fxLowR {};
    std::array<float,padInsertSlots> fxHoldL {}, fxHoldR {};
    std::array<int,padInsertSlots> fxHoldCounter {};
    // Arranger post-voice dynamics/modulation: voice-owned DSP state.
    // This avoids cross-sequence state leakage on shared pad numbers.
    std::array<int,padInsertSlots> timeFxSlots {[]{std::array<int,padInsertSlots> slots; slots.fill(-1); return slots;}()};
    bool hasExtendedFx = false;
    uint8_t sequenceInsertMask = 0;
    int timeFxTailFrames = 0;
    bool hasTimeFx = false;
    std::array<float,padInsertSlots> postLimiterEnvelope {};
    std::array<float,padInsertSlots> postPanPhase {};
    std::array<opensampl_fx::GateState,padInsertSlots> postGateState {};
    std::array<opensampl_fx::DeEsserState,padInsertSlots> postDeEsserState {};
    // Six EQ6 biquads per insert, with independent delay elements per voice.
    struct VoiceEq6State { float z1L=0, z2L=0, z1R=0, z2R=0; };
    std::array<std::array<VoiceEq6State,6>,padInsertSlots> postEq6State {};
};

} // namespace opensampl
