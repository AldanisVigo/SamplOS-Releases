# Arrangement integration checkpoint

This checkpoint adds three independently testable source components:

1. `arrangement_callback_bridge.h`: bounded, allocation-free stereo int32 mix adapter for `ArrangementTransport`. It is **not yet called** from `OpenSamplApp::render()`; no live callback claim is made.
2. `arrangement_editor.h`: typed playlist operations for adding tracks, drum/instrument patterns, audio clips, moving clips between compatible tracks, muting and sorted automation point edits. This controller is **not yet bound** to the MPC buttons/encoder.
3. `triad3_ui.h`: initial JUCE 320x240 OSC/FILTER/ENV/LFO page painter, with placeholder MOD/FX/PRESETS pages. This painter is **not yet invoked** by the app. It has not been compiled against the target JUCE toolchain.

Still required: production callback and transport handoff with no data races; pad-bank sample mapping; device button/encoder routing; complete Triad-3 parameter/preset integration; project save/load command wiring; target ARM64 build and hardware test.

Host tests: `arrangement_callback_bridge_test.cpp`, `arrangement_editor_test.cpp` and previous arrangement tests.

## Track type persistence update (project format 17)
- The eight Song/Playlist track type designations are serialized as a TRACK_TYPES record after the playlist block.
- Loader validates all eight designations (0..3) before mutating the current project and defaults older projects to Drums.
- This is **not** a completed audio/automation track implementation: playback callback, track-specific editors, and clip authoring remain unconnected.
- Full target build and hardware tests are pending.

## Playback routing guard (incremental integration)
- The legacy audio callback now reads each clip's track type and triggers legacy pattern voices only for Drums (0) and Instrument (1). It skips Audio (2) and Automation (3), preventing mislabeled pattern clips from sounding as drums.
- This is an incremental routing safety fix, NOT unified transport or complete audio/automation playback.
- Added `tests/test_track_playback_routing.py`; test and existing layout tests pass locally. ARM64 build and hardware behavior remain unverified.

## Typed editor safety and automation edit update
- Added track type changes only for tracks without clips (prevents orphaning incompatible clips).
- Added track solo and validated track gain/pan editing.
- Added deletion of individual automation points, including removal of empty lanes.
- Expanded arrangement editor regression coverage; host C++ test and four Python routing/layout tests pass.
- These operations are model/editor APIs only, not yet bound to the MPC Sample UI.
- The production callback, complete typed audio/automation UI, recording and project integration remain outstanding.

## Track lifecycle editor update (03)
- Added renameTrack, removeTrack (with dependent clip/automation cleanup), addPattern, and safe removePattern (rejects referenced patterns).
- C++ editor regression includes destructive edits and typed arrangement project round-trip; passed on host.
- Three source layout tests and playback routing Python tests passed on host.
- Not yet connected to MPC controls, production transport, or device build.

## Playback ownership adapter update (04)
- Added `ArrangementCallbackBridge::renderExclusiveInt32` for exclusive arrangement output, rather than additive layering over legacy Song audio.
- The exclusive adapter zeroes its output even while paused/stopped, avoiding stale legacy buffer contents.
- Extended host regression tests for exclusive play/pause/stop and timeline progression; C++ test passed.
- Three layout tests passed. No claim of production `OpenSamplApp::render()` wiring or ARM64 validation.
- Remaining: explicit legacy-vs-arrangement ownership switch in the production callback, thread-safe immutable arrangement handoff, device control routing, recording and persistence integration.

## Checkpoint 05 — transport command handoff
Added `ArrangementCommandQueue`, a bounded SPSC queue for play/pause/stop/seek/tempo requests. The exclusive callback bridge drains commands on the audio thread before rendering. Queue-full reports failure to the caller instead of overwriting commands. Host queue and callback bridge tests pass. This is **not** yet connected to `OpenSamplApp::render()`; arrangement snapshot publication and live ownership switching still require integration.

## Checkpoint 06 — Production callback ownership boundary
- `OpenSamplApp::render()` now has an exclusive typed-arrangement branch before legacy voice and playlist processing.
- The branch is **disabled by default** until the UI publishes a complete arrangement and performs a safe playback handoff. No new hardware control mapping is claimed.
- Added source-contract tests confirming exclusive routing and default-off state.
- Remaining: snapshot handoff, user-facing controls, audio clips/recording, automation editing, and complete ARM64 verification.
