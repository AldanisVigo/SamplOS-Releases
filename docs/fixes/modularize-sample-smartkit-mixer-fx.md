# Modularize sample, FX preset, SmartKit and mixer preset code

`src/opensampl/opensampl_app.cpp` and `opensampl_app.h` had grown past 22,000 and 2,500 lines. Even small fixes to independent features required searching and editing those two files, which made review and regression testing slower.

## Cause

Several self-contained subsystems were implemented as private `OpenSamplApp` members or file-local helpers inside `opensampl_app.cpp`:

- The `Sample` data model lived inside the application class.
- Normalized FX parameter display, EQ6 presets and factory preset tables were at the top of `opensampl_app.cpp`.
- SmartKit analysis, saving, input handling and drawing were spread across app members, even though `opensampl_smart_kit.cpp` already contained the whole workflow.
- Mixer channel presets kept their state and UI methods directly on `OpenSamplApp`.

## Change

- Moved `Sample` into `src/opensampl/sample.h`; `OpenSamplApp::Sample` remains as an alias so existing callers and tests keep working.
- Added `src/opensampl/opensampl_fx_presets.h/.cpp` for EQ6 frequency/gain/Q conversion, parameter display strings, and factory/arranger preset catalogs. `opensampl_app.cpp` imports these with `using` declarations.
- Turned SmartKit into `SmartKitController` in `opensampl_smart_kit.h/.cpp`, owning its stage, mode, hits, futures, lights and cancellation state. The app exposes only `open`, `surface`, `draw`, `service`, `shutdown`, status accessors and stem completion callbacks.
- Turned mixer channel presets into `MixerPresetsController` in `opensampl_mixer_presets.h/.cpp`, with private implementation state, scan/save/recall methods, surface handling and drawing. `OpenSamplApp` now delegates open/naming/confirm checks to it.
- Updated the small number of cross-file references in cut tools, stems, remote, edit history and device dialogs.
- Updated `tests/test_insert_fx_parameters_source.py` to inspect the new FX preset module for the moved display names while still checking the remaining contracts in `opensampl_app.cpp`.

No interaction, audio, lighting or persistence behavior was intentionally changed.

## Verification

- ARM64 Docker build: `make -j4` succeeds with `-Wall -Wextra -Werror`.
- Python suite: `Ran 404 tests ... OK (skipped=23)`.
- All native regressions in `Makefile` pass: arranger audio/automation/performance edits, chop workspace navigation, expansion index, external MIDI, levels/ratchet, live multi-pad chopping, MIDI sync output, pad mixer banks, pad onset/lights, piano pad view, quantize triplets, sample browser index, sample edit controls, sequence arranger monitor and song/sequence handoff. `build/live-chop-recording` printed `Live multi-pad chopping passed with per-pad slices, lights and WAV assignment`.
- `native-session-smoke` requires a disposable SD directory argument; it was not run with a real card directory in this pass.

## Follow-up

- Continue extracting cohesive subsystems out of `opensampl_app.cpp`, starting with low-coupling helpers and controllers that can preserve existing source-inspection test contracts or have their tests updated alongside the move.
- Keep `OpenSamplApp` as the orchestration/audio-thread owner while moving UI state, editing workflows and project serialization helpers into focused classes.
