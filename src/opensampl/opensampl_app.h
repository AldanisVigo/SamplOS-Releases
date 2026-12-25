#include "drivers/platform.h"
#include "opensampl/controller_transport.h"
#include "drivers/card_share.h"
#include "drivers/usb_audio.h"
#include "drivers/usb_mouse.h"
#include "drivers/usb_host_session.h"
#include "dsp/recorder.h"
#include "dsp/stereo_frame_queue.h"
#include "opensampl/arranger_input_fx.h"
#include "opensampl/pad_extended_fx.h"
#include "opensampl/shared_fx_dynamics.h"
#include "opensampl/project_preview_capture.h"
#include "opensampl/mix_export.h"
// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opensampl/tape_reel_clock.h"
#include "runtime/app.h"
#include "opensampl/instrument_library.h"
#include "opensampl/lyrics_editor.h"
#include "opensampl/sample_analysis.h"
#include "opensampl/sample_edit_waveform.h"
#include "opensampl/sample_lfo.h"
#include "opensampl/sample_flatten.h"
#include "opensampl/keygroup_voice.h"
#include "opensampl/sample_match.h"
#include "opensampl/midi_grid.h"
#include "opensampl/midi_link.h"
#include "opensampl/rolling_audio.h"
#include "opensampl/arranger_routing.h"
#include "opensampl/playlist.h"
#include "opensampl/external_knob_fx.h"
#include "opensampl/arrangement_callback_bridge.h"
#include <array>
#include <bitset>
#include <functional>
#include <deque>
#include <chrono>
#include <atomic>
#include <memory>
#include <mutex>
#include <vector>
#include <string>
#include <thread>
#include <fstream>
#include <future>
#include <map>
#include <optional>

namespace opensampl_fx { struct AnalogReadout; }

class OpenSamplApp : public App {
public:
    explicit OpenSamplApp(std::atomic<int>* startupProgress = nullptr,
                          juce::File storageRoot = {});
    ~OpenSamplApp() override;
    void render(const AudioBlock& input, AudioBlock& output) override;
    // Keep 128-frame render blocks, with enough queued audio for a burst
    // of expensive note onsets or a brief delay waking the PCM thread.
    AudioFormat audio_format() const override { return {audio_rate, audio_max_periods}; }
    void audio_opened(const AudioFormat& format) override { midiOutLatencyFrames = format.latency_frames(); }
    const UsbStems* stems() const override { return usbTracksActive ? &usbTracks : nullptr; }
    ScreenMirrorMode screen_mirror() const override;
    void offer_display_frame(const juce::Image&) override;
    bool uses_demand_display() const override { return true; }
    bool display_changed() override;
    void midi(const MidiPortInfo&, const MidiPacket&) override;
    void midi_output(MidiOutput&, Clock::time_point) override;
    void midi_lost() override;
    void midi_closing(MidiOutput&) override;
    void surface(const SurfaceEvent& event) override;
    void lights(SurfaceLights& lights, Clock::time_point now) override;
    void draw(juce::Graphics& g) override;
    opensampl_fx::AnalogReadout analogReadout(int type, int meterType = -1) const;
    void drawPage(juce::Graphics& g, bool fromStudio = false);
    void drawNavigation(juce::Graphics& g, int tab);
    int displayContentY(int y) const;
    bool take_display_refresh() override { return settingsDisplayRefresh.exchange(false); }
    void service(Hardware&) override;
    void jack(const JackEvent&, Hardware&) override;
    std::string command(const std::string& action, const std::string& argument, Hardware&) override;
    std::string command_names() const override { return "os-save os-load os-play os-stop os-bpm os-pattern os-step os-clear-pattern os-browse os-rescan os-pitch os-reverse os-loop os-bank os-assign os-chop os-capture os-song os-song-set os-fx os-status os-midi os-arrangement-status os-arrangement-owner os-audio-perf os-audio-stages os-export os-export-status"; }
    bool claims_wheel_push() const override { return true; }
    bool finished() const override { return exitRequested.load(); }
private:
    opensampl_preview::Capture mixExportCapture {};
    opensampl_export::MixWriter mixWriter;
    opensampl_export::AlignedWriter alignedWriter;
    std::atomic<bool> alignedExport {false}, exportOptionsOpen {false};
    bool alignedWriteFailed = false;
    std::atomic<bool> mixExportRequested {false}, mixExportActive {false};
    std::atomic<bool> mixExportPreview {false};
    std::atomic<bool> mixExportStart {false}, mixExportCancel {false};
    std::atomic<uint64_t> mixExportFramesLeft {0};
    uint64_t mixExportTotalFrames = 0;
    std::atomic<int> mixExportTrack {-1}; // -1 renders the full mix.
    std::atomic<uint64_t> bounceLeadFrames {0};
    std::atomic<int> bounceConfirmTrack {-1};
    std::atomic<uint32_t> bounceSelection {0}, mixBounceTracks {0};
    std::atomic<float> mixBouncePeak {0.f};
    static constexpr float mixBounceHeadroom = 256.f;
    bool insertCondensedTrack(uint32_t sources, int destination, const juce::File& wav);
    std::atomic<bool> bounceReplaceOriginal {false};
    int bounceEmptyTrack = -1;
    int64_t bounceStartTick = 0, bounceLengthTicks = 0;
    juce::File bounceDirectory;
    bool unusedArrangerTrack(int track) const;
    int findBounceTrackSpace(int source) const;
    bool insertBouncedTrack(int source, const juce::File& wav);
    int arrangerTrackDeleteTarget = -1;
    bool canDeleteArrangerTrack() const;
    void resetArrangerTrackInserts(size_t track);
    bool moveArrangerTrack(int from, int to, bool deleteSource = false);
    std::shared_ptr<const juce::String> mixExportResult;
    bool waitingForExportAudio = false;
    Clock::time_point mixExportStartDeadline {};
    void serviceMixExport();
    void finishProjectSave(bool saved);
    std::atomic<int> mainCpuPercent {-1}, mainMemoryPercent {-1};
    CpuTimes previousMainCpu {};
    Clock::time_point nextMainStatus {};
    void sampleMainStatus(const Platform& platform);
    // Audio callback deadline telemetry: lock-free, no heap allocation.
    std::atomic<uint64_t> callbackCount {0};
    std::atomic<uint64_t> callbackPeakUs {0};
    std::atomic<uint64_t> callbackOverBudget {0};
    std::atomic<uint64_t> voiceLimitSteals {0};
    std::atomic<unsigned> peakPolyphony {0};
    // Stage 0: callback preparation, 1: DSP/mixing, 2: post-render publication.
    // Separate typed and legacy paths so averages are not conflated.
    std::array<std::array<std::atomic<uint64_t>, 3>, 2> stagePeakUs {};
    std::array<std::array<std::atomic<uint64_t>, 3>, 2> stageTotalUs {};
    std::array<std::atomic<uint64_t>, 2> pathCallbackCount {};


    // Audio-thread-owned typed arrangement engine. Disabled until the UI can
    // publish a complete immutable arrangement and switch ownership safely.
    opensampl_arrangement::ArrangementCallbackBridge arrangementBridge {audio_rate};
    std::atomic<bool> typedArrangementEnabled {false};
    std::atomic<bool> typedArrangementSyncOk {false};
    std::atomic<uint64_t> typedArrangementSyncRevision {0};
    void publishTypedArrangement();
    void publishTypedDrumKit();
    std::atomic<bool> typedDrumParametersDirty {false}; // UI edits, consumed by service thread
    struct EditSnapshot;
    using EditState = std::shared_ptr<const EditSnapshot>;
    struct EditHistoryEntry {
        EditState before, after;
        int gesture = -1;
        Clock::time_point lastChange {};
    };
    struct EditHistoryScope {
        OpenSamplApp& app;
        EditState before;
        int gesture;
        explicit EditHistoryScope(OpenSamplApp&, bool enabled = true, int gesture = -1);
        ~EditHistoryScope();
    };
    std::deque<EditHistoryEntry> editUndo, editRedo;
    std::deque<bool> editUndoRequests;
    EditState takeHistoryBefore;
    EditState savedProjectState;
    EditState recoverySnapshotState;
    bool projectRecovered = false;
    void markProjectClean();
    SamplOSArrangementFrameV2 performanceEditorFrame() const;
    bool projectHasUnsavedChanges();
    using LegacySteps = std::array<std::array<uint8_t, 16>, 128>;
    std::array<std::shared_ptr<const LegacySteps>, 128> historySteps {};
    void surfaceImpl(const SurfaceEvent&);
    EditState captureEditState();
    bool sameEditState(const EditSnapshot&, const EditSnapshot&) const;
    void recordEdit(EditState before, EditState after, int gesture = -1);
    void restoreEditState(const EditSnapshot& state);
    void clearEditHistory();
    void serviceEditHistory();
    bool editTakeActive() const;
    void visitEditControls(const std::function<void(std::atomic<int>&)>&,
                           const std::function<void(std::atomic<float>&)>&,
                           const std::function<void(std::atomic<bool>&)>&,
                           const std::function<void(std::atomic<uint8_t>&)>&);
    void visitFlexerEditControls(const std::function<void(std::atomic<unsigned>&)>&,
                                 const std::function<void(std::atomic<float>&)>&,
                                 const std::function<void(std::atomic<bool>&)>&);
    struct StepEdit { int pattern, pad, step; uint8_t before, after; };
    std::mutex editMutex;
    midi_grid::Editor midiEditor;
    std::atomic<int> pendingTakeUndo {0}; // -1 undo, +1 redo; service drains repeat queue first
    // Immutable, lock-free audio-thread view of edited notes.
    struct MidiPlayback {
        struct Onset {
            int pair;
            size_t noteIndex;
        };
        std::vector<midi_grid::Note> notes;
        std::array<std::vector<Onset>, 128> byPattern;
    };
    std::shared_ptr<const MidiPlayback> midiPlayback = std::make_shared<const MidiPlayback>();
    std::atomic<int> midiTick {0};
    std::atomic<int> midiAbsoluteTick {0};
    // Monotonic across sequence and Arranger wraps; only advances on scheduled ticks.
    std::atomic<uint64_t> midiRenderTick {0};
    std::array<uint64_t,128> recordedNoteClip {};
    std::array<int,128> recordedNoteId {}; // surface thread: active note per pad
    std::array<int,128> recordedDurationLimit {};
    std::array<uint64_t,128> recordedStartTick {}; // surface thread: monotonic MIDI render clock
    static constexpr int defaultRecordGridTicks = 16; // 1/16 notes
    std::atomic<bool> recordQuantizeEnabled {true}; // independent of grid division
    std::atomic<int> swingPercent {midi_grid::straight_swing};
    std::atomic<int> recordGridTicks {defaultRecordGridTicks}; // mirror of the editor division for the audio thread
    int lastRecordGridTicks = defaultRecordGridTicks; // protected by editMutex
    void setRecordGridTicks(int ticks);
    std::atomic<bool> fullLevelEnabled {false};
    std::array<std::atomic<int>, 128> sequenceSpeedPercent {}; // 50, 100, 200; 0 initializes as 100


    std::atomic<bool> midiHasNotes {false};
    void publishMidi();
    std::atomic<int> gridMode {1}; // 0 drum grid, 1 piano roll
    std::atomic<int> gridLanePage {0}; // 8 lanes per view
    std::atomic<int> gridCursor {0}; // 1/64-note ticks
    static constexpr int gridCutTool = 13, gridDrawTool = 14, gridHumanizeTool = 15,
        gridSelectAllTool = 16, gridRangeTool = 17, gridVelocityTool = 18,
        gridLegatoTool = 19, gridPanTool = 20, gridLengthTool = 21, gridMoveTool = 22, gridToolCount = 23;
    int gridEditPattern = -1, gridEditTool = 0, gridPan = 0;
    int gridRangeStart = 1, gridRangeEnd = 1;
    bool gridRangeRowOnly = false;
    int gridVelocityMode = 0, gridVelocityA = 100, gridVelocityB = 100;
    void openGridEditTool(int tool, int pattern);
    bool gridEditToolSurface(const SurfaceEvent&);
    void drawGridEditTool(juce::Graphics&);
    void cutGridNote(int pattern, int lane, int pitch, int at);
    int drawGridNote(int pattern, int lane, int pitch, int tick);
    void resizeDrawnNote(int delta);
    int gridDrawNoteId = 0;
    int gridHumanizePattern = -1;
    int gridHumanizeTimingMs = 5, gridHumanizeVelocity = 7, gridHumanizeLength = 10;
    uint32_t gridHumanizeSeed = 0;
    bool gridHumanizeSurface(const SurfaceEvent&);
    void drawGridHumanize(juce::Graphics&);
    std::atomic<int> gridTool {0}; // selected editing operation
    std::atomic<int> gridZoom {16}; // ticks per visible column: 4,8,16,32,64
    int gridK1Last = -1; // absolute K1 position, surface thread only; no jump on first touch
    int gridK1Remainder = 0; // fractional microtick accumulator (denominator 127)
    std::atomic<bool> gridSelecting {false};
    std::atomic<int> gridSelectAnchorTick {0};
    std::atomic<int> gridSelectAnchorRow {0};
    std::atomic<int> gridVisibleRows {8}; // fader vertical zoom: 4, 8 or 16 rows
    std::atomic<int> gridRow {0}; // focused row, 0..7
    bool drumIconPickerOpen = false;
    int drumIconPickerPad = 0, drumIconPickerSequence = 0, drumIconChoice = 0;
    std::array<bool, 16> drumIconConsumedPads {};
    bool drumIconSurface(const SurfaceEvent&);
    void drawDrumIconPicker(juce::Graphics&);
    void openPianoRoll();
    void focusPianoRoll(bool keepTime = false);
    // editMutex protects the Piano Roll view and draft masks. An empty mask shows all pads.
    std::bitset<128> pianoVisiblePads, pianoPadDraft;
    int pianoTargetPad = 0, pianoDraftTarget = 0, pianoDraftBank = 0;
    std::atomic<bool> pianoPadPickerOpen {false};
    std::bitset<16> pianoPickerConsumedPads; // surface thread only
    bool pianoPadPickerSurface(const SurfaceEvent&);
    void drawPianoPadPicker(juce::Graphics&);
    void applyPianoPadView();
    void prunePianoPadSelection();
    bool gridShowsPad(int lane) const;
    int pianoDrawPad() const;
    void pasteGridNotes(int tick, int pattern);
    static juce::String pianoPadLabel(int pad);
    static juce::Colour pianoPadColour(int pad);
    std::atomic<int> gridPitchTop {63}; // highest visible piano pitch
    std::vector<int> gridSelectionBeforeDrag; // Sorted IDs from before an additive gesture.
    void moveGridSelection(int microsteps, int grid = 0);
    void moveGridSelectionBySteps(int steps, bool fine = false);
    std::vector<StepEdit> undoSteps, redoSteps;
    std::atomic<bool> shiftHeld {false};
    std::array<int, 2> trimKnobPosition {{-1, -1}}; // surface thread
    std::atomic<bool> noteRepeatHeld {false}, noteRepeatLatched {false};
    std::atomic<int> noteRepeatDivision {16};
    Clock::time_point noteRepeatPressedAt {};
    bool noteRepeatUsed = false; // surface thread only
    bool noteRepeatActive() const noexcept {
        return noteRepeatHeld.load(std::memory_order_relaxed) || noteRepeatLatched.load(std::memory_order_relaxed);
    }
    int activeNoteRepeatDivision() const noexcept {
        return noteRepeatActive() ? noteRepeatDivision.load(std::memory_order_relaxed) : 0;
    }
    static constexpr std::array<int, 8> repeatRates {8, 16, 32, 64, 12, 24, 48, 96};
    static constexpr bool repeatIsTriplet(int division) { return division % 3 == 0; }
    static constexpr int repeatTripletRate(int division) {
        return repeatIsTriplet(division) ? division : std::clamp(division, 8, 64) * 3 / 2;
    }
    static constexpr int repeatButtonDivision(int button, int selected) {
        const bool triplet = repeatIsTriplet(selected);
        const int first = selected == (triplet ? 96 : 64) ? 1 : 0;
        return repeatRates[size_t((triplet ? 4 : 0) + first + button)];
    }
    void stepRepeatRate(int delta);
    static constexpr int levelsArpMode = 7;
    static constexpr int levelsModeCount = levelsArpMode + 1;
    int lastArpPad = -1; // audio thread only

