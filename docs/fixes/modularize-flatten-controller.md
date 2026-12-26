# Extract pad flattening into FlattenController

The pad flattening workflow (`opensampl_flatten.cpp`) was still implemented as `OpenSamplApp` members, with its selected pad/sequence, render settings, source sample, async render future and status message stored in `opensampl_app.h`. Unrelated surfaces and overlay checks read those fields directly.

## Change

- Added `src/opensampl/opensampl_flatten.h` defining `FlattenController`, with a private `Impl` owning the target pad and sequence, flattened settings, source sample, worker future and message.
- Reworked `opensampl_flatten.cpp` into the controller implementation: `openForSelectedPad`, `surface`, `draw`, `service` and `shutdown`, plus `active` and `busy` accessors.
- Removed the flatten fields, settings alias and methods from `OpenSamplApp`; the app now owns a `FlattenController`, delegates surface routing, drawing, servicing and destructor shutdown to it, and the sample-edit tool opens it through `openForSelectedPad`.
- Updated edit history, remote pointer routing and device-activity checks to use controller accessors instead of raw flatten state.

The rendered WAV, reset controls, chop reversal, SD storage path, status messages and overlay layout are unchanged.

## Verification

- ARM64 Docker build: `make -j4` succeeds with `-Wall -Wextra -Werror`.
- Python suite: `Ran 404 tests ... OK (skipped=23)`.
- Native regressions pass: arranger audio/automation/performance edits, chop workspace navigation, expansion index, external MIDI recording, levels/ratchet recording, live multi-pad chopping (`Live multi-pad chopping passed with per-pad slices, lights and WAV assignment`), MIDI sync output, pad mixer banks, pad onset/lights, piano pad view, quantize triplets, sample browser index, sample edit controls, sequence arranger monitor and song/sequence handoff.
- `native-session-smoke` was not run because it requires a disposable SD-card copy containing the sample projects.
