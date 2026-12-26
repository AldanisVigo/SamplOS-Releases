# Extract sample matching into SampleMatchController

Key/tempo sample matching (`opensampl_sample_match.cpp`) was still implemented as `OpenSamplApp` members. `opensampl_app.h` carried its entry list, scan worker and cancellation flag, tag cache, target key/tempo, filtered rows, keyboard pad consumption and overlay state, while other screens reached into those fields.

## Change

- Added `src/opensampl/opensampl_sample_match.h` defining `SampleMatchController` with a private `Impl` owning the target, scan/cache state, worker future, matches, rows, pad consumption and overlay refresh state.
- Reworked `opensampl_sample_match.cpp` into the controller implementation: begin/close, background scan service, key/tempo filtering, auditioning, surface routing and drawing.
- The tag cache and scan types are now private to the controller implementation; the scan entry point is a private controller member and still decodes/analyses missing tags with the existing helpers.
- Replaced the raw sample-match fields and methods in `OpenSamplApp` with a `SampleMatchController` member and accessors (`active`, `surface`, `draw`, `service`, `close`, `shutdown`).
- Updated app browser opening, drawing, input routing, service and destructor shutdown, plus expansion-browser overlay ownership checks, to use the controller.

Key/tempo scoring, folder and browser-search sources, background analysis cadence, auto-preview, preview/loading actions and overlay layout are unchanged.

## Verification

- ARM64 Docker build: `make -j4` succeeds with `-Wall -Wextra -Werror`.
- Python suite: `Ran 404 tests ... OK (skipped=23)`.
- Native regressions pass: arranger audio/automation/performance edits, chop workspace navigation, expansion index, external MIDI recording, levels/ratchet recording, live multi-pad chopping (`Live multi-pad chopping passed with per-pad slices, lights and WAV assignment`), MIDI sync output, pad mixer banks, pad onset/lights, piano pad view, quantize triplets, sample browser index, sample edit controls, sequence arranger monitor and song/sequence handoff.
- `native-session-smoke` was not run because it requires a disposable SD-card copy containing the sample projects.