    std::array<std::atomic<unsigned>,128> padVelocity {};
    double idleRepeatPhase = 0.0; // audio thread only
    int idleRepeatTick = 0;
    // Single-producer (audio), single-consumer (service) bounded repeat-note queue.
    struct RepeatNoteEvent {
        int pad, velocity, microtick, pattern, duration, pitch;
        uint64_t renderTick;
        unsigned stopGeneration;
        uint64_t clipId;
        int64_t absoluteTick;
    };
    static constexpr unsigned repeatQueueCapacity = 2048;
    std::array<RepeatNoteEvent, repeatQueueCapacity> repeatQueue {};
    std::atomic<unsigned> repeatWrite {0}, repeatRead {0};
    std::array<int,128> recordedRepeatDivision {}; // surface thread only
    std::atomic<int> mixerTab {1}; // 0 Pad, 1 Pad Mixer, 2 Mute
    std::atomic<bool> mixerInserts {false};
    std::atomic<int> mixerControl {0}; // 0 level, 1 pan, 2 channel, 3 solo, 4 mute
    std::atomic<int> insertSlot {0};
    std::atomic<bool> insertDetail {false};
    std::atomic<int> insertParameter {0}; // selected parameter index for insert detail
    void selectPadMixerPad(int pad);
    std::array<std::atomic<bool>,128> solo {};
    // Post-insert, post-pan stereo peak levels. Audio callback publishes, UI reads.
    std::array<std::atomic<float>,128> meterPeakL {}, meterPeakR {};
    std::atomic<float> hardwareMasterPeakL {0.f}, hardwareMasterPeakR {0.f};
    static constexpr int padInsertSlots = 8;
    // Audio-thread published, UI-thread read compressor measurements per insert.
    std::array<std::array<std::atomic<float>,padInsertSlots>,128> compressorInputDb {}, compressorOutputDb {}, compressorReductionDb {};
    // Effect 0=empty, 1=drive, 2=low-pass, 3=EQ, 4=compressor, 5=saturation, 6=transient.
    std::array<std::array<std::atomic<int>,padInsertSlots>,128> insertType {};
    std::array<std::array<std::atomic<int>,padInsertSlots>,128> insertPresetIndex {};
    std::array<std::array<std::atomic<bool>,padInsertSlots>,128> insertEnabled {};
    std::array<std::array<std::atomic<float>,padInsertSlots>,128> insertAmount {};
    std::array<std::array<std::atomic<float>,padInsertSlots>,128> insertMix {};
    // Six additional normalized controls per insert, independently editable.
    std::array<std::array<std::array<std::atomic<float>,6>,padInsertSlots>,128> insertExtra {};
    // Six-band parametric EQ: 6 bands x (frequency, gain, Q), normalized.
    std::array<std::array<std::array<std::atomic<float>,20>,padInsertSlots>,128> eq6Params {};
    struct Eq6State { float z1L=0, z2L=0, z1R=0, z2R=0; };
    std::array<std::array<std::array<Eq6State,6>,padInsertSlots>,128> eq6State {};
    // Lock-free post-insert audio tap for the EQ 6 analyzer. One selected pad
    // only; no allocation, locks, or FFT work in the audio callback.
    static constexpr unsigned eqAnalyzerSize = 2048;
    std::array<std::atomic<float>, eqAnalyzerSize> eqAnalyzerAudio {};
    std::atomic<unsigned> eqAnalyzerWrite {0};
    unsigned eqAnalyzerCursor = 0; // audio thread only
    std::pair<int, int> insertAnalyzerFocus {-1, -1};
    std::array<float, 90> eqAnalyzerDisplay {};
    opensampl_fx::TapeReelClock tapeReelClock;
    std::array<std::atomic<float>, 11> insertVisualMeters {};
    std::atomic<float> insertVisualFilterFrequency {0.f};
    std::atomic<int> insertVisualMeterType {0};
    std::array<std::atomic<float>, eqAnalyzerSize> sampleEqAnalyzerAudio {};
    std::atomic<unsigned> sampleEqAnalyzerWrite {0};
    unsigned sampleEqAnalyzerCursor = 0; // audio thread only
    int sampleEqAnalyzerPad = -1; // audio thread only
    std::array<float, 90> sampleEqAnalyzerDisplay {};
    std::atomic<float> padLimiterReduction {0.f};
    void setPadInsertParameter(unsigned pad, unsigned slot, int parameter, float value, bool relative);
    // Lock-free, block-rate Arranger compressor display telemetry. Index 33 is input.
    static constexpr int instrumentFxChannel = opensampl_routing::lastMixerChannel + 1;
    static constexpr size_t instrumentFxIndex = opensampl_routing::fxChannels;
    static constexpr size_t insertEditorChannels = instrumentFxIndex + 1;
    std::array<std::array<std::atomic<float>,opensampl_input_fx::inputSlots>,insertEditorChannels> arrangerCompInput {}, arrangerCompOutput {}, arrangerCompReduction {};
 // display thread only

    std::array<std::array<float,padInsertSlots>,128> insertFilterL {}, insertFilterR {}; // audio thread only
    // Time-based FX are allocated only for slots that use them, from the UI thread.
    // Shared snapshots keep the audio thread free of allocations and data races.
    struct FxTimeState {
        static constexpr unsigned length = 16384; // power of two, ~341ms at 48kHz
        std::array<float, length> left {}, right {};
        unsigned cursor = 0;
        unsigned timeHistory = 0;
        float envelope = 0.0f;
        float phase = 0.0f;
        float lowL = 0.0f, lowR = 0.0f;
    };
    std::array<std::array<std::shared_ptr<FxTimeState>,padInsertSlots>,128> insertTimeState {};
    // Audio-thread-only per-pad/slot dynamics states; no allocations in callback.
    std::array<std::array<opensampl_fx::GateState,padInsertSlots>,128> insertGateState {};
    std::array<std::array<opensampl_fx::DeEsserState,padInsertSlots>,128> insertDeEsserState {};
    std::array<bool, 128> postPadHasSignal {}; // audio thread only
    std::array<std::array<float,padInsertSlots>,128> insertLimiterEnvelope {}; // audio thread only
    // Typed drum pad buses have independent DSP state for each (track,pad,slot).
    // Fixed-size storage avoids allocations in the audio callback.
    std::array<std::array<std::array<float,padInsertSlots>,128>,32> typedPadLimiterEnvelope {};
    std::array<std::array<std::array<float,padInsertSlots>,128>,32> typedPadPanPhase {};
    // Audio-thread-only slot identity; invalidate state on FX replacement or bypass.
    std::array<std::array<std::array<int,padInsertSlots>,128>,32> typedPadLastFxType {};
    struct TypedEqState { float z1L=0, z2L=0, z1R=0, z2R=0; };
    // Six stereo biquads per pad/track/slot; owned exclusively by the audio thread.
    std::array<std::array<std::array<std::array<TypedEqState,6>,padInsertSlots>,128>,32> typedPadEqState {};
    struct TypedEqCoefficients { float b0=1.0f, b1=0.0f, b2=0.0f, a1=0.0f, a2=0.0f; };
    // Recompute once per 64 processed frames per active bus/slot, not per sample.
    std::array<std::array<std::array<std::array<TypedEqCoefficients,6>,padInsertSlots>,128>,32> typedPadEqCoefficients {};
    std::array<std::array<std::array<uint8_t,padInsertSlots>,128>,32> typedPadEqRefresh {};
    // Sequence-owned typed insert DSP. A bounded fixed hash table prevents
    // overlapping source patterns from sharing limiter, pan, or EQ6 history.
    // Slots are reserved for the lifetime of playback; no callback allocations.
    struct TypedSourceInsertState {
        int source = -99, track = -1, pad = -1;
        std::array<float,padInsertSlots> limiter {}, pan {};
        std::array<int,padInsertSlots> lastType {};
        std::array<std::array<TypedEqState,6>,padInsertSlots> eqState {};
        std::array<std::array<TypedEqCoefficients,6>,padInsertSlots> eqCoefficients {};
        std::array<uint8_t,padInsertSlots> eqRefresh {};
    };
    static constexpr size_t typedSourceInsertCapacity = 512;
    std::array<TypedSourceInsertState, typedSourceInsertCapacity> typedSourceInsertPool {};
    TypedSourceInsertState* findTypedSourceInsertState(int source, int track, int pad) noexcept {
        // Hash table is audio-thread-only. Capacity is a power of two.
        const unsigned key = (unsigned(source + 1) * 73856093u) ^
            (unsigned(track) * 19349663u) ^ (unsigned(pad) * 83492791u);
        for (size_t n = 0; n < typedSourceInsertCapacity; ++n) {
            auto& state = typedSourceInsertPool[(size_t(key) + n) & (typedSourceInsertCapacity - 1)];
            if (state.source == source && state.track == track && state.pad == pad) return &state;
            if (state.source == -99) {
                state.source = source; state.track = track; state.pad = pad;
                return &state;
            }
        }
        return nullptr; // Exhaustion bypasses source FX, never aliases another source.
    }
    // Bounded, preallocated time-FX instances. Never allocate in the audio callback.
    // Pool exhaustion bypasses only the time effect; it never steals an active tail.
    struct TypedTimeFxSlot {
        int source = -1, track = -1, pad = -1, insert = -1, type = 0;
        FxTimeState dsp {};
        // -2 means pending bounded cleanup, -1 means available for reuse.
        unsigned clearCursor = 0;
        unsigned quietFrames = 0; // consecutive silent input/output frames
        void release() noexcept {
            track = -2;
            source = -1;
            pad = -1;
            insert = -1;
            type = 0;
            clearCursor = 0;
            quietFrames = 0;
        }
        void clearStep() noexcept {
            if (track != -2) return;
            constexpr unsigned chunk = 128;
            const unsigned end = std::min(clearCursor + chunk, FxTimeState::length);
            for (unsigned i = clearCursor; i < end; ++i) {
                dsp.left[i] = 0.0f;
                dsp.right[i] = 0.0f;
            }
            clearCursor = end;
            if (clearCursor == FxTimeState::length) {
                dsp.cursor = 0;
                dsp.envelope = dsp.phase = dsp.lowL = dsp.lowR = 0.0f;
                quietFrames = 0;
                track = -1;
            }
        }
    };
    static constexpr size_t typedTimeFxCapacity = 16;
    std::array<TypedTimeFxSlot, typedTimeFxCapacity> typedTimeFxPool {};
    std::array<TypedTimeFxSlot, 64> arrangerPadTimeFxPool {};
    size_t arrangerPadTimeFxClearIndex = 0;
    size_t typedTimeFxClearIndex = 0; // audio-thread-only incremental cleanup



    std::array<std::atomic<bool>, 16> shiftedPadConsumed {};
    void editPatternStep(int pattern, int pad, int step, uint8_t value);
    void undoPatternStep(bool redo);

    enum class RollingStage { Closed, Preparing, Select, Confirm, Saving, Error };
    std::atomic<RollingStage> rollingStage {RollingStage::Closed};
    opensampl_rolling::StereoHistory rollingAudio {audio_rate * 20, audio_rate * 4};
    struct RollingSlice {
        int pad = -1; // -1 for an unreserved take that can be assigned to any pad
        std::vector<uint32_t> frames;
    };
    std::vector<RollingSlice> rollingSlices;
    const std::vector<uint32_t>* rollingAudioForPad(size_t pad) const;
    std::array<bool, 128> rollingDestinations {};
    std::array<bool, 16> rollingConsumedPads {};
    uint64_t rollingEnd = 0, rollingRequest = 0;
    int rollingBank = 0, rollingSequence = 0;
    std::atomic<bool> mainSampleRecorder {false};
    int mainSampleRecordPad = -1;
    struct MainSampleRecordSlice {
        int pad = -1;
        size_t start = 0;
        size_t end = 0;
        bool closed = false;
        bool micStart = false;
        size_t stopFrame = 0;
        bool micStop = false;
    };
    std::vector<MainSampleRecordSlice> mainSampleRecordSlices; // guarded by insertAutomationMutex
    bool assignRecordedSample = false;
    bool mainSampleRecorderSurface(const SurfaceEvent&);
    void prepareRecordedSampleAssignment(size_t frames);
    juce::String rollingMessage;
    bool rollingSurface(const SurfaceEvent&);
    bool rollingLights(SurfaceLights&);
    void drawRollingCapture(juce::Graphics&);
    void serviceRollingCapture();
    struct Sample {
        // Source-file descriptor kept separately from decoded audio. Future
        // background streaming can use this without reparsing the WAV header.
        struct Source {
            uint64_t dataOffset = 0;
            uint64_t dataBytes = 0;
            uint16_t encoding = 0, channels = 0, bits = 0, blockAlign = 0;
            uint32_t sampleRate = 0;
        } source;
        std::vector<float> stereo; // Interleaved stereo, normalized floating point
        double rate = 44100.0;
        juce::String name;
        juce::String path;
        size_t frames() const { return stereo.size() / 2; }
    };
    const opensampl_sample_edit::Waveform& sampleEditWaveform(
        const std::shared_ptr<const Sample>&, opensampl_sample_edit::WaveformView);
    std::weak_ptr<const Sample> sampleEditWaveSource, sampleEditWaveIndexSource, sampleEditWaveJobSource;
    opensampl_sample_edit::WaveformView sampleEditWaveView {0., 1.};
    opensampl_sample_edit::Waveform sampleEditWavePeaks {};
    std::vector<float> sampleEditWaveIndex;
    std::future<std::vector<float>> sampleEditWaveJob;
    std::atomic<bool> trimFocusEnd {false};
    enum class TrimAdjustment { Fader, ZoomStep, FrameStep };
    void adjustTrimMarker(unsigned pad, bool start, int amount, TrimAdjustment);
    static constexpr std::array<int, 16> sampleEditToolTabs {{
        12, 13, 14, 15, 8, 9, 10, 11, 4, 5, 6, 7, 0, 1, 2, 3
    }};
    static constexpr std::array<int, 16> shiftedSampleEditToolTabs {{
        6, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1
    }};
    const std::array<int, 16>& sampleEditTools(bool shifted) const {
        return shifted ? shiftedSampleEditToolTabs : sampleEditToolTabs;
    }
    static constexpr int sampleToolsX = 12, sampleToolsY = 60;
    static constexpr int sampleToolsDX = 75, sampleToolsDY = 37;
    static constexpr int sampleToolsW = 70, sampleToolsH = 32;
    std::atomic<bool> sampleEditToolsOpen {false};
    int sampleEditToolsReturnPage = 0;
    std::array<bool, 16> sampleEditToolsConsumed {};
    bool sampleEditToolsSurface(const SurfaceEvent&);
    void openSampleEditTool(int tab);
    void restoreRecordedChopMarkers(int sequence, int source);
    void drawSampleEditTools(juce::Graphics&);
    void applySampleOfflineEdit(bool reduceBits);
    int sampleBitDepth = 12, sampleChannelMode = 0;
    void setPadFade(unsigned pad, bool fromStart, float value);
    void publishPadPerformance(unsigned pad);
    std::atomic<bool> padMuteTargetsOpen {false};
    std::atomic<int> padMuteTargetBank {0};
    std::array<bool, 16> padMuteTargetsConsumed {};
    bool padMuteTargetsSurface(const SurfaceEvent&);
    void drawPadMuteTargets(juce::Graphics&);
    std::atomic<int> editTab {0}; // Trim Chop Pad Tune Env EQ LFO Stretch Loop
    bool sampleLfoTiming = false;
    std::atomic<int> editControl {0};
    int sampleEditFieldCount(int tab) const;
    int sampleEditControlContext() const;
    int sampleEditFaderContext = -1, sampleEditFaderPosition = 0;
    // Chop editing state belongs to the editor, not the pad voice engine.
    std::atomic<bool> manualChopMode {false};
    bool thresholdChopMode = false;
    bool chopZeroSnap = false;
    static float snapChopMarker(const Sample* sample, float requested, float low, float high,
                                float start = 0.f, float end = 1.f, float direction = 0.f);
    float editChopMarker(const Sample* sample, float requested, float low, float high,
                         float start = 0.f, float end = 1.f, float direction = 0.f) const;
    void snapChopRegions(unsigned pad);
    void setChopRegionCount(unsigned pad, int count);
    void snapThresholdMarkers();
    void toggleChopZeroSnap();
    void setManualChopEdge(int marker, bool startEdge, float position, int count, bool gesture = false);
    int manualEdgeGesture = -1;
    Clock::time_point manualEdgeTime{};
    int thresholdSensitivity = 55;
    int previewSensitivity = -1;
    int thresholdPreviewPad = -1, thresholdPreviewSequence = -1;
    std::shared_ptr<const Sample> thresholdSource;
    float thresholdStart = 0.f, thresholdEnd = 1.f;
    opensampl_sample_analysis::Onsets thresholdOnsets;
    std::vector<float> thresholdBoundaries;
    std::array<bool, 16> automaticChopPadConsumed {};
    void refreshThresholdPreview(unsigned pad);
    bool thresholdPreviewReady(unsigned pad, const Sample* sample, float start, float end) const;
    int automaticChopFrames(unsigned pad, const Sample&, const std::vector<float>*,
                            std::array<size_t, 17>&) const;
    std::future<opensampl_sample_analysis::Result> tuneAnalysis;
    std::future<opensampl_sample_analysis::Result> pitchKeyAnalysis;
    int pitchKeyChannel = -1, pitchKeySlot = -1, pitchKeyInstrumentSequence = -1;
    float pitchKeyOriginalRoot = 0.f, pitchKeyOriginalScale = 0.f;
    juce::String pitchKeyMessage;
    void startPitchKeyAnalysis(int channel, int slot);
    void servicePitchKeyAnalysis();
    opensampl_sample_analysis::Result analyzedTune;
    std::shared_ptr<const Sample> analyzedSample;
    float analyzedStart = 0.f, analyzedEnd = 1.f;
    enum class SampleEditAction { Crop, Normalize, BitDepth, Channels, Pitch, Stretch };
    struct SampleEditTarget {
        unsigned pad;
        int sequence;
        std::shared_ptr<const Sample> sample;
    };
    struct SampleEditJob {
        SampleEditAction action;
        SampleEditTarget target;
        float start = 0.f, end = 1.f, speed = 1.f, fine = 0.f;
        int pitch = 0;
        std::array<int, 4> stretchValues {};
        bool lengthOnly = false;
        bool analyzedTrim = false;
    };
    struct SampleEditResult {
        std::shared_ptr<const Sample> sample;
        juce::String message;
        int tempo = 0, key = -1;
    };
    struct SampleEditFeedback {
        SampleEditAction action;
        unsigned pad;
        int sequence;
        std::weak_ptr<const Sample> sample;
        juce::String message;
    };
    std::future<SampleEditResult> sampleEditTask;
    std::optional<SampleEditJob> sampleEditJob;
    std::optional<SampleEditFeedback> sampleEditFeedback;
    std::optional<SampleEditTarget> normalizeTarget;
    SampleEditTarget sampleEditTarget(unsigned pad) const;
    void setSampleEditFeedback(SampleEditAction, const SampleEditTarget&, const juce::String&);
    void clearSampleEditFeedback(SampleEditAction);
    juce::String sampleEditStatusFor(SampleEditAction) const;
    bool canStartSampleEdit(const SampleEditJob&);
    bool startSampleEdit(SampleEditJob, std::function<SampleEditResult()>);
    static SampleEditResult saveSampleEdit(const juce::File& root, const char* folder,
                                           const Sample& source, const char* suffix,
                                           std::vector<float> pcm, unsigned channels,
                                           const char* success);
    void requestSampleNormalize();
    void normalizeSelectedSample(const SampleEditTarget&);
    enum class SampleStretchMode { TempoKey, Encoder, Varispeed };
    SampleStretchMode sampleStretchMode = SampleStretchMode::Encoder;
    int sampleStretchPercent = 100;
    void applySamplePitchEdit(unsigned pad);
    // BPM 0 is Auto/Project and target -1 is Keep. Key -1 is Auto/Keep, -2 is Scales.
    static constexpr std::array<int, 4> defaultStretchValues {{0, 0, -1, -1}};
    void setSampleStretchValue(unsigned pad, int control, int value);
    bool startSampleStretch(unsigned pad, double ratio = 0.0, double pitch = 0.0);
    void serviceSampleEdit();
    void startTuneAnalysis(unsigned pad);
    void trimSelectedSample();
    using FlattenSettings = opensampl_sample_flatten::Settings;
    int flattenPad = -1, flattenSequence = -1;
    FlattenSettings flattenSettings;
    std::shared_ptr<const Sample> flattenSource;
    std::future<std::shared_ptr<const Sample>> flattenTask;
    juce::String flattenMessage;
    bool flattenSurface(const SurfaceEvent&);
    void drawFlatten(juce::Graphics&);
    FlattenSettings flattenParameters(unsigned pad) const;
    void startFlatten();
    void serviceFlatten();
    int timeCorrectPattern = -1, timeCorrectGrid = 0;
    bool timeCorrectSurface(const SurfaceEvent&);
    void drawTimeCorrect(juce::Graphics&);
    static bool writeFloatWav(const juce::File&, const float*, size_t, uint32_t, unsigned channels = 2);
    struct StemResult {
        std::array<std::shared_ptr<const Sample>, 4> samples {};
        juce::String message;
    };
    juce::File sampleStorageRoot() const;
    bool stemSurface(const SurfaceEvent&);
    void drawStems(juce::Graphics&, const juce::String& source);
    void startStemSeparation(bool smartKit = false);
    void serviceStemSeparation();
    struct SmartHit {
        std::shared_ptr<const Sample> sample;
        int category = 0;
        std::array<float, 25> peaks {};
    };
    enum class SmartKitStage { Closed, Setup, Separating, Analyzing, Review, Saving };
    enum class SmartKitMode { Drums, Bass, Melodic, Vocals, Full, Chromatic, Count };
    int smartKitStemMask() const;
    SmartKitMode smartKitMode = SmartKitMode::Drums;
    SmartKitStage smartKitStage = SmartKitStage::Closed;
    std::atomic<int> smartKitPadLights {-1};
    juce::String smartKitStatus;
    int smartKitSensitivity = 2, smartKitPad = 0, smartKitSequence = 0, smartKitTarget = -1;
    std::array<bool, 16> smartKitConsumed {};
    decltype(StemResult::samples) smartKitStems;
    std::vector<SmartHit> smartKitHits;
    std::future<std::vector<SmartHit>> smartKitAnalysis;
    std::future<juce::File> smartKitSave;
    std::shared_ptr<std::atomic<bool>> smartKitCancel = std::make_shared<std::atomic<bool>>(false);
    bool smartKitSurface(const SurfaceEvent&);
    void openSmartKit();
    void drawSmartKit(juce::Graphics&);
    void serviceSmartKit();
    void startSmartKitAnalysis();
    void startSmartKitSave();
    void closeSmartKit();
    enum class GenerateStage { Closed, Prompt, Confirm, Running, Done, Error };
    struct GenerateResult {
        juce::File file;
        juce::String message;
    };
    std::atomic<GenerateStage> generateStage {GenerateStage::Closed};
    opensampl_lyrics::Editor generateEditor {180};
    int generatePad = 0, generatePattern = 0, generateLength = 0;
    bool generateUseContext = true;
    std::array<bool, 16> generateConsumedPads {};
    std::shared_ptr<const Sample> generateOriginal;
    juce::String generateContext, generateMessage;
    std::future<GenerateResult> generateTask;
    std::atomic<bool> generateCancel {false};
    std::atomic<int> generateProgress {0};
    bool generationSurface(const SurfaceEvent&);
    void drawGeneration(juce::Graphics&);
    void openGeneration();
    void startGeneration();
    void serviceGeneration();
    juce::String generationContext() const;
    const char* generationProgressionGenre() const;
    std::future<StemResult> stemTask;
    std::atomic<bool> stemCancel {false};
    std::atomic<int> stemProgress {0};
    int stemSelection = 0, stemMask = 15, stemSequence = -1;
    std::array<int,4> stemDestinations {{-1,-1,-1,-1}}, stemJobPads {};
    std::array<std::shared_ptr<const Sample>,4> stemDestinationsBeforeJob {};
    juce::String stemStatus, stemSourceName;
    std::shared_ptr<const juce::String> stemLiveMessage;
    std::atomic<bool> manualChopRunning {false};
    std::atomic<bool> manualChopClearConfirm {false};
    std::atomic<int> manualChopSource {-1};
    // Manual chops are immutable pad assignments, independent of sorted edit markers.
    std::atomic<int> manualSliceCount {0};
    std::atomic<bool> chopFocusRight {false}, chopFollowMarker {true};
    bool chopWheelHeld = false, chopWheelPanned = false;
    float chopViewStart(unsigned pad, float span) const;
    float chopPlaybackPosition() const;
    std::atomic<float> chopViewportCentre {0.5f}; // normalized horizontal scroll position
    // Audio-thread cut request: direct chop auditions are monophonic.
    std::atomic<int> manualAuditionPad {-1};
    std::atomic<unsigned> manualAuditionSerial {0};
    unsigned lastManualAuditionSerial = 0;
    std::array<std::atomic<float>, 16> manualSliceStarts {};
    std::array<std::atomic<float>, 16> manualSliceEnds {};
    std::shared_ptr<const Sample> manualSourceSample;
    float manualSourceStart = 0.0f, manualSourceEnd = 1.0f;
    float manualLastBoundary = 0.0f;
    struct ChopTuning {
        int pitch;
        float fine;
        bool reverse;
        bool operator==(const ChopTuning& other) const {
            return pitch == other.pitch && fine == other.fine && reverse == other.reverse;
        }
    };
    std::array<std::optional<ChopTuning>, 16> manualChopTunings {};
    struct ManualChopSnapshot {
        int count = 0;
        std::array<float, 16> starts{}, ends{};
        std::array<std::optional<ChopTuning>, 16> tunings{};
        bool operator==(const ManualChopSnapshot& other) const {
            return count == other.count &&
                std::equal(starts.begin(), starts.begin() + count, other.starts.begin()) &&
                std::equal(ends.begin(), ends.begin() + count, other.ends.begin()) &&
                std::equal(tunings.begin(), tunings.begin() + count, other.tunings.begin());
        }
    };
    struct SavedManualChops {
        std::weak_ptr<const Sample> sample;
        ManualChopSnapshot markers;
        float sourceStart = 0.f, sourceEnd = 1.f;
        bool operator==(const SavedManualChops& other) const {
            return !sample.owner_before(other.sample) && !other.sample.owner_before(sample) &&
                sourceStart == other.sourceStart && sourceEnd == other.sourceEnd && markers == other.markers;
        }
    };
    std::map<std::pair<int, unsigned>, SavedManualChops> savedManualChops;
    void rememberManualChops(bool keepEmpty = false);
    bool restoreSavedManualChops(int sequence, unsigned pad);
    std::vector<ManualChopSnapshot> manualChopUndo, manualChopRedo;
    ManualChopSnapshot captureManualChopSnapshot() const;
    void restoreManualChopSnapshot(const ManualChopSnapshot& snapshot);
    void checkpointManualChop();
    void undoManualChop(bool redo);


    std::atomic<bool> chopMarkerSelected {true};
    int chopK3Last = -1;

    using PadFlashDeadlines = std::array<std::atomic<int64_t>, 128>;
    std::array<PadFlashDeadlines, 128> sequencePadFlashUntilMs {};
    PadFlashDeadlines arrangementPadFlashUntilMs {};
    void flashPlaybackPad(unsigned pad, int sequence);

    struct PadLayer {
        std::shared_ptr<const Sample> sample; // Layer 1 uses the pad's main sample.
        float start = 0.f, end = 1.f, gain = 1.f, pan = 0.f, tune = 0.f;
        int low = 0, high = 127;
        bool muted = false, reverse = false;
        size_t loopBegin = 0, loopEnd = 0, loopCrossfade = 0;
        bool keygroup = false, fixedPitch = false;
        opensampl_keygroup::Envelope envelope;
        float velocitySensitivity = 1.f;
    };
    static constexpr int maxPortamentoMs = 500;
    enum class PadNoteOrigin : uint8_t { Sequence, Levels, External, Other };
    struct GlideLane {
        uint64_t clip = 0;
        size_t midiPort = 0;
        unsigned generation = 0, pad = 0;
        int sequence = -1, track = -1, midiChannel = -1;
        PadNoteOrigin origin = PadNoteOrigin::Other;
        int64_t songSegmentStart = -1;
        bool operator==(const GlideLane& other) const {
            return clip == other.clip && midiPort == other.midiPort && generation == other.generation &&
                pad == other.pad && sequence == other.sequence && track == other.track &&
                midiChannel == other.midiChannel && origin == other.origin &&
                songSegmentStart == other.songSegmentStart;
        }
    };
    struct GlidePitch {
        GlideLane lane;
        int pitch = 60;
        uint64_t stamp = 0;
    };
    // Audio-thread history outlives individual sample voices.
    std::array<std::array<GlidePitch, 4>, 512> glidePitches {};
    uint64_t glidePitchStamp = 0;
    int rememberGlidePitch(const GlideLane& lane, int pitch);
    enum class LayerPlay : uint8_t { Cycle, Velocity, Random };
    struct PadLayers {
        LayerPlay mode = LayerPlay::Velocity;
        std::array<PadLayer, 4> layers;
    };
    struct KeygroupZone {
        int low = 0, high = 127;
        PadLayers samples;
    };
    struct KeygroupProgram {
        juce::File program, pack;
        std::vector<KeygroupZone> zones;
        std::shared_ptr<const Sample> firstSample;
        unsigned polyphony = 0;
        const opensampl_keygroup::Envelope& defaultEnvelope() const;
    };
    bool installKeygroup(unsigned pad, int sequence, std::shared_ptr<const KeygroupProgram>);
    static bool isKeygroupProgram(const juce::File&);
    static juce::File keygroupPack(const juce::File& program, const juce::File& root);
    bool padLayersOpen = false;
    int padLayerRow = 0;
    std::array<bool, 16> padLayerConsumed {};
    bool padLayersSurface(const SurfaceEvent&);
    void drawPadLayers(juce::Graphics&);
    using ProjectMediaWriter = std::function<std::string(const std::string&)>;
    void writePadLayers(std::ostream&, const PadLayers*, const ProjectMediaWriter&) const;
    bool readPadLayers(std::istream&, std::shared_ptr<const PadLayers>&, const juce::File& projectDirectory);
    bool writeCollectedKeygroup(const KeygroupProgram&, const juce::File& target,
                                const std::function<juce::File(const juce::File&)>& copySample) const;
    std::array<std::array<uint8_t, 128>, 128> layerCycle {}; // audio thread
    uint32_t layerRandom = 0xd0c4fadeu; // audio thread
    uint32_t layerStrikeCounter = 0; // audio thread

    struct Slot {
        std::shared_ptr<const Sample> sample; // atomic_load/store across threads
        std::shared_ptr<const PadLayers> layers; // atomic_load/store across threads
        std::shared_ptr<const KeygroupProgram> keygroup;
        std::atomic<unsigned> keygroupEnvelopeEdits {0};
        std::atomic<float> start {0.0f};
        std::atomic<float> end {1.0f};
        std::atomic<bool> gated {false}, mono {true};
        std::atomic<int> muteGroup {0};
        std::atomic<int> linkedPad {-1};
        std::atomic<float> fadeIn {0.f}, fadeOut {0.f};
        std::array<std::atomic<uint64_t>, 2> muteTargets {};
        std::atomic<int> articulation {0}, articulationRate {3}, articulationHits {3};
        std::atomic<int> drumIcon {0};
        std::atomic<int> padColour {0};
        std::atomic<int> portamentoMs {0};
        std::atomic<float> gain {1.0f};
        std::atomic<float> pan {0.0f};
        std::atomic<int> pitch {0}; // semitone offset, -24..+24
        std::atomic<bool> muted {false};
        std::atomic<bool> reverse {false};
        std::atomic<bool> loop {false};
        std::atomic<float> attack {0.001f}, decay {0.12f}, sustain {1.f}, release {0.006f};
        std::atomic<float> eqLow {0}, eqMid {0}, eqHigh {0}; // -12..12 dB
        std::atomic<float> modRate {2}, modDepth {0}; // depth on the legacy 0–12 scale
        std::atomic<int> modShape {0}, modTarget {0}, modDivision {0};
        std::atomic<bool> modFree {false};
        std::atomic<int> chopCount {16}; // slices 2..16
        std::atomic<int> chopMarker {1}; // selected internal boundary, 1..count-1
        std::array<std::atomic<float>, 17> chopPositions {}; // normalized slice boundaries
        Slot() { for (int i=0;i<=16;++i) chopPositions[size_t(i)].store(float(i)/16.0f); }
        std::atomic<float> zoom {1.0f}; // editor viewport 1..16
        std::atomic<float> fineTune {0.0f}; // cents -100..100
        std::atomic<float> stretch {1}; // legacy varispeed ratio
        std::array<int, 4> stretchValues = defaultStretchValues;

    };
    static opensampl_sample_lfo::Settings readPadLfo(const Slot&);
    static void resetPadLfo(Slot&);
    std::array<Slot, 128> slots;
    std::array<std::shared_ptr<const opensampl_input_fx::PadEq6>, 128> sampleEq6Profiles;
    // Per-sequence sound kits. Immutable PCM is shared; editable pad state is copied.
    // Tune can edit the current Chop workspace before B3 assigns it to pads.
    std::array<Slot, 16> chopTuneSlots;
    int chopTuneSource = -1, chopTuneSequence = -1, chopTuneMode = -1;
    int chopTuneCount = 0, chopTuneSelected = 0;
    int chopWorkspaceSequence = -1, chopWorkspaceMode = 0;
    const char* manualChopAssignError = nullptr;
    std::map<std::pair<int, unsigned>, std::weak_ptr<const Sample>> assignedChopSamples;
    std::shared_ptr<const Sample> chopTuneSample;
    std::array<bool, 16> chopTunePadConsumed {};
    void refreshChopTune(unsigned source, bool manual);
    void clearChopTune();
    void publishRecordedChopTune(const Slot&, int control);
    void requestChopPreview(std::shared_ptr<const Sample> sample, size_t first, size_t last,
                            double pitch, bool reverse, bool direct = false, float gain = 1.f);
    std::shared_ptr<const Sample> renderChopPitch(const Sample& source, size_t first, size_t last,
                                                   double pitch, bool save);
    bool auditionRecordedChop(unsigned pad, std::shared_ptr<const Sample> sample, size_t first, size_t last,
                              double pitch, bool reverse, unsigned velocity);
    void recordPadNote(unsigned pad, int pitch, unsigned velocity, opensampl::ChopSlice chop = {});
    bool chopTuneSurface(const SurfaceEvent&);
    bool chopTuneInEditor = false;
    bool tuningChops() const { return chopTuneInEditor && page.load() == 1 && editTab.load() == 3 && chopTuneCount > 0 &&
        selectedPad.load() == chopTuneSource && activePattern.load() == chopTuneSequence &&
        chopTuneSample == std::atomic_load(&slots[size_t(chopTuneSource)].sample); }
    const Slot* stagedChopTune(unsigned source, unsigned slice, int mode) const;

    struct PadAssignment {
        std::shared_ptr<const KeygroupProgram> keygroup;
        unsigned keygroupEnvelopeEdits = 0;
        std::shared_ptr<const Sample> sample;
        std::shared_ptr<const PadLayers> layers;
        std::shared_ptr<const opensampl_input_fx::PadEq6> eq6;
        float start=0, end=1, gain=1, pan=0, attack=.001f, decay=.12f, sustain=1.f, release=.006f;
        float eqLow=0, eqMid=0, eqHigh=0, modRate=2, modDepth=0, zoom=1, fineTune=0, stretch=1;
        int modShape=0, modTarget=0, modDivision=0;
        bool modFree=false;
        int pitch=0, chopCount=16, chopMarker=1, muteGroup=0, drumIcon=0, linkedPad=-1;
        bool gated=false, muted=false, reverse=false, loop=false;
        float fadeIn=0.f, fadeOut=0.f;
        std::array<uint64_t, 2> muteTargets {};
        int articulation=0, articulationRate=3, articulationHits=3;
        std::array<float,17> chopPositions {};
        std::array<int, 4> stretchValues = defaultStretchValues;
        bool mono = true;
        int padColour = 0;
        int portamentoMs = 0;
        PadAssignment() { for (int i=0;i<=16;++i) chopPositions[size_t(i)]=float(i)/16.0f; }
    };
    struct InsertCoeffs {
        float ratio=1, makeup=1, attack=0, release=0, knee=0;
        float drive=1, tone=0, output=1, fast=0, slow=0, sustain=0, highPass=0;
        int saturationKind=0;
        float limiterRelease=0, limiterCeiling=1, autoPanStep=0, deEsserCoefficient=0;
        std::array<std::array<float, 5>, 6> eq {};
        int tailFrames = 0;
    };
    struct PadInsertAssignment {
        bool enabled=false;
        int type=0, preset=-1;
        float amount=.5f, mix=1.0f;
        std::array<float,6> extra {};
        std::array<float,20> eq {};
        std::shared_ptr<const InsertCoeffs> prepared;
    };
    static InsertCoeffs preparePadInsert(const PadInsertAssignment&);
    static void prepareSavedPadInsert(PadInsertAssignment&);
    struct LiveInsertCache {
        PadInsertAssignment key;
        InsertCoeffs coefficients;
    };
    std::array<std::array<LiveInsertCache, padInsertSlots>, 128> liveInsertCache;
    opensampl_fx::ExtendedPadFxPool extendedPadFx;
    std::array<opensampl_fx::ExtendedPadBus,64> extendedPadBuses {};
    uint64_t activeExtendedPadBuses = 0;
    using InsertKit = std::array<std::array<PadInsertAssignment,padInsertSlots>,128>;
    std::array<std::unique_ptr<InsertKit>,128> sequenceInsertKits {};
    using SoundKit = std::array<PadAssignment,128>;
    std::array<std::unique_ptr<SoundKit>,128> sequenceKits {};
    // Immutable audio-thread views of each sequence; never read mutable sequenceKits in render().
    std::array<std::shared_ptr<const SoundKit>,128> playbackSoundKits {};
    std::array<std::shared_ptr<const InsertKit>,128> playbackInsertKits {};
    void publishSequenceSoundKit(int sequence);
    std::array<float, 20> sampleEq6Parameters(unsigned pad) const;
    void setSampleEq6(unsigned pad, int parameter, float value);
    int sampleEq6Parameter = 0;
    void publishSampleEditFields(unsigned pad, int tab, int control);
    void captureSoundKit(int sequence);
    void setLinkedPad(unsigned pad, int choice);
    int linkedPadForNote(const midi_grid::Note&) const;
    std::vector<midi_grid::Note> notesWithPadLinks(const std::vector<midi_grid::Note>&) const;
    void captureSoundKitPad(int sequence, unsigned pad, bool publish = true);
    void restoreSoundKit(int sequence);
    void leaveManualChopAudition();
    bool assignManualChopsToNewSequence();

    using InstrumentAssignment = opensampl_instruments::Assignment;
    std::array<std::shared_ptr<const InstrumentAssignment>, 128> sequenceInstruments {};
    std::atomic<int> instrumentPage {0}, instrumentChoice {0}, instrumentParameter {0}, instrumentPresetChoice {0};
    bool instrumentSurface(const SurfaceEvent&);
    int instrumentPadPitch(unsigned pad) const noexcept;
    void setInstrumentOutput(size_t sequence, float level);
    bool instrumentMixerSurface(const SurfaceEvent&);
    void drawInstrumentMixer(juce::Graphics&, const InstrumentAssignment&);
    std::shared_ptr<const InstrumentAssignment> instrumentInsertSnapshot;
    std::atomic<int> instrumentFxMeterBus {-1};
    int instrumentInsertSequence = -1;
    bool instrumentInsertsVisible() const;
    bool mixerInsertEditorOpen() const;
    int mixerInsertEditorChannel() const;
    static size_t mixerInsertEditorIndex(int channel);
    void syncInstrumentInsertEditor();
    void publishInstrumentInsertEdits();
    void prepareInstrumentMixers();
    static void loadInstrumentFxSlot(opensampl_input_fx::Slot&, const opensampl_instruments::MixerInsert&);
    const opensampl_input_fx::State& instrumentFxDisplayState(size_t slot) const;
    opensampl_input_fx::State instrumentFxEmptyDisplay;
    std::atomic<float> instrumentMixerPeakL {0.f}, instrumentMixerPeakR {0.f};
    struct InstrumentMixerBus {
        int sequence = -1, track = -1;
        unsigned tail = 0, tailFrames = 0, configuredBlock = 0;
        uint64_t lastInputFrame = 0;
        float left = 0.f, right = 0.f;
        opensampl_input_fx::Chain chain;
        std::array<std::atomic<unsigned>, opensampl_input_fx::inputSlots> prepare {};
    };
    std::array<InstrumentMixerBus, 32> instrumentMixerBuses {};
    unsigned instrumentMixerBlock = 0;
    uint64_t instrumentMixerFrame = 0;
    uint64_t sampleLfoFrame = 0;
    double sampleLfoBeats = 0.;
    std::array<std::array<opensampl_sample_lfo::PadClock, 128>, 128> padLfoClocks {};
    std::atomic<bool> clearPadLfoClocks {false};
    void drawInstrument(juce::Graphics&);
    void drawXLand(juce::Graphics&, const InstrumentAssignment*, int);
    int instrumentBrowserCount() const;
    juce::String instrumentDisplayName(const InstrumentAssignment&) const;
    bool loadExternalInstrument(int sequence, uint32_t uid);
    void loadInstrumentPreset(int sequence, opensampl_instruments::Instrument type, int preset);
    juce::File instrumentPresetFolder() const;
    void scanUserInstrumentPresets();
    bool saveUserInstrumentPreset(const InstrumentAssignment&);
    bool recallUserInstrumentPreset(int sequence, opensampl_instruments::Instrument type);
    bool userInstrumentPresetSurface(const SurfaceEvent&, int mode, int sequence, const InstrumentAssignment&);
    void drawUserInstrumentPresets(juce::Graphics&, int mode, const InstrumentAssignment&);
    std::vector<juce::File> userInstrumentPresets;
    int userInstrumentPresetRow = 0;
    opensampl_lyrics::Editor userInstrumentPresetName {48};
    juce::String userInstrumentPresetMessage;
    std::shared_ptr<const opensampl_xland::Program> loadXLandProgram(int index, juce::String* error = nullptr);
    void requestXLandLoad(int sequence, int preset, std::optional<opensampl_instruments::Controls> controls = {});
    void serviceXLandLoad();
    std::mutex xlandLibraryLock;
    juce::var xlandCatalog;
    juce::Time xlandCatalogStamp;
    struct XLandCachedAudio { std::weak_ptr<const opensampl_xland::Audio> pcm; double rate = 44100.; };
    std::map<std::string, XLandCachedAudio> xlandAudio;
    std::array<std::weak_ptr<const std::vector<opensampl_xland::Region>>, 84> xlandRegions;
    std::array<std::weak_ptr<const opensampl_xland::Program>, opensampl_xland::programCount> xlandPrograms;
    // Loader owns the final audio-buffer reference; a retiring voice cannot free PCM.
    std::vector<std::shared_ptr<const opensampl_xland::Program>> xlandResidentPrograms;
    std::future<std::shared_ptr<const opensampl_xland::Program>> xlandLoad;
    std::shared_ptr<const InstrumentAssignment> xlandPrevious;
    std::optional<opensampl_instruments::Controls> xlandLoadControls;
    int xlandLoadSequence = 0, xlandLoadPreset = 0;
    bool xlandDiscard = false;
    std::unique_ptr<opensampl_stream::WavMultiVoiceScheduler> xlandStream =
        std::make_unique<opensampl_stream::WavMultiVoiceScheduler>(opensampl_stream::WavDescriptor{});
    bool xlandStreamStarted = false;
    juce::String xlandStatus, xlandLoadError;
    // Off, view, or view with controls. The mode starts off on every boot.
    enum class DisplayLayout : uint8_t { Main, Page, Overlay };
    std::atomic<DisplayLayout> displayLayout {DisplayLayout::Main};
    struct IdleDisplay {
        std::array<int, 13> values {};
        uintptr_t sample = 0, instrument = 0;
        uint16_t assigned = 0;
    };
    IdleDisplay lastIdleDisplay;
    bool wasIdleMain = false, wasDisplayLive = false;
    Clock::time_point nextDisplayProbe {}, nextFallbackDraw {};
    std::atomic<bool> displayInputChanged {false};
    DisplayLayout drawingLayout = DisplayLayout::Overlay;
    int drawingTab = 0;
    juce::Image pageFrame;
    static bool legacyRemoteUnavailable();
    void startNetworkRemote();
    void serviceNetworkRemote();
    void stopNetworkRemote();
    void runNetworkRemote();
    std::atomic<bool> networkRemoteStop {false};
    std::atomic<bool> networkRemoteListening {false};
    std::atomic<bool> networkRemoteViewing {false};
    std::thread networkRemoteWorker;
    struct NetworkInput { char action; int x; int y; };
    std::mutex networkRemoteLock;
    std::deque<NetworkInput> networkInputs;
    std::shared_ptr<const juce::MemoryBlock> networkFrame;
    Clock::time_point networkNextFrame {}, networkInputDeadline {};
    bool networkHeld = false;
    std::atomic<uint8_t> remoteMode {0};
    std::atomic<bool> studioMode{false}, studioConnected{false}, studioPlaying{false};
    std::atomic<uint32_t> studioTick{0};
    bool studioShift = false, studioExitPending = false;
    std::optional<opensampl_controller::Message> studioCommand;
    opensampl_controller::SnapshotReceiver studioClipsIncoming, studioNotesIncoming;
    std::shared_ptr<const opensampl_controller::Snapshot> studioClips, studioNotes;
    std::optional<opensampl_controller::Message> studioClipAck, studioNoteAck;
    std::atomic<unsigned> studioView{1}, studioSelection{0}, studioTempo{120},
                          studioPatternLength{4096}, studioNoteRow{0}, studioMixerTrack{0};
    std::atomic<int> studioPixelsPerBar{33}, studioVisibleTracks{4};
    std::atomic<unsigned> studioGrabbedClip{0};
    std::atomic<int> studioCursorBar{0}, studioCursorTrack{0};
    std::optional<opensampl_controller::Message> studioPlacement;
    std::atomic<unsigned> studioMeter{0};
    std::array<std::atomic<uint32_t>,32> studioMixer{}, studioPeaks{};
    int studioPage() const;
    Clock::time_point studioHeartbeat{}, studioDeadline{};
    std::atomic<bool> remotePaired {false};
    std::string remoteAddress; // MIDI-thread-owned session
    Clock::time_point remoteDeadline {};
    uint16_t remoteToken = 0;
    bool remoteAckPending = false;
    uint32_t remoteButtonsHeld = 0, remotePadsHeld = 0;
    int remotePointerPad = -1, remotePointerButton = -1;
    void releaseRemoteControls();
    void remoteButton(unsigned, bool, uint64_t = 0);
    void remotePad(unsigned, uint8_t, uint64_t = 0);
    void remotePointerPress(int, int, uint64_t, bool localMouse = false);
    void drawContent(juce::Graphics&);
    void serviceUsbMouse();
    void drawUsbMouse(juce::Graphics&);
    void applyUsbMouseEvents(const UsbMouse::Poll&);
    bool canMouseEditArranger() const;
    bool beginArrangerMouse(int x, int timelineY, int firstBar, int barWidth,
                            int firstTrack, int rows, int rowHeight);
    void updateArrangerMouse();
    void endArrangerMouse(bool commit);
    UsbMouse usbMouse;
    UsbHostSession usbHost;
    Clock::time_point usbHostNextPoll {};
    bool usbHostDialog = false, usbHostModulesPending = false;
    int usbHostDeviceScroll = 0;
    void serviceUsbHost();
    bool usbHostSurface(const SurfaceEvent&);
    void drawUsbHost(juce::Graphics&);
    struct MouseDrag {
        enum class Action { Move, TrimLeft, TrimRight };
        opensampl_playlist::Clip original;
        std::optional<opensampl_playlist::Clip> preview;
        int x = 0, y = 0, firstBar = 0, barWidth = 0, firstTrack = 0, rows = 0, rowHeight = 0;
        std::vector<int> trackRows;
        Action action = Action::Move;
        bool moved = false;
    };
    std::optional<MouseDrag> mouseDrag;
    bool usbMouseConnected = false, usbMouseDown = false, mouseUsesRemote = false;
    int mouseX = 160, mouseY = 120, mouseDeltaX = 0, mouseDeltaY = 0, mouseWheel = 0;
    std::array<bool, 64> mouseButtonEdges {};
    size_t mouseButtonEdgeCount = 0;
    void remotePointerRelease();
    void remotePointerMove(int x, int y, uint64_t timestamp);
    void remoteControl(SurfaceControl, uint8_t value, uint64_t timestamp);
    int remoteFaderTop = 0, remoteFaderBottom = 0;
    void endRemoteSession();
    static constexpr int settingsCardRow = 4, settingsRemoteRow = 5, settingsManualRow = 6, settingsGenerateRow = 7;
    static constexpr int settingsUsbOutputRow = 8, settingsAboutRow = 9, settingsStudioRow = 10;
    static constexpr int settingsTextSizeRow = 11, settingsUsbHostRow = 12, settingsVisibleRows = 6;
    static constexpr int settingsMidiClockRow = 13, settingsMidiOutRow = 14, settingsMidiChannelRow = 15, settingsLiveMidiRow = 16;
    static constexpr int settingsMidiGroupRow = 17;
    static constexpr std::array settingsMidiRows {settingsMidiClockRow, settingsMidiOutRow,
                                                  settingsMidiChannelRow, settingsLiveMidiRow};
    static constexpr int settingsMidiGroupIndex = 8;
    bool settingsMidiExpanded = false;
    int settingsRowCount() const;
    int settingsRowAt(int index) const;
    // Direct USB controls stay out of the release menu until the hardware connection is verified.
    static constexpr std::array settingsRows {0, 1, 2, 3, settingsCardRow, settingsRemoteRow, settingsManualRow,
                                               settingsGenerateRow, settingsMidiGroupRow,
                                               settingsAboutRow, settingsStudioRow, settingsTextSizeRow};
    std::atomic<bool> largeDisplayText {true}, displayTextSaveRequested {false};
    juce::File displayTextPreference() const;
    void serviceDisplayTextPreference();
    std::atomic<bool> usbInterfaceOutputEnabled {false};
    std::atomic<UsbStreamState> usbInterfaceOutputStatus {UsbStreamState::Stopped};
    bool usbInterfaceOutputApplied = false;
    std::string previousUsbOutput;
    void serviceUsbInterfaceOutput(Hardware&);
    bool aboutOpen = false;
    juce::String aboutVersion;
    void openAbout();
    void drawAbout(juce::Graphics&);
    int settingsFirstRow() const;
    void openManual();
    bool manualSurface(const SurfaceEvent&);
    void drawManual(juce::Graphics&);
    int manualButtonAt(int x, int y);
    bool manualOpen = false, manualReading = false, manualZoom = false;
    int manualChapter = 0, manualPage = 0;
    const unsigned char* manualImageBytes = nullptr;
    juce::Image manualImage;
    struct ManualReadingPage {
        int source = 0;
        float top = 0.f, height = 0.f;
        bool image = false, continued = false;
    };
    void paginateManualChapter();
    int manualLayoutChapter = -1;
    std::vector<ManualReadingPage> manualReadingPages;
    std::vector<juce::TextLayout> manualBodyLayouts;
    static constexpr int duckTrackSourceBase = 128;
    bool motherDuckyOpen = false, motherDuckyPickSource = false;
    bool motherDuckyTrackView = false;
    int motherDuckyTrackBank = 0;
    std::array<bool, 16> motherDuckyConsumedPads {};
    std::atomic<int> motherDuckySource {-1};
    std::array<std::atomic<uint64_t>, 2> motherDuckyTargets {};
    std::atomic<uint32_t> motherDuckyTrackTargets {0};
    std::atomic<bool> motherDuckyEnabled {true};
    std::atomic<int> motherDuckyDepth {80}, motherDuckyAttack {8}, motherDuckyRelease {45}, motherDuckyColor {0};
    std::atomic<float> motherDuckyReduction {0.f};
    float motherDuckyEnvelope = 0.f, motherDuckyPreviousPeak = 0.f;
    float motherDuckyColorSlew = 0.f, motherDuckyMasterGuard = 1.f;
    bool motherDuckySurface(const SurfaceEvent&);
    void drawMotherDucky(juce::Graphics&);
    void resetMotherDucky();
    bool settingsSurface(const SurfaceEvent&);
    void drawSettings(juce::Graphics&);
    std::array<std::atomic<bool>*, 4> settingsValues();
    std::array<bool, 16> settingsPadConsumed {};
    bool lyricsSurface(const SurfaceEvent&);
    void drawLyrics(juce::Graphics&);
    opensampl_lyrics::Editor lyricsEditor;
    std::array<bool,16> lyricsConsumedPads {};
    std::atomic<bool> lyricsOpen {false};
    std::atomic<bool> lyricsReadMode {false};
    bool lyricsVocalReady = false;
    std::atomic<int64_t> arrangerSeekTick {-1};
    std::atomic<int64_t> pendingMidiTakeSeek {-1};
    std::array<std::atomic<unsigned>, 128> midiTakePadTrigger {};
    std::atomic<int64_t> arrangerVocalStartTick {-1};
    std::atomic<bool> arrangerVocalPositioned {false};
    std::atomic<bool> settingsDisplayRefresh {false};
    int lyricsScroll = 0;
    bool settingsOpen = false;
    bool returnToStockConfirm = false;
    enum class DeviceDialog { None, Card, Power };
    enum class DeviceAction { None, ShareCard, ReturnCard, Stock, Shutdown };
    DeviceDialog deviceDialog = DeviceDialog::None;
    DeviceAction deviceAction = DeviceAction::None;
    CardShareStatus cardAccessStatus;
    uint64_t powerButtonPresses = 0;
    uint64_t cardReturnGeneration = 0;
    juce::String deviceMessage;
    std::atomic<bool> sdDiskPaused {false};
    std::mutex audioWorkerDiskMutex;
    bool deviceDialogSurface(const SurfaceEvent&);
    void drawDeviceDialog(juce::Graphics&);
    bool serviceDeviceDialogs(Hardware&);
    bool storageActivityInProgress() const;
    int settingsSelection = 0;
    void capturePadInserts(unsigned pad);
    void applyArrangerPreset(int channel, int slot, int type);
    int arrangerPresetTarget = -1, arrangerPresetIndex = -1;
    bool isInsertReorderGesture(const SurfaceEvent&) const;
    void moveMixerInsert(int direction);
    struct Voice {
        double lfoBeats = 0.;
        int lfoSequence = -1;
        opensampl_sample_lfo::Settings lfo;
        opensampl_sample_lfo::PadClock lfoOrigin;
        opensampl_sample_lfo::LowPass lfoFilter;
        float notePan = 0.f;
        std::shared_ptr<const Sample> sample;
        std::shared_ptr<const InstrumentAssignment> instrument;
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
    void releaseArrangerPadTimeFx(Voice&) noexcept;
    std::array<Voice, 256> voices; // Audio thread only
    // Dense active-voice index: maintained exclusively on the audio thread.
    std::array<unsigned, 256> activeVoiceIndices{};
    std::array<bool, 256> activeVoiceRegistered{};
    unsigned activeVoiceCount = 0;
    template <typename Apply>
    void forVoiceStrike(Voice& lead, Apply apply) {
        apply(lead);
        if (!lead.layerStrike) return;
        for (unsigned i = 0; i < activeVoiceCount; ++i) {
            auto& voice = voices[activeVoiceIndices[i]];
            if (&voice != &lead && voice.active && voice.layerStrike == lead.layerStrike) apply(voice);
        }
    }
    static constexpr unsigned maxActiveVoices = 32;
    static constexpr unsigned maxProgressionVoices = 8; // Preserve up to six tones per chord with room for overlap.
    static constexpr int stealFadeFrames = 48;
    struct StolenVoiceTail {
        float left = 0.f, right = 0.f;
        unsigned pad = 0;
        int track = -1, frames = 0;
        int instrumentBus = -1, instrumentSequence = -1;
    };
    std::array<StolenVoiceTail,16> stolenVoiceTails {};
    unsigned stolenVoiceTailCount = 0;
    void finishVoiceRecording(Voice& voice);
    void retireVoice(unsigned index, bool declick);
    void makeVoiceRoom(unsigned index, unsigned incomingCost);
    // Published by audio thread, read by UI. -1 means no active playback.
    std::array<std::atomic<float>, 128> padPlayhead {};
    std::array<std::atomic<unsigned>, 128> trigger {}; // MIDI -> audio thread
    std::array<std::atomic<int>, 128> triggerPitch {}; // 16 Levels audition pitch (MIDI 60 = unshifted)
    std::atomic<int> levelsMode {0}; // 0 pitch, 1 velocity, 2 ratchet, 3 scales, 4 chords, 5 progressions, 6 patterns
    std::atomic<int> levelsSourcePad {0};
    int levelsReturnPage = 0, levelsReturnInstrumentPage = 0; // Surface thread only.
    std::atomic<bool> levelsFromArranger {false}; // Keep Arranger audio active while 16 Levels is open.
    std::atomic<uint64_t> levelsRecordClipId {0};
    uint64_t provisionalTakeClip = 0;
    int provisionalTakePreviousSequence = -1;
    void discardEmptyArrangerMidiTake();
    std::atomic<int64_t> levelsRecordClipStart {0}; // Absolute clip start for 16 Levels MIDI recording.
    std::atomic<int> levelsLastPad {-1};
    struct ExternalNote {
        size_t port;
        int channel, note, velocity;
        unsigned status;
        opensampl_midi_link::TrackInput::Port source;
    };
    struct KeygroupMidiChannel {
        size_t port = 0;
        int channel = -1;
        bool sustain = false;
        double bend = 1.0;
    };
    std::array<KeygroupMidiChannel, 32> keygroupMidiChannels {};
    std::array<ExternalNote, 256> externalNotes {};
    std::atomic<unsigned> externalNoteWrite {0}, externalNoteRead {0};
    std::atomic<bool> externalMidiPanic {false};
    void receiveExternalMidi(const MidiPortInfo&, const MidiPacket&);
    void renderExternalMidi(bool discard);
    enum class MidiRoute : uint8_t { Off, Usb, Din };
    std::atomic<bool> midiClockEnabled {false}, midiClockRunning {false};
    std::atomic<MidiRoute> midiOutRoute {MidiRoute::Off};
    std::atomic<bool> liveMidiOutEnabled {false};
    std::atomic<unsigned> midiOutChannel {1}, midiOutReadyConfig {0};
    opensampl_midi_link::ClockInput midiClock;
    opensampl_midi_link::NoteOutput midiNoteOutput;
    // MIDI-thread transport and output state.
    std::string midiClockAddress;
    int64_t midiClockResumeTick = 0;
    int midiClockResumeSong = 0;
    enum class MidiClockCommand { None, Start, Continue };
    MidiClockCommand midiClockPending = MidiClockCommand::None;
    static constexpr int arrangerTrackCount = 32;
    struct RoutedInputEvent {
        uint64_t token = 0, rendered = 0;
        unsigned take = 0, transport = 0;
        int track = -1, pattern = -1, pad = 0, pitch = 60, velocity = 0;
        int tick = 0, grid = 0, duration = 0;
    };
    struct RoutedInputGate {
        size_t port = 0;
        int channel = 0, note = 0;
        RoutedInputEvent onset;
    };
    struct RoutedInputNote {
        uint64_t clip = 0;
        int id = 0, pattern = 0, onset = 0, local = 0;
    };
    std::array<RoutedInputGate, 256> routedInputGates {}; // Audio thread.
    std::array<RoutedInputEvent, 1024> routedInputQueue {};
    std::atomic<unsigned> routedInputWrite {0}, routedInputRead {0}, routedInputTake {0};
    unsigned nextRoutedInputTake = 0; // Surface thread under insertAutomationMutex.
    uint64_t routedInputToken = 0; // Audio thread.
    std::map<uint64_t, RoutedInputNote> routedInputNotes; // Service thread.
    std::array<std::pair<unsigned, uint64_t>, arrangerTrackCount> routedInputClips {};
    bool hasArmedMidiInputs() const;
    void serviceRoutedMidiInput();
    uint64_t routedRecordingClip(const RoutedInputEvent&);
    bool growRoutedRecordingClip(uint64_t clip, int64_t end);
    void copySequenceContents(int source, int destination, bool copyNotes);
    bool pushRoutedMidiEvent(const RoutedInputEvent&);
    void releaseRoutedMidiGate(RoutedInputGate&);
    struct MidiDelivery {
        std::string address;
        unsigned channel = 1, generation = 0;
        std::array<bool, 128> held {};
    };
    std::array<MidiDelivery, arrangerTrackCount + 1> midiDelivery {};
    std::array<opensampl_midi_link::NoteOutput, arrangerTrackCount> arrangerMidiNotes {};
    std::array<std::atomic<unsigned>, arrangerTrackCount> arrangerMidiReady {};
    std::array<unsigned, arrangerTrackCount> arrangerMidiRenderRoute {};
    // Audio-thread output state.
    MidiRoute midiOutRenderRoute = MidiRoute::Off;
    unsigned midiOutRenderChannel = 1, midiOutLatencyFrames = audio_frames * audio_max_periods;
    int midiOutRenderTrack = -2;
    bool midiOutRenderPlaying = false, midiOutRenderLive = false;
    int midiOutLevelMode = -1, midiOutLivePattern = -1;
    uint64_t midiOutLiveFrame = 0;
    void receiveMidiClock(const MidiPortInfo&, const MidiPacket&, Clock::time_point);
    void serviceMidiLink(MidiOutput&, Clock::time_point);
    bool deliverMidiNote(MidiOutput&, MidiDelivery&, unsigned note, unsigned velocity);
    void stopMidiClock();
    void stopSequencerTransport();
    // Single producer (surface) / single consumer (audio) fixed-size gesture queue.
    // The producer writes payload before publishing the write index (release).
    struct LevelGesture { int mode = 0, key = 0, velocity = 100, strum = 0; unsigned press = 0; };
    static constexpr unsigned levelGestureCapacity = 256;
    std::array<LevelGesture, levelGestureCapacity> levelGestures {};
    std::atomic<unsigned> levelGestureWrite {0}, levelGestureRead {0};
    std::atomic<unsigned> levelGestureOverflow {0};
    // Diagnostic counters: UI pad press -> audio callback -> audible voice allocation.
    std::atomic<unsigned> levelPadEvents {0}, levelAudioGestures {0}, levelVoiceStarts {0}, levelMissingSamples {0};
    std::atomic<int> levelAudioOwner {0};
    struct LevelHit { double frames = 0; int pitch = 60, velocity = 100, duration = 256; bool direct = false, pattern = false, progression = false; int patternKey = -1, physicalKey = -1; int quantizeOffset = 0, maxGrid = midi_grid::microticks_per_bar; bool followPad = false, firstRepeat = false, pitchedPad = false; int mode = -1; bool delayed = false, firstTone = false, repeating = false; unsigned press = 0; };
    uint64_t levelHitMask = 0;
    std::array<LevelHit, 64> levelHits {}; // audio thread, bounded and allocation-free
    struct LevelRecordedHit {
        int pad, pitch, velocity, microtick, pattern, duration;
        uint64_t clipId;
        bool resize = false;
        uint64_t renderTick = 0;
        unsigned stopGeneration = 0;
    };
    static constexpr unsigned levelRecordCapacity = 2048;
    std::array<LevelRecordedHit, levelRecordCapacity> levelRecorded {};
    std::atomic<unsigned> levelRecordWrite {0}, levelRecordRead {0};
    std::atomic<int> levelsRoot {0}; // 0-11 chromatic root, adjusted by K1
    std::atomic<bool> levelsMinor {false}; // legacy major/minor choice for other modes
    std::atomic<int> levelsScale {0}; // K2 in Scales mode: shared scale library index
    std::atomic<int> levelsPitchScale {14}; // Chromatic keeps the original Pitch layout.
    void browseProgressions(int delta);
    std::atomic<int> progressionGenre {0};
    std::atomic<int> progressionIndex {0}; // index within the active genre
    std::atomic<bool> progressionStrumDown {false};
    std::atomic<int> progressionStrum {0}; // Fader: 0 = simultaneous, 127 = maximum upward strum
    std::atomic<int> levelsOctave {0}; // K3 in Scales and Progressions modes: -3 to +3 octaves, default 0
    // Per-pad held state enables polyphonic note repeat in 16 Levels.
    std::array<std::atomic<bool>, 16> levelsPadHeld {};
    std::array<std::atomic<unsigned>, 16> levelsPadPress {};
    std::array<std::atomic<int>, 16> levelsPadVelocity {};
    std::array<double, 16> levelsRepeatFramesLeft {}; // audio thread only
    std::array<bool, 16> levelsRepeatArmed {}; // audio thread only
    std::atomic<int> levelsHeldRatchet {-1}; // momentary roll, -1 when released
    std::atomic<int> levelsRatchetVelocity {100};
    // Free-running Ratchet clocks for stopped audition and Ratchet alone.
    std::array<double, 16> ratchetPadFramesLeft {}; // audio thread only
    std::array<bool, 16> ratchetPadArmed {}; // audio thread only
    std::atomic<int> levelsHeldPattern {-1}; // -1 stops held pattern playback
    int levelLoopKey = -1; // audio thread
    double levelLoopFrames = 0.0; // audio thread

    std::array<std::atomic<bool>, 128> held {};
    std::array<unsigned, 128> lastTrigger {}; // Audio thread only
    // Transport and step grid: MIDI thread writes; audio thread reads.
    std::array<std::array<std::array<std::atomic<uint8_t>, 16>, 128>, 128> patterns {};
    std::atomic<int> activePattern {0};
    std::array<std::atomic<bool>, 128> sequenceCreated {};
    std::atomic<bool> sequenceSelector {false};
    std::atomic<int> sequenceCopySource {-1}; // -1 inactive, -2 choose source
    std::atomic<int> sequenceCopyConfirm {-1}; // occupied destination awaiting confirmation
    bool sequenceEraseArmed = false;
    int sequenceDeleteTarget = -1;
    void duplicateSequence(int source, int destination);
    void deleteSequence(int sequence);
    std::atomic<int> sequenceSelectorBank {0}; // 0..7, sixteen sequences per bank
    std::atomic<bool> seqButtonHeld {false};
    bool seqLongPressArmed = false; // surface/service thread
    std::chrono::steady_clock::time_point seqPressedAt {};
    int seqReturnPage = 2;
    void chooseSequence(int index, bool stopVoices = true);
    std::vector<uint64_t> audioClipsInCursorBar() const;
    bool arrangerAudioSelection = false;
    bool arrangerMultiCopyOpen = false;
    uint64_t arrangerMultiCopyFocus = 0;
    std::vector<uint64_t> arrangerMultiCopyClips;
    juce::String arrangerMultiCopyStatus;
    bool arrangerMultiCopySurface(const SurfaceEvent&);
    void closeArrangerMultiCopy();
    std::vector<uint64_t> arrangerMultiCopyCandidates() const;
    using AutomationLaneKey = std::array<int, 3>; // Track, insert slot, parameter.
    struct ArrangerAutomationCopy {
        struct Lane { AutomationLaneKey key; bool selected = false; };
        std::vector<uint64_t> clips;
        int64_t destination = 0;
        bool group = false;
        int focus = 0;
        std::vector<Lane> lanes;
        juce::String error;
    };
    std::optional<ArrangerAutomationCopy> arrangerAutomationCopy;
    void requestArrangerCopy(const std::vector<uint64_t>& clips, int64_t destination, bool group);
    bool finishArrangerCopy(ArrangerAutomationCopy&);
    bool arrangerAutomationCopySurface(const SurfaceEvent&);
    void drawArrangerAutomationCopy(juce::Graphics&);
    int manualArrangerRecordSequence = -1;
    void selectArrangerClip(uint64_t id);
    std::atomic<int> editStep {0};
    // Flexer master performance FX. Audio callback owns the ring buffer and write index;
    // the UI publishes pad selection and wet amount atomically.
    std::atomic<bool> flexerOpen {false};
    int flexerBank = 0; // Independent A-H bank, never changes drum-pad bank.
    int flexerCopySource = -1; // -1 idle; -2 waiting for destination; >=0 confirm.
    int flexerCopyDestination = -1;
    int flexerCopyPendingSource = -1;
    int flexerLastTouchedPad = 0;
    int flexerActiveLivePad = -1; // UI/service thread; -1 means automation owns playback.
    bool flexerPatternEditor = false;
    int flexerEditStep = 0;
    int flexerEditLane = 0; // 0 platter, 1 crossfader

    std::atomic<int> flexerPad {-1};
    std::atomic<int> flexerQueuedPad {-1};
    std::atomic<int64_t> flexerQueuedTick {-1};
    std::atomic<bool> flexerQuantize {false}; // Off = instant; On = next quarter-note beat.

    // Flexer performance events live on a dedicated Arranger child lane, not
    // an audio/MIDI track. Protected by insertAutomationMutex on UI/service.
    struct FlexerEvent { int64_t tick = 0; int pad = -1; float amount = -1.f; };
    std::vector<FlexerEvent> flexerEvents;
    bool flexerPerformanceRecording = false;
    bool flexerPerformanceTakeStarted = false;
    struct FlexerTake { int64_t start = 0; int64_t end = 0; };
    std::vector<FlexerTake> flexerTakes;
    int flexerActiveRecordingPad = -1; // A take exists only while a pad is held
    int flexerSelectedTake = -1; // Index of the explicitly selected FLEXER take
    int64_t flexerLastRecordTick = -1; // Detect transport wrap while recording
    bool flexerLaneSelected = false; // Arranger cursor can focus the master FLEX BEAT lane
    bool flexerClipDeleteConfirm = false; // FLEXER mini-timeline selected clip confirmation
    bool flexerDeleteAllConfirm = false; // B1 confirms SHIFT+ERASE in Arranger
    int64_t flexerRecordingStartTick = -1;
    size_t flexerRecordingStartEvent = 0;
    int64_t flexerLastPlaybackTick = -1;
    std::atomic<float> flexerWet {0.85f};
    std::atomic<bool> flexerBypassed {false};
    std::atomic<float> arrangerFlexerMix {1.f};
    float flexerBypassMix = 1.f; // Smoothed mixer level and bypass multiplier.
    // B3 selects a dedicated WAV already loaded on an MPC pad. UI owns updates;
    // audio callback retains a shared snapshot for each block.
    std::atomic<bool> flexerSampleMode {false};
    std::shared_ptr<const Sample> flexerScratchSample;
    int flexerScratchSourcePad = -1;
    double flexerSampleHead = 0.0; // audio thread only
    bool flexerLastSampleMode = false; // audio thread only

    std::array<float, 32768> flexerRingL {};
    std::array<float, 32768> flexerRingR {};
    uint32_t flexerWrite = 0;
    uint32_t flexerPhase = 0;
    double flexerReadHead = 0.0; // fractional platter position; audio thread only
    float flexerLastSpeed = 0.f;
    float flexerLastGate = 1.f;
    float flexerAttack = 0.f;
    int flexerLastPad = -1;
    std::atomic<uint32_t> flexerVisualPhase {0};
    std::atomic<bool> playing {false};
    std::atomic<unsigned> stopGeneration {0}; // STOP requests; audio thread owns voice cleanup
    std::atomic<bool> silenceMixFxRequested {false}, stopMonitorRequested {false};
    bool stopMonitorUntilActivity = false; // Audio thread only
    bool mixFxStopped = true; // Audio thread only; idle until a source starts
    unsigned lastStopGeneration = 0; // Audio thread only
    std::atomic<bool> recording {false};
    struct Meter { int beats, unit; };
    static constexpr std::array<Meter, 9> meters {{
        {4,4}, {2,4}, {3,4}, {5,4}, {6,8}, {7,8}, {9,8}, {12,8}, {3,8}
    }};
    std::array<std::atomic<float>, 128> sequenceTempo {}; // 0 follows project tempo
    std::array<std::atomic<int>, 128> sequenceMeter {}; // index into meters
    float tempoForSequence(int pattern) const;
    static juce::String tempoText(float tempo);
    int sequenceBarTicks(int pattern) const;
    int projectBarTicks() const;
    bool projectTimingAvailable() const;
    void serviceTempoHold();
    void registerTempoTap(Clock::time_point when);
    Clock::time_point tempoPress {};
    bool tempoHeld = false;
    std::atomic<int> projectMeter {0};
    int sequenceLengthTicks(int pattern) const;
    int audibleSequence() const;
    bool timingMarkerSurface(const SurfaceEvent&);
    void drawTimingMarkerEditor(juce::Graphics&);
    bool sectionEditorOpen = false, sectionEditConfirm = false;
    enum class SectionAction { Duplicate, RippleDelete, Move, RippleInsert };
    int sectionStart = 0, sectionEnd = 1, sectionDestination = 0, sectionField = 0;
    SectionAction sectionAction = SectionAction::Duplicate;
    juce::String sectionEditStatus;
    bool sectionEditorSurface(const SurfaceEvent&);
    void openSectionEditor(int firstBar, int endBar, int destinationBar, SectionAction);
    bool applySectionEdit(SectionAction, int firstBar, int endBar, int destinationBar);
    void drawSectionEditor(juce::Graphics&);
    enum class TimingEditor { Closed, Sequence, Marker, Project };
    std::atomic<TimingEditor> timingEditor {TimingEditor::Closed};
    int timingField = 0, draftTempoHundredths = 0, draftMeter = 0, editingMarkerBar = 0;
    bool markerDeleteConfirm = false;
    std::map<int, std::string> arrangerMarkers;
    opensampl_lyrics::Editor markerEditor {24};
    std::array<bool, 16> timingConsumedPads {};
    static constexpr int defaultProjectBpm = 90;
    std::atomic<float> bpm {defaultProjectBpm};
    // Surface-thread tap history. Three taps (two intervals) establish tempo;
    // subsequent taps average up to four recent intervals.
    std::array<std::chrono::steady_clock::time_point, 5> tempoTaps {};
    int tempoTapCount = 0;
    std::array<std::atomic<int>, 128> sequenceBars {}; // per-pattern length, initialized to 1 bar
    int seqK2Last = -1, seqK3Last = -1; // absolute controllers; surface thread only
    int seqK3Remainder = 0;
    std::atomic<bool> metronomeEnabled {true};
    std::atomic<bool> countInEnabled {true};
    std::atomic<bool> sequenceRecordReady {false}; // opens at first sequencer beat
    std::atomic<bool> countInGraceWindow {false}; // final 50 ms of count-in; audio-thread published
    std::atomic<int> countInRemaining {0}; // UI: beats remaining
    int countInBeats = 0; // audio thread only
    double beatFramesLeft = 0.0; // audio thread only
    double clickPhase = 0.0; // audio thread only
    int clickSamplesLeft = 0; // audio thread only
    bool clickAccent = false;

    std::atomic<int> currentStep {0}; // sixteenth-note cursor in the active sequence
    // Home SHIFT+ERASE copy gesture; surface thread owns destination mask.
    std::atomic<bool> eraseHeld {false};
    std::array<std::atomic<bool>, 128> erasePadHeld {};
    // Store pad index + 1 until the physical release, even across bank changes.
    std::array<int, 16> erasePadTargets {};
    int64_t eraseLastTick = -1;
    int eraseLastSequence = -1;
    void serviceHeldPadErase();
    std::atomic<int> clearPadConfirm {-1}; // -1 = closed, otherwise absolute pad index
    std::atomic<int> clearPadStop {-1}; // audio thread owns voice shutdown
    bool padCopyActive = false;
    int padCopySource = -1;
    std::array<bool, 128> padCopyDestinations {};
    void finishPadCopy();
    std::atomic<int> selectedPad {0}; // absolute pad 0..127
    static constexpr int browserPanelTop = 69;
    static constexpr int browserRowsTop = browserPanelTop + 28;
    static constexpr int browserRowHeight = 23;
    static constexpr int browserVisibleRows = 4;
    static constexpr int soundBrowserVisibleRows = 5;
    std::atomic<int> browserDestinationPad {0}; // selected by tapping a pad in the sound browser
    std::atomic<int> activeBank {0}; // bank A..H
    std::array<std::atomic<int>, 16> physicalPadBank {}; // keep note-off routed to original bank
    std::atomic<int> page {0}; // Pads, Sample, Sequence, Mixer, System, Browser, Recorder, Song, FX
    std::atomic<int> parameter {0};
    std::atomic<float> master {0.8f};
    // Project browser state lives on the control/service thread; UI reads snapshots.
    const juce::File storageRoot;
    juce::File sdRoot() const;
    std::array<juce::File, 3> browserStorageRoots() const;
    bool isWritableProjectFile(const juce::File& file) const;
    void projectOpenTrace(const juce::String& message);
    juce::File resolveProjectMedia(const std::string& path, const juce::File& projectDirectory) const;
    std::string serializeProjectMedia(const std::string& path) const;
    juce::File projectDirectory;
    juce::File projectCurrentFile;
    std::shared_ptr<const std::vector<juce::File>> projectFiles = std::make_shared<const std::vector<juce::File>>();
    std::atomic<int> projectIndex {0};
    std::atomic<bool> projectNaming {false};
    std::atomic<bool> projectOverwriteConfirm {false};
    std::atomic<bool> projectLoadConfirm {false};
    std::atomic<bool> projectNewConfirm {false};
    int projectReturnPage = 0;
    std::atomic<bool> projectPreviewEnabled {false};
    std::atomic<bool> projectNewRequested {false};
    juce::File projectLoadTarget;
    enum class ProjectReplacement { None, Open, New };
    ProjectReplacement projectReplacementConfirm = ProjectReplacement::None;
    ProjectReplacement projectAfterSave = ProjectReplacement::None;
    void confirmProjectReplacement(ProjectReplacement action);
    void performProjectReplacement(ProjectReplacement action);
    bool resetEmptyProject();
    std::atomic<bool> projectDeleteConfirm {false};
    std::atomic<bool> projectDeleteRequested {false};
    juce::File projectDeleteTarget;
    bool deleteSelectedProject();
    std::atomic<bool> projectOverwriteRequested {false};
    juce::File projectOverwriteTarget;
    opensampl_lyrics::Editor projectNameEditor {64};
    std::array<bool,16> projectNameConsumedPads {};
    void beginProjectNameEditing(const juce::String& initial);
    bool projectNamePadSurface(const SurfaceEvent&);
    void drawPhoneKeypad(juce::Graphics&, int top, bool multiline);
    static void lightPhoneKeypad(SurfaceLights&);
    static void drawKeypadInput(juce::Graphics&, const opensampl_lyrics::Editor&, const juce::String& hint,
                                juce::Rectangle<int>, float fontSize, juce::Colour);
    void drawBrowserKeypad(juce::Graphics&, const opensampl_lyrics::Editor&, const juce::String& title);
    void drawProjectNameEditor(juce::Graphics&);
    bool shutdownInProgress = false;
    std::atomic<bool> projectNameClearConfirm {false};
    std::atomic<bool> projectNamePresetsOpen {false};
    std::atomic<int> projectPresetCategory {0};
    std::atomic<int> projectPresetIndex {0};
    std::atomic<bool> projectPresetChooseCategory {true};
    juce::String projectNameDraft {"NEW PROJECT"};
    std::atomic<bool> projectRescanRequested {false};
    void scanProjects();
    bool projectEnter();
    bool projectBack();
    juce::File projectSelectedFile() const;
    bool projectPreviewAvailable() const;
    std::shared_ptr<const juce::String> projectOperationMessage;
    std::atomic<bool> projectOperationVisible {false};
    std::atomic<bool> projectLoading {false};
    std::atomic<int> projectLoadPercent {0};
    std::shared_ptr<const juce::String> projectLoadStage;
    std::shared_ptr<const juce::String> projectLoadFailure;
    std::atomic<bool> saveRequested {false};
    std::atomic<int> projectSaveProgress {-1}; // -1 idle, 0..99 during a requested save
    void drawProjectSaveProgress(juce::Graphics&, int progress) const;
    bool projectSaveBusy() const;
    void reportProjectSaveProgress(int progress);
    std::atomic<bool> loadRequested {false};
    std::atomic<bool> exitRequested {false};
    double midiPhase = 0.0; // Audio thread only
 // Audio thread only
    bool transportWasPlaying = false;
    Voice* startVoice(unsigned pad, unsigned velocity, bool fromSequencer = false, int pitch = 60, int lengthTicks = 0, int durationMicro = 0, int arrangerTrack = -1, int soundSequence = -1, uint64_t arrangerClipId = 0, bool progressionVoice = false, int instrumentPitch = -1, int linkSourcePad = -1, int notePan = 0, opensampl::ChopSlice chop = {},
                      int64_t songSegmentStart = -1, const PadLayer* layer = nullptr, bool extraLayer = false, bool firstLayerVoice = true,
                      uint32_t layerStrike = 0, PadNoteOrigin noteOrigin = PadNoteOrigin::Sequence,
                      unsigned layerIndex = 0, size_t midiPort = 0, int midiChannel = -1, int previousPitch = 60);
    std::array<uint64_t, 2> idleMidiVoiceMask{}; // Audio-thread-only free pool
    void changeParameter(int delta);
    bool saveProject(bool recovery = false, bool collect = false);
    std::atomic<bool> projectCollectRequested {false};
    juce::File collectedProjectFolder;
    juce::File recoveryProjectFile() const;
    bool clearProjectRecovery();
    void serviceProjectRecovery();
    enum class RecoveryAction { None, Recover, Discard };
    RecoveryAction recoveryAction = RecoveryAction::None;
    std::atomic<bool> recoveryPrompt {false};
    bool recoveryChecked = false;
    Clock::time_point nextRecoveryCheck {};

    bool renderProjectPreview(const juce::File& projectFile);
    std::atomic<bool> projectPreviewRenderFailed {false};
    bool loadProject();
    bool loadProjectFile(const juce::File& file);
    juce::Typeface::Ptr font;
    void loadSamples(std::atomic<int>* startupProgress);
    static constexpr unsigned maxExpansionSampleSeconds = 120;
    static constexpr unsigned maxMp3SampleSeconds = 15 * 60;
    static std::shared_ptr<const Sample> decodeMp3(const juce::File&, bool previewPrefix, size_t frameLimit, unsigned maxSeconds);
    static std::shared_ptr<const Sample> decodeWav(const juce::File& file, bool previewPrefix = false,
                                                   size_t frameLimit = 0, unsigned maxSeconds = 30);
    std::shared_ptr<const Sample> decodeProjectPadWav(const juce::File& file) const;
    void mixBrowserPreview(int32_t* output, unsigned frames); // audio callback only
    // Browser audition uses a one-shot voice independent of pad triggers and recording.
    struct PreviewVoice {
        std::shared_ptr<const Sample> sample;
        size_t begin = 0, end = 0;
        double rate = 1.0;
        bool reverse = false;
        int page = 5;
        float chopStart = -1.f, chopEnd = -1.f;
        float gain = 1.f;
    };
    struct PreviewRequest {
        juce::File file, sourceRoot;
        PreviewVoice voice;
        Clock::time_point notBefore {};
    };
    struct ChopPreviewPitch {
        std::shared_ptr<const Sample> source;
        size_t begin = 0, end = 0;
        double pitch = 0.;
        bool operator==(const ChopPreviewPitch& other) const {
            return source == other.source && begin == other.begin && end == other.end && pitch == other.pitch;
        }
    };
    struct RenderedChopPreview {
        ChopPreviewPitch key;
        std::shared_ptr<const Sample> audio;
    };
    std::array<RenderedChopPreview, 4> chopPreviewCache;
    size_t nextChopPreviewCache = 0;
    ChopPreviewPitch pendingChopPreview, renderingChopPreview;
    std::future<std::shared_ptr<const Sample>> chopPreviewRender;
    std::shared_ptr<const Sample> prepareChopPreview(const ChopPreviewPitch&);
    void prepareChopTunePreview(const Slot&);
    void serviceChopPreview();
    enum class ProjectPreviewStatus { Idle, Reading, Ready, Unreadable, Silent };
    std::atomic<ProjectPreviewStatus> projectPreviewStatus {ProjectPreviewStatus::Idle};
    struct ClipEditor {
        uint64_t id = 0;
        int pad = -1, sequence = -1, previewPage = 7;
        std::shared_ptr<const Sample> padSource;
        bool active() const { return id != 0 || pad >= 0; }
        int64_t first = 0, last = 0, start = 0, end = 0, offset = 0;
        int zoom = 0, tool = 0, pitch = 0, gainDb = 0;
        bool gainOnly = false;
        std::array<int, 3> knobs {{-1, -1, -1}};
        double rate = 1.0;
        juce::String status;
        std::string source;
        std::array<float, 1024> peaks {};
    } clipEditor;
    struct WaveEditResult {
        juce::File file;
        std::shared_ptr<const Sample> sample;
    };
    std::future<WaveEditResult> clipEditJob;
    std::future<std::array<float, 1024>> clipEditorWaveform;
    std::future<std::shared_ptr<const Sample>> clipEditorPreview;
    bool openClipEditor();
    void openPadWaveEditor();
    void loadWaveEditorPeaks();
    bool clipEditorSurface(const SurfaceEvent&);
    void drawClipEditor(juce::Graphics&);
    void serviceClipEditor();
    void requestProjectPreview();
    void requestFilePreview(const juce::File& file = {}, double rate = 1.0,
                            Clock::time_point notBefore = {}, const juce::File& sourceRoot = {});
    void requestPadPreview(int pad);
    void servicePreview();
    std::shared_ptr<const PreviewRequest> previewRequested;
    std::shared_ptr<const PreviewRequest> previewServiced; // service thread only
    std::shared_ptr<const PreviewVoice> previewPublished;
    std::shared_ptr<const PreviewVoice> previewAudioVoice; // audio thread only
    std::atomic<float> chopPreviewPlayhead {-1.f};
    double previewPosition = 0.0; // audio thread only
    static constexpr unsigned previewRampFrames = 16;
    unsigned previewAge = 0, previewTailFrames = 0; // audio thread only
    std::array<float, 2> previewLast{}, previewTail{};
    bool previewPlaying = false; // audio thread only
    std::atomic<float> previewVolume {0.75f};
    std::atomic<bool> browserAutoPreview {true}; // K1: scroll-to-audition, pads always audition
    bool assignFile(unsigned pad, const juce::File& file, bool recordHistory = false);
    void scanBrowser();
    bool browserEnter();
    void browserOpenOrLoad();
    void queueBrowserFile(const juce::File&);
    void queueBrowserFile(const juce::File&, const juce::File& sourceRoot);
    struct BrowserSearchItem {
        juce::File file, root;
    };
    using BrowserSearchResults = std::vector<BrowserSearchItem>;
    std::shared_ptr<const BrowserSearchResults> browserSearchResults;
    std::future<BrowserSearchResults> browserSearchWorker;
    std::shared_ptr<std::atomic<bool>> browserSearchCancel;
    bool browserSearchOpen = false, browserSearchPending = false;
    bool browserSearchForceRefresh = false;
    std::atomic<bool> browserSearchEditing {false};
    int browserSearchRow = 0;
    std::array<bool, 16> browserSearchPadConsumed {};
    opensampl_lyrics::Editor browserSearchKeyboard {64};
    juce::String browserSearchQuery, browserSearchError;
    static BrowserSearchResults searchBrowserSamples(std::array<juce::File, 3> roots, juce::String query,
                                                     const std::shared_ptr<std::atomic<bool>>& cancel, bool includeKeygroups = true,
                                                     bool refresh = false);
    bool browserSearchSurface(const SurfaceEvent&);
    void serviceBrowserSearch();
    void drawBrowserSearch(juce::Graphics&);
    void closeBrowserSearch();
    void auditionBrowserSearch(bool automatic, double rate = 1.0);
    struct SampleMatchEntry {
        juce::File file, root;
        opensampl_sample_analysis::Result tags;
    };
    struct SampleMatchScan {
        std::atomic<bool> cancel {false}, finished {false};
        std::atomic<int> examined {0};
        std::mutex mutex;
        std::vector<SampleMatchEntry> available;
        bool limited = false;
    };
    struct SampleMatchCacheEntry {
        juce::int64 bytes = 0, modified = 0;
        opensampl_sample_analysis::Result tags;
    };
    using SampleMatchCache = std::map<juce::String, SampleMatchCacheEntry>;
    std::shared_ptr<SampleMatchCache> sampleMatchCache = std::make_shared<SampleMatchCache>();
    std::shared_ptr<SampleMatchScan> sampleMatchScan;
    std::future<void> sampleMatchWorker;
    juce::File sampleMatchFolder, sampleMatchRoot;
    std::shared_ptr<const BrowserSearchResults> sampleMatchSearchResults;
    opensampl_sample_match::Target sampleMatchTarget;
    std::vector<SampleMatchEntry> sampleMatches;
    std::vector<size_t> sampleMatchRows;
    std::array<bool, 16> sampleMatchPadConsumed {};
    Clock::time_point sampleMatchRefresh {};
    int sampleMatchRow = 0;
    bool sampleMatchOpen = false, sampleMatchStart = false;
    static void scanSampleMatches(juce::File folder, juce::File root,
                                  std::shared_ptr<const BrowserSearchResults>, std::shared_ptr<SampleMatchScan>, std::shared_ptr<SampleMatchCache>);
    void beginSampleMatch();
    void closeSampleMatch();
    void serviceSampleMatch();
    void filterSampleMatch();
    void auditionSampleMatch(bool automatic);
    bool sampleMatchSurface(const SurfaceEvent&);
    void drawSampleMatch(juce::Graphics&);
    void openBrowser(bool forAudioTrack = false);
    bool browserBack();
    struct ExpansionKit {
        juce::String name;
        juce::File program, preview;
        bool keygroup = false;
    };
    struct ExpansionPack {
        juce::String name;
        juce::File folder, artwork;
        std::vector<ExpansionKit> kits;
    };
    struct ExpansionRequest {
        juce::File root, pack, artwork, program, preview;
        bool audition = false, load = false, preparePads = false;
        int sequence = 0;
        unsigned revision = 0;
        int destinationPad = 0;
    };
    struct ExpansionMedia {
        juce::Image artwork;
        std::shared_ptr<const Sample> preview;
        std::unique_ptr<SoundKit> kit;
        std::shared_ptr<const KeygroupProgram> keygroup;
        juce::String status;
        int pads = 0;
        int layeredPads = 0;
    };
    static std::vector<ExpansionPack> scanExpansions(const juce::File& root, bool refresh = false);
    static ExpansionMedia readExpansion(const ExpansionRequest& request);
    bool expansionBrowserSurface(const SurfaceEvent&);
    void drawExpansionBrowser(juce::Graphics&);
    void serviceExpansionBrowser();
    void filterExpansions();
    void selectExpansionMedia(bool audition, bool load = false);
    void closeExpansionBrowser();
    juce::File expansionRoot;
    std::vector<ExpansionPack> expansionPacks;
    std::vector<int> expansionRows;
    std::future<std::vector<ExpansionPack>> expansionScan;
    std::future<ExpansionMedia> expansionMediaJob;
    std::optional<ExpansionRequest> expansionPending, expansionInFlight;
    unsigned expansionRevision = 0;
    int expansionPack = -1, expansionRow = 0;
    bool expansionBrowserOpen = false, expansionConfirm = false;
    std::atomic<bool> expansionSearchOpen {false};
    bool expansionScanRequested = false, expansionScanForceRefresh = false, expansionLoading = false;
    std::array<bool, 16> expansionPadsConsumed {};
    opensampl_lyrics::Editor expansionSearch {64};
    juce::String expansionQuery, expansionStatus;
    juce::Image expansionArtwork;
    juce::File expansionArtworkFile;
    struct ExpansionPadKit {
        unsigned revision;
        std::unique_ptr<const SoundKit> sounds;
    };
    struct ExpansionPadEvent {
        unsigned revision = 0;
        uint8_t pad = 0, velocity = 0;
    };
    struct ExpansionPreviewVoice {
        const Sample* sample = nullptr;
        double position = 0.0, step = 0.0;
        size_t begin = 0, end = 0;
        float left = 0.f, right = 0.f;
        int age = 0, release = -1;
        uint8_t pad = 0, muteGroup = 0;
        bool gated = false;
    };
    std::shared_ptr<const ExpansionPadKit> expansionPadKit;
    std::shared_ptr<const ExpansionPadKit> expansionAudioKit; // audio callback only
    std::vector<std::shared_ptr<const ExpansionPadKit>> expansionRetiredPadKits; // service-owned cleanup
    std::array<ExpansionPreviewVoice, 32> expansionPreviewVoices {};
    std::array<uint8_t, 128> expansionPreviewCycles {};
    uint32_t expansionPreviewRandom = 0xb2803f51u;
    std::array<ExpansionPadEvent, 64> expansionPadEvents {};
    std::atomic<unsigned> expansionPadRead {0}, expansionPadWrite {0};
    std::optional<ExpansionPadEvent> expansionWaitingPad;
    std::optional<ExpansionRequest> expansionPadPreparation;
    Clock::time_point expansionPadPrepareAfter {};
    std::atomic<int> expansionPreviewBank {0};
    std::array<int, 16> expansionHeldPad {{-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1}};
    bool expansionPadUnavailable = false;
    void clearExpansionPadPreview();
    void queueExpansionPad(ExpansionPadEvent);
    void auditionExpansionPad(const SurfaceEvent&);
    void mixExpansionPads(int32_t* output, unsigned frames);
    void startExpansionPad(const ExpansionPadEvent& event);
    int browserReturnPage = 0;
    bool browserSelectedAudio() const;
    juce::File browserDirectory; // empty = virtual storage-source selector
    juce::File browserRoot; // confines navigation to the selected source
    bool chopSample(unsigned pad, const std::vector<float>* boundaries = nullptr);
    void saveRecording();
    // Immutable snapshots: service may rescan while UI and command threads read.
    std::shared_ptr<const std::vector<juce::File>> browserFiles =
        std::make_shared<const std::vector<juce::File>>();
    std::atomic<int> browserIndex {0};
    struct BrowserAssignment { int pad; int pattern; juce::File file, root; };
    std::deque<BrowserAssignment> browserAssignments; // guarded by insertAutomationMutex
    std::atomic<int> browserAssignmentNotice {0}; // signed one-based destination: success/failure
    std::atomic<bool> browserForAudioTrack {false};
    struct AudioClipImportRequest { juce::File file; int track; int64_t tick; };
    std::optional<AudioClipImportRequest> audioClipImportRequest; // guarded by insertAutomationMutex
    const char* audioClipImportError = nullptr;
    bool importArrangerAudio(const juce::File& file, int track, int64_t tick, bool looperExport = false,
                             unsigned maxSeconds = 5 * 60);
    struct ChopAssignmentRequest {
        int sequence, pad, mode;
        std::weak_ptr<const Sample> sample;
    };
    std::optional<ChopAssignmentRequest> chopRequested; // guarded by insertAutomationMutex
    void serviceChopAssignment();
    // 0 idle, 1 recording, 2 stop requested, 3 stopped and ready to write.
    // Only audio thread transitions 2 -> 3, preventing capture buffer write races.
    std::atomic<int> captureState {0};
    std::atomic<size_t> capturedFrames {0};
    // Arranger capture: UI confirms first; audio callback starts after count-in.
    std::atomic<bool> arrangerRecordWarning {false};
    std::atomic<const char*> arrangerRecordError {nullptr};
    std::atomic<bool> arrangerCapture {false};
    std::atomic<int> arrangerCaptureTrack {0};
    std::atomic<int64_t> arrangerCaptureTick {0};
    std::atomic<int64_t> arrangerCaptureEndTick {0}; // exclusive, zero for an unbounded take
    std::atomic<float> arrangerCaptureBpm {120};
    // SPSC ring: audio callback writes PCM, worker streams WAV to SD card.
    dsp::StereoFrameQueue<int16_t> streamRing {1u << 19};
    std::atomic<bool> streamStop {false}, streamFailed {false};
    std::thread streamThread;
    std::string streamPath;
    uint64_t streamWritten = 0; // Read by the service thread after joining the writer.
    bool startArrangerVocalTake();
    bool startStream();
    void finishStream();
    bool requestCaptureStop() noexcept;
    std::vector<float> captureBuffer; // allocated once, written only by audio thread
    // Playlist edits occur on the UI/service thread. The audio callback only
    // reads immutable snapshots; never lock or allocate in render().
    opensampl_playlist::Playlist playlist;
    // Immutable downsampled audio peaks. Built only by service(), never draw()/render().
    struct WaveformPreview { std::vector<float> peaks; int sampleRate=48000; int64_t frames=0; };
    using WaveformPreviews = std::map<std::string, WaveformPreview>;
    std::shared_ptr<const WaveformPreviews> waveformPreviews = std::make_shared<const WaveformPreviews>();
    std::shared_ptr<const std::vector<opensampl_playlist::Clip>> waveformPlaylistSeen;
    std::shared_ptr<const opensampl_playlist::PlaybackIndex> playlistPlayback =
        std::make_shared<const opensampl_playlist::PlaybackIndex>();
    std::shared_ptr<const std::vector<opensampl_playlist::Clip>> publishedPlaylist() const;
    std::atomic<bool> playlistMode {false};
    // Grid audition is a listening preference, independent of Arranger recording.
    std::atomic<bool> sequenceArrangerMonitor {false};
    bool sequenceArrangerMonitoring() const noexcept {
        return page.load(std::memory_order_relaxed) == 2 &&
            sequenceArrangerMonitor.load(std::memory_order_relaxed) &&
            !classicSongOpen.load(std::memory_order_relaxed);
    }
    bool sequenceArrangerWasActive = false; // audio thread only

    std::atomic<int> playlistCursorBar {0};
    std::atomic<bool> arrangerLoopEnabled {false};
    int64_t arrangerLoopStartTick() const noexcept;
    int64_t arrangerLoopEndTick() const noexcept;
    int64_t arrangerRecordStartTick(int64_t tick) const noexcept;
    std::atomic<int> arrangerLoopStartBar {0}; // zero-based start; end is exclusive
    std::atomic<int> arrangerLoopBars {8};
    bool arrangerLoopSelectEnd = false;
    std::atomic<bool> arrangerLoopEditing {false};
    std::atomic<bool> arrangerFollowPlayhead {true};
    int arrangerFollowK2Last = -1;
    std::atomic<int> playlistTrack {0};
    std::atomic<int> playlistPixelsPerBar {33}; // SHIFT+fader: horizontal arranger zoom
    std::atomic<int> playlistVisibleTracks {4}; // fader: 2, 4, 6 or 8 arranger lanes
    // Song editor track designations (not yet persisted or rendered by arrangement engine).
    static constexpr int timelineTrackCount = arrangerTrackCount + 2;
    static constexpr int flexibleTrack = 3;
    static constexpr int mixerAutomationSlot = 20;
    enum MixerAutomation { Volume, Pan, Mute, Solo };
    int arrangerTrackType(int track) const noexcept {
        return track >= 0 && track < arrangerTrackCount ? playlistTrackTypes[size_t(track)].load() : -1;
    }
    static bool allowsPattern(int type) noexcept { return type == 0 || type == 1 || type == flexibleTrack; }
    static bool allowsAudio(int type) noexcept { return type == 2 || type == flexibleTrack; }
    static bool validAutomationTarget(int channel, int slot, int parameter);
    void setMixerAutomation(int channel, int parameter, float value, bool capture);
    bool mixerAutomationTake = false;
    std::array<std::atomic<int>, arrangerTrackCount> playlistTrackTypes {};
    std::array<std::atomic<int>, arrangerTrackCount> playlistTrackColors {}; // palette index, persisted in project
    // Folder membership affects timeline visibility; mixer routing stays independent.
    std::array<std::atomic<int>, arrangerTrackCount> arrangerFolderGroups {};
    std::array<std::atomic<bool>, arrangerTrackCount> arrangerFolderCollapsed {};
    int arrangerFolderAnchor(int track) const;
    std::vector<int> arrangerTimelineRows(bool studio = false) const;
    int arrangerTimelineRowIndex(const std::vector<int>& rows, int track) const;
    bool toggleArrangerFolder();
    std::array<std::atomic<float>, arrangerTrackCount> arrangerGain {}, arrangerPan {}, arrangerPeakL {}, arrangerPeakR {};
    std::array<std::atomic<bool>, arrangerTrackCount> arrangerMuted {}, arrangerSolo {};
    juce::String arrangerOutputLabel(int destination) const;
    int liveUsbTrack() const;
    UsbStems usbTracks {}; // audio thread only
    bool usbTracksActive = false;
    unsigned typedUsbFrame = 0;
    void writeUsbTrackFrame(const opensampl_routing::Frame&, unsigned frame);
    std::array<std::atomic<int>, arrangerTrackCount> arrangerTrackOutput {};
    std::array<std::array<std::atomic<float>, opensampl_routing::returns>,
               arrangerTrackCount + opensampl_routing::subs> arrangerSends {};
    std::array<std::atomic<float>, opensampl_routing::buses> arrangerBusGain {}, arrangerBusPan {}, arrangerBusPeakL {}, arrangerBusPeakR {};
    std::array<std::atomic<bool>, opensampl_routing::buses> arrangerBusMute {}, arrangerBusSolo {};
    bool arrangerRoutingOpen = false, arrangerMidiRoutingOpen = false, arrangerMidiInputOpen = false;
    std::array<std::atomic<int>, arrangerTrackCount> arrangerTrackMidi {}, arrangerTrackMidiInput {}, arrangerTrackMidiSource {};
    std::array<std::atomic<bool>, arrangerTrackCount> arrangerTrackMidiArmed {};
    opensampl_input_fx::Chain::SidechainFrame arrangerSidechainFrame {};
    uint32_t arrangerSidechainSources = 0;
    opensampl_routing::Routing typedRouting; // audio thread snapshot for typed playback
    opensampl_routing::Routing captureArrangerRouting() const;
    bool arrangerRoutingSurface(const SurfaceEvent&);
    void drawArrangerRouting(juce::Graphics&);
    bool hasSavedRouting() const;
    void saveArrangerRouting(std::ostream&) const;
    struct SavedArrangerRouting {
        using Insert = opensampl_instruments::MixerInsert;
        opensampl_routing::Routing routing;
        std::array<std::array<Insert, opensampl_input_fx::trackSlots>, opensampl_routing::buses> inserts {};
    };
    using SavedArrangerInsert = SavedArrangerRouting::Insert;
    SavedArrangerInsert captureArrangerInsert(size_t channel, size_t slot) const;
    void restoreArrangerInsert(size_t channel, size_t slot, const SavedArrangerInsert&);
    using MixerPreset = std::array<SavedArrangerInsert, opensampl_input_fx::inputSlots>;
    struct MixerPresetEntry { juce::String name; juce::File file; int factory = -1; };
    std::vector<MixerPresetEntry> mixerPresets;
    opensampl_lyrics::Editor mixerPresetName {48};
    juce::String mixerPresetMessage;
    int mixerPresetRow = 0, mixerPresetChannel = 0;
    bool mixerPresetOpen = false, mixerPresetConfirm = false;
    std::atomic<bool> mixerPresetNaming {false};
    void scanMixerPresets();
    bool saveMixerPreset();
    bool recallMixerPreset();
    bool mixerPresetSurface(const SurfaceEvent&);
    void drawMixerPresets(juce::Graphics&);
    static SavedArrangerInsert makeChannelFactoryInsert(int type, int preset);
    SavedArrangerInsert arrangerInsertClipboard;
    juce::String arrangerInsertMessage;
    bool arrangerInsertMoving = false;
    bool arrangerInsertClipboardSurface(const SurfaceEvent&);
    bool hasExtendedArrangerInserts() const;
    void saveExtendedArrangerInserts(std::ostream&) const;
    struct ExtendedArrangerInsert {
        size_t channel, slot;
        SavedArrangerInsert settings;
    };
    bool readExtendedArrangerInserts(std::istream&, std::vector<ExtendedArrangerInsert>&) const;
    void restoreExtendedArrangerInserts(const std::vector<ExtendedArrangerInsert>&, bool clearAll = false);
    bool readArrangerRouting(std::istream&, SavedArrangerRouting&) const;
    void applyArrangerRouting(const SavedArrangerRouting&);
    void resetArrangerRouting();
    std::atomic<bool> arrangerMixerOpen {false};
    std::atomic<bool> arrangerInputInsertsOpen {false};
    std::atomic<int> arrangerMixerChannel {0}; // 0..31 tracks, 32 input, 33 master
    UsbAudioInput arrangerUsbInput;
    // Keep existing numeric IDs stable for saved projects.
    enum class ArrangerInputSource { Off, Line, Mic, Usb, Interface, LineLeft, LineRight };
    static constexpr std::array arrangerInputChoices {
        ArrangerInputSource::Off, ArrangerInputSource::Line, ArrangerInputSource::LineLeft,
        ArrangerInputSource::LineRight, ArrangerInputSource::Mic, ArrangerInputSource::Usb,
        ArrangerInputSource::Interface
    };
    static constexpr const char* arrangerInputNames[] {
        "off", "line", "mic", "usb", "interface", "line-left", "line-right"
    };
    static constexpr const char* arrangerInputLabels[] {
        "Off", "Rear Line 1/L + 2/R (Stereo)", "Built-in Mic", "USB-C from Computer",
        "USB Audio Interface", "Rear Line 1/L (Mono)", "Rear Line 2/R (Mono)"
    };
    std::atomic<ArrangerInputSource> arrangerInputSource {ArrangerInputSource::Line};
    std::atomic<int> arrangerInputSourceRequest {-1};
    int arrangerInputSourceChoice = -1; // UI thread; -1 closes the picker.
    bool arrangerInputSourceInitialized = false; // Service thread.
    std::atomic<bool> arrangerInputRouteFailed {false};
    void openInputSourcePicker();
    void drawInputSourcePicker(juce::Graphics&);
    void serviceInputSource(Hardware&);
    void resetInputInserts(bool useDefaults = true);
    std::atomic<float> arrangerInputGain {1.f}, arrangerInputPan {0.f}, arrangerMasterGain {1.f};
    std::atomic<bool> arrangerInputMonitor {false}, arrangerInputMute {false}, arrangerRecordWet {true};
    std::atomic<float> arrangerInputPeakL {0.f}, arrangerInputPeakR {0.f};
    opensampl_input_fx::InputChain arrangerInputFx {}; // DSP state is audio-thread-owned
    // Track, master and bus DSP state is only touched by the audio callback.
    std::array<opensampl_input_fx::Chain,opensampl_routing::fxChannels> arrangerChannelFx {};
    std::array<std::array<std::atomic<int>,opensampl_input_fx::inputSlots>,insertEditorChannels> arrangerChannelFxType {};
    std::array<std::array<std::atomic<float>,opensampl_input_fx::inputSlots>,insertEditorChannels> arrangerChannelFxAmount {};
    std::array<std::array<std::atomic<float>,opensampl_input_fx::inputSlots>,insertEditorChannels> arrangerChannelFxMix {};
    std::array<std::array<std::atomic<bool>,opensampl_input_fx::inputSlots>,insertEditorChannels> arrangerChannelFxBypass {};
    std::atomic<int> arrangerChannelFxSlot {0};
    std::atomic<int> arrangerInputFxSlot {0};
    std::atomic<bool> arrangerFxDetailOpen {false};
    std::atomic<int> arrangerFxParameter {0};
    opensampl_knob_fx::ExternalFx externalKnobFx;
    std::array<std::atomic<int64_t>, opensampl_knob_fx::knobCount> knobFxSettings {{opensampl_knob_fx::master << 8,
        opensampl_knob_fx::master << 8, opensampl_knob_fx::master << 8}};
    std::shared_ptr<const opensampl_knob_fx::Timeline> knobFxPlayback =
        std::make_shared<const opensampl_knob_fx::Timeline>();
    std::atomic<bool> knobFxOpen {false}, knobFxEditing {false};
    std::atomic<unsigned> knobFxTouched {0};
    opensampl_knob_fx::StereoBank knobFxMaster {}, knobFxPads {};
    std::array<opensampl_knob_fx::StereoBank, arrangerTrackCount> knobFxTrackPads {};
    std::array<std::array<unsigned, opensampl_knob_fx::knobCount>, arrangerTrackCount> knobFxTrackTail {};
    uint32_t knobFxTailTracks = 0;
    std::array<opensampl_knob_fx::Setting, opensampl_knob_fx::knobCount> knobFxPrevious {};
    std::array<int, opensampl_knob_fx::knobCount> knobFxReleaseBlocks {};
    opensampl_knob_fx::Take knobFxPending;
    opensampl_knob_fx::Timeline knobFxStaged;
    size_t knobFxPointsRemaining = 0, knobFxTakesRemaining = 0;
    void closeKnobFxGesture();
    std::atomic<bool> knobFxRecording {false};
    bool knobFxDelete = false, knobFxFull = false, knobFxLaneSelected = false;
    bool knobFxEditorFromLane = false;
    void selectKnobFxTake(int index);
    int knobFxSelected = 0, knobFxTake = -1, knobFxPoint = 0;
    int64_t knobFxLastTick = 0;
    void publishKnobFx(opensampl_knob_fx::Timeline);
    void resetKnobFx();
    void finishKnobFxTake();
    void serviceKnobFxTake();
    bool knobFxSurface(const SurfaceEvent&);
    void drawKnobFx(juce::Graphics&);

    // Experimental live insert automation: UI/service-thread owned, not audio callback.
    struct InsertAutomationPoint {
        int64_t tick = 0;
        uint8_t channel = 0, slot = 0, parameter = 0;
        float value = 0.f;
    };
    // An automation region is an editable timeline object; points remain the
    // playback source, so the existing audio engine is unchanged.
    struct InsertAutomationClip {
        uint64_t id = 0;
        int64_t start = 0, end = 0;
        uint8_t channel = 0, slot = 0, parameter = 0;
    };
    std::vector<InsertAutomationClip> insertAutomationClips;
    uint64_t nextInsertAutomationClipId = 1;
    uint64_t selectedInsertAutomationClip = 0;
    bool automationEditorOpen = false;
    int automationEditorZoom = 0;
    bool automationEditorReplaceRecording = false;
    int64_t automationEditorLastWriteTick = -1;
    float automationEditorLastWriteValue = 0.f;
    int automationEditorK1 = -1, automationEditorK2 = -1, automationEditorK3 = -1, automationEditorFader = -1;
    uint64_t automationTakeFirstClipId = 1;
    int automationK1Last = -1;
    int automationK2Last = -1;
    int automationK3Last = -1;
    int64_t selectedAutomationPointTick = -1;
    mutable std::recursive_mutex insertAutomationMutex;
    std::vector<InsertAutomationPoint> insertAutomationPoints;
    bool insertAutomationArmed = false;
    int64_t insertAutomationLastTick = -1;
    void captureInsertAutomation(int channel, int slot, int parameter, float value);
    void writeAutomationEditorReplacePoint(int64_t tick, float value);
    void applyInsertAutomation();
    void extendMixerAutomationTake(int64_t tick);

    // Compressor parameters shared by the arranger input/track instances.
    // Indexed 0=ratio, 1=knee, 2=makeup, 3=attack, 4=release.
    std::array<std::array<std::array<std::atomic<float>,5>,opensampl_input_fx::inputSlots>,insertEditorChannels> arrangerCompressorParams {};
    // EQ6: 6 x frequency/gain/Q plus edge filter shapes, one state per arranger insert.
    std::array<std::array<std::array<std::atomic<float>,20>,opensampl_input_fx::inputSlots>,insertEditorChannels> arrangerEq6Params {};
    // Delay: feedback/spread/tone; Reverb: predelay/damping/width.
    std::array<std::array<std::array<std::atomic<float>,3>,opensampl_input_fx::inputSlots>,insertEditorChannels> arrangerTimeFxParams {};
    // Key, scale, correction speed, and formant shift per Arranger insert.
    std::array<std::array<std::array<std::atomic<float>,opensampl_fx::advancedControlCount>,
                          opensampl_input_fx::inputSlots>,insertEditorChannels> arrangerAdvancedParams {};
    std::array<std::array<std::array<std::atomic<float>,4>,opensampl_input_fx::inputSlots>,insertEditorChannels> arrangerPitchParams {};

    std::array<std::atomic<int>,opensampl_input_fx::inputSlots> arrangerInputFxType {};
    std::array<std::atomic<float>,opensampl_input_fx::inputSlots> arrangerInputFxAmount {};
    std::array<std::atomic<float>,opensampl_input_fx::inputSlots> arrangerInputFxMix {};
    std::array<std::atomic<bool>,opensampl_input_fx::inputSlots> arrangerInputFxBypass {};
    std::atomic<bool> playlistTrackTypeEditing {false};
    std::atomic<int> playlistTypeChoice {0};
    std::atomic<uint64_t> playlistSelected {0};
    std::optional<opensampl_playlist::Clip> pendingArrangerPlacement;
    int emptyArrangerPlacementTrack(int after) const;
    void finishArrangerPlacement(opensampl_playlist::Clip clip, bool replace);
    std::atomic<bool> playlistMoving {false};
    std::atomic<bool> playlistLoopEditing {false};
    bool arrangerCutTool = false;
    bool arrangerStretchTool = false;
    juce::String cutStatus;
    void cutArrangerAtCursor();
    juce::String cutPatternClip(const opensampl_playlist::Clip&, int64_t);
    void explodeArrangerClip();
    bool sameSequenceSounds(int left, int right) const;
    static bool sameSoundKit(const SoundKit&, const SoundKit&);
    static bool sameInsertKit(const InsertKit&, const InsertKit&);
    std::atomic<int> playlistFineOffset {0};
    // Disk-backed playback cache. Worker performs all file I/O; callback only
    // reads an immutable, bounded PCM window. Supports long recordings.
    struct AudioWindow {
        uint64_t clipId = 0;
        int64_t firstFrame = 0;
        uint64_t sourceFrames = 0;
        uint32_t sampleRate = 0;
        std::string source;
        std::shared_ptr<const std::vector<float>> pcm;
    };
    std::shared_ptr<const std::vector<AudioWindow>> audioWindows;
    std::atomic<bool> audioWorkerStop {false};
    std::atomic<int64_t> audioWantedTick {0};
    std::thread audioWorker;
    void audioPlaybackWorker();
    void prepareArrangerMidiTake();
    void extendArrangerMidiClip(uint64_t id, int pattern, int64_t sourceEnd, int64_t timelineEnd);
    int freeArrangerSequence(int excluded = -1) const;
    int instrumentChangeSequence(int sequence);
    bool usesArrangerPlayback(int currentPage) const;
    void publishPlaylist();
    struct SongEntry {
        int sequence, firstBar, lastBar, repeats;
        bool operator==(const SongEntry& other) const {
            return sequence == other.sequence && firstBar == other.firstBar &&
                lastBar == other.lastBar && repeats == other.repeats;
        }
    };
    static constexpr int classicSongLimit = 128;
    std::vector<SongEntry> classicSong;
    std::atomic<bool> classicSongOpen {false};
    std::shared_ptr<const std::vector<opensampl_playlist::Clip>> classicSongPlayback;
    enum class SongView { List, Picker, Convert, Remove };
    SongView classicSongView = SongView::List;
    int classicSongRow = 0, classicSongChoice = 0, classicSongField = 0;
    juce::String classicSongStatus;
    void stopClassicSong();
    bool classicSongSurface(const SurfaceEvent&);
    void drawClassicSong(juce::Graphics&);
    std::vector<int> classicSongChoices() const;
    std::vector<opensampl_playlist::Clip> classicSongClips() const;
    juce::String convertClassicSong(bool toArranger);
    std::vector<midi_grid::Note> notesForSequenceEdit(int sequence) const;
    std::atomic<bool> songMode {false};
    std::array<std::atomic<uint8_t>, 16> song {}; // sequence indices, 0..127
    std::atomic<int> songPosition {0};
    std::atomic<int> songLength {4};
    std::atomic<float> drive {0.0f};
    std::atomic<float> cutoff {1.0f};
    float filterL = 0, filterR = 0; // audio thread only
    std::atomic<int> notice {0}; // 0 idle, 1 saved, 2 error, 3 loaded, 5 trimmed, 6 no trim

    std::atomic<unsigned> mixProfileSamples {0};
    std::array<std::atomic<uint64_t>, 3> mixProfileTotalNs {}, mixProfilePeakNs {};
    std::atomic<bool> mixProbeEnabled {false};
    std::atomic<unsigned> mixProbeFrames {0}, mixProbeClampedFrames {0};
    std::atomic<float> mixProbeMasterInputPeak {0.f}, mixProbeOutputPeak {0.f};

    enum class LooperState { CountIn, Recording, Playing, Overdub, ManualOverdub, Paused };
    struct LooperTake {
        static constexpr size_t waveformBins = 144;
        LooperTake(size_t frames, int beats, int beatsPerBar)
            : pcm(frames * 2), beatFrames(double(frames) / beats), barBeats(beatsPerBar) {}
        std::vector<int16_t> pcm;
        std::atomic<LooperState> state {LooperState::CountIn};
        const double beatFrames;
        const int barBeats;
        int64_t arrangementTick = -1; // Set before publishing the take.
        std::atomic<bool> arrangementStartPending {false};
        std::array<std::atomic<int>, waveformBins> peaks {};
        std::atomic<size_t> progress {0}, playhead {0};
        size_t waveformBin = waveformBins;
        int waveformPeak = 0;
        std::atomic<bool> rewind {false}, undoReady {false}, hasUndo {false}, undoRequested {false};
        std::atomic<bool> manualOverdubQueued {false};
        std::atomic<bool> exportFreeze {false}, exportReady {false};
        size_t exportedUndoPrefix = 0; // Published with exportReady.
        std::vector<int16_t> undoPcm; // Prepared off the audio thread, read after undoReady.
        std::array<int, waveformBins> undoPeaks {};
        size_t undoFrames = 0, restoreEnd = 0, restoreFramesLeft = 0;
        size_t cursor = 0; // audio thread only
        bool atLoopEnd = false;
    };
    using LooperRack = opensampl_instruments::MixerInserts;
    std::shared_ptr<LooperTake> looperTake;
    std::vector<std::shared_ptr<LooperTake>> retiredLooperTakes;
    std::shared_ptr<const LooperRack> looperRack = std::make_shared<const LooperRack>();
    std::vector<std::shared_ptr<const LooperRack>> retiredLooperRacks;
    std::shared_ptr<const LooperRack> looperInputRack = std::make_shared<const LooperRack>();
    opensampl_input_fx::Chain looperFx, looperInputFx;
    std::atomic<bool> looperOpen {false};
    std::atomic<bool> looperMonitor {false}, looperClockReset {false}, looperOverdubEnabled {false};
    std::atomic<int> looperBeat {-1};
    double looperClickFramesLeft = 0.0;
    int looperClockBeat = 0, looperClickAge = 0, looperLeadBeats = 0;
    float looperClickPhase = 0.f;
    bool looperClickAccent = false;
    std::chrono::steady_clock::time_point looperHoldStarted {};
    SurfaceEvent looperShortPress {};
    bool looperLoopHeld = false, looperLongPress = false, looperReplayPress = false;
    bool looperRackOpen = false, looperFxDetail = false, looperEditingInput = false;
    int looperBarsIndex = 1, looperSlot = 0, looperParameter = 0;
    bool looperEraseConfirm = false;
    std::atomic<bool> looperArrangementEnabled {false};
    std::atomic<bool> looperResampleInstrument {false};
    enum class LooperDestination { SD, Pad, Arranger };
    struct LooperExport {
        std::shared_ptr<LooperTake> take;
        LooperDestination destination;
        int pattern, pad, track;
        int64_t tick;
    };
    std::optional<LooperExport> looperExportJob;
    bool looperExportOpen = false, looperExportPadPicker = false;
    int looperExportPad = -1;
    void queueLooperExport(LooperDestination, int pad = -1);
    void serviceLooperExport();
    juce::String looperMessage;
    bool looperSurface(const SurfaceEvent&);
    void serviceLooper();
    void drawLooper(juce::Graphics&);
    int64_t looperArrangementStartTick() const noexcept;
    void startLooper();
    bool prepareLooperUndo(LooperTake&);
    void prepareLooperFx(float tempo, const opensampl_knob_fx::ExternalFx::RackState* plugins);
    float looperClick(LooperTake*, double beatFrames, int barBeats, bool enabled);
    void processLooperInput(float& l, float& r);
    void mixLooperSignal(float l, float r, float inputL, float inputR, bool monitor, float& left, float& right);
    void mixLooper(LooperTake&, float inputL, float inputR, bool monitorInput, float& left, float& right);

};
